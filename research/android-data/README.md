# Android data-path reference (ruan, parrot, Jio, 2026-12-10)

Read-only, from Android over adb, with Jio data up (`rmnet_ipa0` + `rmnet_data0/2` UP). Full files: `netmgr_config.xml` and `dsi_config.xml`
(from /vendor/etc/data). The active target is `parrot` (ro.board.platform), lines 3228-3443.

Oracle for the modem `ds_rmnet_meta_sm.c:5639` crash. This is what the Android stack sends; compare it with the Windows WDA/DPM requests.
- `qmi_dpm_enabled=1`, DPM over a single QMUX channel: `single_qmux_ch_name=DATA5_CNTL`, conn id `rmnet0`; `dpm_retry_timeout=10000`
- `wda_data_format_enabled=1`; **DL/UL aggregation protocol = 9** (QMAPv5); DL agg 63 pkts / 64844 B; UL agg 32 pkts / 16384 B / 1 000 000 us, ul features 0
- `dl_gro_enabled=1`, `ul_gso_enabled=1`, `rsc=2`, `rsb=2`, `dl_marker_enabled=2`, `kfc_mode=4`, `kfc_qmap=1`, `dfc_ps_ext=1`, `qmi_pc=1`
- phys dev `rmnet_ipa0`, max_mtu 9216, 17 data ports (rmnet_data0..16) + 16 reverse (iWLAN) ports, `iwlan_enable=3`
