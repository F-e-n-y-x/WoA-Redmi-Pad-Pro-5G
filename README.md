<img src="docs/banner.png" alt="Windows 11 on the Redmi Pad Pro 5G. Runs from internal storage, with Wi-Fi. No sound or GPU desktop yet." width="100%">

# Windows 11 on the Redmi Pad Pro 5G

Windows 11 Pro for Arm, running directly on a Xiaomi tablet with a Snapdragon 7s Gen 2. It starts from internal storage and works by touch, with
Wi-Fi, battery level and USB docks. As far as we know, it is the first Windows start on this chip (SM7435).

Windows has no drivers for much of this tablet. Those written for it are here, along with the firmware tables that describe the hardware to Windows.

## Should you install it?

**Not yet, unless you develop drivers.** There is no installer, no sound, and the processor draws the desktop instead of the GPU. Above all, a mistake
in the partition table can leave the tablet in Qualcomm's emergency mode (EDL), and **there is no public tool to rescue this chip from it.**

If you want to help or learn, read on. The code is documented, and so are the dead ends.

## What works

State of 10 December 2026.

| | State | Details |
|---|---|---|
| **Starting up, all 8 cores** | Works | Own UEFI build and ACPI tables |
| **Internal storage** | Works | Microsoft's own driver |
| **Touch, brightness, buttons** | Works | Own drivers. The power key locks the screen, as on Android |
| **Battery** | Works | Charging state, and an estimated level |
| **Wi-Fi 6E** | Works | Qualcomm's driver on this project's tables |
| **USB-C docks** | Works | Charges and connects devices at once. USB 2 speed only |
| **Bluetooth** | Partly | Pairs and carries data. Needs one registry value set by hand; audio not tried |
| **5G and 4G** | Partly | The modem registers on a 5G network. **No mobile data, SMS or calls,** and it can crash within minutes |
| **GPU** | Partly | Own driver: Vulkan 1.4 and OpenGL 4.6 pass their tests. Direct3D 11 hangs, so the driver is off in daily use |
| **Restarting** | Partly | Hangs for about 10 minutes, then restarts. Cause found, fix not ready |
| **Sound, cameras, sleep** | No | Not started |
| **Video over USB-C** | No | The tablet has no wiring for it. A DisplayLink adapter would be the only way |

## Screenshots

<table>
<tr>
<td width="50%"><img src="docs/screenshots/taskmgr-cpu.png" alt="Task Manager showing a Snapdragon 7s Gen 2 with 8 cores"></td>
<td width="50%"><img src="docs/screenshots/taskmgr-wifi.png" alt="Task Manager showing Wi-Fi traffic"></td>
</tr>
<tr>
<td>All 8 cores of the Snapdragon 7s Gen 2</td>
<td>Wi-Fi 6E, connected</td>
</tr>
<tr>
<td><img src="docs/screenshots/device-manager.png" alt="Device Manager with batteries, touch, buttons, network and USB-C"></td>
<td><img src="docs/screenshots/ruan-fixes-app.png" alt="The Ruan Fixes companion app"></td>
</tr>
<tr>
<td>Device Manager: battery, touch, buttons, USB-C</td>
<td>Ruan Fixes, the companion app for brightness, rotation, keys and drivers</td>
</tr>
</table>

<details>
<summary>More screenshots: memory, storage, system information, network</summary>
<br>
<table>
<tr>
<td width="50%"><img src="docs/screenshots/taskmgr-memory.png" alt="Task Manager: 8 GB of memory"></td>
<td width="50%"><img src="docs/screenshots/taskmgr-disk.png" alt="Task Manager: internal UFS storage"></td>
</tr>
<tr>
<td>Memory</td>
<td>Internal storage</td>
</tr>
<tr>
<td><img src="docs/screenshots/system-information.png" alt="System Information: Xiaomi Redmi Pad Pro 5G"></td>
<td><img src="docs/screenshots/quick-settings.png" alt="Quick settings"></td>
</tr>
<tr>
<td>System Information</td>
<td>Quick settings</td>
</tr>
<tr>
<td><img src="docs/screenshots/network-connections.png" alt="Network Connections with Cellular and Wi-Fi"></td>
<td><img src="docs/screenshots/network-sharing.png" alt="Network and Sharing Center, online over Wi-Fi"></td>
</tr>
<tr>
<td>The 5G modem shows up as a Cellular adapter</td>
<td>Online over Wi-Fi</td>
</tr>
</table>
</details>

