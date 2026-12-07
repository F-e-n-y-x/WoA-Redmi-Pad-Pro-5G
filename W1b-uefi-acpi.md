# W1b: ruan UEFI with ACPI + UEFI Shell (build done, NOT booted)

**2026-12-02 review: two build bugs fixed (Shell had no boot option; AcpiTables FILE_GUID 06CE→06CD). Current facts are in STATE.md; the notes below are the original build record, some of them corrected there.**

Image: `/DATA/tank/ruan-win/out/uefi-acpi.img` (2.1 MB, Android boot image: BootShim + FD + DTB).
Tree: `/DATA/tank/ruan-win/uefi-ruan` (copy of unixnu-work.old/uefi-ruan; the macOS tree is untouched). Build log: /tmp/w1b-build.log, build exit 0.

## What changed vs the macOS build
- ruanPkg/Binaries/ruan/ruan.toml/ruan.dtb synced from `macOS/uefi` (as build-ruan.sh does).
- `ruan.fdf`: AcpiTableDxe, AcpiPlatformDxe, `RuleOverride = ACPITABLE ruan/AcpiTables.inf` enabled; `ShellPkg/Application/Shell/Shell.inf` added.
- `ruan.dsc`: `ruan/AcpiTables.inf` in [Components]; Shell lib classes; Shell with Level1/2/3 + Debug1 command libs (acpiview).
- `Silicium-ACPI/Platforms/Xiaomi/ruan/`: AcpiTables.inf + APIC/FACP/GTDT/IORT/PPTT/SPCR .aml and DSDT.aml (= DSDT_Minimal, from windows/acpi/netrani).
- The macOS image has no payload in the FD: BdsDxe boots from disk (UniXNU loader). This one adds Shell; only `Shell.efi` compiled was checked, not that BDS launches it.

## RAM-only test (no flashing)
Tablet in fastboot: `fastboot boot /DATA/tank/ruan-win/out/uefi-acpi.img`. Power-cycle returns to Android.

## Success
UEFI shell prompt (or boot menu with "UEFI Shell"). In the shell:
`acpiview -s` lists APIC GTDT FACP PPTT IORT SPCR DSDT (and XSDT); `acpiview -t FACP` shows X_DSDT patched non-zero.

## Possible failures
- No shell appears, boots to nothing or tries the disk: BdsDxe did not pick up Shell. Fallback: add a PlatformBootManager boot option for Shell GUID 7C04A583-9E3E-4f1c-AD65-E05268D0B4D1, or put a Shell.efi on a FAT USB.
- Hang before display: a bad table (IORT is guessed, see acpi/netrani/README.md); retry with the IORT/PPTT lines removed from AcpiTables.inf.
- (Wrong, see STATE.md: IortDtDxe only patches the XBL DT, it adds no ACPI IORT.)
- The FD is compressed, so verifying the DXEs inside it needs `acpiview` on device.
