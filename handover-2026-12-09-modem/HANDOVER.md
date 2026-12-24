# Modem (MPSS, 4G/5G) on Windows — handover 2026-12-09 22:45

For: agy or any agent taking over the modem track. Written by Claude at the end of the 2026-12-08/09 sprint.
Read first: `windows/handover-2026-12-08-modem/HANDOVER.md` (rules, install state, methods, pitfalls: all still valid),
then `windows/MODEM-STATE.md` (dated sections, newest at the bottom), then `windows/research/ipa-v52-bringup.md` (the IPA plan).
Tags: **[V]** verified on the tablet or in a file, **[I]** inferred.

## 0. Summary

| Area | State |
|---|---|
| MPSS boot, QMI (DMS/NAS/WMS/UIM/PDC) | ✅ [V] since 2026-12-08 |
| RF / ONLINE | ✅ [V] fixed 2026-12-09: root cause was the TFTP root folder (`System32\drivers\DriverData\Qualcomm\TFTP`, not `System32\DriverData`). The modem loads `modem_pr/so/*.mbn` RF modules over TFTP |
| Registration | ✅ [V] Jio SIM: 5G NR SA, REGISTERED + PS attached, stable (after `qmi_probe datacentric`) |
| Airtel (or any 2nd subscription activated by the host) | ❌ [V] modem asserts within 20 s – 3 min: `ipa_sio.c:2854 … Init message from A7 not yet received` |
| SMS / voice | ❌ Jio needs IMS (VoLTE/VoNR only). Airtel would use CS/SGs but is blocked by the IPA assert |
| Mobile data in Windows | ❌ needs a full IPA v5.2 + GSI driver (months, plan b) |
| Windows Cellular UI (WWAN/MBB, network-mode selector) | ❌ not started; needs data path + an MBB class driver |

**The gate for everything left is IPA.** Progress on it (all [V], logs in `windows/logs/modem-ipa-*`):
1. a0: we publish the AP IPA QMI service (svc 0x31, inst 0x101) from Windows; the modem sends INDICATION_REGISTER (0x20); we answer success; modem healthy.
2. M = IPA SRAM base = **0** (Android debugfs `gen_reg`: SHARED_MEM_RESTRICTED 0, SHARED_MEM_SIZE 0x880 → 0x4400 B), HW v5.2 (0x50020000).
3. a1: we also send INIT_DRIVER (0x21, upstream v5.2 offsets, M = 0) + INIT_COMPLETE (0x22). No INIT_DRIVER response in 20 s, and the modem
   **moves past the A7-init check** and asserts at the next step, without any Airtel activation:
   `ipa_hal.c:8206 IPA Assert: GSI_STATUS_SUCCESS == errval failed: Failed to initialize GSI channel: CHID 1 IPA EPID 8 errval 5`.
   ⇒ The modem now needs a powered IPA with GSI firmware loaded. Under Windows nothing votes the IPA clock and nothing loads `ipa_fws` (PAS 15).

## 1. Next steps (start at 1)

1. **Restore a clean baseline first** (blocks both the daily driver and clean IPA experiments).
   - Since ~22:15 a normal Windows boot (no ipasvc) asserts with the old `ipa_sio` text without any host provisioning [V].
   - Suspects [I]: (a) Android's RIL, which booted between the healthy 21:20 Windows run and the failing one with both SIMs, changed
     persistent UIM/subscription state; or (b) our 21:05 `qmi_probe provision` persisted.
   - Discriminator, ready to run: `tools/modem/uim-early.ps1` (one-shot task, same boot, with RuanMpssBoot disabled) boots MPSS and
     reads `uimcfg` + `slots` as soon as UIM is on QRTR, before the assert window. Run it with `-mode deprov` to deactivate card 1
     (Airtel) right after boot (`qmi_probe deprovision 0`). Compare with the 21:05 values: auto-selection 0, phys slot 2 inactive.
   - If deprovision races and loses: ask the user to put **Jio alone in slot 1**. That config ran 10+ min clean. Pulling Airtel
     alone leaves Jio in the inactive phys slot 2.
   - Pass: 10 min without assert, Jio registered (`qmi_probe sysinfo`).
   - If Android changes the state: document it as a dual-boot hazard (every Android boot breaks the Windows modem).
2. **One UEFI test boot for IPA power + GSI firmware** (fold plan a1-0 + a1-1; M is already known):
   - RuanTest/UEFI, next to the existing MPSS preload/PAS path (a hang only resets to fastboot):
     IP0 RPMh BCM vote + ICC votes (config + memory paths) → PAS 15 `ipa_fws` (mdt + b01..b04 from modem_a `image/`;
     `tools/merge-mdt.py` flattens) → read `GSI_STATUS` (0x3E29000 region, see plan §4) only. Expect ENABLED = 1.
   - Keep Linux's order: Android logs "IPA FW loaded" at 4.76 s, **before** the modem boots.
   - Then, in the same boot, run `qmi_probe ipasvc 420 init` (via `ipa-a1.ps1`) and read the next assert.
   - Do not pre-build plan a1-2 (SRAM/table init by CPU). The assert-by-assert method has found every gate so far.
   - Watch: the vote may be dropped at ExitBootServices. If the GSI assert persists although GSI_STATUS ENABLED = 1 in UEFI, suspect this
     first (re-vote from `ruanipab` D0Entry). The SMP2P "ipa" enabled bit is 0 (1.0.0.10); set it to 1 only while the vote is held.
   - Don't guess what `errval 5` means; get it from the modem image strings or the GSI status enum if it stays.
