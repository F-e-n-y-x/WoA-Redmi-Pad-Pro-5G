# First touch test: ruantouchbb on the installed Windows (prepared 2026-12-03, not run)

## Images
- `/DATA/tank/ruan-win/out/uefi-win-touch.img` (sha256 `a45a2086…79237d`): the current RuanTest tree (15 s menu, ruan.cfg,
  RUAN_OTG_WRITE 1, other write flags 0) with `ruan/AcpiTablesTOUCH.inf` = DSDT_TOUCH.aml (DSDT_USB + `\_SB.TCH0`,
  `ACPI\RUAN0001`, TLMM `Memory32Fixed 0x0F100000/0x37000`). Same FILE_GUID as the other ACPI infs. Build log `out/touch-build.log`.
  The build tree is switched back to `AcpiTablesPE.inf`. `DSDT_TOUCH.aml` and `AcpiTablesTOUCH.inf` stay in `Silicium-ACPI/Platforms/Xiaomi/ruan/`.
- `/DATA/tank/ruan-win/w2/pe-TOUCH.img`: the config session (steps 1-4, idempotent) plus step [5]. Rebuild with
  `TOUCH=1 tools/build-config-pe.sh` (WIM `w2/diag/boot-touch.wim`). Like the config build, it also overwrites `pe-D.img`.
  Step [5] runs only if `X:\ruan\touch\ruantouchbb.inf` exists, so a plain `pe-CONFIG.img` rebuild skips it.

## Step [5] (winpe/config/diag.cmd)
1. `reg load HKLM\OFFSW` (SOFTWARE), then `reg import X:\ruan\touch\cert.reg`. This writes `ruantest.cer` (thumbprint `ED4CF654…7D28`)
   as `Blob` under `Microsoft\SystemCertificates\{ROOT,TrustedPublisher}\Certificates\<thumb>`. The reg file is made by
   `tools/cert-reg.py`: the serialized cert with property 3 (SHA1) and property 32 (DER). Each store is checked with `reg query`, then the hive is unloaded.
2. `bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on`. The install already set it; this is a re-set, and the result is logged.
3. `dism /Image:W:\ /Add-Driver /Driver:X:\ruan\touch\ruantouchbb.inf /ForceUnsigned`, then `/Get-Drivers`.
4. The log goes to `T:\ruan-touch-log.txt` with the DISM log appended. It is also merged into `T:\ruan-config-log.txt`.

## UEFI and gpio10-13
The UEFI does not need to leave gpio10-13 in GPIO mode. The driver writes the TLMM ctl/io registers of pins 10-13 itself
in its pin init (`ruantouchbb.c`, function select 0, 6 mA, OE on 11-13), so `touch_probe=0` stays.
The host boot path is unchanged. The menu entry "Windows (USB host: keyboard/Ethernet)" runs `PrepareWindows` → `UsbHostSwitch(TRUE)`, which does the dwc3 host switch plus
`PmicOtgOn` (OTG boost write, RUAN_OTG_WRITE 1) right before StartImage.

## Run order (tablet in fastboot; OTG adapter + mouse, no charger)
```sh
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows"
UEFI=/DATA/tank/ruan-win/out/uefi-win.img tools/ruan-pe.sh /DATA/tank/ruan-win/w2/pe-TOUCH.img 6
```
1. WinPE runs steps 1-5. The summary stays on the panel for 2 min, showing `[5] cert in ROOT OK`, `cert in TrustedPublisher OK`,
   `dism add-driver rc=0` and `testsigning Yes`. Then it reboots, and the PMIC mark lands it in fastboot.
2. `fastboot boot /DATA/tank/ruan-win/out/uefi-win-touch.img`. In the 15 s menu pick **1. Windows (USB host: keyboard/Ethernet)**, because ruan.cfg says `usb=device`.
3. Windows: PnP binds `ACPI\RUAN0001` → mshidkmdf + ruantouchbb (lower filter). Test touch on the panel, and keep the OTG mouse as a fallback.
4. If touch is dead: Device Manager → "ruan Touch Screen" status/code. Debug output has the `ruanbb:` prefix (pins, chip id, download, `hb:` every 10 s)
   and needs DbgView as admin, or RDP once there is a network. Read `T:\ruan-touch-log.txt` from the PC: `ruan-backup.py --part stage` + mtools.

## Risks
- Not run anywhere. `reg import` of the minimal blob (props 3+32) is the standard registry store format, but no certutil checked it here.
- `/ForceUnsigned` only skips the DISM check. The kernel load still needs testsigning plus the cert in Root.
- Bit-bang at DISPATCH every 8 ms costs CPU even when idle. The firmware download is about 1-2 s at the macOS rate.
