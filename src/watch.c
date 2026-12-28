// SPDX-License-Identifier: GPL-3.0-or-later
// BO2 (PPSA34502 v1.010) resolution watcher. Launches the game if it is not running, then stays
// resident and patches campaign (eboot.bin) and Zombies (codzm.elf) in memory each time one starts,
// before its renderer initialises. Never closes the game, never touches files, ignores multiplayer.
// Build with -DRES=1440 or 2160. Add -DHFR for 120 Hz: hfr.h then redirects the game's one
// sceVideoOutOpen call so the game itself asks the system for 120 Hz output, and stays at 60 if refused.
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <time.h>
#include <unistd.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include "patches.h"
#ifndef RES
#define RES 2160
#endif
#define COUNT(a) (int)(sizeof(a) / sizeof(*(a)))
#define MAXN 32

extern const intptr_t KERNEL_ADDRESS_DMAP_BASE;
int kernel_proc_getpaddr(int, unsigned long, unsigned long*, unsigned long*);
typedef struct { uint32_t app_id; uint64_t u1; uint32_t type; char title[10]; char u2[0x3c]; } app_info_t;
typedef struct { uint32_t size, user_id, app_opt; uint64_t crash_report; uint32_t check_flag; } launch_ctx_t;
typedef struct { char pad[45], msg[3075]; } note_t;
int sceKernelGetAppInfo(pid_t, app_info_t*);
int sceKernelSendNotificationRequest(int, note_t*, size_t, int);
int sceUserServiceInitialize(void*);
int sceUserServiceGetForegroundUser(uint32_t*);
int sceSystemServiceLaunchApp(const char*, char**, launch_ctx_t*);

typedef struct { const char *name; const patch_t *p; int n; intptr_t vid, flip, pool, open, stub, cave, res, lat; uint8_t ltail[7]; intptr_t cap, maxfps; } prog_t;
static const prog_t progs[] = {
  {"campaign", patch_sp, COUNT(patch_sp), 0x2b71e20, 0x2b71e80, 0x2221fa8, 0x62aeca, 0x7b4ce0, 0x7c2700, 0x31dffb0, 0x65f332, {0x3b, 0x48, 0x8d, 0x05, 0x75, 0x2b, 0x51}, 0x371883, 0x1b747e8},
  {"Zombies", patch_zm, COUNT(patch_zm), 0x38d7ea0, 0x38d7f00, 0x2cf0780, 0x7671ca, 0x8f37a0, 0x901200, 0x3f46040, 0x79b522, {0x3b, 0x48, 0x8d, 0x05, 0x05, 0xca, 0x13}, 0x3842ae, 0x23f9a68}};

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static uint32_t rd(pid_t p, intptr_t a) { uint32_t v = 0; mdbg_copyout(p, a, &v, 4); return v; }
static const uint8_t *want(const patch_t *p) { return RES == 1440 ? p->p1440 : p->p2160; }
static int known(const patch_t *p, const uint8_t *c) { return !memcmp(c, p->old, 4) || !memcmp(c, p->p1440, 4) || !memcmp(c, p->p2160, 4); }
static void note(const char *f, ...) {
  static note_t n; va_list a; memset(&n, 0, sizeof n);
  va_start(a, f); vsnprintf(n.msg, sizeof n.msg, f, a); va_end(a);
  printf("[note] %s\n", n.msg); sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
}
static pid_t find(char *comm, size_t cl) {
  static char *b; static size_t cap; int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0}; app_info_t ai;
  if (!b) b = malloc(cap = 1 << 20);
  size_t n = cap; if (!b || sysctl(mib, 4, b, &n, 0, 0)) return -1;
  for (char *p = b; p < b + n;) {
    struct kinfo_proc *k = (void*)p; p += k->ki_structsize; memset(&ai, 0, sizeof ai);
    if (!sceKernelGetAppInfo(k->ki_pid, &ai) && !strncmp(ai.title, "34502", 5)) { snprintf(comm, cl, "%s", k->ki_comm); return k->ki_pid; }
  }
  return -1;
}
// number of sites holding a known value; *done = sites already holding the wanted value
static int match(pid_t pid, intptr_t base, const prog_t *g, int *done) {
  uint8_t c[4]; int m = 0; *done = 0;
  for (int j = 0; j < g->n; j++) {
    if (mdbg_copyout(pid, base + g->p[j].va, c, 4) || !known(&g->p[j], c)) return m;
    m++; *done += !memcmp(c, want(&g->p[j]), 4);
  }
  return m;
}
static int patch(pid_t pid, intptr_t base, const prog_t *g) {
  intptr_t ka[MAXN]; uint8_t c[4]; unsigned long pa, len; int w = 0;
  if (g->n > MAXN) return -1;
  for (int j = 0; j < g->n; j++) { // check every site through the kernel map before writing any
    if (kernel_proc_getpaddr(pid, base + g->p[j].va, &pa, &len) || len < 4) return -1;
    ka[j] = KERNEL_ADDRESS_DMAP_BASE + pa;
    if (kernel_copyout(ka[j], c, 4) || !known(&g->p[j], c)) return -1;
  }
  for (int j = 0; j < g->n; j++) {
    kernel_copyin(want(&g->p[j]), ka[j], 4);
    if (!mdbg_copyout(pid, base + g->p[j].va, c, 4) && !memcmp(c, want(&g->p[j]), 4)) w++;
  }
  return w;
}
#ifdef HFR
#include "hfr.h"
#endif
static void *launch(void *u) {
  launch_ctx_t c = {.size = sizeof c}; char *argv[] = {0}; (void)u;
  sceUserServiceInitialize(0);
  if (!sceUserServiceGetForegroundUser(&c.user_id)) printf("launch: %#x\n", sceSystemServiceLaunchApp("PPSA34502", argv, &c));
  return 0;
}

