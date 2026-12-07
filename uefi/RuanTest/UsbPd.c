// SPDX-License-Identifier: MIT
// PM7250B Type-C + USB-PD PHY capture on ruan (uefi-pddump build only, RUAN_PD_DUMP 1). windows/research/usb-pd.md.
// Facts (V):
//   ruan-live.dts qcom,pm7250b@2 reg <0x08 0x00> = SID 8; qcom,usb-pdphy@1700 "qcom,qpnp-pdphy" status "disabled" (parrot-pm7250b.dtsi:
//   "supported over ADSP Glink"); typec@1500. PPIDs: TYPEC 0x815, PDPHY 0x817, USBIN 0x813, DCDC 0x811.
//   PD PHY registers: ruan kernel drivers/usb/pd/qpnp-pdphy.c = upstream drivers/usb/typec/tcpm/qcom/qcom_pmic_typec_pdphy.c:
//   MSG_CONFIG 0x40 (b3 data role DFP, b2 power role source, b1:0 spec rev, 1 = PD 2.0), TX_SIZE 0x42, TX_CONTROL 0x44,
//   EN_CONTROL 0x46 b0, RX_SIZE 0x48 (len - 1), RX_STATUS 0x4A b2:0 frame type, RX_ACKNOWLEDGE 0x4B (0 = buffer owned by the PHY,
//   non-zero = message pending, qpnp-pdphy.c pd_phy_write), FRAME_FILTER 0x4C (b0 SOP, b5 hard reset), BIST 0x4E, RX_BUFFER 0x80.
//   Open sequence = pd_phy_open: roles + rev, EN 0, EN 1, filter, RX_ACK 0. Peripheral IRQ block: RT 0x10, latched 0x18, clear 0x14
//   (PD PHY bits: 0 sig-tx, 1 sig-rx (hard reset), 2 msg-tx, 3 msg-rx, 4 tx-failed, 5 tx-discarded, 6 rx-discarded, 7 fr-swap).
// What this does: L0 reads only. L1 (after the PC cable is pulled) opens the PHY as a PD 2.0 sink/UFP: the PHY then answers every
// SOP message with a hardware GoodCRC, so a PD source expects a Request; none is sent, so it will Hard Reset (VBUS bounce). That is a
// volatile PMIC write, undone at the end (EN/filter/MSG_CONFIG restored). No Request, no DR_Swap, no VCONN, no DCDC/charger writes.
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include "BootResetCore.h"
#include "UsbOtgPmic.h"
#include "UsbPd.h"
#include "UsbPdCore.h"

#define PD_OBS  ((volatile uint32_t *)0x0C440000)
#define PD_CHN  ((volatile uint32_t *)0x0C500000)

enum { P_TYPEC, P_PDPHY, P_USBIN, P_DCDC, P_CHGR, P_COUNT };
STATIC CONST UINT32  mPpid[P_COUNT] = { 0x815, 0x817, 0x813, 0x811, 0x810 };
STATIC CONST CHAR16  *mName[P_COUNT] = { L"typec", L"pdphy", L"usbin", L"dcdc", L"chgr" };
STATIC struct br_arbiter  mArb;
STATIC int                mApid[P_COUNT];
STATIC int                mOwner[P_COUNT];

// One capture event, stored during the capture and printed afterwards (panel text is slow and would delay the polling)
typedef struct {
  UINT64    Us;
  UINT8     Kind;   // 'r' message, 'l' latched IRQ bits, 'c' TYPEC 0x0B change, 'v' USBIN 0x10 change, 'h' PHY re-armed after hard reset
  UINT8     Len;
  UINT8     St;     // RX_STATUS for 'r'
  UINT8     B[32];
} PD_EVENT;

#define PD_MAX_EVENTS  96
STATIC PD_EVENT  mEv[PD_MAX_EVENTS];
STATIC UINTN     mEvCount, mEvLost;

STATIC
UINT64
NowUs (
  VOID
  )
{
  UINT64  C, F;

  __asm__ volatile ("mrs %0, cntvct_el0" : "=r" (C));
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (F));
  return F ? C * 1000000 / F : 0;
}

STATIC
int
Rd (
  IN  UINTN  P,
  IN  UINT8  Reg,
  OUT UINT8  *V
  )
{
  *V = 0;
  return mApid[P] < 0 ? -1 : br_read8 (PD_OBS, &mArb, mApid[P], Reg, V);
}

STATIC
int
Wr (
  IN UINTN  P,
  IN UINT8  Reg,
  IN UINT8  V
  )
{
  return mApid[P] < 0 ? -1 : br_write8 (PD_CHN, mApid[P], Reg, V);
}

