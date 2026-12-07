# Android read-only probe (2026-12-03, rooted OneUI ROM on ruan, adb <redacted>; nothing written on the tablet)
Tag: V = read on the device today.
- Slot `_a` active (V) → E1/E2 `modem_a` assumption holds. WPSS fw dir `/vendor/firmware_mnt/image/qca6750` present (bdwlan.e0x, bd83u*.elf).
- **EFS backup done** (V): modemst1/modemst2/fsg (8 MiB each, sdf2/3/4), fsc (128 KiB, sdf5), persist (32 MiB, sda2) → /DATA/tank/ruan-win/backup/20261203/efs/ + copy /DATA/blue/ruan-win-backup/20261203/efs/ (SHA256SUMS; device sha256 matched). Contains IMEI/RF cal: never commit/publish. persist was read while Android ran (may differ slightly later).
- **Two SY7758 backlight chips** (V): i2c-1 = i2c@984000 (QUP0 SE1) addr 0x2e and i2c-2 = i2c@990000 (QUP0 SE4) addr 0x2e, both bound to driver sy7758. One `panel0-backlight` (624/4095 at probe). ruanbacklight only drives SE1 → must mirror writes to SE4.
- Accelerometer (V): `bmi3x0 Accelerometer` (BOSCH) via QTI sensor hub (SEE) → rotation.md: chip = BMI3x0, not ICM.
- Keys (V): pmic_pwrkey KEY_POWER, pmic_resin KEY_VOLUMEDOWN, gpio-keys KEY_VOLUMEUP (matches buttons-backlight.md). Also `xiaomi-hall` input device (cover/keyboard hall sensor; not handled in Windows yet).
- Display (V): Android uses one plane (plane-2) 1600x2560 AB24 unscaled, mode `1600x2560x120vid` (120 Hz video mode, pclk 549393 kHz, htotal 1660, vtotal 2758). sde debugfs has reg_dump/sde_reg if register reads are needed later.
- Battery at probe (V): capacity 100, 4367 mV, -251 mA, status Charging, charge_type Fast, USB from PC (5 V / 500 mA max).
