# Audio on Windows for ruan (SM7435 parrot): hardware, prior art and a staged plan (2026-12-04)

Research and static RE only: no tablet use, no build, no commit. Tags: **V** = read here (file:line, binary, URL); **C** = third-party claim; **I** = inference.
DT source: `/root/unixnu-work.old/vg/UniXNU-Redmi-Pad-Pro-5G/hardware/private/ruan-live.dts` (live DT from the tablet; called `live` below).
ADSP firmware: b40 `NON-HLOS.bin` (`work/release/OneUI8.5-ruan-v2.5-b40-20261110/images/`), `/image/adsp.b00-b42` copied read-only to a temp dir for `strings`.

## 0. Verdict
- **Speakers, headphones and mic all go through the ADSP.** The Android ADSP image is AudioReach (GPR/APM/SPF), with its own `audio_pd`.
  Qualcomm's Windows audio stack (lisa pack) needs an **Elite** Windows ADSP image (`ADSP.HT.5.5…LAHAINA`); ruan's ADSP is AudioReach
  (`ADSP.HT.5.7…WAIPIO`) and no Windows image exists for parrot (§2, V/I). **Nothing from the Qualcomm audio stack is reusable**; internal audio
  is our own code (AudioReach client, or a DSP-less LPASS path). Months, not weeks (I).
- **The quickest working sound is a USB-C audio dongle or a USB headset** on the in-box `usbaudio2.sys`. It needs only USB host, which already
  works. It touches neither the ADSP nor the codec. This is stage 0 and it can be tested today.
- **The ADSP is shared with battery/charging (charger_pd) and sensors (sensor_pd).** Bring it up once, for all three (adsp-route.md A1/A2).
  Audio comes after battery, on top of the same GLINK/QRTR link.

## 1. ruan's audio hardware (live DT + firmware)
| Part | What | Evidence |
|---|---|---|
| Audio DSP | ADSP (LPASS Q6), PAS 1, `qcom,parrot-adsp-pas`, reg 0x03000000, GLINK edge `lpass`, remote pid 2 | live:7626-7660 (V) |
| DSP framework | **AudioReach**: `qcom,gpr` → `qcom,spf_core` + `qcom,audio-pkt` on the ADSP GLINK edge; `qcom,spf-core-platform`, `qcom,audio-pkt-core-platform` | live:7674-7684, 21604, 22018 (V) |
| ADSP image | `QC_IMAGE_VERSION_STRING=ADSP.HT.5.7-01268-WAIPIO-1.61253.2`; PDs `msm/adsp/root_pd`, `audio_pd`, `charger_pd`, `sensor_pd`; service `avs/audio`; strings `gpr_qsocket.c`, `GPR INIT START`, `apm_` 16x, `spf_` 11x, `amdb` 8x, `q6asm` 0x | NON-HLOS adsp.b00-b42 strings (V) |
| PD registry | `adspua.jsn`: domain adsp/`audio_pd`, qmi instance 74, services `tms/servreg` + `avs/audio` | NON-HLOS /image (V) |
| Image variant | adsp vs adsp2 (chip id 0x24F rule in UEFI, fuse rule in Android) | adsp-route.md §2 (V) |
| Codec, digital | LPASS digital codec `qcom,lpass-cdc`: va-macro 0x033F0000, tx-macro 0x03220000, rx-macro 0x03200000, wsa-macro 0x03240000 (wsa/wsa2 macros and their WSA883x slaves disabled); LPI pinctrl 0x03440000 | live:24626-24860, 22036 (V) |
| Codec, analog (headset) | **WCD937x** (`qcom,wcd937x-codec` "okay"; wcd938x "disabled"), on SoundWire masters rx_swr (rx-macro) and tx/va_swr | live:24682-24738, 24888, 24918 (V) |
| Speakers | **4 smart amps on I2C**, two possible vendors (both nodes "ok", the driver probes what is fitted, I): SIA81x9 (`si,sia81xx`, type `sia81x9`, I2C 0x28/0x29 on `i2c@980000` (R) and `i2c@a80000` (L), reset GPIOs 0x6a/0x67/…) or FourSemi `foursemi,fs16xx` @0x34/0x35 on the same buses (reset GPIO 0x59/0x58). Card: `si,sia81xx-aux-devs-prefix` SpkrLeft_One/Two, SpkrRight_One/Two, `qcom,wsa-max-devs 0` | live:15296-15345, 15774-15850, 26820-26860, 24937-24939 (V) |
| Speaker data path | MI2S/TDM from LPASS (`qcom,mi2s-audio-intf 1`, `msm-mi2s-master` all 1, `tdm-max-slots 8`); which MI2S/TDM port is not in the DT (machine driver) | live:24932-24957 (V); port = I |
| Mics | `qcom,audio-routing` lists AMIC1-3 (WCD937x) and TX DMIC0-3 (digital mics on va/tx macro, `cdc-dmic01/23/45-gpios`) | live:24953 (V); which ones are fitted = I |
| Headset jack / USB-C | `fsa4480@42` (`qcom,fsa4480-i2c`) on an I2C bus whose node is "disabled" (live:15419-15430); card has `fsa4480-i2c-handle`, but `qcom,msm-mbhc-usbc-audio-supported = 0` and MBHC gnd/hphl switch 1 | live:15427, 24925, 24945-24952 (V) |
| USB audio offload | `qcom,usb-audio-qmi-dev` (ADSP USB offload, stream id 0x0f); not needed on Windows (in-box USB audio runs on the host controller) | live:827-831 (V) |
| DP audio | `qcom,msm-ext-disp` audio codec rx | live:21028-21034 (V) |
| Machine | `qcom,waipio-asoc-snd`, model `parrot-qrd-snd-card`, sku `parrot-qrd-sku1-snd-card`, nvmem `adsp_variant` | live:24930-24960 (V) |

