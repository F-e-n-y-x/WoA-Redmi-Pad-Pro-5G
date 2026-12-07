# Windows 11 ARM64 on the Redmi Pad Pro 5G ("ruan", SM7435) — research and plan

Status 2026-12-02: **UEFI+ACPI+Shell image built and host-verified, not booted yet.** Current state, fixes, test
commands and the step ladder: **`STATE.md`** (start there). Build notes: `W1b-uefi-acpi.md`; WinPE/GPT plan:
`W2-winpe-and-gpt.md`; ACPI sources: `acpi/netrani/`; UEFI tree patches: `uefi/`.
Detail with sources: `research/ecosystem.md` (projects, drivers, install methods, tagged Verified/Claim/Inference)
and `research/local-uefi.md` (what our own UEFI already has).

## Short answer
Nobody has booted Windows on SM7435 (Qualcomm codename **Netrani**, Android "parrot") yet, on any device.
It is possible in principle (same path the Xiaomi Pad 5/6/7 ports took), and we start further ahead than most because
our Mu-Silicium UEFI already runs on ruan. Realistic first goal: **Windows desktop on the basic framebuffer
(software rendering), booted from UFS, with USB keyboard/mouse.** GPU acceleration (Adreno 710), Wi-Fi and audio have no
Windows drivers anywhere and would be long-term projects.

## What we already have (our UEFI, `macOS/uefi` → `macOS/host-work/uefi-ruan`)
- Mu-Silicium checkout with our own `ruanPkg` on upstream `NetraniPkg` (the same silicon package as the POCO X6 "garnet").
- Working on the tablet: display (GOP 1600×2560), UFS (stock Qualcomm UFSDxe), USB device mode + **USB mass storage**
  (lets a PC write the Windows image straight to the tablet's UFS), FAT, RTC, variables, 8 cores (XNU proves it).
- Boot: `fastboot boot` of a RAM-only image (nothing flashed). It has a boot manager, so launching Windows'
  `bootaa64.efi` from an EFI partition should be possible, but it has never been tried.
- **Missing:** ACPI. The AcpiTableDxe/AcpiPlatformDxe/AcpiTables entries in `ruan.dsc`/`ruan.fdf` are commented out, and
  Silicium-ACPI has no Netrani tables. Windows cannot boot without ACPI.

## Closest working examples
| Device | SoC | How far | Why it matters to us |
|---|---|---|---|
| Xiaomi Pad 7 `uke` (VitalityUser/uke-woa-dualboot) | SM7675, Adreno 732 | Windows 24H2 desktop on basic display; own UFS driver; USB host experimental; no GPU/Wi-Fi/touch | Same situation as ours (no Qualcomm drivers for the SoC); shows the minimum that works |
| Xiaomi Pad 6 `pipa` (nishant713/woa-pipa-v2) | SM8250 | Desktop, touch, Wi-Fi, BT, battery, backlight; GPU not working | **Novatek SPI touch driver** (NT36532) and its own power-management (PEP) port, our best templates |
| Xiaomi 11 Lite 5G NE `lisa` | SM7325 (Kodiak) | Almost everything except audio/camera | Uses Qualcomm 7c+ Gen 3 laptop drivers; **Kodiak ACPI tables are our template** |
| Xiaomi Pad 5 `nabu` (erdilS guide, Project Aloha) | SM8150 | Full port | Reference install guide, dual-boot tools, GPT fix |

Project Renegade (SDM845/SM8150/SM8250) started this scene; its site has been archived since 2022. Active work is now
**Project Aloha** (mu_aloha_platforms, AcpiTableGenerator, DriverUpdater, porting guides) and **Project Silicium**
(Mu-Silicium, Silicium-ACPI) plus per-device repos.

## Plan (one visible result per step, same rules as the macOS roadmap)
| # | Step | Result you'd see | Risk |
|---|---|---|---|
| W0 | Decisions: where Windows lives (take most of userdata sda21 71 GiB, or shrink the macOS root sda22); Windows 11 version (24H2 rewrites the GPT on other LUNs → brick to EDL unless the GPT fix runs first) | — | user decision |
| W1 | ACPI tables for Netrani: copy Silicium-ACPI `Kodiak` (APIC, GTDT, FACP, PPTT, IORT, MCFG, SPCR, DBG2, minimal DSDT), fill in addresses from ruan's device tree (GIC, timers, SMMU, UFS, USB); enable ACPI in ruanPkg | UEFI still boots, `acpiview` in the UEFI shell lists the tables | none (RAM boot) |
| W2 | Boot Windows PE from a USB stick via the same RAM-booted UEFI | Windows logo → WinPE command prompt on screen | none (nothing written to the tablet) |
| W3 | UFS under Windows: try the inbox UFS driver; if it hangs, a small UFS driver like uke's `ukeufs.sys` | WinPE sees the tablet's disks | none (read-only check) |
| W4 | Install: back up the GPT, run the GPT fix, add ESP + Windows partitions, write the image from the PC through our UEFI's USB mass storage mode (`dism /apply-image`, `bcdboot`) | Windows desktop from UFS, still RAM-booting the UEFI, Android untouched | **partition change: ask first** |
| W5 | Basics: USB host (XHCI as PNP0D10, Type-C role), touch (adapt pipa's Novatek SPI driver with our ruan touch knowledge), backlight, buttons, battery | usable tablet with touch | low |
| W6 | Power management (PEP) from the Linux parrot clock/regulator data, following pipa's port | sleep, cooler, battery life | medium |
| W7 | Long-term / maybe never: Adreno 710 GPU, Wi-Fi (no driver for this chip class), audio, camera | — | research |

Every step keeps Android and the macOS/iPadOS work untouched until W4, and W4 needs the user's OK plus a note to the ROM
session (AGENTS.md).

## Checked on the tablet 2026-11-30 (read-only)
- Touch: **NT36532 over SPI** (BOE panel), the same IC as the Xiaomi Pad 6, so pipa's Windows touch driver is a direct template.
- Wi-Fi/BT: **WCN6750**, same as the Xiaomi Pad 7: no Windows driver exists (use USB Ethernet/tethering).
- Hypervisor: **Gunyah with gh-watchdog**: Windows needs the watchdog handled like the Pad 7 port did.
- USB: USB 2 only (USB 3 lanes not wired, tested). Type-C/charger is run by the ADSP.
- Still open: backlight IC, GPU (no Windows driver for Adreno 710 anyway).