// APID of each peripheral: the first mapping, replaced by one our EE owns (same rule as br_find / OtgFind)
STATIC
VOID
MapApids (
  VOID
  )
{
  UINT32  Apids = mArb.core[BR_FEATURES / 4] & BR_FEATURES_APIDS_MASK;

  for (UINTN p = 0; p < P_COUNT; p++) {
    mApid[p]  = -1;
    mOwner[p] = -1;
    for (UINT32 i = 0; i < Apids && i < 1024; i++) {
      UINT32  M = mArb.core[(BR_APID_MAP + 4 * i) / 4];
      int     O;

      if ((M == 0) || (((M >> 8) & 0xfff) != mPpid[p])) {
        continue;
      }

      O = (int)(mArb.cnfg[(BR_CNFG_OWNER + 4 * i) / 4] & 7u);
      if ((mApid[p] < 0) || (O == mArb.ee)) {
        mApid[p]  = (int)i;
        mOwner[p] = O;
      }
    }

    Print (L"RuanTest: pd: %s ppid %03x apid %d owner %d (ee %u)\n", mName[p], mPpid[p], mApid[p], mOwner[p], mArb.ee);
  }
}

STATIC
VOID
DumpRegs (
  IN UINTN         P,
  IN CONST CHAR16  *When,
  IN CONST UINT8   *Regs,
  IN UINTN         Count
  )
{
  CHAR16  Line[200];
  UINTN   Len = UnicodeSPrint (Line, sizeof (Line), L"RuanTest: pd: %s %s", When, mName[P]);
  UINT8   V;

  for (UINTN i = 0; i < Count; i++) {
    Len += (Rd (P, Regs[i], &V) == 0)
           ? UnicodeSPrint (Line + Len, sizeof (Line) - Len * sizeof (CHAR16), L" %02x=%02x", Regs[i], V)
           : UnicodeSPrint (Line + Len, sizeof (Line) - Len * sizeof (CHAR16), L" %02x=--", Regs[i]);
  }

  Print (L"%s\n", Line);
}

// L0: everything that tells the Type-C/PD state, observer reads only
STATIC
VOID
DumpAll (
  IN CONST CHAR16  *When
  )
{
  // TYPEC: SNK 06 (Rp level b3:1), SRC 08, SM 09 (b5 attached), SM 0a (b5 vSafe5V, b6 vSafe0V), MISC 0b (b0 attached, b1 orientation,
  // b5 VBUS, b6 SNK_SRC_MODE), legacy 0d, U_USB 0f, MODE_CFG 44, VCONN 46, CCOUT 48, EXIT_STATE 50 (upstream qcom_pmic_typec_port.c)
  STATIC CONST UINT8  Typec[] = { 0x04, 0x05, 0x06, 0x08, 0x09, 0x0a, 0x0b, 0x0d, 0x0f, 0x44, 0x46, 0x48, 0x50 };
  // PDPHY: type/subtype, IRQ RT/type/pol-hi/pol-lo/en/latched, MSG_CONFIG, TX_SIZE, TX_CONTROL, EN, RX_SIZE, RX_STATUS, RX_ACK, FILTER, BIST
  STATIC CONST UINT8  Phy[] = { 0x04, 0x05, 0x10, 0x11, 0x12, 0x13, 0x15, 0x18, 0x40, 0x42, 0x44, 0x46, 0x48, 0x4a, 0x4b, 0x4c, 0x4e };
  STATIC CONST UINT8  Usbin[] = { 0x07, 0x08, 0x10 };
  // DCDC 07 = ICL status (50 mA/LSB), 40 = CMD_OTG; CHGR 06 = charger status 1 (b2:0 trickle/pre/fullon/taper/term), 70 = float voltage
  STATIC CONST UINT8  Dcdc[]  = { 0x07, 0x40 };
  STATIC CONST UINT8  Chgr[]  = { 0x06, 0x07, 0x70 };

  DumpRegs (P_TYPEC, When, Typec, ARRAY_SIZE (Typec));
  DumpRegs (P_PDPHY, When, Phy, ARRAY_SIZE (Phy));
  DumpRegs (P_USBIN, When, Usbin, ARRAY_SIZE (Usbin));
  DumpRegs (P_DCDC, When, Dcdc, ARRAY_SIZE (Dcdc));
  DumpRegs (P_CHGR, When, Chgr, ARRAY_SIZE (Chgr));
}

