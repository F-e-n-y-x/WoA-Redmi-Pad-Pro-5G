// SPDX-License-Identifier: MIT
// PM7250B SCHG OTG boost on ruan, raw SPMI (arbiter v7, EE 0). Facts:
//   ruan-live.dts qcom,pm7250b@2 reg <0x08 0x00> = SPMI SID 8; qcom,pm7250b-smb5 dcdc@1100 (otg-* irqs), typec@1500, smb5 status "disabled"
//   (ADSP ChargerPD owns the charger via pmic_glink, also in UEFI: QcomChargerDxe "use PmicGlink").
//   ruan kernel drivers/power/supply/qcom/smb5-reg.h: USBIN_BASE 0x1300 (USB_INT_RT_STS 0x1310 b4 plugin), DCDC_CMD_OTG_REG 0x1140 OTG_EN_BIT b0, DCDC_OTG_CFG_REG 0x1153 OTG_EN_SRC_CFG_BIT b1
//   (0 = software CMD_OTG, 1 = Type-C hardware), TYPE_C_MODE_CFG_REG 0x1544, status 0x1506/08/09/0B; drivers/regulator/qcom_usb_vbus-regulator.c.
// PPID = SID << 8 | peripheral: DCDC 0x811, USBIN 0x813, TYPEC 0x815. The write needs RUAN_OTG_WRITE 1 AND the arbiter saying EE 0 owns the DCDC APID.
#include <Uefi.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include "BootResetCore.h"
#include "UsbOtgPmic.h"

#ifndef RUAN_OTG_WRITE
#define RUAN_OTG_WRITE  1  // 1 = set OTG_EN when EE 0 owns the DCDC APID (works on hardware since ctl8, 2026-12-03)
#endif

#define OTG_PPID_DCDC   0x811
#define OTG_PPID_TYPEC  0x815
#define OTG_PPID_USBIN  0x813
#define OTG_OBS         ((volatile uint32_t *)0x0C440000)
#define OTG_CHN         ((volatile uint32_t *)0x0C500000)

// br_find's loop with the PPID as a parameter (br_find itself is fixed to the SDAM). -1 = no APID maps this PPID.
STATIC
int
OtgFind (
  IN  CONST struct br_arbiter  *A,
  IN  UINT32                   Ppid,
  OUT int                      *Owner,
  OUT UINT32                   *Map
  )
{
  UINT32  Apids = A->core[BR_FEATURES / 4] & BR_FEATURES_APIDS_MASK;
  int     Apid  = -1;

  *Owner = -1;
  *Map   = 0;
  for (UINT32 i = 0; i < Apids && i < 1024; i++) {
    UINT32  M = A->core[(BR_APID_MAP + 4 * i) / 4];
    int     O;

    if ((M == 0) || (((M >> 8) & 0xfff) != Ppid)) {
      continue;
    }

    O = (int)(A->cnfg[(BR_CNFG_OWNER + 4 * i) / 4] & 7u);
    if ((Apid < 0) || (O == A->ee)) {
      Apid   = (int)i;
      *Owner = O;
      *Map   = M;
    }
  }

  return Apid;
}

// Reads Count registers of one APID and prints them on one line; unreadable ones show as "--". Observer reads need no ownership.
STATIC
VOID
OtgDump (
  IN CONST struct br_arbiter  *A,
  IN CONST CHAR16             *Name,
  IN UINT32                   Ppid,
  IN CONST UINT8              *Regs,
  IN UINTN                    Count
  )
{
  CHAR16  Line[160];
  UINTN   Len;
  UINT32  Map;
  int     Owner;
  int     Apid = OtgFind (A, Ppid, &Owner, &Map);
  UINT8   V;

  if (Apid < 0) {
    Print (L"RuanTest: usb otg: %s ppid %03x: no APID\n", Name, Ppid);
    return;
  }

  Len = UnicodeSPrint (Line, sizeof (Line), L"%s ppid %03x apid %d owner %d (ee %u) irqown %u", Name, Ppid, Apid, Owner, A->ee,
          (Map >> 24) & 1);
  for (UINTN i = 0; i < Count; i++) {
    if (br_read8 (OTG_OBS, A, Apid, Regs[i], &V) == 0) {
      Len += UnicodeSPrint (Line + Len, sizeof (Line) - Len * sizeof (CHAR16), L" %02x=%02x", Regs[i], V);
    } else {
      Len += UnicodeSPrint (Line + Len, sizeof (Line) - Len * sizeof (CHAR16), L" %02x=--", Regs[i]);
    }
  }

  Print (L"RuanTest: usb otg: %s\n", Line);
}

