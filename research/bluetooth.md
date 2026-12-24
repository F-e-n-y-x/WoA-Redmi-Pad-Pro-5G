# Bluetooth (WCN6750) on Windows 11 ARM64 on ruan: findings and staged plan

2026-12-05. Research and staging only: no tablet access, nothing booted. Tags: **V** = verified (read in a file, the live DT, a binary's
disassembly or a primary source), **I** = inferred, **C** = claimed by a third party and not checked.

## 0. Answer

- **Transport: a plain 4-wire UART, not WPSS/GLINK.** V: live DT `bt_wcn6750` (`qcom,wcn6750-bt`) + `hsuart0` =
  `qcom,qup_uart@a94000` (`msm-geni-serial-hs`) = **QUPv3 wrapper 1 SE5**, reg 0x0A94000/0x4000, SPI 0x166 level (GSIV **0x186**),
  pins CTS 14 / RTS 15 / TX 16 / RX 17 (func 1), wakeup byte 0xFD. **No `dmas`** on this node (SE3/touch has GPI `dmas` and is
  GSI-locked), so SE5 should run FIFO/SE-DMA firmware (I, B1 checks). Chip boots at 115200 (H4); Android runs 3.2 Mbaud.
- **Power:** five RPMh rails (smpb7 0.88 V, smpe8, smpb8, smpb9 2.2 V, ldob22 1.8 V) + **BT_EN = TLMM gpio35**; SW_CTRL gpio61
  (input), WL_EN gpio36. **UEFI already votes all five rails and raises WL_EN** in `WifiWpssRun()` (V: WifiWpss.c `mVrms`), the
  same order asteroids/macOS use. BT does not need the WPSS firmware itself, only the shared PMU rails (I, matches Linux btqca).
- **Windows stack (all in the lisa repo, V):** `qcuart7280.sys` (ACPI\QCOM0A16, own serial driver, no SerCx2) →
  `qcbtfmuart_hsp7280.sys` (ACPI\VEN_QCOM&DEV_0A6B&SUBSYS_IDP07280, H4 transport + rampatch/NVM download, opens the UART through
  the resource hub) → child `QCA_SHB\UART_H4` → `qcbtaddvscregistry7280.inf` (in-box `bth.inf` BthMini, VsMsftOpCode 0xFD70).
  There is no in-box H4 transport on Windows; the only alternative is the WDK `serialhcibus` sample (MS-PL) + own chip init.
- **Two PEP dependencies in qcuart7280 block it as shipped; one 3-instruction patch removes both** (§2). qcbtfmuart only logs
  its PEP failure (V). No GIO0/qcgpio is needed if UEFI holds BT_EN high and `RadioGPIOControled` = 0 (V: GPIO is optional).
- **Firmware:** ruan's own `msbtfw11.tlv` + `msnv11.bin` (BTFW.MOSELLE.1.1.1-00218, from the stock `bluetooth` FAT image), in the
  DriverStore next to the driver (INF `%13%`). lisa ships 1.1.0-00453 of the same files (same TLV layout, V).
- **Speed limit without PEP:** qcuart writes a fixed divider per baud and asks the PEP for the matching SE source clock. With the
  clock fixed by UEFI at 7.3728 MHz, bauds 300-460800 are exact; **3.2 Mbaud needs 51.2 MHz, which qcuart cannot even request**
  (not in its PEP index table, V). Stage 1 runs at 115200 (HID/keyboard/mouse fine, A2DP audio not).
- **Prior art:** every Windows BT success found (lisa, a52sxq, Fold3 SM8350, Duo, nabu, Silicium SD 720G-888) runs qcuart +
  qcbtfmuart **with qcpep** (V/C, §5). Nobody documents running them without a PEP. Fold3 needed a patched PEP to switch the UART
  clock on and voted a GCC branch by hand for another SE (V). This plan is new ground.

## 1. Hardware facts (ruan)

