// SPDX-License-Identifier: MIT
// PM7250B SCHG OTG boost (USB-C VBUS 5 V) over the SPMI arbiter. windows/research/usb-otg-pmic.md, usb-dock.md.
#ifndef USB_OTG_PMIC_H
#define USB_OTG_PMIC_H

#define RUAN_OTG_AUTO  0  // ruan.cfg otg= values (same lines in RuanCfg.h)
#define RUAN_OTG_ON    1
#define RUAN_OTG_OFF   2

BOOLEAN
PmicOtgOn (
  IN UINT8  Mode
  );

VOID
PmicOtgOff (
  VOID
  );

#endif