Reading:
- **Headphones = 3.5 mm jack on the WCD937x.** The live DT has MBHC with mechanical switches (`msm-mbhc-gnd-swh 1`, `msm-mbhc-hphl-swh 1`)
  and `msm-mbhc-usbc-audio-supported 0` (live:24950-24952, V): that is a physical jack, not USB-C analog audio. Redmi Pad Pro lists a 3.5 mm
  jack in its specs (C). The fsa4480 node sits on a disabled bus (live:15419-15430, V), so USB-C analog headsets are unused (I).
- So the WCD937x is needed for **headphone output, headset mic and jack detection**, plus the built-in analog mics if they are AMICs.
- Speakers need no Qualcomm codec chip: LPASS MI2S/TDM -> SIA81x9/FS16xx. The amps need I2C init (vendor register tables, Android
  firmware/params in vendor, not located yet) plus an I2S clock from LPASS.
- USB-C digital audio (dongle with DAC) needs only the USB host controller.

## 2. Prior art (lisa, Galaxy A52s, SC7280/SM7325 WoA)
Downloads (untrusted, read only): `/DATA/tank/ruan-win/research-src/audio/lisa/` (13 INF/XML/JSON + `qcadsp7280.mbn` 20.8 MB) from
github.com/AistopGit/windows_oem_xiaomi_lisa. `/DATA/tank/ruan-win/adsp/lisa-pkgs` has only Audio/RPC + `qcsubsys_ext_adsp7280` (V).

**lisa's Qualcomm audio stack (V, INFs):**
- Packages: `qcadcm7280`, `qcauddev7280` (audio device + headset button), `qcslimbus7280` (+ SLM1.bin), `qcadsprpc(d)7280`, `qcaudminiport7280`
  (+ ProxyAPO.dll, AudioResourceConstraints_7280.xml), `qcauddev_ext7280`, `qcacsp_idp7280` (8 `.acdb`), QCListenSM, `TFA987x_amp`
  (`ACPI\GTFA9874/9873/9872`, KMDF "WoA msmnile", binary only), `qcsubsys_ext_adsp7280` + 35 ADSP shared objects + `qcadsp7280.mbn`.
  No WCD/SoundWire/WSA codec package.
- Enumeration: only the ADSP node is in ACPI (`QCOM0A1B`, SUBSYS_IDP07280). The ADSP driver creates children from the registry
  (`Desktop\0` QCOM0A0F SLM1, `Desktop\1` QCOM0A22 ADCM) → `ADCM\QCOM0A23` (AUDD) → `AUDD\QCOM0A29` (miniport) + `AUDD\QCOM0A34` (headset button).
