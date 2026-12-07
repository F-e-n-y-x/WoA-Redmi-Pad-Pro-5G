// E1 Wi-Fi experiment (windows/research/wifi-port.md section 6): start the WPSS through Qualcomm's own PILDxe and log every step.
#ifndef WIFI_WPSS_H
#define WIFI_WPSS_H

VOID
WifiWpssRun (
  VOID
  );

// A1 (research/adsp-route.md), adsp3: boot the ADSP (PAS 1) with the raw-SMC WPSS path (no PILDxe), image picked by ChargerLib's
// chip-id rule, then wait up to 12 s for its SMP2P slave-kernel ready. TRUE if ready; every failure is logged ("adsp...") and returns FALSE.
BOOLEAN
AdspBootRun (
  VOID
  );

// W3: WLAN SMMU streams 0x1c00/0x1c01 to the pass-through bank (ruan.cfg wifi_smmu=1)
VOID
WifiSmmuBypass (
  VOID
  );

// ADSP stage 1: audio stream 0x1801 to the pass-through bank (logs adsp-smmu:)
VOID
AdspSmmuBypass (
  VOID
  );

#endif
