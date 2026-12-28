// SPDX-License-Identifier: GPL-3.0-or-later
// 120 Hz output for BO2, firmware 14.42 only (library code is compared first; anything else stays at 60 Hz).
// libSceVideoOut keeps "title declared 120 Hz" (attribute3 & 0x40) in one variable, read once at start.
// The routine below runs inside the game in place of its sceVideoOutOpen call: open, let the library
// initialise, set that variable, ask if output mode 15 (119.88 Hz) is available, switch only if it is.
#define VO_CHECK 0x184f2   // cmp dword ptr [declared], 0
#define VO_FLAG  0x358d0
enum { H_WAIT, H_ARMED, H_ON, H_OFF };

static int kwrite(pid_t pid, intptr_t va, const void *old, const void *new, size_t n) {
  unsigned long pa, len; uint8_t c[256];
  if (n > sizeof c || kernel_proc_getpaddr(pid, va, &pa, &len) || len < n) return -1;
  if (kernel_copyout(KERNEL_ADDRESS_DMAP_BASE + pa, c, n) || memcmp(c, old, n)) return -2;
  if (kernel_copyin(new, KERNEL_ADDRESS_DMAP_BASE + pa, n)) return -3;
  return mdbg_copyout(pid, va, c, n) || memcmp(c, new, n) ? -4 : 0;
}
// The display service refuses mode 15 unless the kernel's app record for the process declares it as well.
// Same record sceKernelGetAppInfo returns; checked word for word before one 32-bit value is changed.
#define APPINFO 0x460
#define ATTR3   0x4c
static int declare(pid_t pid) {
  uint8_t a[0x100] = {0}, k[0x58]; intptr_t p = kernel_get_proc(pid); uint32_t v;
  if (!p || sceKernelGetAppInfo(pid, (app_info_t*)a) || kernel_copyout(p + APPINFO, k, sizeof k)) return -1;
  if (memcmp(a, k, sizeof k) || memcmp(k + 0x10, "PPSA34502", 9)) return -2;
  memcpy(&v, k + ATTR3, 4); if ((v & ~0x40040u) != 0x400000) return -3;
  v |= 0x40040; // 0x40 = 120 Hz output, 0x40000 = VRR supported
  if (kernel_copyin(&v, p + APPINFO + ATTR3, 4) || sceKernelGetAppInfo(pid, (app_info_t*)a) || memcmp(a + ATTR3, &v, 4)) return -4;
  return 0;
}
static int kset(pid_t pid, intptr_t va, const void *old, const void *new, size_t n) { // fine if already set
  uint8_t c[256]; if (n <= sizeof c && !mdbg_copyout(pid, va, c, n) && !memcmp(c, new, n)) return 0;
  return kwrite(pid, va, old, new, n);
}
static uint8_t *put(uint8_t *p, const char *b, int n) { memcpy(p, b, n); return p + n; }
#define P(s) p = put(p, s, sizeof(s) - 1)
static uint8_t *imm(uint8_t *p, uint64_t v, int n) { memcpy(p, &v, n); return p + n; }
static uint8_t *call_mode(uint8_t *p, uint64_t fn, int mode) { // fn(handle, mode, 0, 0, 0)
  P("\x89\xdf\xbe"); p = imm(p, mode, 4); P("\x31\xd2\x31\xc9\x45\x31\xc0\x45\x31\xc9\x48\xb8"); p = imm(p, fn, 8); P("\xff\xd0"); return p;
}
static int hfr_code(uint8_t *b, uint64_t open, uint64_t sup, uint64_t cfg, uint64_t flag, uint64_t res) {
  uint8_t *p = b, *j1, *j2;
  P("\x53\x41\x54\x48\x83\xec\x08\x48\xb8"); p = imm(p, open, 8);       // push rbx; push r12; sub rsp,8; mov rax,open
  P("\xff\xd0\x89\xc3\x85\xc0\x0f\x8e"); j1 = p; p += 4;                // call rax; mov ebx,eax; test; jle out
  P("\x49\xbc"); p = imm(p, res, 8); P("\x41\xc7\x04\x24\x01\x00\x00\x00"); // mov r12,res; [r12]=1
  p = call_mode(p, sup, 1); P("\x41\x89\x44\x24\x04");                  // library initialises here
  P("\x48\xb8"); p = imm(p, flag, 8); P("\xc7\x00\x40\x00\x00\x00");    // declared = 0x40
  p = call_mode(p, sup, 15); P("\x41\x89\x44\x24\x08\x85\xc0\x0f\x8e"); j2 = p; p += 4;
  p = call_mode(p, cfg, 15); P("\x41\x89\x44\x24\x0c");
  imm(j2, p - (j2 + 4), 4); P("\x41\xc7\x04\x24\x02\x00\x00\x00");      // done: [r12]=2
  imm(j1, p - (j1 + 4), 4); P("\x89\xd8\x48\x83\xc4\x08\x41\x5c\x5b\xc3"); // out: eax=handle; restore; ret
  return p - b;
}
static int hfr_step(pid_t pid, intptr_t base, const prog_t *g, int s, double age) {
  static const uint8_t zero[256], chk[7] = {0x83, 0x3d, 0xd7, 0xd3, 0x01, 0x00, 0x00};
  uint8_t code[256] = {0}, c[16], oc[5] = {0xe8}, nc[5] = {0xe8}; int32_t r[4];
  if (s == H_WAIT) {
    uint32_t fw = kernel_get_fw_version() >> 16; // 14.42 shares its kernel layout with 14.40 in the SDK
    if (fw != 0x1442 && fw != 0x1440) { note("BO2 %s: 120 Hz needs firmware 14.42, staying at 60", g->name); return H_OFF; }
    if (rd(pid, base + g->vid + 0x90)) {
      if (!mdbg_copyout(pid, base + g->res, r, 16) && r[0] == 2 && r[2] > 0 && !r[3]) return H_ARMED; // set by an earlier run
      note("BO2 %s: too late for 120 Hz, staying at 60", g->name); return H_OFF; } // VideoOut already open
    uint32_t h = 0; if (kernel_dynlib_handle(pid, "libSceVideoOut.sprx", &h) || !h) return s;
    intptr_t lb = kernel_dynlib_mapbase_addr(pid, h), fo = kernel_dynlib_dlsym(pid, h, "sceVideoOutOpen"),
      fs = kernel_dynlib_dlsym(pid, h, "sceVideoOutIsOutputSupported"), fc = kernel_dynlib_dlsym(pid, h, "sceVideoOutConfigureOutput");
    if (lb <= 0 || fo <= 0 || fs <= 0 || fc <= 0) return s;
    if (mdbg_copyout(pid, lb + VO_CHECK, c, 7)) return s;
    int32_t rel = g->stub - (g->open + 5); memcpy(oc + 1, &rel, 4); rel = g->cave - (g->open + 5); memcpy(nc + 1, &rel, 4);
    if (memcmp(c, chk, 7) || mdbg_copyout(pid, base + g->res, r, 16) || r[0] || r[1] || r[2] || r[3]) {
      note("BO2 %s: system library not recognised, staying at 60", g->name); return H_OFF; }
    int n = hfr_code(code, fo, fs, fc, lb + VO_FLAG, base + g->res), e = kwrite(pid, base + g->cave, zero, code, n);
    int d = e ? 0 : declare(pid); printf("declare 120 Hz: err %d\n", d); if (d) e = d * 10;
    if (!e) e = kwrite(pid, base + g->open, oc, nc, 5);
    printf("%s 120 Hz routine: %d bytes, err %d, %.0f ms after start\n", g->name, n, e, age * 1000);
    if (e) note("BO2 %s: 120 Hz setup failed (%d), staying at 60", g->name, e);
    return e ? H_OFF : H_ARMED;
  }
  if (s == H_ARMED) {
    if (mdbg_copyout(pid, base + g->res, r, 16) || r[0] != 2) return s;
    printf("%s mode 1 supported %#x, 120 Hz supported %#x, configure %#x, %.0f ms after start\n", g->name, r[1], r[2], r[3], age * 1000);
    if (r[2] <= 0 || r[3]) { note("BO2 %s: 120 Hz refused (%#x/%#x), staying at 60", g->name, r[2], r[3]); return H_OFF; }
    // Two caps hold the game at 60: a 12 ms latency target, and com_maxfps (whole ms per frame, only with v-sync on).
    uint8_t o[8] = {0x7c}, w[8] = {0xeb}; memcpy(o + 1, g->ltail, 7); memcpy(w + 1, g->ltail, 7);
    static const uint8_t co[8] = {0x7e, 0x20, 0x84, 0xc0, 0x74, 0x1c, 0xb8, 0xe8}, cw[8] = {0xeb, 0x20, 0x84, 0xc0, 0x74, 0x1c, 0xb8, 0xe8};
    intptr_t dv = 0; mdbg_copyout(pid, base + g->maxfps, &dv, 8);
    int e1 = kset(pid, base + g->lat, o, w, 8), e2 = kset(pid, base + g->cap, co, cw, 8);
    printf("%s latency wait err %d, frame cap err %d (com_maxfps %u)\n", g->name, e1, e2, dv ? rd(pid, dv + 0x28) : 0);
    note("BO2 %s: 120 Hz output on%s", g->name, e1 || e2 ? ", but a frame cap is still there" : ""); return H_ON;
  }
  return s;
}
#undef P
