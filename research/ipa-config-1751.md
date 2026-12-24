# IPA msg 0x27 and the `ipa_sio.c:1751` assert (ruan, IPA v5.2)

Static research only, 2026-12-10. Nothing on the tablet was touched.
Tags: [V] I read it in a file, disassembly or source. [I] inferred. [U] unknown.

Sources:
- `work/analysis-axion29/fs/vendor_dlkm/vendor_dlkm/lib/modules/ipam.ko`: EI tables decoded from `.data` plus `.rela.data`, and llvm-objdump disassembly.
- `/DATA/tank/ruan-win/modem/tftp-root/.../image/modem.b19`: strings from the same MPSS that asserts.
- `/DATA/tank/ruan-win/modem/m4a/qcmbbnetadapter7280/qcmbbnetadapterfilter7280.sys`: the Windows QBI filter, disassembled.
- `vendor/bin/netmgrd` and `vendor/etc/data/netmgr_config.xml` from the same Android dump.
- CodeLinaro dataipa `ipa_qmi_service_v01.h` and `msm_ipa.h` (branch data-kernel.lnx.3.1.r3-rel).
- Upstream `drivers/net/ipa/data/ipa_data-v5.2.c` (git.kernel.org).

## TL;DR

1. Msg 0x27 is `QMI_IPA_CONFIG_REQ_V01`, sent by the modem to the AP. Downstream answers with only the result TLV. Our bare success is already the right reply [V].
2. The 1751 assert is not about 0x27. It fires in the modem function `ipa_sioi_set_per_ep_mapping` [V, modem strings]. That function maps an SIO data port to an AP endpoint. `ipa_dst_per_id` is the AP pipe that DL data goes to.
3. That pipe number comes from a **QMI DPM OPEN_PORT** request (Data Port Mapper, svc 0x2F), field `hardware_ep_pair.producer_pipe_num`. It does not come from IPA QMI (svc 0x31).
   - On Android, netmgrd sends it with numbers from ipam.ko `RMNET_IOCTL_GET_EP_PAIR`: consumer = ep 2, producer = **ep 18** [V for ipam.ko; I for the netmgrd send].
   - On Windows, the qcmbb QBI filter sends it [V]. It uses the pipe ids that our `ruanipab` stub returns: **UL 1, DL 2** (`ruanipab.c:128`) [V].
4. Ep 2 is an AP→IPA pipe, below every Q6 pipe number. Ep 18 is above every Q6 pipe number. So 2 fails the assert and 18 passes it, whichever Q6 pipe the constant names [I].
5. Smallest next change: `p->EpId = (PipeType == 0) ? 2u : 18u;` in `ruanipab.c`. It needs no QMI change. It needs no hardware setup to pass this assert. Real DL data will still need ep 18 / GSI ch 9 on the AP (§4).
6. Caveat [U]: this chain only holds if the `IPAB\QCOM0AD7` adapter (and so the qcmbb filter) was **enabled** in the 12-10 run. It was disabled on 12-09 as a mitigation. See §4 for the check.

## 1. Msg 0x27: CONFIG_REQ

- ID: `QMI_IPA_CONFIG_REQ_V01 0x0027` [V, header line 3118].
- Direction: modem (client) → AP server 0x31/inst 1. ipam.ko handles it in `handle_ipa_config_req` (`.text 0x10751c`) [V].
- Request layout: `ipa3_config_req_msg_data_v01_ei`, `.data+0x32548` [V]. Field names come from `struct ipa_config_req_msg_v01`, which matches the EI order and types [V].

