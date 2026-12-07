// End-to-end check of a patched boot.img under qemu-aarch64 (user mode): make emu IMG=out.img
// Maps the image's kernel where ABL would put an Image, a software SPMI arbiter at the real addresses, and the FD base; enters
// the Image start with x0 = fake DTB, as ABL does. A brk at the original code1 target (Android) and at the FD's first word
// (UEFI, after the shim copied it) stops the run; the handler reports which one, x0-x3 and the flag byte the shim wrote.
// `ic iallu` is EL1-only, so its SIGILL is stepped over.
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#define KBASE    0x48000000UL
#define FD_BASE  0xA7100000UL
#define APID     37
#define DTB      0x8C000000UL
#define BRK(n)   (0xD4200000u | ((n) << 5))
static volatile uint32_t *core = (void *)0x0C400000, *cnfg = (void *)0x0C42D000, *obs = (void *)0x0C440000, *chn = (void *)0x0C500000;
static uint64_t android_at;

static void *map(unsigned long a, size_t n) {
  void *p = mmap((void *)a, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (p != (void *)a) {perror("mmap"); exit(2);}
  return p;
}

static void on_sig(int sig, siginfo_t *si, void *uc_) {
  ucontext_t *uc = uc_;
  uint64_t pc = uc->uc_mcontext.pc, *x = (uint64_t *)uc->uc_mcontext.regs;
  if (sig == SIGILL && *(uint32_t *)pc == 0xD508751F) {uc->uc_mcontext.pc += 4; return;}  // ic iallu
  const char *path = pc == android_at ? "android" : pc == FD_BASE ? "uefi" : "LOST";
  dprintf(1, "path=%s pc=%#lx x0=%#lx x1=%lx x2=%lx x3=%lx chn_wdata=%#x chn_cmd=%#x\n", path, (unsigned long)pc, (unsigned long)x[0],
         (unsigned long)x[1], (unsigned long)x[2], (unsigned long)x[3], chn[(0x1000 * APID + 0x10) / 4], chn[(0x1000 * APID) / 4]);
  _exit(sig == SIGTRAP && path[0] != 'L' && x[0] == DTB && !x[1] && !x[2] && !x[3] ? 0 : 1);
}

int main(int argc, char **argv) {
  if (argc != 3) {fprintf(stderr, "usage: emutest <patched.img> <flag byte>\n"); return 2;}
  int fd = open(argv[1], O_RDONLY);
  uint8_t hdr[4096];
  if (fd < 0 || read(fd, hdr, sizeof hdr) != sizeof hdr || memcmp(hdr, "ANDROID!", 8)) {fprintf(stderr, "bad image\n"); return 2;}
  uint32_t ks = *(uint32_t *)(hdr + 8);
  uint8_t *k = map(KBASE, (ks + 0xFFFFF) & ~0xFFFFFUL);
  if (pread(fd, k, ks, 4096) != ks) {fprintf(stderr, "short read\n"); return 2;}

  // shim header (shim.S): code1 -> shim; android_off at +0x10, fd_off at +0x20
  uint32_t c1 = *(uint32_t *)(k + 4);
  uint64_t shim = 4 + (uint64_t)(((int32_t)(c1 << 6)) >> 6) * 4;
  if (memcmp(k + shim + 8, "RUANDBS1", 8)) {fprintf(stderr, "not patched\n"); return 2;}
  android_at = KBASE + *(uint64_t *)(k + shim + 0x10);
  *(uint32_t *)android_at = BRK(1);
  *(uint32_t *)(k + shim + *(uint64_t *)(k + shim + 0x20)) = BRK(2);  // first word of the FD (reset vector) in the source copy
  map(FD_BASE, 0x300000);

  map(0x0C400000, 0x3000); map(0x0C42D000, 0x4000); map(0x0C440000, 0x40000); map(0x0C500000, 0x100000);
  core[0] = 0x70020000; core[1] = 300;
  core[(0x2000 + 4 * APID) / 4] = 0x071 << 8;
  cnfg[APID] = 0;
  obs[(0x20 * APID + 0x08) / 4] = 1; obs[(0x20 * APID + 0x18) / 4] = strtoul(argv[2], 0, 0);
  chn[(0x1000 * APID + 0x08) / 4] = 1; chn[(0x1000 * APID + 0x10) / 4] = 0xEE;

  static uint8_t alt[65536];  // the shim's own stack is only 4 KiB
  stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt};
  sigaltstack(&ss, 0);
  struct sigaction sa = {.sa_sigaction = on_sig, .sa_flags = SA_SIGINFO | SA_ONSTACK};
  sigaction(SIGTRAP, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0);
  __builtin___clear_cache((char *)k, (char *)k + ks);
  register uint64_t x0 asm("x0") = DTB, x1 asm("x1") = 0, x2 asm("x2") = 0, x3 asm("x3") = 0, x16 asm("x16") = KBASE;
  asm volatile("br x16" :: "r"(x0), "r"(x1), "r"(x2), "r"(x3), "r"(x16));
  return 3;
}