3. After the modem accepts INIT_DRIVER (a response with result 0): provision Airtel, then SMS
   (`qmi_probe smsraw <pdu>`, pdu from `sms_decode.encode_submit()`; the user's test number is in the conversation only, never in files).
4. Later: IMS for Jio voice/SMS; IPA data path (plan b); re-enable the cellular adapter `IPAB\QCOM0AD7\…` only once IPA works
   (it triggers the SIO setup); Windows cellular UI.

Realistic estimate: step 1 is hours. Step 2 is days if the vote+PAS works, about 1.5–3 weeks for milestone a if more gates appear.
Mobile data is months.

## 2. Tablet state at handover (22:45)

- Last seen: a Windows RAM boot (`fastboot boot uefi-mpss4.img`) from Android at ~22:35 did not come up on Wi-Fi/USB within 7 min
  (known pitfall: first RAM boot right after Android sometimes hangs or falls back; retry). Before that, one boot fell back to Android.
- Windows scheduled tasks: **RuanMpssBoot = DISABLED** (for the uim-early test). Re-enable it for daily use:
  `schtasks /change /tn RuanMpssBoot /enable`. RuanIpaA0 disabled. RuanIpaA1 deleted. RuanUimEarly not created yet.
- `C:\ruan\uim-early.ps1` copied. `C:\ruan\m2\qmi_probe.exe` on the tablet is the **old** build (scp failed: file in use).
  Copy the new one (with `deprovision`) before running uim-early.
- Cellular adapter `IPAB\QCOM0AD7\3&43A47A1&0&0` disabled. `DeferMpssBoot = 1`. ruanipab 1.0.0.10.
- SIMs: slot 1 Airtel, slot 2 Jio.

## 3. Tools added in this sprint (`windows/tools/modem/`)

| Tool | What |
|---|---|
| `qmi_probe.exe sysinfo` | NAS System Info: LTE/NR service, PLMN, LTE reject cause (no cell ids) |
| `qmi_probe.exe datacentric \| voicecentric \| csonly` | NAS SSP usage setting / CS-only domain + GSM/UMTS mode |
| `qmi_probe.exe slots \| uimcfg \| provision [cs] \| deprovision [0\|2]` | UIM slot status (ICCID hidden), auto-selection config, activate / deactivate provisioning sessions (0 = primary GW = card 1, 2 = secondary GW) |
| `qmi_probe.exe sms [s] \| smsraw <pdu> \| msisdn` | WMS: wait for MT SMS (stdout only), raw send, own number (screen only) |
| `qmi_probe.exe ipasvc [s] [init]` | publishes AP IPA QMI svc 0x31/0x101, answers modem requests; with `init` sends INIT_DRIVER (M = 0) + INIT_COMPLETE after INDICATION_REGISTER |
| `sms_decode.py` | SMS-DELIVER decoder + `encode_submit()` (self-tested) |
| `ipa-a0.sh/.ps1`, `ipa-a1.sh/.ps1`, `uim-early.ps1` | test cycles; the `.ps1` runs on the tablet as a SYSTEM task so Wi-Fi blips don't kill it |
| `online-cycle.sh`, `airtel-cs.sh` | reset → RAM boot → watch mode/registration/crash |

Build: `CC=/DATA/tank/ruan-win/buildenv/llvm-mingw-20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64/bin/aarch64-w64-mingw32-clang;
$CC -O2 -Wall -Wextra -Werror -Wno-cast-function-type -o qmi_probe.exe qmi_probe.c`

## 4. Access + methods (delta to the 12-08 handover)

- Tablet is on **this PC's USB** now (fastboot serial `<redacted>`); no potter needed.
- Windows IP changes on every Wi-Fi reconnect: `avahi-resolve -4 -n RUAN-PAD.local`. ssh `ruan@<ip>` (test account pw `ruan`).
- Fast reset: `flush.ps1`, wait ~10 s, `C:\ruan\ipab8\ruan_reboot.exe` → fastboot → `fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-mpss4.img`.
  Android: `fastboot reboot` from fastboot; back: `adb reboot bootloader`.
- Android oracle (root via `adb shell "su -c '…'"`): `mount -t debugfs debugfs /sys/kernel/debug`, then `/sys/kernel/debug/ipa/*`
  (gen_reg, ep_reg, hw_type…) and `/sys/kernel/debug/ipc_logging/ipa/log` (rolling, too small to keep boot-time QMI; **never `cat log_cont`**:
  it blocks forever). Modem SSR via `/sys/class/remoteproc/remoteproc2/state` dropped adb and was not useful.
- Pitfalls new in this sprint:
  - A scheduled task created right before a fast reset is **lost** (registry not flushed even with flush.ps1 seconds later).
    Create it and `schtasks /run` it in the same boot.
  - One-liner chains `ssh … & sleep & ruan_reboot` break when Wi-Fi drops mid-way; run each step and check it.
  - `pkill -f` patterns that match your own shell kill it (exit 144). Kill by PID.

## 5. Commits (branch `macos`, all under `windows/`)

`9ee4a33`, `c981b86` (registered on 5G NR), `55b67fe` (SMS receive), `823812b` (dual SIM, IPA gate), `17319ac` (IPA plan),
`d0c8941` (ipasvc a0), `c46ff84` (M = 0, INIT_DRIVER → GSI gate), plus this handover.