| Item | Value | Source |
|---|---|---|
| UART | QUP1 SE5 `qcom,qup_uart@a94000`, 0x0A94000/0x4000, `interrupts-extended = <&intc 0 0x166 4>, <&tlmm 17 4>` (SPI 358 = GSIV 0x186 level-high; RX-wake on gpio17) | ruan-live.dts 16073 V |
| Clocks | `<&gcc 88 93 94>` = WRAP1_S5, WRAP_1_M_AHB, WRAP_1_S_AHB. UEFI ClockDxe names: `gcc_qupv3_wrap_1_{m,s}_ahb_clk`, `gcc_qupv3_wrap1_core{,_2x}_clk`, `gcc_qupv3_wrap1_s5_clk` (s3 versions proven by touchprobe-0451: enable + SetClockFreqHz Success) | DT V; s5 name I (same pattern) |
| GCC (direct) | vote 0x162008 (wrap1 core_2x 18, core 19, m/s_ahb 20/21, s0-s5 22-27), SE5 RCG 0x128618, CBCR 0x128610 | macOS bluetooth/plan.md (gcc-parrot.c) V |
| BT node | `qcom,bt-reset-gpio` <&tlmm 0x23> (35), `qcom,bt-sw-ctrl-gpio` 0x3d (61), `qcom,wl-reset-gpio` 0x24 (36); supplies io/aon/dig/rfacmn/rfa-0p8/rfa1/rfa2/ipa-2p2 | ruan-live.dts 26288 V |
| Rails | smpb7 880 mV, smpe8 1872, smpb8 1256, smpb9 2200, ldob22 1800: voted HPM+on by `WifiWpssRun()` step 2b | uefi-ucsi WifiWpss.c 625 V |
| SE firmware | loaded by XBL/TZ from `qupv3fw` (Linux-format SEFW ELF, `/DATA/tank/ruan-win/touch/qupfw/qupv3fw.elf`); `SE_FIFO_IF_DISABLE` (0x2008) write **faults** on ruan (SE3 test 2026-12-03) | touch-fifo.md, STATE.md V |
| Firmware | `/DATA/tank/ruan-win/wifi/fw/windows/msbtfw11.tlv` (190860 B, sha 84cc5814…), `msnv11.bin` (6366 B, sha 3a161bd6…); also msbtfw11.mbn (ELF, what Linux prefers for WCN6750) | V |

## 2. Driver RE (lisa binaries, sha256 of qcuart7280.sys 1045d273…a5df)

### qcuart7280.sys (ACPI\QCOM0A16, KMDF 1.33)
- **DriverEntry** registers `EvtDriverDeviceAdd` = **0x14000D8D0** (WDF_DRIVER_CONFIG built at INIT 0x14001A108). V
- AddDevice reads `_UID` → ctx+0x38 and `_STR` (method names 'AeoB'/'_UID'/'_STR' at 0x14000EEB8): `swscanf("QUP_%d_SE_%d")` →
  ctx+0x3C/+0x40, flags `4W` (ctx+0x81), `DBG` (+0x82), `BT` (+0x80). V. `Instance\<_UID>\EnableDma` (INF: 0 for 1-9, 11-16) → keep
  **_UID 8** as lisa → FIFO mode, no SMMU/DMA (I: field → registry path).
