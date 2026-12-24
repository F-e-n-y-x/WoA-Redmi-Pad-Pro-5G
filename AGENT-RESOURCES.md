# Resources for agents working on Windows/ruan (read with BOOT-IMAGE.md)

Facts checked 2026-12-10 02:10 by Claude. Update this file when something changes.

## 1. Where the tablet is and how to reach it
- **USB:** on THIS PC (the host you run on). Fastboot serial **`<redacted>`**. No potter / zima needed any more.
- **Windows over Wi-Fi:** the IP changes on every Wi-Fi reconnect (it was .108 … .130 on 12-10). Never hard-code it:
  `avahi-resolve -4 -n RUAN-PAD.local` → IP (mDNS). If mDNS is silent, try the last IP ± 1.
  "Not on USB" is normal while Windows runs: Windows does not expose USB to the PC. Check SSH, not `lsusb`.
- **SSH (Windows test account):** `sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 ruan@<ip> '<cmd>'` (cmd.exe shell).
  Copy files with `sshpass -p ruan scp … ruan@<ip>:C:/path/`.
- **Android** (normal power-on): `adb` over USB, root with `adb shell "su -c '…'"` (KernelSU; `supolicy --live` for SELinux rules).
- **Camera** (to see the screen): relay `http://192.168.10.10:8090/latest.jpg` (was DOWN on 12-09/10; ask the user to look if needed).
  Never publish camera frames.
- **PC Bluetooth adapter:** TP-Link UB500 (BlueZ, `bluetoothctl`) for BT tests; auto-confirm agent `tools/bt/pc-yes-agent.py`
  (writes /tmp/bt-yes-agent.pid; stop it by that PID).