| TLV | Type (EI) | Field | Note |
|---|---|---|---|
| 0x10 | s32 enum | peripheral_type | 1 USB, 2 HSIC, **3 PCIe** [V] |
| 0x11 | u8 | hw_deaggr_supported | |
| 0x12 | u32 | max_aggr_frame_size | |
| 0x13 | s32 enum | ipa_ingress_pipe_mode | |
| 0x14 | s32 enum | peripheral_speed_info | |
| 0x15 | u32 | dl_accumulation_time_limit | EI uses 4-byte enum type; same wire size |
| 0x16 | u32 | dl_accumulation_pkt_limit | |
| 0x17 | u32 | dl_accumulation_byte_limit | |
| 0x18 | u32 | ul_accumulation_time_limit | |
| 0x19 | u32 | hw_control_flags | |
| 0x1A | u32 | ul_msi_event_threshold | |
| 0x1B | u32 | dl_msi_event_threshold | |
| 0x1C | u32 | ul_fifo_size | |
| 0x1D | u32 | dl_fifo_size | |
| 0x1E | u32 | dl_buf_size | |

- The response EI is `ipa3_config_resp_msg_data_v01_ei` (`.data+0x32928`). It has only TLV 0x02 = `qmi_response_type_v01_ei` (reloc at `.data+0x32940`) [V].
- ipam.ko calls `qmi_send_response(..., msg 0x27, max len 7, resp)` with `resp` zeroed. That is result 0 / error 0 [V, `0x107608..0x107628`].
- So `02 04 00 00 00 00 00` is exactly what downstream sends. No change is needed.
- Before replying, downstream forwards the request to `ipa_mhi_handle_ipa_config_req` (ipa_fmwk.ko → ipa_clientsm.ko MHI callback) [V]. This is MHI/PCIe tethering config and is not relevant to ruan's embedded data path [I].

### The capture in the brief
- The brief lists 0x10, 0x11 (len 4), 0x12 (len 1) and 0x15..0x1B. That adds up to 67 B, not 56 B. The EI also says 0x11 is u8 and 0x12 is u32.
- 56 B is exactly 8 TLVs of 4 bytes each: 0x10 plus 0x15..0x1B [I].
- The "0x11 = 0x10, 0x12 = 1" lines match the INIT_DRIVER *response* (default_end_pt 16, init_pending 1). `ipa_init_thread` prints that response concurrently with the main loop [I].
- If so, CONFIG_REQ = peripheral PCIe, dl_time 6, dl_pkt 150, dl_bytes 225000, ul_time 7, flags 0, ul_msi 48, dl_msi 64 [I; values U until re-dumped].
- Fix the log: print one raw hexdump per message under a lock.
- The modem has a string "DPM aggr info - UL Fifo size %d, DL Fifo Size %d, DL buf size %d" [V]. CONFIG_REQ is probably a side effect of a DPM port open [I]. Why it says PCIe is [U].

## 2. What sets the DL SIO map / `ipa_dst_per_id`

### Modem side [V, modem.b19 strings, in order]
- The assert text is `dl_sio_map_ptr->ipa_dst_per_id > (ipa_hw_pipe_id_e)IPA_HW_Q6_DL_PRODUCER_PIPE_ID`.
- It sits next to the log `"%s: ipa_dst_per_id: %u, dl_sio_map_ptr..."` and the function name `ipa_sioi_set_per_ep_mapping`.
- It is called from `ipa_ctl_update_sio_mapping` (see `"Mux id %u DPM indicates Install bridge rule"`).
- Nearby strings: `"DPM is deactivating SIO idx"`, `"Endp %d not registered yet with phys_map_ptr"`, `ipa_ctl_lookup_phys_ep_mapping(&phys_map_ptr, per_ep_id)`.
- So SIO ports are created by the modem's DPM. Each DL map gets a *peripheral endpoint id* (`per_ep_id`), which is a raw IPA pipe number (cast to `ipa_hw_pipe_id_e`) [I].
- The 2854 check (`init_done`, "Init message from A7") is in the same SIO-config path. INIT_DRIVER cleared it. The next check in that path is 1751 [I].