// Clears CMD_OTG OTG_EN (boost off) if it is set. Returns TRUE if it was set.
STATIC
BOOLEAN
OtgBoostOff (
  IN CONST struct br_arbiter  *A,
  IN int                      Apid
  )
{
  UINT8  Cmd = 0;

  if ((br_read8 (OTG_OBS, A, Apid, 0x40, &Cmd) != 0) || ((Cmd & 0x01) == 0)) {
    return FALSE;
  }

  br_write8 (OTG_CHN, Apid, 0x40, (UINT8)(Cmd & ~0x01));
  return TRUE;
}

// TRUE when DCDC is mapped and owned by our EE (needed for any write). *Apid gets the APID.
STATIC
BOOLEAN
OtgDcdcOwned (
  IN  CONST struct br_arbiter  *A,
  OUT int                      *Apid
  )
{
  int     Owner;
  UINT32  Map;

  *Apid = OtgFind (A, OTG_PPID_DCDC, &Owner, &Map);
  return (*Apid >= 0) && (Owner == A->ee);
}

STATIC
BOOLEAN
OtgArbiter (
  OUT struct br_arbiter  *A
  )
{
  A->core = (volatile uint32_t *)0x0C400000;
  A->cnfg = (volatile uint32_t *)0x0C42D000;
  A->ee   = 0;
  if ((A->core[0] < BR_VERSION_V7_MIN) || (A->core[0] >= BR_VERSION_V8_MIN)) {
    Print (L"RuanTest: usb otg: arbiter version %08x is not v7, skipped\n", A->core[0]);
    return FALSE;
  }

  return TRUE;
}

// Observer read of one register of a peripheral; FALSE if the PPID has no APID or the read fails.
STATIC
BOOLEAN
OtgRead (
  IN  CONST struct br_arbiter  *A,
  IN  UINT32                   Ppid,
  IN  UINT8                    Reg,
  OUT UINT8                    *V
  )
{
  int     Owner;
  UINT32  Map;
  int     Apid = OtgFind (A, Ppid, &Owner, &Map);

  return (Apid >= 0) && (br_read8 (OTG_OBS, A, Apid, Reg, V) == 0);
}