- Registry: `ImagePath %13%\qcadsp7280.mbn`; qcpdsr `PDToSubsysDeviceMapping\audio` → `\Device\SUBSYS_ADSP`; `adspua.jsn` = audio_pd,
  instance 74, avs/audio (same as ruan's); AUDD `ExternalSpeakerCodec 0`, `ExternalHeadsetCodec 0`, `IsMBHCReq 1`, `SwrSleep 1`,
  `AnalogUSBAudioSupport 0`, `Bustype 2`.
- lisa has no DSDT in the repo and no status table: whether its audio works is unknown (V).

**The firmware split (the deciding fact):**
| | Windows `qcadsp7280.mbn` (lisa pack) | ruan Android `adsp` (b40 NON-HLOS) |
|---|---|---|
| Version | `ADSP.HT.5.5-00832.1-LAHAINA-1`, `kodiak.adsp.prodQ` (V) | `ADSP.HT.5.7-01268-WAIPIO-1.61253.2` (V) |
| Framework | **Elite**: `elite` 61x, `AFE` 398x, `gpr_` 0, `apm_` 0 (V) | **AudioReach**: `gpr_` 19x, `apm_` 16x, `spf_` 11x, `elite` 2x (V) |
- qcaudminiport/qcauddev speak Elite services (AFE/ASM/ADM); ruan's ADSP speaks GPR/APM/SPF. **The Qualcomm Windows audio stack cannot drive
  ruan's ADSP (I, strong).** No Windows ADSP image exists for parrot, and a kodiak image will not authenticate on parrot (I).
- Galaxy A52s (kodiak): "Audio: Requires WP ADSP for Audio subsystem to work. Workaround hasn't been found yet ❌", sensors ✅
  (V, github.com/woa-a52s/windows_silicon_qcom_kodiak). "WP ADSP" = the Windows-variant ADSP image with the audio PD config qcaudminiport expects (I).
  Even with Elite on both sides (Android kodiak is Elite too) it did not work there; with AudioReach on ruan, reuse is out.

**Other ports:** Pad 5 nabu (SM8150) audio OK (ecosystem.md, erdilS status, V there); Lumia 950 (MSM8994) speaker under WoA (C, windowslatest
2018). No kodiak or parrot port with working internal audio found. Smart-amp prior art on Windows: only lisa's TFA987x (binary). Nothing for
sia81xx/fs16xx. Templates: Microsoft SysVAD (WaveRT miniport sample). CoolStar's Chromebook audio drivers: not open (C).
**Not checked:** 7280_CLS BOM, aarch64-laptops SC7280/X13s DSDT audio nodes, Silicium status tables, Surface Duo.

## 3. ADSP bring-up under Windows for audio
Facts already settled (adsp.md, adsp-route.md, wifi-port.md; V there):
- PAS 1, carveout 0x9A200000/0x2900000 (UEFI relocates from link 0x87300000), firmware `\image\adsp` or `\image\adsp2` from `modem_a`,
  one image (no adsp_dtb on parrot). SMP2P in 443 / out 429, IPCC client 3, GLINK `lpass` items 478/479/480.
- UEFI does **not** start the ADSP today (dump 2026-12-03: "Chg Fw Load not required boot to HLOS"; no 443/480). TZ fn 0x0200021A unsupported.
- Staged and **never booted**: `out/uefi-adspboot*.img` (A1, PILDxe ProcessPilImage FULL_ADSP/FULL_ADSP2 from modem_a, 12 s slave-kernel watch)
  and `out/uefi-adspwin.img` (A2, same then Windows). Code: `windows/uefi/RuanTest/WifiWpss.c:1260-1300` (`SubsysBoot`, `mAdsp`, `mAdsp2`,
  `AdspBootRun`). This is exactly the WifiWpssRun pattern that made Wi-Fi work, generalised (V).
- Those images were built from the pre-Wi-Fi tree. The working Wi-Fi tree is `uefi-wpss` (pclink + WifiSmmuBypass). **Rebuild A1/A2 on the
  uefi-wpss tree** so one image starts both WPSS and ADSP (I: two `SubsysBoot` calls, ADSP first).

Which qcsubsys settings apply (by analogy with WPSS, V for WPSS, I for ADSP):
| Setting | WPSS (working) | ADSP |
|---|---|---|
| Who loads | UEFI (WifiWpssRun) | UEFI (AdspBootRun) |
| qcsubsys loaded detection | patched qcsubsys; TZ query unsupported → SMP2P slave-kernel | same; `qcsubsys_ext_adsp7280.inf`: `UefiLoadedSubsysDetectionStatus 0`, `SubsysUefiLoadedImageAction 1` (keep running), ImagePath only as a dummy |
| Restart | `WPSSRestartEnabled 0` + `RPE_RestartingClientList` empty (fixed the 60-90 s reset) | **qcsubsys `Parameters\ADSPRestartEnabled` 1 -> 0** (V: lisa qcsubsys INF has ADSP/AMSS/Cdsp/WPSSRestartEnabled = 1) **+ `ADSP\RPE_RestartingClientList` (lisa = GUID_ADSP_DEVINTERFACE_GLINK, V `qcsubsys_ext_adsp7280.inf`) -> empty.** Mandatory: an ADSP restart would also cut charging and needs a cold boot (topaz, adsp.md) |
| SMMU | `WifiSmmuBypass()` streams 0x1C00/0x1C01 | `remoteproc-adsp` has no iommus (V). Audio buffers: `msm-audio-ion` `iommus = <&apps_smmu 0x1801 0x0>`, `qcom,smmu-sid-mask 0xf` (live:22024-22026, V) -> bypass SID 0x1801 (mask 0xF) the same way before stage 3 data flows (I) |
| PEP/power | no PEP; RPMh votes from UEFI survive EBS (wifi-pep.md) | same assumption; LPASS audio clocks are voted by the ADSP itself via `lpass_audio_hw_vote` (live:24925 clock) through the "hw vote" path: Windows side needs no clock driver if the ADSP votes (I) |

Risks:
- **Charging:** with the ADSP up, charger_pd owns Type-C/PD/charging (adsp-route.md §3). Every ADSP crash or restart stops charging. Keep
  restarts off; test on battery ≥ 60 %, charger attached.
- **Hard reset after EBS** (seen with WPSS until restarts were off): expect the same for the ADSP; apply the registry before the first boot
  with qcsubsys + ADSP device enabled.
- **Two loaders:** if the ACPI ADSP node is on and the ext INF still says "Windows loads", qcsubsys PAS-loads a second ADSP over the running one
  (adsp-route.md A3 note). ADSP node `_STA 0` until the ext INF edits are in.
- **SMMU faults** on the audio PD shared buffers once data flows (stage 3+).

## 4. Staged plan
Each stage: the smallest test that gives a yes/no. Tablet steps are user-run (cycle.sh / maint path, PC cable only → device-mode images).

### Stage 0: USB-C audio on the in-box driver (today, no ADSP)
- Files: none. In-box `usbaudio2.sys` (UAC2) / `usbaudio.sys` (UAC1).
- Needs: a host-mode image (OTG boost) with a dongle (DAC) or USB headset. **Not on the PC-cable-only setup** (host mode + powered PC port =
  boost into a powered port, STATE.md rule). Use the daily/host image with the dongle and a powered hub/dock as available.
- Test: Device Manager → Sound → "USB Audio Device"; `Get-PnpDevice -Class AudioEndpoint`; play a tone. Mic of a USB headset too.
- Prior art: in-box, works on any WoA port with working USB host (C, see §2).

### Stage 1: ADSP up and alive (UEFI), no audio driver
- UEFI: A1 (`uefi-adspboot.img`) first, as staged (adsp-route.md §5 run table). Pass = `ProcessPilImage(FULL_ADSP*) = Success`, 443
  slave-kernel bit1, FIFO 480 non-zero.
- Then A2 on the uefi-wpss tree (ADSP + WPSS + Windows). Pass = Windows boots and stays up > 5 min; Wi-Fi still works; RuanBattStatus
  shows the charger state (ChargerPD alive).
- Registry first (maint/hiveset.py): ADSP restart off + ADSP RPE list empty (§3 table), even before any ADSP driver loads.

### Stage 2: GLINK lpass + QRTR visible in Windows
- Drivers: the Wi-Fi set already installed (qcipcc patched, qcglink .4401, qcipcrouter, qcpdsr, qctftp) + `qcsubsys_ext_adsp7280` edited
  (§3) + ACPI ADSP node from `windows/acpi/netrani/ADSP_SNIPPET.asl` (`QCOM0A1B`, wdog GSIV 0x206) merged into DSDT_WIFI, `_STA 0x0F`.
- qcpdsr needs the PD registry: `adspua.jsn` (audio_pd), `adsps.jsn`, `adspr.jsn`, `battmgr.jsn` from NON-HLOS `/image`.
- Test signal: qcsubsys trace shows ADSP IMAGE_LOADED_IN_UEFI and RPE ready; QRTR lookup lists services on node 5 (ADSP); PDR shows
  `msm/adsp/audio_pd` up. Battery (adsp-route.md A3, pmic_glink) is the first real client on this link; do it first.

### Stage 3: talk AudioReach (no prior art; Qualcomm's Windows stack is Elite-only, §2)
- GPR runs over the GLINK channel `adsp_apps` on the lpass edge (`qcom,gpr { qcom,glink-channels = "adsp_apps" }` with children spf_core,
  audio-pkt, q6prm `qcom,audio_prm`, live:7666-7690, V). Audio buffers go through `qcom,msm-audio-ion` with `qcom,smmu-enabled` (live:22028, V). No Windows driver speaks GPR (§2), so this is **our own code**:
  - Port the Linux upstream AudioReach chain (sound/soc/qcom/qdsp6/audioreach.c, q6apm.c, q6prm.c, q6apm-lpass-dais.c, topology.c) into a
    KMDF component behind qcglink's channel API, or into our own ruanglink client (adsp.md §5) if qcglink's API is not usable.
  - Graph/topology: Linux uses an ASoC topology file per board (`*-tplg.bin` in linux-firmware for sm8250/sm8450/sc8280xp/x1e). None exists for
    parrot. The Android ACDB/AR graph (`vendor/etc/acdbdata`, `.acdb` + `workspaceFile.qwsp`) holds ruan's graphs: parse it, or write a minimal
    graph by hand (PCM in → MI2S/TDM out, WR shared mem EP → codec DMA RX).
  - First test: q6prm clock request (MI2S bit clock on) and APM `GET_SPF_STATE` = ready. Pure control-path, no sound.
- Upstream Linux support for SM7435 audio: none in mainline as of the DT used here (I, check `sound/soc/qcom/sc8280xp.c` style machine
  drivers; nearest relatives: SM8450/SM8550 AudioReach, SC7280 `qcom,sc7280-*`).

### Stage 4: speakers (SIA81x9 / FS16xx + MI2S)
- Kernel side: a WaveRT miniport (portcls) or an ACX (`AcxCx`) driver that hands PCM to the ADSP graph from stage 3 (shared-memory endpoint),
  plus an I2C client per amp (4x, on the two QUP buses 0x980000/0xa80000). There is no Windows GENI I2C driver in use: touch runs
  GPIO bit-bang over TLMM 0x0F100000 (touch-gpi.md:7-17, V). Amp init is a one-shot register script, so the same bit-bang (TLMM pins of the
  two SEs, not read yet) from UEFI or the audio driver is enough (I).
- Amp init: dump the Android vendor amp params (sia81xx/fs16xx `.bin`/`.fsm`, `vendor/firmware`) and the Linux driver sequence
  (Xiaomi kernel `sia81xx` / `fs16xx` sources) → static register script.
- Test: a 1 kHz tone on one amp, then 4 channels. No prior art for these amps under Windows (I).
- Alternative, untested (I): Linux SC7180/SC7280 Chromebooks drive LPASS MI2S from HLOS without the DSP (`lpass-cpu.c`, `lpass-sc7280.c`,
  HLOS DMA). If parrot's LPASS MI2S/clock blocks are reachable from HLOS without an XPU fault, speakers could skip AudioReach. Risk: the
  same kind of hard reset as the WPSS (secure-side fault); probe read-only from UEFI first. Do not build the plan on it.

### Stage 5: mics and headset (WCD937x over SoundWire)
- Needs a SoundWire master driver (LPASS swr-mstr at the rx/tx/va macros) + WCD937x codec init + MBHC (jack detect). Linux has all of it
  (`wcd937x.c`, `wcd937x-sdw.c`, `soundwire/qcom.c`). Windows: none (I). DMICs (if fitted) on the va/tx macro need only LPASS register setup +
  the ADSP graph (no SoundWire): **do DMICs first**, then headphones (rx_swr -> WCD937x HPHL/HPHR), then headset mic + MBHC.
- Test: record from DMIC0 via the stage-3 graph; tone on the 3.5 mm jack.

### Order and effort (I)
| Stage | Unlocks | Effort | Prior art |
|---|---|---|---|
| 0 | USB-C dongle/headset audio | hours | in-box |
| 1 | ADSP alive (also charging, sensors) | 1-2 boots | Wi-Fi pattern (ours) |
| 2 | ADSP services visible in Windows | days | Wi-Fi + battery A3 (ours) |
| 3 | AudioReach control path | weeks | Linux only |
| 4 | Speakers | weeks | none on Windows |
| 5 | Mics, USB-C analog headset | weeks | Linux only |

## Not checked
- Which MI2S/TDM port feeds the amps; amp firmware/param files in vendor; fitted mics (AMIC vs DMIC).
- ADSP SMMU stream ids for audio buffers; exact ext-INF value names for ADSP restart.
- Whether the fsa4480 bus is enabled in other DT overlays (dtbo).