### AP side on Android
- ipam.ko does **not** send the pipe numbers over IPA QMI. It exposes them to userspace with `RMNET_IOCTL_GET_EP_PAIR` (`ipa3_wwan_ioctl` `0xfd3b0..0xfd41c`): `c = ipa_get_ep_mapping(34 APPS_WAN_PROD)`, `p = ipa_get_ep_mapping(35 APPS_WAN_CONS)` [V].
- netmgrd has `ipa_get_ep_pair: ioctl RMNET_IOCTL_GET_EP_PAIR as c:%d p:%d`, `netmgr_qmi_dpm_port_open`, and `hardware_data_port_list[%d].hardware_ep_pair.consumer_pipe_num/producer_pipe_num` [V strings].
- The DPM profile with `phys_net_dev rmnet_ipa0` has `qmi_dpm_enabled 1` [V]. Which profile ruan selects is [U].
- ipam.ko ep map, row 23 of `ipa3_ep_mapping` (`.rodata+0x56ad4`, 24 rows x 129 clients x 52 B, ep at +0x14, ch at +0x18) [V].
  - Row 23 is v5.2 [V by cross-match]: every pair below equals upstream `ipa_data-v5.2.c`. The row is chosen by an internal index byte at ctx+0x7d04, not by `IPA_HW_v5_2`.

| Client | ep / ch | EE | Upstream v5.2 name |
|---|---|---|---|
| 34 APPS_WAN_PROD | **2 / 5** | AP | AP_MODEM_TX |
| 35 APPS_WAN_CONS | **18 / 9** | AP | AP_MODEM_RX |
| 33 APPS_LAN_CONS | 11 / 7 | AP | AP_LAN_RX |
| 36 APPS_CMD_PROD | 9 / 6 | AP | AP_COMMAND_TX |
| 95 APPS_WAN_COAL_CONS | 17 / 8 | AP | – |
| 104 / 105 WAN_LOW_LAT PROD/CONS | 3 / 2, 24 / 15 | AP | – |
| 52 Q6_WAN_PROD | 7 / 0 | Q6 | MODEM_AP_TX |
| 53 Q6_WAN_CONS | 16 / 7 | Q6 | MODEM_AP_RX |
| 74 Q6_DL_NLO_DATA_PROD | 10 / 2 | Q6 | MODEM_DL_NLO_TX |
| 54 CMD, 51 LAN_CONS, 75, 77, 79, 122 | 8, 12, 14, 15, 13, 4 | Q6 | – |

- The modem's INIT_DRIVER response (ctrl_comm_dest_end_pt = default_end_pt = 16) is Q6_WAN_CONS ep 16 [V by table].

### AP side on Windows [V, filter disassembly]
- `qbi_os_win_dpm_open` (`0x14000cf70`) builds `QMI_DPM_OPEN_PORT_REQ` in a 0xFA0 B buffer:
  - `+0x588` hw_data_port_list_valid = 1, `+0x58C` len = 1
  - `+0x590` ep_type = 4, `+0x594` iface_id = 0
  - `+0x598` / `+0x59C` = the two values from `QnetFltrDatapathIfaceGetEndpointId`
- The log right after that call is `"qbi_hc_get_ep_id: ... Prod EP ID: %ul, Cons EP ID: %ul"` (VA 0x140083198). So `+0x598` = Prod EP, `+0x59C` = Cons EP.
- Field order inside DPM is consumer then producer [I: 32 control ports x 44 B ends exactly at 0x588; netmgrd logs consumer before producer].
- Either way, `+0x598` gets the AP UL pipe and `+0x59C` the AP DL pipe [I].
- Those values come from IF2+0x50 `IPAGetPipeId` (modem-ipab-if.md:77) [I]. Our stub returns 1 for PipeType 0 (UL) and 2 for PipeType 2 (DL) [V].
- So the modem is told: DL destination = pipe 2.

