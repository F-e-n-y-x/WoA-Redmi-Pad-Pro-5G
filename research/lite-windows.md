# Lightest Windows for ruan (research 2026-12-02, two Opus agents, web only; nothing downloaded)
Tags: V = read in a source, C = someone claims, I = inference.

## Ghost Spectre Superlite: not usable as our base
- **No ARM64 build exists** (V: every listing says x64; no WoA/nabu/Snapdragon report uses it). Our tablet is ARM64, so it is ruled out.
- Anonymous authors, file-host downloads, no build script, only MD5 hashes (V). Some Malwarebytes hits reported on one build (C). Builds typically come pre-activated via KMS (C); the "Ghost Online Activator" is offered (C). This breaks the Windows EULA.
- What it strips (C, varies per build): Defender (optional), Store, WinSxS backup, sometimes WinRE, Update paused, telemetry, OneDrive, many drivers.
- Sources: iboysoft.com/howto/ghost-spectre-windows-11.md, how2shout.com (Ghost Spectre 24H2 guide), giga.de, genbeta.com.

## Our own lite ARM64 image from official media (recommended)
- **Base: Windows 11 IoT Enterprise LTSC 2024 ARM64**, free 90-day eval from Microsoft Evaluation Center (V), build 26100, few inbox apps, no Store (C), minimum 2 GB RAM / 16 GB disk, TPM/Secure Boot optional (V). Fallback: UUP dump 26100 arm64 Pro, converted on Linux (V: converter needs aria2c, cabextract, wimlib, chntpw, genisoimage).
- **Windows DISM is required** for driver injection, app removal, bcdboot, testsigning. An x64 Windows VM works for offline ARM64 servicing (V, MS "Arm64 device manufacturing"). Linux wimlib can only apply/edit files, not service (V).
- **tiny11builder** (github.com/ntdevlabs/tiny11builder) supports ARM64 (V). tiny11 keeps Update/Defender/WinRE. **tiny11 Core** guts WinSxS + WinRE, "cannot be updated or serviced" (V): only for a disposable test image, inject drivers first.
- Microsoft-supported trimming that keeps servicing (V, MS Compact OS / component store docs): `DISM /Apply-Image ... /Compact`, `/Cleanup-Image /StartComponentCleanup /ResetBase`, `powercfg /h off`, `/Remove-ProvisionedAppxPackage`.
- Must keep for our path: DriverStore/PnP, `\Windows\Boot\EFI` + bcdboot, Code Integrity + bcdedit (testsigning needs Secure Boot off; drivers still need a test signature), WinRE (inject drivers into it too).
- Unattend: schneegans.de unattend generator supports Arm64 (V); with DISM-apply put it at `W:\Windows\Panther\unattend.xml` (I).
- Validation OS (MS, ARM64, command-line) could be a quick first-boot smoke test (I).

## Recipe (I, to be confirmed on device)
1. LTSC 2024 ARM64 eval ISO (or UUP dump arm64 Pro), ~5 GB: ask before downloading.
2. Windows VM: `dism /Apply-Image /ImageFile:install.wim /Index:N /ApplyDir:W:\ /Compact`
3. `dism /Image:W:\ /Add-Driver /Driver:<ruan drivers> /Recurse /ForceUnsigned` (UFS driver is boot-critical).
4. `bcdboot W:\Windows /s S: /f UEFI`; `bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on` (+ nointegritychecks).
5. Optional: unattend in Panther, remove provisioned apps. Keep WinRE/Defender/Update at first.
Expected: ~8-12 GB installed, ~1.5-2.5 GB idle RAM on basic display (I, measure on first boot).
What porters use: nabu guide = official ARM64 ESD + DISM + bcdboot, no lite images (V); LumiaWOA = UUP dump arm64 (V).

## Ghost Spectre studied (2026-12-03, user's download, read-only, nothing executed)
- Archive `G-W11.P.25H2.U13.WPE64` (7z) = `WIN11.PRO.25H2.U13.X64.(WPE).ISO`: **x64 only** (Win11 Pro 25H2 build 26200.9974). Cannot run on ruan.
- install.wim editions: Compact, Compact+DEF, Superlite, Superlite+DEF, Superlite SE, Superlite SE+DEF.
- Superlite idx 3: 132271 files / 19.77 GB uncompressed — **same file count as Compact**: Superlite = Compact files + registry/service tweaks.
- vs our ARM64 IoT LTSC 2024 idx 1: 90700 files / 19.53 GB. Ghost Spectre still has 2209 files in Program Files\WindowsApps (LTSC: 5), and removes Edge (LTSC 397 files), Defender data (LTSC 19), smartscreen.exe, Search app. WinRE kept in both; WinSxS 117k vs 74k entries.
- Takeaway: LTSC is already leaner; our "superlite" = LTSC + DISM removal of Edge/Defender/SmartScreen/OneDrive + Ghost-Spectre-style service/telemetry registry tweaks (applied offline to W:\ before first boot, or via unattend RunSynchronous).
