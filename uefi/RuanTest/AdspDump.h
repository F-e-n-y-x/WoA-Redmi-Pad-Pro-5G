// Read-only ADSP link dump (out/uefi-adspdump.img). See windows/research/adsp.md.
#ifndef ADSP_DUMP_H_
#define ADSP_DUMP_H_

VOID
AdspDump (
  VOID
  );

// RuanTest.c: append one line to the RAM log only (not the panel), for bulk hex
VOID
RuanLogOnly (
  IN CONST CHAR8  *Line
  );

#endif
