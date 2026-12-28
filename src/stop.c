// SPDX-License-Identifier: GPL-3.0-or-later
// Stops my own resident BO2 watchers: processes named payload.elf whose image contains the watcher's text.
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
static int has(const char *h, size_t n, const char *k, size_t l) { for (size_t i = 0; i + l <= n; i++) if (h[i] == *k && !memcmp(h + i, k, l)) return 1; return 0; }
int main(void) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0}; size_t n = 1 << 20; char *b = malloc(n); static char m[0x40000];
  setvbuf(stdout, 0, _IONBF, 0); if (sysctl(mib, 4, b, &n, 0, 0)) return 1;
  for (char *p = b; p < b + n;) { struct kinfo_proc *k = (void*)p; p += k->ki_structsize;
    if (k->ki_pid == getpid() || strcmp(k->ki_comm, "payload.elf")) continue;
    intptr_t e = kernel_dynlib_mapbase_addr(k->ki_pid, 0); int hit = 0;
    int mb[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, k->ki_pid}; size_t vn = 1 << 20; char *v = malloc(vn);
    if (!sysctl(mb, 4, v, &vn, 0, 0)) for (char *q = v; q < v + vn && !hit;) { struct kinfo_vmentry *w = (void*)q; if (!w->kve_structsize) break; q += w->kve_structsize;
      if (!(w->kve_protection & KVME_PROT_READ) || w->kve_end - w->kve_start > 0x100000) continue;
      for (uint64_t a = w->kve_start; a < w->kve_end && !hit; a += 0x4000) { if (mdbg_copyout(k->ki_pid, a, m, 0x4000)) continue; char key[] = "CO2 %s started before the patch"; key[0] = 'B'; hit = has(m, 0x4000, key, sizeof key - 1); } }
    printf("pid %d base %#lx watcher %d", k->ki_pid, (long)e, hit); if (hit) printf(" stop %d", kill(k->ki_pid, SIGKILL)); puts(""); free(v);
  }
  return 0;
}
