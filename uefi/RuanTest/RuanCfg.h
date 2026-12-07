// Parser for \ruan\ruan.cfg on the Windows ESP: "key=value" lines, '#' comments, spaces, CRLF and a UTF-8 BOM are fine.
// Pure code (no UEFI calls) so a host test can drive it: windows/uefi/RuanTest/cfgtest.c. Format: windows/RUAN-CONTROL.md.
#ifndef RUAN_CFG_H
#define RUAN_CFG_H

typedef struct {
  BOOLEAN UsbHost;          // usb=host|device: which Windows entry the menu starts on
  UINT32  MenuTimeout;      // menu_timeout=<s>, 0 = no menu (boot the default at once)
  UINT32  PcWindow;         // pc_window=<s>: USB PC link before Windows, 0 = none
  BOOLEAN TouchProbe;       // touch_probe=0|1
  BOOLEAN FastbootOnReset;  // fastboot_on_reset=1|0: PMIC "bootloader" mark before Windows
  UINT32  DisplayW;         // display=<W>x<H>|native: GOP mode set before Windows, 0 = native
  UINT32  DisplayH;
  BOOLEAN Scale;            // scale=0|1: DPU upscales the display= window to the full panel (needs display=WxH)
  UINT8   Otg;              // otg=auto|on|off: PM7250B VBUS boost in host mode (RUAN_OTG_*)
} RUAN_CFG;

#define RUAN_OTG_AUTO  0  // auto = boost only when no dock/charger supplies VBUS (same lines in UsbOtgPmic.h)
#define RUAN_OTG_ON    1  // on = always boost (uefi-daily behaviour)
#define RUAN_OTG_OFF   2  // off = never boost

#define RUAN_CFG_DEFAULTS  { FALSE, 15, 120, TRUE, TRUE, 0, 0, FALSE, RUAN_OTG_AUTO }  // test defaults: 15 s menu, touch probe on
#define CFG_MAX_TIMEOUT    60
#define CFG_MAX_PC_WINDOW  600   // the BDS backstop resets after 3600 s

STATIC
BOOLEAN
CfgIs (IN CONST CHAR8 *S, IN UINTN N, IN CONST CHAR8 *Word)
{
  UINTN i = 0;

  for ( ; i < N && Word[i] != 0; i++) {
    if (S[i] != Word[i]) {
      return FALSE;
    }
  }

  return i == N && Word[i] == 0;
}

STATIC
BOOLEAN
CfgNum (IN CONST CHAR8 *S, IN UINTN N, IN UINT32 Max, OUT UINT32 *Out)
{
  UINT32 V = 0;

  if (N == 0 || N > 9) {
    return FALSE;
  }

  for (UINTN i = 0; i < N; i++) {
    if (S[i] < '0' || S[i] > '9') {
      return FALSE;
    }

    V = V * 10 + (UINT32)(S[i] - '0');
  }

  *Out = (V > Max) ? Max : V;
  return TRUE;
}

// "<W>x<H>" (e.g. 1200x1920) or "native" (0x0)
STATIC
BOOLEAN
CfgSize (IN CONST CHAR8 *S, IN UINTN N, OUT UINT32 *W, OUT UINT32 *H)
{
  UINTN X = 0;

  if (CfgIs (S, N, "native")) {
    *W = *H = 0;
    return TRUE;
  }

  while (X < N && S[X] != 'x') {
    X++;
  }

  return X < N && CfgNum (S, X, 100000, W) && CfgNum (S + X + 1, N - X - 1, 100000, H) && *W > 0 && *H > 0;
}

#define CFG_SPACE(c)  ((c) == ' ' || (c) == '\t' || (c) == '\r')

// Returns how many non-empty lines it could not use (they change nothing), or -1 for a UTF-16 file (Cfg untouched).
STATIC
INTN
CfgParse (IN CONST CHAR8 *Text, IN UINTN Len, IN OUT RUAN_CFG *Cfg)
{
  UINTN  P = 0;
  INTN   Bad = 0;
  UINT32 N, H;

  if (Len >= 2 && (((UINT8)Text[0] == 0xFF && (UINT8)Text[1] == 0xFE) || ((UINT8)Text[0] == 0xFE && (UINT8)Text[1] == 0xFF))) {
    return -1;
  }

  if (Len >= 3 && (UINT8)Text[0] == 0xEF && (UINT8)Text[1] == 0xBB && (UINT8)Text[2] == 0xBF) {
    P = 3;
  }

  while (P < Len) {
    UINTN Ks = P, End, Eq, Ke, Vs, Ve;

    while (P < Len && Text[P] != '\n') {
      P++;
    }

    End = P++;
    for (UINTN i = Ks; i < End; i++) {
      if (Text[i] == '#') {
        End = i;
        break;
      }
    }

    for (Eq = Ks; Eq < End && Text[Eq] != '='; Eq++) {
    }

    Ke = Eq;
    Vs = (Eq < End) ? Eq + 1 : End;
    Ve = End;
    while (Ks < Ke && CFG_SPACE (Text[Ks])) {
      Ks++;
    }

    while (Ke > Ks && CFG_SPACE (Text[Ke - 1])) {
      Ke--;
    }

    while (Vs < Ve && CFG_SPACE (Text[Vs])) {
      Vs++;
    }

    while (Ve > Vs && CFG_SPACE (Text[Ve - 1])) {
      Ve--;
    }

    if (Eq == End) {
      Bad += (Ks < Ke) ? 1 : 0;  // blank/comment lines are fine, "foo" without '=' is not
      continue;
    }

    CONST CHAR8 *K = Text + Ks, *V = Text + Vs;
    UINTN        Kn = Ke - Ks, Vn = Ve - Vs;

    if (CfgIs (K, Kn, "usb") && (CfgIs (V, Vn, "host") || CfgIs (V, Vn, "device"))) {
      Cfg->UsbHost = CfgIs (V, Vn, "host");
    } else if (CfgIs (K, Kn, "menu_timeout") && CfgNum (V, Vn, CFG_MAX_TIMEOUT, &N)) {
      Cfg->MenuTimeout = N;
    } else if (CfgIs (K, Kn, "pc_window") && CfgNum (V, Vn, CFG_MAX_PC_WINDOW, &N)) {
      Cfg->PcWindow = N;
    } else if (CfgIs (K, Kn, "touch_probe") && (CfgIs (V, Vn, "0") || CfgIs (V, Vn, "1"))) {
      Cfg->TouchProbe = CfgIs (V, Vn, "1");
    } else if (CfgIs (K, Kn, "fastboot_on_reset") && (CfgIs (V, Vn, "0") || CfgIs (V, Vn, "1"))) {
      Cfg->FastbootOnReset = CfgIs (V, Vn, "1");
    } else if (CfgIs (K, Kn, "display") && CfgSize (V, Vn, &N, &H)) {
      Cfg->DisplayW = N;
      Cfg->DisplayH = H;
    } else if (CfgIs (K, Kn, "scale") && (CfgIs (V, Vn, "0") || CfgIs (V, Vn, "1"))) {
      Cfg->Scale = CfgIs (V, Vn, "1");
    } else if (CfgIs (K, Kn, "otg") && (CfgIs (V, Vn, "auto") || CfgIs (V, Vn, "on") || CfgIs (V, Vn, "off"))) {
      Cfg->Otg = CfgIs (V, Vn, "on") ? RUAN_OTG_ON : CfgIs (V, Vn, "off") ? RUAN_OTG_OFF : RUAN_OTG_AUTO;
    } else {
      Bad++;
    }
  }

  return Bad;
}

#endif