Every picture on this page was taken on the tablet, running Windows from its own storage.

## How it starts

A PC sends the UEFI firmware to the tablet, which runs it from memory. It is never written to the tablet, so a normal power-on still goes to Android.

```mermaid
flowchart LR
    A["fastboot boot<br/>from a PC"] --> B["UEFI firmware<br/>in memory"]
    B --> C["ACPI tables<br/>describe the tablet"]
    C --> D["Windows Boot Manager<br/>on internal storage"]
    D --> E["Windows 11<br/>with these drivers"]
```

The firmware also wakes the Wi-Fi, sound and modem processors before Windows starts. Every Windows restart lands in fastboot, ready for the next try.

## Before you touch anything

> [!CAUTION]
> - **Back up every partition table first.** `tools/ruan-backup.py` only reads.
> - **Never write to `modemst1`, `modemst2`, `fsg` or `fsc` without a backup.** They hold your IMEI and radio calibration, which nobody can recreate.
> - **The modem tools can change the modem's own storage.** Read the [modem handover](handover-2026-12-08-modem/HANDOVER.md) before using `tools/modem/`.

> [!WARNING]
> The unattended setup files in `install/` create an administrator called `ruan` with the password `ruan`, and turn on SSH.
> **Change the password before the tablet joins a network you don't control.**

The drivers are test-signed, so Windows runs in Test Mode.

## Find your way around

| Path | What you'll find |
|---|---|
| [`BOOT-IMAGE.md`](BOOT-IMAGE.md) | **Start here.** The one firmware image all work is based on, and how to build it |
| `drivers/` | Touch, backlight, buttons, battery, GPU and modem drivers |
| `acpi/`, `uefi/` | Tables that describe the hardware, and changes to the Mu-Silicium firmware |
| `app/RuanControl/` | The Ruan Fixes companion app |
| `tools/` | Build, test and backup tools for the PC |
| [`research/`](research/) | One file per topic, including what did not work |
| [`STATE.md`](STATE.md), [`GPU-STATE.md`](GPU-STATE.md), [`MODEM-STATE.md`](MODEM-STATE.md) | Working diaries. Long, with evidence for each step |

**Where help matters most:**
1. **Direct3D 11.** The GPU hangs on the first triangle. Fixing that opens the way to a GPU-drawn desktop. Start at the end of `GPU-STATE.md`.
2. **The restart hang.** One Qualcomm driver waits forever. See [restart-hang.md](research/restart-hang.md).
3. **Mobile data.** It needs a driver for Qualcomm's data path (IPA), which is months of work. See [ipa-v52-bringup.md](research/ipa-v52-bringup.md).
4. **Sound.** There is only a [plan](research/audio-plan.md) so far.

## What is not included

No Qualcomm, Xiaomi or Microsoft drivers, firmware or Windows media: they may not be redistributed. Take them from your own tablet or the vendor's
packages, and use Microsoft's own Windows for Arm. None of these companies supports or endorses this project.

## Other systems on this tablet

- [One UI 8.5](https://github.com/F-e-n-y-x/oneui-ruan-rom), the one for everyday use
- [iPadOS 17](https://github.com/F-e-n-y-x/UniXNU-Redmi-Pad-Pro-5G/tree/ipados) and [macOS 27](https://github.com/F-e-n-y-x/UniXNU-Redmi-Pad-Pro-5G/tree/macos)

## Credits

- [Project Silicium](https://github.com/Project-Silicium) for Mu-Silicium, the ACPI templates and KernelErrataPatcher
- [Project Aloha](https://github.com/Project-Aloha) for the Windows 24H2 partition table fix
- [UniXNU](https://github.com/UniXNU) and vildangil for the restart-to-fastboot code
- [Mesa](https://mesa3d.org) for Turnip, Zink and freedreno
- [libqmi](https://gitlab.freedesktop.org/mobile-broadband/libqmi) and the Linux Qualcomm drivers, as references
- wimlib, ntfs-3g and gptfdisk

This project's own code is under the [MIT licence](LICENSE). Everything else: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