- **PEP blocker 1 (AddDevice fatal):** 0x14000DE50 `bl 0x140013E28` pushes `BSRC_UART_{2,4}Wire_{1,2}.bin` (an AeoB PEP config for
  `\_SB.UAR1`, ICB votes `ICBID_MASTER_QUP_0`) to the PEP: `IoGetDeviceInterfaces({55BECA03-…F0C7})` (qcpep's interface) →
  `IoGetDeviceObjectPointer` → … A negative status at 0x14000DE58 (`tbz w19,#31`) returns it from AddDevice. With no PEP0 the list
  is empty → path error (exactly qcsubsys' 0xC000003B case, wifi-port.md §14). V (IAT 0x1400161E0/1D0/090 = IoGetDeviceInterfaces /
  IoGetDeviceObjectPointer / RtlInitUnicodeString).
- **PEP blocker 2 (every baud change):** set-baud 0x140009D90 looks the baud up in a {baud, source Hz, divider} table at
  0x1400163F0, then 0x140009EE0 maps the source Hz to a PEP clock index (7.3728M→0, 14.7456M→1, 29.4912M→2, 32M→3, 48M→4, 64M→5,
  80M→6, 96M→7, 102.4M→8, 112M→9, 117.96M→10, 128M→11; anything else → fail) and calls 0x140011070 =
  `PoFxPowerControl(GUID {3404DAAC-8E2C-41E4-8458-3158E5AD442B}, {0, index})`, success only if the PEP answers 3/ok. No PEP → false →
  set-baud fails. V
- Baud table (V): 300…460800 all use **7372800 Hz** with dividers 0xC000…0x20; 921600 = 14.7456M, 1M = 16M, 1.5M = 24M, 2M = 32M,
  2.5M = 40M, 3M = 48M, **3.2M = 51.2M**, 3.5M = 56M, 3.6864M = 58.98M, 4M = 64M. 16M/24M/40M/51.2M/56M/58.98M have no index →
  those bauds fail even on lisa (I: lisa's qcbtfmuart BaudRate 3200000 then cannot work as configured; not our problem).
- Divider write 0x1400100E0: the table value holds `div << 5` (low 5 bits must be 0); it writes `(div << 4) | 1` to
  `GENI_SER_M_CLK_CFG` (0x48) and `_S_` (0x4C). 115200 → 0x80 → div 4 → 7372800 / 4 / 115200 = **16x oversampling** (V). B1 uses the
  same div 4/16x first, so a B1 pass at 16x means qcuart's numbers fit ruan's QUP; if B1 only answers at 32x, qcuart runs 2x fast (I).
- **No hard-wired Kodiak MMIO on the normal path** (V): every fixed-address `MmMapIoSpaceEx` (0x140001E2C/1E80/2104 FPGA GPIO,
  0x14000C33C GCC dump, 0x14000C560/C67C/C7B0 TLMM 0x300000 / QGIC) is gated on registry values (`FpgaGpioCfgRx`, `GpioRxData`,
  `ClkrgmBase`+`UartInstance` (must equal 0xFC400000), `TlmmBase`, `QgicBase`, `AdmBase`/`DMOV_*`) that the INF never sets.
  The only real map is the ACPI SE window (0x140007E14, size 0x4000).
- Resource loop 0x14000E960: memory + the first interrupt **without** CM flag 0x10 (secondary). The RX-wake GpioInt is optional. I
  (from the loop; no "missing GpioInt" failure seen).

**Patch (`windows/drivers/bt/patch-qcuart.py`, file offsets in the sha above):**
| VA | file off | old | new | why |
|---|---|---|---|---|
| 0x14000DE58 | 0xD258 | `f301f836` tbz w19,#31 | `0f000014` b 0x14000DE94 | AddDevice: ignore the failed BSRC push to the absent PEP (sets ctx+0x83 = pushed, status 0) |
| 0x14000A030 | 0x9430 | `101c0094` bl 0x140011070 | `3f000071` cmp w1,#0 | clock request: no PoFxPowerControl |
| 0x14000A034 | 0x9434 | `131c0053` uxtb w19,w0 | `f3179f1a` cset w19,eq | succeed only for index 0 = 7.3728 MHz (the rate UEFI sets); other bauds still fail honestly |

### qcbtfmuart_hsp7280.sys (BTH0)
- PEP: 0x140039300 (same `{55BECA03}` lookup, "GetPEPDeviceObject is failed") is called from 0x14001293C; a failure is **only
  logged** (0x140012944 → 0x140012974 continues). V
- Connection resources (0x140015D34): class 2/type 3 (UART) → ctx+0x40, class 2/type 1 (I2C) → +0x48, **class 1/type 2 (GpioIo) →
  +0x50**. The GPIO open at 0x140017168 is **skipped when +0x50 is 0** (`cbz x8`). V. → BTH0 needs only `UartSerialBusV2`.
- No `MmMapIoSpace*` import at all (V, IAT): no fixed MMIO; it reaches hardware only through the UART and the (absent) GPIO.
- `RadioGPIOControled` (→ ctx+0x2FC) is tested in the radio on/off handler (0x14002194C, 0x140021A6C): non-zero = toggle BT_EN.
  Set 0 (nabu's INF does the same, V/C). Radio off/on then goes over HCI only; BT_EN stays where UEFI left it.
- Firmware: names per ROM version (`msbtfw11.tlv`, `msnv11.bin`, `crbtfw*`, …); NVM board-id file first, "Can't find the board id's
  nvm file, Open the dafault .bin file" fallback (V, string); "Change nvm baud rate to registry setting" (V, string) → registry
  `BaudRate` decides the chip's UART speed.

## 3. ACPI (staged: `windows/acpi/netrani/BT_SNIPPET.asl`, not in any image)
Replaces the `_STA 0` UAR8/BTH0 stub in DSDT_UCSI.asl:
- **UAR8** `QCOM0A16`, `_UID 8`, `_STR "QUP_1_SE_5,4W,BT"`, `_CCA 0`, Memory32Fixed 0x0A94000/0x4000, Interrupt level-high **0x186**.
  No `_DEP` (lisa: PEP0), no GpioInt (needs GIO0).
- **BTH0** `QCOM0A6B` + `_SUB` "IDP07280" (= `\_SB.PSUB`, as the WLAN child enumerated with SUBSYS_IDP07280), `_DEP {UAR8}`,
  `_CRS` = `UartSerialBusV2 (115200, 8N1, 0xC0, FlowControlHardware, 32/32, "\\_SB.UAR8")` only. No GpioIo (BT_EN from UEFI).
  `_PRW/_S0W/_S4W` as lisa.
- The NVM extension INF (qcbtfmuart_ext7280) matches only MTP/QRD/CLS07280 → it does not bind to IDP07280. Harmless: its tags are
  Qualcomm placeholders ("invalid value for QC internal platforms").

## 4. Driver packages (staged: `windows/drivers/bt/build-bt.sh` → `/DATA/tank/ruan-win/bt/pkg/`)
| Package | Change | Signing |
|---|---|---|
| qcuart7280 | binary patch (§2), DriverVer 1.0.4056.4401 | ruantest (testsigning) |
| qcbtfmuart_hsp7280 | .sys unchanged (unsigned in lisa: WHQL catalog only, V) + embedded ruantest signature; INF: DriverVer .4401, `BaudRate` 115200, `RadioGPIOControled` 0, `DeepSleepPEPNotificationEnabled` 0, `RadioRtD2Enabled` 0, `SWInBandSleepEnabled` 0, `SSREnabled` 0, `BtLogEnabled` 1; ruan's msbtfw11.tlv + msnv11.bin (+ .b01 copy, as lisa) | ruantest catalog, .sys keeps Qualcomm's signature |
| qcbtaddvscregistry7280 | unchanged | WHQL catalog (Microsoft Windows Hardware Compatibility Publisher, V) |
Order on the tablet: `pnputil /add-driver` all three (no `/install` until the ACPI image is booted), then boot the BT ACPI image.

## 5. Prior art (agent survey 2026-12-05; sources in the survey list below)
| Port | BT on Windows | How |
|---|---|---|
| lisa (SM7325) | ✅ V/C | Silicium-ACPI: UAR8 QCOM0A16 "QUP_0_SE_7,4W,BT" 0x99C000 GSIV 0x280, BTH0 _DEP {PEP0,PMIC,UAR8}, UartSerialBusV2 115200 + GpioIo 85; qcpep loaded |
| a52sxq (SM7325) | ✅ C | same layout as lisa |
| Galaxy Z Fold3 (SM8350) | ✅ V | qcuart8350 + qcbtfmuart_hsp8350; **patched PEP** to clock the UART (stock BSP PEP bug-checks 0x14E); GpioIo = BT_EN; rails from UEFI; their own driver votes GCC for SE17 because the PEP never does |
| nabu (SM8150) | ✅ C | qcuart8150 + qcbtfmuart7180, `RadioGPIOControled` 0, no DeepSleepPEP key |
| Duo 1/2, Silicium 720G-888 devices | ✅ C | status tables; all with PEP0 |
| OnePlus Open (SM8550), aston, most SM8350-8475 Silicium ports | ❌ | status tables |
| garnet (SM7435, same SoC) | no Windows | Mu-Silicium NetraniPkg, ACPI commented out |
Sources: github.com/Project-Silicium/Silicium-ACPI (Platforms/Xiaomi/lisa, Samsung/a52sxq), Project-Silicium/Mu-Silicium Status.md,
AistopGit/windows_oem_xiaomi_lisa, agcarbajo/Port-Windows-11-Galaxy-Z-Fold3 (uefi/acpi/ssdt/SSDT-Q2QBTUR.asl,
drivers/src/q2q_stm_spi/driver/q2q_stm_spi.c 216-250), Project-Aloha/windows_oem_xiaomi_nabu, microsoft/Windows-driver-samples
bluetooth/serialhcibus, learn.microsoft.com "Transport bus driver for Bluetooth power control handling guidelines".

## 6. Staged plan (each step one device test by the main session; nothing flashed)

| Step | What | Pass sign | Rollback |
|---|---|---|---|
| **B1** UEFI HCI probe | **built**: `out/uefi-bt1.img` sha256 `0542f82e12407978f7a02cd5591c2bb6bb597c5a96271b70adf4a97ae70f9f0e` (2179072 B, log `out/bt1-build.log`, Success with -Werror; RuanTest.efi has the `bt:` strings). Run: `tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-bt1.img`, then `grep '^bt: ' logs/<newest>/log.txt`. Source = `windows/uefi/bt-probe.patch` on the uefi-ucsi RuanTest of 2026-12-05 02:42 (tree `/DATA/tank/ruan-win/uefi-bt`, `RUAN_BT_PROBE 1`, early exit like the E1/adspdump images): WifiWpssRun (rails + WL_EN + WPSS), wrap1 + s5 clocks via EFI_CLOCK (s5 = 7.3728 MHz), gpio14-17 func 1, **read-only gate** (SE5 proto must be 2 = UART, `IF_DISABLE_RO` bit0 must be 0; never writes 0x2008), FIFO UART 115200 8N1 + RTS/CTS, BT_EN 0→1, then VSC 0xFC00/0x19 (get version; retried at the other oversampling if silent) + HCI_Reset, then BT_EN low, log over USB, back to fastboot | `bt: SE5 fw_rev=…02xx proto=2 if_disable=…0`, `bt: ver N bytes: 04 …` (non-empty event), `bt: hci reset answered` | none needed (RAM-only, no Windows); full power-off after |
| B2 | clock survival into Windows: daily image + B1's clock/pin/BT_EN setup left on (`RUAN_BT_PROBE 2`, no HCI), then read GCC 0x128610 (CBCR, bit31 CLK_OFF) / vote 0x162008 and SE5 0x68 from Windows with the GPU session's read-only MMIO probe (ruanusbprobe-style) | CLK_OFF 0, fw_rev still 0x2xx | boot uefi-daily.img |
| B3 | packages staged (`pnputil /add-driver`, 3 pkgs) + boot `uefi-bt2.img` with BT_SNIPPET in the DSDT | UAR8 + BTH0 Started, child `QCA_SHB\UART_H4` + "Qualcomm(R) Bluetooth Radio" OK, `Get-PnpDevice -Class Bluetooth`, Settings shows the BT toggle | boot uefi-daily.img (no ACPI devices → drivers idle); `pnputil /delete-driver oemNN` |
| B4 | pair a BT mouse/keyboard | input works | as B3 |
| B5 (later) | > 460800 baud: UEFI sets s5 to 48 MHz and the patch allows index 4 → `BaudRate` 3000000 (needs the chip-side 3M VSC, which qcbtfmuart sends from the registry value) | A2DP headphones play | back to B3 settings |
| B6 (later) | GIO0 for BT_EN/SW_CTRL (radio off really cuts power) once touch moves off its raw TLMM window | radio toggle cycles BT_EN | — |

B1 prints `bt: reading SE5 …` / `bt: reading QUP1 wrapper version …` before each first read (a hang shows which), saves and
restores SE5's M/S IRQ enables (sets M_CMD_DONE and RX watermark/last like geni_se_select_fifo), dumps whatever arrives during the
BT_EN toggle (`bt: boot rx N bytes`) and still reads the reply if TX-done times out.
B1 log reading: `proto=2` and `if_disable` bit0 = 0 → gate passed (else `STOP:` line, nothing written to SE5). `ver … 04 0e …` or
`04 ff …` with non-zero bytes = the chip answers (soc id in the reply; Wi-Fi log saw soc_id 0x40140110). `tx stuck … cts=1` = the chip
never raised RTS (not powered / BT_EN / rails); `ver 0 bytes` at both oversamplings = clock or pin problem. If B1 hangs the tablet:
the bootloader mark sends the next reset to fastboot; note the last `bt:` line on screen.

## 7. Risks (honest)
1. **SE5 may be GSI-only like SE3** (IF_DISABLE=1). Then qcuart's FIFO mode cannot work, the 0x2008 switch faults, and BT needs
   GPI DMA (which hung the bus for touch) or a bit-banged UART (too slow for 115200? I) → B1 tells, read-only, before any write.
2. **QUP clocks may be gated at ExitBootServices** by ClockDxe → qcuart's first SE read hangs the bus (reset). B2 checks before B3.
3. **No PEP anywhere in this stack is unproven** (nobody did it, §5). PoFx without a PEP plugin: component activation should complete
   at once (I); qcuart's D-state paths are not traced. If qcuart idles the SE with no PEP, nothing gates the clock (fine).
4. qcbtfmuart's `UART_TO_*`/IBS timings assume 3.2 Mbaud; at 115200 the 190 KB rampatch takes ~17 s per boot (I).
   If it times out: raise `UART_TO_WRITE`, or go to B5.
5. BT_EN high from UEFI to Windows start (~30-60 s) with the chip idle in ROM: harmless on Android-class boards (I). Radio off in
   Settings does not cut power (no GPIO).
6. Firmware/NVM: ruan's 1.1.1 tlv vs lisa's 1.1.0: same chip/ROM 0x11 family (V names). Linux prefers the signed `.mbn` for WCN6750;
   qcbtfmuart only loads `.tlv` — lisa proves the tlv path on the same chip (C).
7. Rails come from the Wi-Fi path (`WifiWpssRun`); a BT-only boot without it would time out at B1 (log shows `sw_ctrl`/no answer).
8. WLAN/BT coexistence: `WlanCoexEnabled` 0 as lisa; 2.4 GHz throughput may suffer (I).

## 8. Files
- this file; `windows/acpi/netrani/BT_SNIPPET.asl` (compiles into a DSDT_UCSI copy: 0 errors, same 2 warnings as the base);
  `windows/drivers/bt/` (build-bt.sh, patch-qcuart.py, *.inf.patch); `windows/uefi/bt-probe.patch` (BtProbe.c/.h + RuanTest hooks);
  packages `/DATA/tank/ruan-win/bt/pkg/` (built 2026-12-05, catalogs verify against ruantest.crt; SHA256SUMS inside);
  UEFI tree `/DATA/tank/ruan-win/uefi-bt` (copy of uefi-ucsi, now `RUAN_BT_PROBE 1`; set 2 for B2 = daily flow + BtProbe(KeepOn)
  after WifiWpssRun, then rebuild with `. /DATA/tank/ruan-win/uefi-ruan/.venv/bin/activate && python3 build_uefi.py -d ruan`).
- RE scratch (not kept): `/tmp/btre` (xref/iat helpers over the lisa binaries).

## 9. Device results 2026-12-09 (Claude)
- **B1 PASS** (`out/uefi-bt1.img`, log `logs/20261209-224613/`): SE5 fw_rev 0x206 proto 2 (UART), FIFO 115200 at 16x (div 4,
  7.3728 MHz), BT_EN 0→1, `sw_ctrl`=1. VSC get-version answered (21 B `04 0E 12 01 00 FC 00 19 …`), **HCI_Reset answered**
  (`04 0E 04 01 03 0C 00`). The chip, rails, clocks, pins and qcuart's divider numbers are all right.
- **B2 = already in the daily image**: uefi-mpss tree has `RUAN_BT_PROBE 2` (BtProbe(TRUE) after WifiWpssRun), and DSDT_MPSS already
  has UAR8 + BTH0 enabled. The 3 packages are installed on the tablet (qcuart oem?, qcbtfmuart .4402 = oem75, addvsc).
- **Windows state, read with `drivers/ruanbtprobe` (new read-only KMDF probe, Root\RuanBtProbe, log in its Parameters\Log)**:
  GCC vote has wrap1 2x/core/m_ahb/s_ahb/s5; SE5 CBCR clk_off 0; gpio14-17 func 1 (CTS low = chip ready); BT_EN gpio35 out 1;
  SW_CTRL 1; SE5 fw 0x206, m/s_clk 0x41 (div 4). Hardware is fully up in Windows.
- Symptom: UAR8 (qcuart) Started; BTH0 (qcbtfmuart) **Code 10, 0xC0000001**.
- qcbtfmuart log = `C:\Windows\ServiceState\QcBluetooth\Data\btlog.log` (BtLogEnabled=1 in the class key Parameters; copy in
  `logs/bt-btlog-20261209.txt`): all INF values read OK (115200, no GPIO), then
  `FdoOpenDevice: \Device\RESOURCE_HUB\…01 … Failed to open FDO I/O target, error:C0000001`.
  Note: the class key `{e0cbf06c…}\0000\Parameters` had lost the INF's BTUART.AddReg values (only 3 hand-set values left);
  they were re-applied from the INF (btdbg-pre.ps1 generator) — check after any reinstall.
- qcuart WPP (control GUID `ce22e47e-2675-49c8-9d20-790bdaca429b`, logman + SDK arm64 tracefmt, message numbers only;
  `drivers/ruanbtprobe/qcuart-wpp.ps1`, `logs/bt-qcuart-wpp-20261209.txt`): create msg 140 → descriptor parser 0x140011748
  msgs 17..34 → **msg 35 = header check failed** → create returns C0000001.
- **Root cause [V by RE]:** the parser (0x140011a8c..) requires the UART connection descriptor RevisionID = **1** (also 0x8E,
  ResSrcIdx 0, type 3, TS revision 1, TS length 10). Our BTH0 used `UartSerialBusV2` → RevisionID **2**
  (bytes `8E 1D 00 02 00 03 …`).
- **Fix (built, NOT yet device-tested):** `acpi/mpss/DSDT_MPSS.dsl` BTH0 → `UartSerialBus` (V1); new AML differs from the old in
  exactly 2 bytes (checksum, RevisionID 02→01). Image `out/uefi-mpss5.img` (sha256 123c13c7…953f) = mpss4 tree + this DSDT only
  (FVMAIN checked: new descriptor present, old absent).
- Test (next): RAM-boot `uefi-mpss5.img`, `Get-PnpDevice` → BTH0 OK + child `QCA_SHB\UART_H4` + "Bluetooth" in Settings. Two RAM
  boots tonight (one mpss4, one mpss5) fell back to Android with boot reason "bootloader" (known flaky pattern); retry if so.
- **23:30 device result (uefi-mpss5, RAM boot):** BTH0 "Qualcomm(R) Bluetooth UART Transport Driver" **Status OK** (was Code 10);
  UAR8 OK. [V] The RevisionID fix works. Not yet seen: child `QCA_SHB\UART_H4` / "Bluetooth Radio" (not in the Class=Bluetooth
  list at first check) → next: read btlog.log (firmware download / HCI init) and `Get-PnpDevice -PresentOnly | ? InstanceId -match QCA_SHB`.
- **2026-12-10 00:20 — Bluetooth radio WORKS [V, 2 fresh boots]:** with `SWInBandSleepEnabled = 1` (lisa's original value; our INF
  patch had set 0) qcbtfmuart runs `FdoDevD0Entry_SwInband` → `FdoInitFirmwareAndPdo(CB)` → rampatch + NVM download → "Soc init
  successful" → `FdoCreateOneChildDevice QCA_SHB\UART_H4`. Device Manager: "Qualcomm(R) Bluetooth Radio Driver" OK, Microsoft
  Bluetooth Enumerator / LE Enumerator / RFCOMM / PAN OK, bthserv Running.
  RE chain (qcbtfmuart .4402): FdoDevD0Entry 0x14001ed10 takes the SwInband branch only if `[0x14007b5f4] != 0 && byte
  [0x14007b21b] == 1`; FdoInitFirmwareAndPdo (0x14001e2f0) has a single caller, FdoDevD0Entry_SwInband (0x14001e4d8). Without
  SwInband, the child is created only by DeepSleepNotifCallBack (PEP), the IOCTL path or ResetFirmware.
  Set today only in the registry (class key `{e0cbf06c…}\0000\Parameters\SWInBandSleepEnabled = 1`). **TODO:** drop the
  SWInBandSleepEnabled line from `drivers/bt/qcbtfmuart_hsp7280.inf.patch` and rebuild the package (build-bt.sh) so a reinstall
  keeps it. A disable/enable of BTH0 on an already-patched chip fails (UART write timeout C00000B5); only a fresh boot (UEFI BT_EN
  reset) works — don't restart the BT devices by hand.
- Risk seen: BugCheck 0xA0 (INTERNAL_POWER_ERROR, P2 0xF0) at 22:51 tablet time while BT devices were being disabled/enabled.
- Next: Settings → Bluetooth toggle + pair a device (B4); uefi-mpss5 as the new daily image.
- **2026-12-10 01:00 — B4 PASS (pair + data) [V]** against the PC's TP-Link UB500 (BlueZ, `tools/bt/pc-yes-agent.py`):
  - `tools/bt/bt-scan.ps1` (WinRT): adapter `00:03:0B:50:C6:CC` (classic+LE, central), Bluetooth radio On; inquiry found the PC +
    another classic device; LE scan found 9 advertisers.
  - `tools/bt/btpair` (C# WinRT, custom pairing that accepts): **must run in the interactive session** (ssh/session 0 →
    AccessDenied); task XML `btpair/btpair-task.xml` (Users SID, on demand). Result `pair: Paired` (SSP numeric comparison);
    BlueZ: Paired yes, Bonded yes, Connected yes.
  - `l2ping` PC→tablet: 10/10 and 20/20 (600 B), 0 % loss, RTT 20-40 ms (0 B) / 75-95 ms (600 B) = 115200-baud UART bound [I].
  - BD address 00:03:0B:50:C6:CC looks like a default from the NVM/RandomBTAddr, not ruan's real address [I]; Android's bdaddr
    (persist) should be programmed later (qcbtfmuart BD address registry value / NVM tag 2).
  - Next: B5 (3 Mbaud: UEFI s5 clock 48 MHz + qcuart patch index 4 + BaudRate 3000000) for audio; INF patch SWInBandSleepEnabled 1.