// Arbiter v7 EE 0 (same constants as UsbOtgPmic.c), then the APID + owner of each peripheral (printed every time: owners are the
// first thing to compare before/after an ADSP boot)
STATIC
BOOLEAN
ArbInit (
  VOID
  )
{
  mArb.core = (volatile uint32_t *)0x0C400000;
  mArb.cnfg = (volatile uint32_t *)0x0C42D000;
  mArb.ee   = 0;
  if ((mArb.core[0] < BR_VERSION_V7_MIN) || (mArb.core[0] >= BR_VERSION_V8_MIN)) {
    Print (L"RuanTest: pd: arbiter version %08x is not v7, skipped\n", mArb.core[0]);
    return FALSE;
  }

  MapApids ();
  return TRUE;
}

VOID
PdSnapshot (
  IN CONST CHAR16  *When
  )
{
  if (ArbInit ()) {
    DumpAll (When);
  }
}

STATIC
PD_EVENT *
AddEvent (
  IN UINT64  T0,
  IN UINT8   Kind
  )
{
  if (mEvCount >= PD_MAX_EVENTS) {
    mEvLost++;
    return NULL;
  }

  ZeroMem (&mEv[mEvCount], sizeof (PD_EVENT));
  mEv[mEvCount].Us   = NowUs () - T0;
  mEv[mEvCount].Kind = Kind;
  return &mEv[mEvCount++];
}

// pd_phy_open order: roles (sink, UFP) + PD 2.0 rev first (the hardware GoodCRC uses them), EN 0 -> 1, SOP + hard reset filter, RX_ACK 0
STATIC
int
PhyOpen (
  IN UINT8  MsgCfg
  )
{
  int  Rc = Wr (P_PDPHY, 0x40, (UINT8)((MsgCfg & ~0x0f) | 0x01));

  Rc = Rc ? Rc : Wr (P_PDPHY, 0x46, 0x00);
  Rc = Rc ? Rc : Wr (P_PDPHY, 0x46, 0x01);
  Rc = Rc ? Rc : Wr (P_PDPHY, 0x4c, 0x21);
  Rc = Rc ? Rc : Wr (P_PDPHY, 0x4b, 0x00);
  return Rc;
}

// Polls the PHY for up to WaitUs until the port attaches, then AfterUs more. Returns the number of messages seen.
STATIC
UINTN
Capture (
  IN UINT8   MsgCfg,
  IN UINT64  WaitUs,
  IN UINT64  AfterUs
  )
{
  UINT64    T0 = NowUs (), Attached = 0, Now;
  UINT8     Misc = 0, LastMisc = 0xff, Vbus = 0, LastVbus = 0xff, Ack = 0, Lat = 0, Size = 0, St = 0;
  UINTN     Msgs = 0;
  BOOLEAN   Took = FALSE;  // previous pass consumed a message via RX_ACK: its msg-rx latch is stale
  PD_EVENT  *E;

  for (;;) {
    Now = NowUs () - T0;
    if (Attached ? (Now - Attached > AfterUs) : (Now > WaitUs)) {
      break;
    }

    if ((Rd (P_TYPEC, 0x0b, &Misc) == 0) && (Misc != LastMisc)) {
      if ((E = AddEvent (T0, 'c')) != NULL) {
        E->B[0] = Misc;
      }

      LastMisc = Misc;
      if ((Misc & 0x01) && !Attached) {
        Attached = (Now != 0) ? Now : 1;
      }
    }

    if ((Rd (P_USBIN, 0x10, &Vbus) == 0) && (Vbus != LastVbus)) {
      if ((E = AddEvent (T0, 'v')) != NULL) {
        E->B[0] = Vbus;
      }

      LastVbus = Vbus;
    }

    Lat = 0;
    if ((Rd (P_PDPHY, 0x18, &Lat) == 0) && (Lat != 0)) {
      Wr (P_PDPHY, 0x14, Lat);
      if ((E = AddEvent (T0, 'l')) != NULL) {
        E->B[0] = Lat;
      }
    }

    // A message is pending when RX_ACK is non-zero (qpnp-pdphy.c), or msg-rx latched (in case RX_ACK does not show it) unless that
    // latch belongs to the message the previous pass already took. Latch-only reads are tagged St b7 ("latch" in the log).
    Ack = 0;
    Rd (P_PDPHY, 0x4b, &Ack);
    if ((Ack != 0) || ((Lat & 0x08) && !Took)) {
      Took = (Ack != 0);
      if ((Rd (P_PDPHY, 0x48, &Size) == 0) && (Size >= 1) && (Size <= 31) && (Rd (P_PDPHY, 0x4a, &St) == 0)) {
        St = (UINT8)(Took ? St : (St | 0x80));
        E = AddEvent (T0, 'r');
        for (UINTN i = 0; E != NULL && i <= Size; i++) {
          Rd (P_PDPHY, (UINT8)(0x80 + i), &E->B[i]);
        }

        if (E != NULL) {
          E->Len = (UINT8)(Size + 1);
          E->St  = St;
        }

        Msgs++;
      }

      Wr (P_PDPHY, 0x4b, 0x00);  // buffer back to the PHY
    } else {
      Took = FALSE;
    }

    // Hard reset received: re-arm as upstream pmic_typec_pdphy_reset (TX 0, filter 0, EN 0, 400-500 us, open again)
    if (Lat & 0x02) {
      Wr (P_PDPHY, 0x44, 0x00);
      Wr (P_PDPHY, 0x4c, 0x00);
      Wr (P_PDPHY, 0x46, 0x00);
      gBS->Stall (500);
      PhyOpen (MsgCfg);
      AddEvent (T0, 'h');
    }
  }

  return Msgs;
}

