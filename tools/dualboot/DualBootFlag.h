// SPDX-License-Identifier: MIT
// Power-on dual boot flag for ruan (windows/research/dualboot.md): one byte of PMK8350 SDAM 2 (SID 0, peripheral 0x7100, the SDAM
// that holds the reboot reason at 0x48), reached through the same SPMI APID as BootResetCore.h. Shared by the boot_a shim
// (tools/dualboot/shim.c) and the UEFI menu (RuanTest). Pure code: no UEFI or libc calls, so shimtest.c drives it on the host.
// Not 0x48: ABL's GetRebootReason calls ClearResetReason before the kernel runs, so a cookie there is gone when the shim reads it.
#ifndef DUAL_BOOT_FLAG_H
#define DUAL_BOOT_FLAG_H

enum {
  DB_FLAG_ADDR    = 0x66,  // SDAM 2 byte, 0x40..0x7F is the first 64 B of the scratch memory; must read 0x00 in the T1 dump
  DB_FLAG_NONE    = 0x00,  // nobody asked for anything: the shim starts the UEFI menu
  DB_FLAG_PENDING = 0x5A,  // the shim started UEFI; the menu clears it once a choice is made
  DB_FLAG_ANDROID = 0xA5,  // the menu picked Android: the shim boots it once
};

enum { DB_BOOT_UEFI = 0, DB_BOOT_ANDROID = 1 };

// What the shim does with the flag byte it read: the target, and the value to write back (== Flag: write nothing).
// PENDING seen again = the last UEFI start never got to a menu choice (crash, hang + long Power press): Android, so no boot loop.
// A value we never write = the byte is not ours after all: Android and no write, as if the shim were not there.
static inline int db_shim_choice(uint8_t Flag, uint8_t *Next) {
  *Next = Flag;
  if (Flag == DB_FLAG_NONE) {*Next = DB_FLAG_PENDING; return DB_BOOT_UEFI;}
  if (Flag == DB_FLAG_ANDROID || Flag == DB_FLAG_PENDING) *Next = DB_FLAG_NONE;
  return DB_BOOT_ANDROID;
}
#endif
