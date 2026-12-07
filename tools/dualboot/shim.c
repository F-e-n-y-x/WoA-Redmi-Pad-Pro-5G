// SPDX-License-Identifier: MIT
// C half of the boot_a dual boot shim (entry in shim.S). Runs right after ABL: EL1, MMU and D-cache off, so every access is
// Device memory (hence -mstrict-align) and nothing here may call libc. Returns DB_BOOT_ANDROID or DB_BOOT_UEFI.
// SPMI windows from ruan-live.dts spmi@c42d000 (EE 0), the same ones RuanTest's bootloader mark uses on the tablet.
typedef unsigned char UINT8;
typedef unsigned int  UINT32;
#include "BootResetCore.h"
#include "DualBootFlag.h"

#ifndef SPMI_CORE
#define SPMI_CORE  0x0C400000UL
#define SPMI_CNFG  0x0C42D000UL
#define SPMI_OBS   0x0C440000UL
#define SPMI_CHNL  0x0C500000UL
#endif

int db_decide(void) {
  struct br_arbiter Arb = {(volatile uint32_t *)SPMI_CORE, (volatile uint32_t *)SPMI_CNFG, 0};
  struct br_found   Found;
  uint8_t           Flag, Next;
  int               Boot;

  // no SDAM we may write = no way to keep state: Android, as if the shim were not there
  if (br_find(&Arb, &Found) || Found.owner != Arb.ee) return DB_BOOT_ANDROID;
  if (br_read8((volatile uint32_t *)SPMI_OBS, &Arb, Found.apid, DB_FLAG_ADDR, &Flag)) return DB_BOOT_ANDROID;
  Boot = db_shim_choice(Flag, &Next);
  // UEFI only once PENDING is stored, else a UEFI crash could never fall back to Android
  if (Next != Flag && br_write8((volatile uint32_t *)SPMI_CHNL, Found.apid, DB_FLAG_ADDR, Next)) return DB_BOOT_ANDROID;
  return Boot;
}