STATIC
VOID
PrintEvents (
  VOID
  )
{
  CHAR16  Line[200];
  UINTN   Len;
  UINTN   Caps = 0;

  for (UINTN n = 0; n < mEvCount; n++) {
    PD_EVENT  *E  = &mEv[n];
    UINT32    Ms  = (UINT32)(E->Us / 1000), Frac = (UINT32)(E->Us % 1000);
    UINTN     Hdr = E->B[0] | (E->B[1] << 8);

    switch (E->Kind) {
      case 'c':
        Print (L"RuanTest: pd: +%u.%03u ms typec 0b=%02x (attached %u orientation %u vbus %u)\n", Ms, Frac, E->B[0], E->B[0] & 1,
          (E->B[0] >> 1) & 1, (E->B[0] >> 5) & 1);
        break;
      case 'v':
        Print (L"RuanTest: pd: +%u.%03u ms usbin 10=%02x (plugin %u)\n", Ms, Frac, E->B[0], (E->B[0] >> 4) & 1);
        break;
      case 'l':
        Print (L"RuanTest: pd: +%u.%03u ms pdphy latched %02x%a%a%a%a%a\n", Ms, Frac, E->B[0], (E->B[0] & 0x02) ? " HARD_RESET" : "",
          (E->B[0] & 0x08) ? " msg-rx" : "", (E->B[0] & 0x40) ? " rx-discarded" : "", (E->B[0] & 0x04) ? " msg-tx" : "",
          (E->B[0] & 0x01) ? " sig-tx" : "");
        break;
      case 'h':
        Print (L"RuanTest: pd: +%u.%03u ms phy re-armed after hard reset\n", Ms, Frac);
        break;
      default:
        Len = UnicodeSPrint (Line, sizeof (Line), L"RuanTest: pd: +%u.%03u ms rx%a sop%u len %u %a id %u rev %u dr %a pr %a nobj %u:",
                Ms, Frac, (E->St & 0x80) ? " (latch)" : "", E->St & 7, E->Len, pd_msg_name (Hdr), pd_hdr_id (Hdr), pd_hdr_rev (Hdr) + 1,
                pd_hdr_dr (Hdr) ? "DFP" : "UFP", pd_hdr_pr (Hdr) ? "SRC" : "SNK", pd_hdr_nobj (Hdr));
        for (UINTN i = 0; i < E->Len; i++) {
          Len += UnicodeSPrint (Line + Len, sizeof (Line) - Len * sizeof (CHAR16), L" %02x", E->B[i]);
        }

        Print (L"%s\n", Line);
        if (pd_hdr_ext (Hdr) || (2 + 4 * pd_hdr_nobj (Hdr) > E->Len)) {
          break;
        }

        // Decode the first Source_Capabilities in full, and every VDM header
        if ((pd_hdr_nobj (Hdr) != 0) && (pd_hdr_type (Hdr) == 1) && (Caps++ == 0)) {
          for (UINTN i = 0; i < pd_hdr_nobj (Hdr); i++) {
            UINT32  P = pd_obj (E->B, (UINT32)i);

            if (pd_pdo_kind (P) == 0) {
              Print (L"RuanTest: pd:   PDO%u fixed %u mV %u mA%a%a%a%a\n", (UINT32)i + 1, pd_fixed_mv (P), pd_fixed_ma (P),
                (i == 0 && pd_fixed_drp (P)) ? " DRP" : "", (i == 0 && pd_fixed_ext (P)) ? " unconstrained" : "",
                (i == 0 && pd_fixed_usb (P)) ? " USB-comm" : "", (i == 0 && pd_fixed_drd (P)) ? " DRD(DR_Swap)" : "");
            } else if (pd_pdo_kind (P) == 3) {
              Print (L"RuanTest: pd:   PDO%u apdo %08x pps %u-%u mV %u mA\n", (UINT32)i + 1, P, pd_pps_min_mv (P), pd_pps_max_mv (P), pd_pps_ma (P));
            } else {
              Print (L"RuanTest: pd:   PDO%u %a %u-%u mV raw %08x\n", (UINT32)i + 1, pd_pdo_kind (P) == 1 ? "battery" : "variable",
                pd_var_min_mv (P), pd_var_max_mv (P), P);
            }
          }
        } else if ((pd_hdr_nobj (Hdr) != 0) && (pd_hdr_type (Hdr) == 15)) {
          UINT32  V = pd_obj (E->B, 0);

          Print (L"RuanTest: pd:   VDM svid %04x structured %u cmdtype %u cmd %u\n", pd_vdm_svid (V), pd_vdm_structured (V),
            pd_vdm_cmdtype (V), pd_vdm_cmd (V));
        }

        break;
    }
  }

  if (mEvLost != 0) {
    Print (L"RuanTest: pd: %u more events not stored\n", (UINT32)mEvLost);
  }
}