// Mode (ruan.cfg otg=): auto = boost only when nothing on the port supplies VBUS (no Rp seen on CC, no USBIN plug-in);
// on = always boost (the uefi-daily behaviour); off = never touch the boost. Returns TRUE if the boost was turned on.
// A powered dock/charger presents Rp and drives VBUS itself: boosting into it = two sources on VBUS, and no charging.
// windows/research/usb-dock.md.
BOOLEAN
PmicOtgOn (
  IN UINT8  Mode
  )
{
  // DCDC: power path 0b, RT status 10, CMD_OTG 40, OTG current limit 52, OTG_CFG 53, fault cfg 56.
  // TYPEC: SNK 06 (Rp seen), SRC 08, state machine 09, MISC 0b (b0 CC attached, b1 orientation, b6 SNK_SRC_MODE), MODE_CFG 44.
  // USBIN: APSD status 07, APSD result 08, RT status 10 (b4 USBIN_PLUGIN = VBUS present).
  STATIC CONST UINT8  DcdcRegs[]  = { 0x04, 0x05, 0x0b, 0x10, 0x40, 0x52, 0x53, 0x56 };
  STATIC CONST UINT8  TypecRegs[] = { 0x04, 0x05, 0x06, 0x08, 0x09, 0x0b, 0x44 };
  STATIC CONST UINT8  UsbinRegs[] = { 0x04, 0x05, 0x07, 0x08, 0x10 };
  CONST CHAR16        *Name       = (Mode == RUAN_OTG_ON) ? L"on" : (Mode == RUAN_OTG_OFF) ? L"off" : L"auto";
  struct br_arbiter   Arb;
  int                 Apid;
  UINT8               Snk = 0, Usbin = 0, Cl = 0, Cfg = 0, Cmd = 0;
  BOOLEAN             HaveSnk, HaveUsbin;
  int                 Rc;

  if (!OtgArbiter (&Arb)) {
    return FALSE;
  }

  OtgDump (&Arb, L"dcdc", OTG_PPID_DCDC, DcdcRegs, ARRAY_SIZE (DcdcRegs));
  OtgDump (&Arb, L"typec", OTG_PPID_TYPEC, TypecRegs, ARRAY_SIZE (TypecRegs));
  OtgDump (&Arb, L"usbin", OTG_PPID_USBIN, UsbinRegs, ARRAY_SIZE (UsbinRegs));
  if (Mode == RUAN_OTG_OFF) {
    Print (L"RuanTest: usb otg: otg=off, boost not touched\n");
    return FALSE;
  }

  if (!RUAN_OTG_WRITE || !OtgDcdcOwned (&Arb, &Apid)) {
    Print (L"RuanTest: usb otg: otg=%s, write skipped (RUAN_OTG_WRITE %d or DCDC not owned by ee %u)\n", Name, RUAN_OTG_WRITE, Arb.ee);
    return FALSE;
  }

  if (Mode == RUAN_OTG_AUTO) {
    // A boost left on by an earlier boot would make our own VBUS look like a dock: switch it off and let VBUS fall first.
    if (OtgBoostOff (&Arb, Apid)) {
      gBS->Stall (300000);
      Print (L"RuanTest: usb otg: boost was already on, switched off for the check\n");
    }

    HaveSnk   = OtgRead (&Arb, OTG_PPID_TYPEC, 0x06, &Snk);
    HaveUsbin = OtgRead (&Arb, OTG_PPID_USBIN, 0x10, &Usbin);
    if (!HaveSnk && !HaveUsbin) {
      Print (L"RuanTest: usb otg: otg=auto: Type-C and USBIN unreadable, boost OFF (otg=on forces it)\n");
      return FALSE;
    }

    // SNK_STATUS b6:0 = detected source type (Rp level / DAM), USB_INT_RT_STS b4 = USBIN_PLUGIN (smb5-reg.h)
    if ((HaveSnk && ((Snk & 0x7F) != 0)) || (HaveUsbin && ((Usbin & 0x10) != 0))) {
      Print (L"RuanTest: usb otg: otg=auto: EXTERNAL source (typec 06=%02x usbin 10=%02x): boost OFF, dock/charger powers VBUS\n",
             Snk, Usbin);
      return FALSE;
    }

    Print (L"RuanTest: usb otg: otg=auto: no source on the port (typec 06=%02x usbin 10=%02x): boost ON\n", Snk, Usbin);
  }

  // OTG current limit (PM7250B = smb5_pm8150b_params otg_cl: raw = (mA - 500) / 500, 1.5 A = 2, max 3 A = 5). ruan firmware
  // leaves 2 (ctl7 photo); only a lower value is raised to 1.5 A, nothing above that without a measurement.
  Rc = br_read8 (OTG_OBS, &Arb, Apid, 0x52, &Cl);
  if ((Rc == 0) && ((Cl & 0x07) < 2)) {
    Rc = br_write8 (OTG_CHN, Apid, 0x52, 0x02);
    Print (L"RuanTest: usb otg: current limit raw %02x -> 02 (1.5 A) rc=%d\n", Cl, Rc);
  }

  // Same two steps as qcom_usb_vbus-regulator.c: OTG_EN_SRC_CFG = 0 (software control), then CMD_OTG OTG_EN = 1.
  Rc = br_read8 (OTG_OBS, &Arb, Apid, 0x53, &Cfg);
  if (Rc == 0) {
    Rc = br_write8 (OTG_CHN, Apid, 0x53, (UINT8)(Cfg & ~0x02));
  }

  if (Rc == 0) {
    Rc = br_read8 (OTG_OBS, &Arb, Apid, 0x40, &Cmd);
  }

  if (Rc == 0) {
    Rc = br_write8 (OTG_CHN, Apid, 0x40, (UINT8)(Cmd | 0x01));
  }

  gBS->Stall (50000);  // boost soft start before the status read-back
  Print (L"RuanTest: usb otg: otg=%s boost write rc=%d (1 timeout, 2 denied/failed) cfg was %02x cmd was %02x\n", Name, Rc, Cfg, Cmd);
  OtgDump (&Arb, L"dcdc", OTG_PPID_DCDC, DcdcRegs, ARRAY_SIZE (DcdcRegs));
  OtgDump (&Arb, L"typec", OTG_PPID_TYPEC, TypecRegs, ARRAY_SIZE (TypecRegs));
  return Rc == 0;
}

// Boost off before device mode (PC log window): the PC already powers VBUS.
VOID
PmicOtgOff (
  VOID
  )
{
  struct br_arbiter  Arb;
  int                Apid;

  if (OtgArbiter (&Arb) && OtgDcdcOwned (&Arb, &Apid) && OtgBoostOff (&Arb, Apid)) {
    Print (L"RuanTest: usb otg: boost off (device mode)\n");
  }
}
