<h1 align="center">Windows 11 on Arm for the Redmi Pad Pro 5G</h1>

<p align="center">
  Native Windows 11 (ARM64) on the Xiaomi Redmi Pad Pro 5G, codename <b>ruan</b>.<br>
  Snapdragon 7s Gen 2 (SM7435, "Netrani"), Adreno 710 GPU, 8 GB RAM.
</p>

<p align="center">
  <img alt="Windows 11 Pro 24H2" src="https://img.shields.io/badge/Windows%2011-24H2%20build%2026100-0078D4?logo=windows11&logoColor=white">
  <img alt="ARM64" src="https://img.shields.io/badge/arch-ARM64-555">
  <img alt="Snapdragon 7s Gen 2" src="https://img.shields.io/badge/SoC-Snapdragon%207s%20Gen%202-CC0000?logo=qualcomm&logoColor=white">
  <img alt="Status" src="https://img.shields.io/badge/status-in%20development-orange">
  <img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-green">
</p>

<p align="center">
  <img src="docs/screenshots/desktop.png" alt="Windows 11 desktop running natively on the Redmi Pad Pro 5G" width="900">
</p>

All screenshots on this page were taken on the tablet itself, running Windows from its own UFS storage.

---

## Highlights

- **First Windows boot on SM7435.** Windows 11 Pro (build 26100) runs from the tablet's internal UFS, with all 8 CPU cores.
- **Own drivers for the hardware Windows doesn't know:**
  - touch (Novatek NT36532), backlight (dual SY7758), buttons and power key, battery.
- **Qualcomm firmware brought up from Windows:**
  - Wi-Fi 6E (WCN6750), audio DSP, USB-C power delivery with powered docks;
  - the 5G modem processor, which now boots and talks to Windows.
- **Own GPU driver for the Adreno 710.** It is a WDDM driver: Vulkan 1.4 (Mesa Turnip) and OpenGL 4.6 (Mesa Zink) pass their tests, and Direct3D 11 is in progress.
- **Nothing is flashed to boot it.** The UEFI is started with `fastboot boot`, so Android keeps working on the same device.

## Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/taskmgr-cpu.png" alt="Task Manager: Snapdragon 7s Gen 2, 8 cores"><br><sub><b>CPU</b>: Snapdragon 7s Gen 2, 8 cores at 2.40 GHz</sub></td>
    <td width="50%"><img src="docs/screenshots/taskmgr-memory.png" alt="Task Manager: 8 GB memory"><br><sub><b>Memory</b>: 8 GB, 3418 MHz, described by our SMBIOS tables</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/taskmgr-wifi.png" alt="Task Manager: Wi-Fi WCN6750"><br><sub><b>Wi-Fi</b>: Qualcomm WCN6750 Wi-Fi 6E, connected</sub></td>
    <td><img src="docs/screenshots/taskmgr-disk.png" alt="Task Manager: UFS disk"><br><sub><b>Storage</b>: internal UFS through Microsoft's inbox <code>storufs</code> driver</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/system-information.png" alt="System Information"><br><sub><b>System Information</b>: Xiaomi Redmi Pad Pro 5G, UEFI firmware from Project Silicium</sub></td>
    <td><img src="docs/screenshots/device-manager.png" alt="Device Manager"><br><sub><b>Device Manager</b>: batteries, HID touch and buttons, network, USB-C connector manager</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/network-connections.png" alt="Network Connections: Cellular and Wi-Fi"><br><sub><b>Network Connections</b>: Wi-Fi online; the X53 5G modem appears as a <i>Cellular</i> adapter</sub></td>
    <td><img src="docs/screenshots/quick-settings.png" alt="Quick settings"><br><sub><b>Quick settings</b>: Wi-Fi, cellular (no service yet), battery level</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/network-sharing.png" alt="Network and Sharing Center"><br><sub><b>Network and Sharing Center</b>: internet over Wi-Fi</sub></td>
    <td><img src="docs/screenshots/ruan-fixes-app.png" alt="Ruan Fixes app"><br><sub><b>Ruan Fixes</b>: companion app for brightness, rotation, keys, USB/boot and driver status</sub></td>
  </tr>
</table>

## Hardware support

