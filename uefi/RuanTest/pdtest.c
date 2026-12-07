// Host test for UsbPdCore.h: cc -I. pdtest.c && ./a.out  -> "pdtest ok"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "UsbPdCore.h"

int
main (void)
{
  // Source_Capabilities from a PD 2.0 DFP source, MessageID 0, 2 objects: 5 V 3 A (DRP, unconstrained, USB comm, DRD) + PPS 3.3-11 V 3 A
  const unsigned char Caps[] = { 0x61, 0x21, 0x2c, 0x91, 0x01, 0x2e, 0x3c, 0x21, 0xdc, 0xc0 };
  unsigned            H      = Caps[0] | (Caps[1] << 8);
  unsigned            P1     = pd_obj (Caps, 0), P2 = pd_obj (Caps, 1);

  assert (H == 0x2161);
  assert (pd_hdr_type (H) == 1 && pd_hdr_nobj (H) == 2 && pd_hdr_id (H) == 0 && pd_hdr_rev (H) == 1);
  assert (pd_hdr_dr (H) == 1 && pd_hdr_pr (H) == 1 && pd_hdr_ext (H) == 0);
  assert (strcmp (pd_msg_name (H), "Source_Capabilities") == 0);
  assert (P1 == 0x2E01912C && pd_pdo_kind (P1) == 0 && pd_fixed_mv (P1) == 5000 && pd_fixed_ma (P1) == 3000);
  assert (pd_fixed_drp (P1) && pd_fixed_ext (P1) && pd_fixed_usb (P1) && pd_fixed_drd (P1));
  assert (P2 == 0xC0DC213C && pd_pdo_kind (P2) == 3 && ((P2 >> 28) & 3) == 0);
  assert (pd_pps_max_mv (P2) == 11000 && pd_pps_min_mv (P2) == 3300 && pd_pps_ma (P2) == 3000);

  // Control messages: DR_Swap (9), PD 3 Not_Supported (16), GoodCRC
  assert (strcmp (pd_msg_name (0x0049), "DR_Swap") == 0);
  assert (strcmp (pd_msg_name (0x0090), "Not_Supported") == 0);
  assert (strcmp (pd_msg_name (0x0041), "GoodCRC") == 0);
  assert (strcmp (pd_msg_name (0x8000 | 0x1001), "Extended") == 0);
  // Variable 5-12 V 2 A; battery 5-20 V 60 W
  {
    unsigned V = (2u << 30) | (240u << 20) | (100u << 10) | 200u;
    unsigned B = (1u << 30) | (400u << 20) | (100u << 10) | 240u;

    assert (pd_pdo_kind (V) == 2 && pd_var_max_mv (V) == 12000 && pd_var_min_mv (V) == 5000 && pd_var_ma (V) == 2000);
    assert (pd_pdo_kind (B) == 1 && pd_var_max_mv (B) == 20000 && pd_batt_mw (B) == 60000);
  }

  // Structured VDM REQ Discover Identity from the PD SID, and a DisplayPort Configure ACK
  assert (pd_vdm_svid (0xFF008001u) == 0xFF00 && pd_vdm_structured (0xFF008001u) && pd_vdm_cmdtype (0xFF008001u) == 0);
  assert (pd_vdm_cmd (0xFF008001u) == 1);
  assert (pd_vdm_svid (0xFF018151u) == 0xFF01 && pd_vdm_cmdtype (0xFF018151u) == 1 && pd_vdm_cmd (0xFF018151u) == 17);
  puts ("pdtest ok");
  return 0;
}