// Waits until TYPEC 0x0B b0 (CC attached) equals Want, up to Seconds. TRUE when reached.
STATIC
BOOLEAN
WaitCc (
  IN BOOLEAN  Want,
  IN UINTN    Seconds
  )
{
  UINT64  End = NowUs () + (UINT64)Seconds * 1000000;
  UINT8   Misc;

  while (NowUs () < End) {
    if ((Rd (P_TYPEC, 0x0b, &Misc) == 0) && (((Misc & 1) != 0) == Want)) {
      return TRUE;
    }

    gBS->Stall (10000);
  }

  return FALSE;
}

VOID
PdDump (
  VOID
  )
{
  UINT8  MsgCfg = 0, En = 0, Filter = 0, Dcdc = 0;
  UINTN  Msgs;
  int    Rc;

  if (!ArbInit ()) {
    return;
  }

  DumpAll (L"pc");
  if ((mApid[P_PDPHY] < 0) || (mOwner[P_PDPHY] != mArb.ee)) {
    Print (L"RuanTest: pd: PD PHY not owned by ee %u: capture skipped (L0 only)\n", mArb.ee);
    return;
  }

  // Our own boost on VBUS would fight the dock (usb-dock.md 1a); a boost left from an earlier boot is switched off
  if ((Rd (P_DCDC, 0x40, &Dcdc) == 0) && (Dcdc & 1)) {
    PmicOtgOff ();
  }

  Rd (P_PDPHY, 0x40, &MsgCfg);
  Rd (P_PDPHY, 0x46, &En);
  Rd (P_PDPHY, 0x4c, &Filter);
  Print (L"RuanTest: pd: >>> UNPLUG the PC cable now, then plug in the powered DOCK / monitor (60 s each) <<<\n");
  if (!WaitCc (FALSE, 60)) {
    Print (L"RuanTest: pd: still attached after 60 s, capturing anyway\n");
  }

  Rc = PhyOpen (MsgCfg);
  Print (L"RuanTest: pd: detached; PHY open (sink/UFP, PD 2.0, SOP + hard reset) rc=%d, waiting for the dock\n", Rc);
  Msgs = Capture (MsgCfg, 60000000, 12000000);
  DumpAll (L"dock");
  // Restore what was there before (pd_phy_close order: TX 0, then EN; filter and MSG_CONFIG back to the read values)
  Wr (P_PDPHY, 0x44, 0x00);
  Wr (P_PDPHY, 0x4c, Filter);
  Wr (P_PDPHY, 0x46, En);
  Wr (P_PDPHY, 0x40, MsgCfg);
  Print (L"RuanTest: pd: capture done: %u messages, %u events; PHY restored (40=%02x 46=%02x 4c=%02x)\n", (UINT32)Msgs,
    (UINT32)mEvCount, MsgCfg, En, Filter);
  PrintEvents ();
  Print (L"RuanTest: pd: >>> UNPLUG the dock, plug the PC cable back in for the log (USB window 180 s) <<<\n");
  WaitCc (FALSE, 60);
}