int main(void) {
  char comm[32] = "", cc[32] = ""; pid_t pid, cur = -1; intptr_t base, cb = 0; const prog_t *g = 0; pthread_t t;
  enum { NEW, RUN, SKIP } st = SKIP; double seen = 0, gone = now(), sec = 0, lt = 0, worst = 0; uint32_t f, fl = 0, fs = 0, slow = 0;
  int shown = 0;
  signal(SIGPIPE, SIG_IGN); setvbuf(stdout, 0, _IONBF, 0);
#ifdef HFR
  int hs = 0; note("BO2 %dp 120 Hz patch ready", RES);
#else
  note("BO2 %dp patch ready", RES);
#endif
  if (find(comm, sizeof comm) < 0) pthread_create(&t, 0, launch, 0);
  for (;; usleep(2000)) {
    double n = now();
    if ((pid = find(comm, sizeof comm)) < 0) { if (cur >= 0) { printf("%s gone\n", cc); cur = -1; gone = n; } if (n - gone > 60) break; continue; }
    base = kernel_dynlib_mapbase_addr(pid, 0);
    if (pid != cur || (base > 0 && base != cb) || strcmp(comm, cc)) {
      cur = pid; cb = base; snprintf(cc, sizeof cc, "%s", comm); st = NEW; seen = n; g = 0;
#ifdef HFR
      hs = 0;
#endif
      printf("program %s pid %d base %#lx\n", comm, pid, (long)base);
    }
    if (st == NEW) {
      if (base <= 0) { if (n - seen > 20) st = SKIP; continue; }
      for (int i = 0; i < COUNT(progs) && st == NEW; i++) {
        int done; if (match(pid, base, &progs[i], &done) != progs[i].n) continue;
        g = &progs[i]; uint32_t w = rd(pid, base + g->vid);
        if (w) { printf("%s already running at %u wide, %d/%d sites patched\n", g->name, w, done, g->n);
          if (done != g->n) note("BO2 %s started before the patch. Close the game and open it again.", g->name); }
        else { int k = patch(pid, base, g); w = rd(pid, base + g->vid);
          printf("%s matched %.0f ms after start, wrote %d/%d, width still %u\n", g->name, (now() - seen) * 1000, k, g->n, w);
          if (k == g->n && !w) note("BO2 %s: %dp patch applied", g->name, RES); else note("BO2 %s: patch failed (%d/%d)", g->name, k, g->n); }
        st = RUN; shown = 0; sec = lt = n; worst = 0; slow = 0; fl = fs = rd(pid, base + g->flip);
      }
      if (st == NEW && n - seen > 20) { printf("%s not recognised, left alone\n", comm); st = SKIP; }
    } else if (st == RUN) {
#ifdef HFR
      hs = hfr_step(pid, base, g, hs, n - seen);
#endif
      if ((f = rd(pid, base + g->flip)) != fl) { double ms = (n - lt) * 1000; if (ms > worst) worst = ms; if (ms > 25) slow++; lt = n; fl = f; }
      if (!shown && f) { shown = 1; printf("%s first frame %.0f ms after start\n", g->name, (n - seen) * 1000); }
      if (n - sec >= 2) {
        printf("%s %ux%u out %ux%u fps %.1f worst %.0f ms slow %u pool free %.0f MiB\n", g->name, rd(pid, base + g->vid), rd(pid, base + g->vid + 4),
          rd(pid, base + g->vid + 8), rd(pid, base + g->vid + 12), (f - fs) / (n - sec), worst, slow,
          (rd(pid, base + g->pool + 0x52c) - rd(pid, base + g->pool + 0x1c)) / 1048576.0);
        fs = f; sec = n; worst = 0; slow = 0;
      }
    }
  }
  note("BO2 closed, %dp patch stopped", RES);
  return 0;
}