### Other candidates (not what sets the DL map)
- **ENDP_DESC_INDICATION 0x3F** (AP → modem, `qmi_send_indication`, max 507 B) [V].
  - It is only sent from `ipa3_wwan_ioctl` paths, via `ipa_send_wan_pipe_ind_to_modem`.
  - It carries the RSC entry (ic AP, ep_type 3), and the low-latency / flow-control entries (ep_type 0xB ep 24, 0xA ep 3), each with status CONNECTED [V].
  - Optional. It is not the DL map.
- **INIT_DRIVER TLVs 0x23..0x25**: stats/SMEM info. They are not related to SIO mapping [I].
- **AP endpoint registers**: the asserting function only checks a number; it reads no register [I].

## 3. `IPA_HW_Q6_DL_PRODUCER_PIPE_ID` and valid `ipa_dst_per_id`

- The exact value is [U]. It is a modem-internal enum, and the F3 log that would print it is not in the crash text.
- The Q6 pipes in the v5.2 map are 4, 7, 8, 10, 12, 13, 14, 15, 16. The best guess is 10 (Q6_DL_NLO_DATA_PROD, the modem's DL source) or 7 [I].
- Whichever one it is: 2 ≤ it, so the assert fails. 18 > 16 ≥ it, so the assert passes [I].
- Valid `ipa_dst_per_id` values are AP-side IPA *producer* pipes (IPA → AP): 18 (APPS_WAN_CONS, the normal one), 17 (coalescing), 24 (low latency) [I].

## 4. Recommendation

**Change 1 (driver only, one line):** `drivers/ruanipab/ruanipab.c:128`
`p->EpId = (PipeType == 0) ? 2u : 18u;   /* v5.2 APPS_WAN_PROD / APPS_WAN_CONS (ipam.ko ep map row 23) */`
- The filter then sends DPM {ep_type 4, iface 0, UL 2, DL 18}. That is the same pair Android's GET_EP_PAIR gives.
- Keep our INIT_DRIVER ctrl_comm_dest_end_pt = 18. It is consistent with this.
- No QMI change is needed. The CONFIG_REQ reply is already correct.

**Before or with the test (cheap discriminators):**
1. Confirm the IPAB adapter state in the run: `pnputil /enum-devices /instanceid "IPAB\QCOM0AD7\3&43A47A1&0&0"`.
   - If it was disabled, Windows sent no DPM. Then the bad dst came from elsewhere (Airtel auto-activation or modem-held DPM state) [U], and change 1 alone will not help.
2. Log each `IpabGetPipeId` call (handle, returned id) to the registry, as ruanipab already does for SCM codes. A call shortly before the assert proves the DPM path.
3. In qmi_probe, hexdump msg 0x27 raw under a lock so the TLVs are not interleaved.

**What only QMI or the driver can fix vs what needs IPA hardware:**
- Change 1 should be enough to get past 1751. It is a number check [I].
- After that, the modem will program its side to route DL to ep 18. Nothing on the AP drains ep 18 / GSI ch 9.
  - DL packets will back up, and the modem may hit HOLB or SMP2P-clock checks (`"HOLB not set on IPA-Q6 prod pipes as AP is clock gated"` [V string]).
  - Real data needs plan step a2/b: AP GSI channels for ep 2 (ch 5) and ep 18 (ch 9), endpoint init, and the QMAP aggregation config.
- Possible next gate [I]: the Windows filter sets the data format to MBIM over WDA. The modem has `"SIO call rejected due to incorrect header type"`. Android uses QMAP (netmgr agg protocol 7/5 in its profile).

**Optional Android read (needs the ROM session's OK, read-only):**
- `logcat -b all | grep -iE "EP_PAIR|dpm"` while mobile data comes up. netmgrd logs `Got EP_PAIR c:%d p:%d` and the full DPM request (`netmgr_qmi_dpm_log_state`: ep_type, iface_id, consumer/producer pipes).
- That confirms Android's ep_type/iface_id. Windows sends 4/0.
- The pipe pair (2/18) is already [V] from the ipam.ko static disassembly, so this read is not needed for change 1.
