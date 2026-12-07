# ruanwddm ACPI node (uefi-gpu tree)
- `DSDT_GPU.asl` = `windows/acpi/netrani/DSDT_UCSI.asl.g` (image K/L; compiles byte-identical to uefi-ucsi's DSDT_UCSI.aml) + Device GPU0
  (_HID RUAN0016, _UID 0, _CCA 0, Memory32Fixed 0x03D00000/0xE0000, _STA 0xF, no interrupt) LAST in \_SB. iasl 20250404: 0 errors,
  the same 2 warnings as the base (pre-existing empty resource templates).
- Tree `/DATA/tank/ruan-win/uefi-gpu` = `cp -a` of uefi-ucsi at the L state (Mu-ruan.img == out/uefi-ucsi-l.img, RuanTest.c L:
  RUAN_HOST_NOBOOST 1 + femto CFG0 fix) with exactly three changes: `Silicium-ACPI/Platforms/Xiaomi/ruan/DSDT_GPU.aml` (from this .asl),
  `.../AcpiTablesGPU.inf` (AcpiTablesUCSI.inf with DSDT_GPU.aml), `ruanPkg/ruan.fdf` ACPITABLE -> ruan/AcpiTablesGPU.inf;
  `Conf/.AutoGenIdFile.txt` deleted (it pointed at uefi-ucsi's Build).
- Build: `cd /DATA/tank/ruan-win/uefi-gpu && . /DATA/tank/ruan-win/uefi-ruan/.venv/bin/activate && python3 build_uefi.py -d ruan -c`
  -> `Mu-ruan.img` -> `/DATA/tank/ruan-win/out/uefi-gpu-wddm.img`.
