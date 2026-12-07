// SPDX-License-Identifier: MIT
// PM7250B Type-C / USB-PD PHY capture (uefi-pddump). windows/research/usb-pd.md.
#ifndef USB_PD_H
#define USB_PD_H

VOID
PdDump (
  VOID
  );

// Read-only snapshot (APID owners + Type-C/PD PHY/USBIN/DCDC/CHGR registers), lines "RuanTest: pd: <When> ...". adsp-route.md A1.
VOID
PdSnapshot (
  IN CONST CHAR16  *When
  );

#endif