| Component | Status | Notes |
|---|:---:|---|
| Boot (UEFI, ACPI, 8 cores) | ✅ | Mu-Silicium + own `ruanPkg`, own ACPI tables for SM7435 |
| Internal storage (UFS) | ✅ | Microsoft inbox driver |
| Display | ✅ | UEFI framebuffer; own display + render driver in testing |
| Touch | ✅ | Own KMDF driver for the NT36532 |
| Brightness | ✅ | Both SY7758 backlight chips, Win+Ctrl+Up/Down keys |
| Power key, volume keys | ✅ | Power key turns the screen off and locks, like Android |
| Battery | ✅ | Level (estimated) and charging state |
| Wi-Fi 6E | ✅ | Qualcomm WCN6750 driver chain on our ACPI |
| USB-C, powered docks | ✅ | Charging + USB devices at the same time (USB 2.0 port) |
| GPU acceleration | 🚧 | Own WDDM driver: Vulkan 1.4 + OpenGL 4.6 pass tests; D3D11 / desktop composition next |
| Cellular (5G/4G) | 🚧 | Modem boots, SIM detected, QMI works; radio not yet online |
| Bluetooth | 🚧 | Controller answers; firmware download step still fails |
| Audio | ❌ | Not started |
| Cameras | ❌ | Not started |
| Sleep / modern standby | ❌ | Not started |
| Video out | ❌ | USB-C is USB 2.0 only (no DisplayPort alt mode); DisplayLink would be the only option |

✅ works · 🚧 in progress · ❌ not yet

## How it boots

```
power on ─► Qualcomm XBL ─► fastboot (stock ABL)
                               │  fastboot boot uefi.img      (from a PC, nothing is written)
                               ▼
                     Mu-Silicium UEFI + ruanPkg
                     own ACPI tables, SMBIOS, firmware preload
                               │
                               ▼
                     Windows Boot Manager on the UFS ESP
                               │
                               ▼
                     Windows 11 ARM64 + drivers in this repo
```

The UEFI image sets the PMIC reboot reason to *bootloader*, so every Windows restart returns to fastboot.

## Repository layout

| Path | Contents |
|---|---|
| `acpi/` | ACPI tables for SM7435 (DSDT parts for each subsystem) |
| `uefi/` | `ruanPkg` changes and patches for Mu-Silicium |
| `drivers/` | Windows drivers: touch, backlight, buttons, battery, GPU (`ruanwddm`, `ruangpu`), modem bus (`ruanipab`), Mesa build glue |
| `app/RuanControl/` | the Ruan Fixes companion app |
| `tools/` | PC-side tools: image building, test cycles, modem and QMI probes |
| `research/` | notes on each subsystem: GPU, modem, Bluetooth, Wi-Fi, docks |
| `STATE.md`, `GPU-STATE.md`, `MODEM-STATE.md` | detailed progress logs with evidence |

## Status and limitations

This is a development project, not an installer:
- The drivers are **test-signed**, so Windows runs in Test Mode.
- Getting Windows onto the tablet changes the UFS partition table. A mistake can leave the tablet stuck in Qualcomm's emergency download mode (EDL), and there is no public signed firehose loader for SM7435 to recover it.
- Back up every partition table first (`tools/ruan-backup.py` is read-only). Never write the modem storage partitions (`modemst1/2`, `fsg`, `fsc`) without a backup: they hold the device's IMEI and radio calibration.

- The test install (`install/unattend*.xml`) creates a local admin account **`ruan` with password `ruan`** and enables
  OpenSSH for remote debugging. **Change that password** (or remove OpenSSH) before connecting the tablet to any network
  you don't control.
- The modem tools in `tools/modem/` can load configuration into the modem and let it write its storage. Read
  `handover-2026-12-08-modem/HANDOVER.md` first.

**Not included:** Qualcomm, Xiaomi and Microsoft drivers, firmware and Windows media. They are not redistributable;
extract them from your own device or the vendor's packages, and use Microsoft's own ARM64 Windows media.
Nothing here is supported or endorsed by Xiaomi, Qualcomm or Microsoft.

## License

The code written for this project is released under the [MIT License](LICENSE). Third-party components keep their own
licenses: see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Credits

- [Project Silicium / Mu-Silicium](https://github.com/Project-Silicium): UEFI, ACPI templates, KernelErrataPatcher
- [Project Aloha](https://github.com/Project-Aloha): 24H2 GPT errata
- [UniXNU](https://github.com/UniXNU) / vildangil: PMIC reboot-to-fastboot code
- [Mesa](https://mesa3d.org): Turnip, Zink, freedreno
- [libqmi](https://gitlab.freedesktop.org/mobile-broadband/libqmi) and the Linux kernel Qualcomm drivers: protocol references
- wimlib, ntfs-3g, gptfdisk
