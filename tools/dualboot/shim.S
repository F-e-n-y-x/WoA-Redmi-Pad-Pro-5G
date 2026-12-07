// SPDX-License-Identifier: MIT
// boot_a dual boot shim (windows/research/dualboot.md). mkdualboot.py appends this binary + the UEFI FD to Android's raw arm64
// Image and points the Image's first branch (code1, "b primary_entry") here. ABL enters at the Image start with x0 = DTB,
// MMU and D-cache off; code0 ("MZ", add x13, x18, #0x16) runs first and is harmless.
// db_decide() (shim.c) reads/updates the SDAM flag. Android: branch to the original code1 target with x0-x3 as ABL left them.
// UEFI: copy the FD to its base (as Silicium's BootShim does) and jump there. Any check that fails goes to Android.
// Header fields are written by mkdualboot.py; offsets are fixed (DB_HDR_* in mkdualboot.py).

  .section .text.entry, "ax"
  .globl _entry
_entry:
  b     _start              // +0x00
  .long 0                   // +0x04
  .ascii "RUANDBS1"         // +0x08 magic
_android_off:  .quad 0      // +0x10 original code1 target, from the Image start
_shim_off:     .quad 0      // +0x18 this shim, from the Image start
_fd_off:       .quad 0      // +0x20 the FD, from this shim
_fd_size:      .quad 0      // +0x28 bytes to copy (multiple of 16)
_fd_base:      .quad 0      // +0x30 where the FD runs (0xA7100000)
_orig_ksize:   .quad 0      // +0x38 boot header kernel_size before patching (for unpatching)
_orig_isize:   .quad 0      // +0x40 arm64 header image_size before patching
_orig_insn:    .long 0      // +0x48 original instruction at Image+_patch_at
_patch_at:     .long 0      // +0x4c 4 (code1) or 0 (code0 of a non-EFI Image)

_start:
  mov   x19, x0             // ABL's DTB and x1-x3, kept for whichever OS starts
  mov   x20, x1
  mov   x21, x2
  mov   x22, x3
  adr   x23, _entry
  adr   x9, _stack_top
  mov   sp, x9
  bl    db_decide
  cbnz  w0, _android

  // UEFI: source and target must be sane and must not overlap this shim + FD
  ldr   x4, _fd_off
  add   x4, x23, x4         // source
  ldr   x6, _fd_size
  ldr   x5, _fd_base        // target
  cbz   x6, _android
  tst   x6, #15
  b.ne  _android
  ldr   w7, [x4, #0x28]     // EFI_FIRMWARE_VOLUME_HEADER.Signature "_FVH"
  movz  w8, #0x465F
  movk  w8, #0x4856, lsl #16
  cmp   w7, w8
  b.ne  _android
  add   x9, x5, x6          // target end
  add   x10, x4, x6         // source end
  cmp   x23, x9
  b.hs  _copy               // shim starts above the target
  cmp   x5, x10
  b.lo  _android            // target starts below the source end: overlap
_copy:
  ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x6, x6, #16
  b.ne  _copy
  dsb   sy
  ic    iallu               // fresh code at the FD base
  dsb   sy
  isb
  ldr   x9, _fd_base
  b     _go

_android:
  ldr   x9, _shim_off
  sub   x9, x23, x9         // Image start
  ldr   x10, _android_off
  add   x9, x9, x10
_go:
  mov   x0, x19
  mov   x1, x20
  mov   x2, x21
  mov   x3, x22
  br    x9

  .section .stack, "aw"
  .balign 16
  .space 4096
_stack_top:
