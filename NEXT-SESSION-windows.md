THIS SESSION: first REVIEW, then TEST on the tablet.
Part 1 (review, before touching the tablet): check the Windows work done so far. Verify every file/claim (images exist and are what the notes say, ACPI tables compile with iasl, UEFI image contents, WinPE/GPT plan steps), find gaps or mistakes, and write windows/STATE.md: what exists and where, what is verified vs untested, open questions, the exact first test commands, and the step ladder below with a status per step. Update windows/README.md links.
Part 2 (testing): when part 1 is done, ask me to confirm the tablet is free (no macOS session using it), then run the ladder below with RAM-only boots. Record every result in windows/STATE.md.

Start the Windows 11 ARM64 bring-up on the Redmi Pad Pro 5G (ruan, Snapdragon 7s Gen 2 SM7435 "parrot", Adreno 710, Gunyah hypervisor). Project: /DATA/tower/Projects/Redmi Pad Pro 5G. Read AGENTS.md first: another session owns macOS/ (and the ROM session owns port/, live-changes/, work/); you own windows/. Commit only windows/ paths (never git add -A), no GitHub push unless I ask.

Read first: windows/README.md (plan: Mu-Silicium UEFI + ACPI, Project Renegade style), windows/research/, windows/W1b-uefi-acpi.md (built UEFI image /DATA/tank/ruan-win/out/uefi-acpi.img and windows/uefi-acpi.img; ACPI tables in windows/acpi/netrani/ compile with iasl) and windows/W2-winpe-and-gpt.md (WinPE + partition plan). Nothing has been booted on the tablet yet.

Tablet rules:
- It is on this PC's USB (fastboot serial <redacted>). Other sessions also test on it: before using it, check that no macOS test is running (ask me), and park it in fastboot afterwards.
- RAM-only tests first: `fastboot boot <uefi image>` never writes the tablet. Ask me before ANY flashing or partition change. Partition 22 "unixnu" (sda22) holds macOS: never touch it. GPT backups are in /root/unixnu-work/gpt-backup/.
- After I enter fastboot by hand (Power+Vol-down), run `fastboot reboot bootloader` once before booting.
- Check the battery (fastboot getvar battery-voltage) before calling a reset a crash.
- Screenshots or photos only when I ask.

Goal ladder:
1. UEFI boot: `fastboot boot` the uefi-acpi image. Does the UEFI menu or shell show on the panel? Is there USB or serial output? A display needs the GOP framebuffer from the ABL handoff.
2. Check the ACPI tables in the UEFI shell (acpiview), and the memory map.
3. WinPE ARM64 from USB storage or a RAM disk (W2): how far does it boot? Record the stop code.
4. Then drivers: UFS storage, touch (Novatek NT36532 SPI), USB, display, and maybe the Qualcomm drivers from similar Snapdragon devices.

Useful facts from the macOS work (macOS/.planning/STATE.md and research/):
- Hardware: Gunyah hypervisor with a watchdog; WFI traps to Gunyah. SGIs are delivered (measured). The PMIC reboot-reason cell can mark "bootloader".
- Display: panel 1600x2560 at 60 Hz, VIG0 pipe at 0xae05000, framebuffer at 0xb8000000, stride 0x1900.
- GPU: Adreno 710 runs at 734 MHz after the GMU vote.
- Sensors and audio sit behind the ADSP.
- USB is USB 2 only.

Use Opus 5.5 agents for research (keep the number moderate). Record progress in windows/STATE.md.