## 2. Moving between states
| From → to | How |
|---|---|
| Windows → fastboot | `powershell -File C:\ruan\ipab8\flush.ps1`, wait 15 s, then `C:\ruan\ipab8\ruan_reboot.exe` (fast reset via ruanipab). Needs an image with the IPAB device (uefi-all*). |
| Windows (image without IPAB, e.g. uefi-gpu-wddm4) → fastboot | `shutdown /r /f /t 0` (UEFI default `fastboot_on_reset=1` lands in fastboot, ~20 s). |
| fastboot → Windows | `fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-allN.img` (RAM only), Windows on Wi-Fi after ~50-60 s |
| fastboot → Android | `fastboot -s <redacted> reboot` |
| Android → fastboot | `adb reboot bootloader` (don't ask the user for buttons) |
| stuck / nothing visible | ask the user: hold Power + Vol-down → fastboot; then run `fastboot reboot bootloader` once (Vol-down moved the menu) |
The first RAM boot right after Android sometimes falls back to Android: just repeat `adb reboot bootloader` + `fastboot boot`.

## 3. Running things on the tablet (what works)
- Put the logic in a `.ps1`, `scp` it, run `powershell -NoProfile -ExecutionPolicy Bypass -File C:\…\x.ps1`. Inline PowerShell over
  ssh breaks on quoting.
- **Wi-Fi drops every few minutes.** Wrap every ssh/scp in a retry loop and CHECK the result of each step (a failed trigger
  followed by reading an old result file = wrong conclusion). Long jobs: a one-shot task that writes a result file + `DONE`, then poll.
- **One-shot SYSTEM task:** register from XML (`<UserId>S-1-5-18</UserId>`, no trigger) with `schtasks /create /f /tn X /xml file`,
  start with `schtasks /run /tn X`. **Interactive-session task** (needed for UI, screenshots, BT pairing): XML with
  `<GroupId>S-1-5-32-545</GroupId>` (user `ruan` has the same name as the computer: never `/ru ruan`).
- **After a test: delete the task AND move its script** to `C:\ruan\old\`. Registry deletions can come back after a fast reset
  (see pitfalls); a task without its script is harmless. A leftover logon task killed Ruan Fixes at every logon for 2 days.

## 4. Tools on the tablet
| Path | What |
|---|---|
| `C:\ruan\ipab8\flush.ps1`, `ruan_reboot.exe`, `mpss-start.ps1` | flush hives + volume; fast reset to fastboot; boot the modem (EFS disk writable + IOCTL) |
| `C:\ruan\ipab6\ruan_diag.exe` | modem: SMEM 428/435 bits + **Crash421** (modem crash reason) |
| `C:\ruan\m2\qmi_probe.exe` | QMI tool. **The copy on the tablet is OLD** (no `deprovision`, no `ipasvc init`): copy `windows/tools/modem/qmi_probe.exe` first |
| `C:\ruan\old\` | test scripts moved out on 12-10: `ipa-a0.ps1`, `ipa-a1.ps1`, `readme-shots.ps1`, `oneshot.ps1`, BT test scripts. Copy fresh ones from the repo (`windows/tools/modem/…`) |
| `C:\ruan\uim-early.ps1` | modem UIM baseline probe (needs the NEW qmi_probe) |
| `C:\ProgramData\ruan\` | `status\` result files, `wddm\` + `gpu\` (GPU packages), `umd-debug\` (debug ruanumd.dll + d3d11test), `brightness.txt`, `ruancontrol-start.txt` |
| `C:\Windows\ServiceState\QcBluetooth\Data\btlog.log` | Qualcomm BT driver log |
| Registry `HKLM\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters\Status` | GPU KMD status lines (SYSTEM hive: survives resets) |

## 5. PC-side tools
| What | Path |
|---|---|
| aarch64 Windows C compiler | `/DATA/tank/ruan-win/buildenv/llvm-mingw-20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64/bin/aarch64-w64-mingw32-clang` (+ llvm-objdump, llvm-readobj) |
| KMDF driver build + test-sign | `windows/tools/kmdf/build.sh` (example: `windows/drivers/ruanbtprobe/build.sh`); signing key needs root |
| .NET 8 (C# apps, WinRT) | `export DOTNET_ROOT=/DATA/tank/ruan-win/tools/dotnet PATH=$DOTNET_ROOT:$PATH` (examples: `windows/app/RuanControl`, `windows/tools/bt/btpair`) |
| UEFI build | `. /DATA/tank/ruan-win/uefi-ruan/.venv/bin/activate && python3 build_uefi.py -d ruan` in the tree |
| WDK/SDK tools (ARM64 tracefmt, devcon, traceview) | `/DATA/tank/ruan-win/buildenv/x/sdk.cpp/c/bin/10.0.26100.0/arm64/`, `/DATA/tank/ruan-win/buildenv/x/wdk.arm64/c/tools/10.0.26100.0/ARM64/` |
| Mesa trees (Turnip, D3D10 UMD) | `/DATA/tank/ruan-win/buildenv/src-turnip/` (UMD: `windows/drivers/umd/build.sh build` = incremental; `all`/`patch` RESETS the Mesa tree to the saved patch) |
| ACPI | `iasl` (compile; `iasl -d` one file at a time) |
| UEFI test images with USB log | `windows/tools/ruan-test.sh <img>` (RuanTest early-exit images: log + screenshot over a USB RAM disk) |
| Sysinternals DebugView CLI (ARM64) | was fetched to /tmp; `dbgviewcli64a.exe --accepteula -k -v -l file --duration N` captures kernel DbgPrint |

**UEFI log in a normal (daily-flow) boot:** no Windows-side reader exists [V: none found]. Options: the "PC link" boot-menu entry
in RAM-boot mode (log/push session over USB, `research/dualboot.md`), or a RuanTest early-exit test image via `ruan-test.sh`.

## 6. Tablet state right now (2026-12-10 02:10)
- Windows on **uefi-all1** (RAM boot), 192.168.10.130, uptime ~25 min. All subsystems OK (BOOT-IMAGE.md table).
- `RuanMpssBoot` task **Disabled** (modem not started at boot: with SIM1 Airtel + SIM2 Jio it hits the ipa_sio assert).
- `ruanwddm` service **Start=4** (GPU dormant, Code 32). For a GPU test boot set Start=3 first.
- Bluetooth: class key `SWInBandSleepEnabled=1` (registry only). Don't disable/enable BT devices by hand (C00000B5, once BugCheck 0xA0).
- SIMs: slot 1 Airtel, slot 2 Jio.

## 7. Pitfalls (each one cost hours)
- **Registry writes in SOFTWARE and the user hive (HKCU) are lost on fast resets**, even after flush.ps1. SYSTEM-hive values and
  files survive. Store switches in SYSTEM or in files.
- **BCD changes (`bcdedit`) live on the ESP and are lost on fast resets; even a clean restart that hangs >10 min can lose them.**
  2026-12-10: agy left `debug on` + `loadoptions EEM` (KDNET over USB, needs uefi-all3's DBG2/UFN0) in BCD; every other image
  (all1/all2) then failed to boot before the event log started. Fixed offline (backup /DATA/tank/ruan-win/backup/20261210/).
  Offline repair path: boot `out/uefi-maint.img` (PC link, 15 min) → `tools/ruan-nbd.py` + `nbd-client -b 4096 127.0.0.1 10809 /dev/nbd0 -N ruan`
  → esp = nbd0p22, win = nbd0p23 → `tools/maint/maint.sh --no-push` pulls Minidump/System.evtx/boot.log; edit BCD/hives with python hivex.
- **A clean restart persists everything** (SYSTEM, SOFTWARE, HKCU, files: marker test 2026-12-10); fast resets lose SOFTWARE/HKCU.
- `pkill -f <pattern>` kills your own shell when the pattern is in your command line (exit 144). Kill by PID.
- `iasl -d a.aml b.aml` does not decompile both: one file per call.
- scp onto an in-use exe fails: `move` the old one to `.old.exe` first.
- Windows Wi-Fi off = the adapter disappears until reboot: never turn Wi-Fi off from a script.
- Never reset/unbind the PC's USB controllers (the user's SSD shares them).

## 8. Rules (user's)
- RAM boot only (`fastboot boot`); no flashing or partition changes without the user's explicit OK.
- Never print, log or commit IMEI, ICCID, EID, phone numbers or EFS contents.
- The root password of this PC comes from the user only: never write it into files, memory or commits.
- Commit only `windows/` paths (`git add windows/...`, never `git add -A`); end commit messages with the attribution line.
- Android airplane mode may be toggled for modem tests, but leave it OFF.
