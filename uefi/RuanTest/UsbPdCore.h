// SPDX-License-Identifier: MIT
// USB Power Delivery message decode (header, PDOs, VDM header), pure integer code so pdtest.c can check it on the host.
// Field layout: ruan kernel include/linux/usb/pd.h (PD_HEADER_*, PDO_*, VDO_*); same as the PD 3.x spec tables 6-1, 6-9..6-15, 6-29.
#ifndef USB_PD_CORE_H
#define USB_PD_CORE_H

// Message header (16 bit, little endian on the wire = RX buffer bytes 0..1)
static inline unsigned pd_hdr_type (unsigned h) { return h & 0x1f; }        // PD 3: 5 bits (PD 2 uses 4, bit 4 is 0 there)
static inline unsigned pd_hdr_dr (unsigned h) { return (h >> 5) & 1; }      // SOP: port data role, 1 = DFP
static inline unsigned pd_hdr_rev (unsigned h) { return (h >> 6) & 3; }     // 0 = 1.0, 1 = 2.0, 2 = 3.x
static inline unsigned pd_hdr_pr (unsigned h) { return (h >> 8) & 1; }      // SOP: port power role, 1 = source
static inline unsigned pd_hdr_id (unsigned h) { return (h >> 9) & 7; }
static inline unsigned pd_hdr_nobj (unsigned h) { return (h >> 12) & 7; }
static inline unsigned pd_hdr_ext (unsigned h) { return (h >> 15) & 1; }

static inline const char *
pd_msg_name (unsigned h)
{
  static const char *const Ctrl[] = {
    "?0", "GoodCRC", "GotoMin", "Accept", "Reject", "Ping", "PS_RDY", "Get_Source_Cap", "Get_Sink_Cap", "DR_Swap", "PR_Swap",
    "VCONN_Swap", "Wait", "Soft_Reset", "Data_Reset", "Data_Reset_Complete", "Not_Supported", "Get_Source_Cap_Extended",
    "Get_Status", "FR_Swap", "Get_PPS_Status", "Get_Country_Codes", "Get_Sink_Cap_Extended"
  };
  static const char *const Data[] = {
    "?0", "Source_Capabilities", "Request", "BIST", "Sink_Capabilities", "Battery_Status", "Alert", "Get_Country_Info",
    "Enter_USB", "EPR_Request", "EPR_Mode", "Source_Info", "Revision", "?13", "?14", "Vendor_Defined"
  };
  unsigned t = pd_hdr_type (h);

  if (pd_hdr_ext (h)) {
    return "Extended";
  }

  if (pd_hdr_nobj (h) == 0) {
    return t < sizeof (Ctrl) / sizeof (Ctrl[0]) ? Ctrl[t] : "Control?";
  }

  return t < sizeof (Data) / sizeof (Data[0]) ? Data[t] : "Data?";
}

// Power Data Objects (Source/Sink_Capabilities). kind: 0 fixed, 1 battery, 2 variable, 3 augmented (PPS when bits 29:28 = 0).
static inline unsigned pd_pdo_kind (unsigned p) { return p >> 30; }
// Fixed: voltage 50 mV units, current 10 mA units
static inline unsigned pd_fixed_mv (unsigned p) { return ((p >> 10) & 0x3ff) * 50; }
static inline unsigned pd_fixed_ma (unsigned p) { return (p & 0x3ff) * 10; }
// Fixed supply flags, PDO1 of a source only (pd.h PDO_FIXED_*)
static inline unsigned pd_fixed_drp (unsigned p) { return (p >> 29) & 1; }   // dual-role power
static inline unsigned pd_fixed_ext (unsigned p) { return (p >> 27) & 1; }   // unconstrained / externally powered
static inline unsigned pd_fixed_usb (unsigned p) { return (p >> 26) & 1; }   // USB communications capable
static inline unsigned pd_fixed_drd (unsigned p) { return (p >> 25) & 1; }   // dual-role data: accepts/sends DR_Swap
// Variable and battery: max/min voltage 50 mV units; variable current 10 mA, battery power 250 mW
static inline unsigned pd_var_max_mv (unsigned p) { return ((p >> 20) & 0x3ff) * 50; }
static inline unsigned pd_var_min_mv (unsigned p) { return ((p >> 10) & 0x3ff) * 50; }
static inline unsigned pd_var_ma (unsigned p) { return (p & 0x3ff) * 10; }
static inline unsigned pd_batt_mw (unsigned p) { return (p & 0x3ff) * 250; }
// PPS APDO: max 100 mV units (24:17), min 100 mV (15:8), current 50 mA (6:0)
static inline unsigned pd_pps_max_mv (unsigned p) { return ((p >> 17) & 0xff) * 100; }
static inline unsigned pd_pps_min_mv (unsigned p) { return ((p >> 8) & 0xff) * 100; }
static inline unsigned pd_pps_ma (unsigned p) { return (p & 0x7f) * 50; }

// Vendor_Defined header (first data object): SVID 31:16 (0xFF00 = PD SID, 0xFF01 = DisplayPort, 0x413C = Dell),
// structured b15, command type 7:6 (0 REQ, 1 ACK, 2 NAK, 3 BUSY), command 4:0 (1 Discover Identity, 2 SVIDs, 3 Modes,
// 4 Enter Mode, 5 Exit Mode, 6 Attention, 16+ SVID specific: DP 16 Status Update, 17 Configure)
static inline unsigned pd_vdm_svid (unsigned v) { return v >> 16; }
static inline unsigned pd_vdm_structured (unsigned v) { return (v >> 15) & 1; }
static inline unsigned pd_vdm_cmdtype (unsigned v) { return (v >> 6) & 3; }
static inline unsigned pd_vdm_cmd (unsigned v) { return v & 0x1f; }

// Little-endian 32-bit data object i of a raw message (2 header bytes, then 4 bytes per object)
static inline unsigned
pd_obj (const unsigned char *msg, unsigned i)
{
  const unsigned char *o = msg + 2 + 4 * i;

  return (unsigned)o[0] | ((unsigned)o[1] << 8) | ((unsigned)o[2] << 16) | ((unsigned)o[3] << 24);
}

#endif
