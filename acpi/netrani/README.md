# Netrani (SM7435, ruan) ACPI drafts - step W1

Templates: Project-Silicium Silicium-ACPI `Silicon/Qualcomm/Kodiak` (SM7325). DT source: `macOS/docs/hardware/private/ruan-live.dts`.
**Status: all 7 tables compile with iasl 20250404 (0 errors).** Compiled only, not booted. Workarounds: FACP X_DSDT is a placeholder (EDK2 patches it); SPCR is rev 4 (newer fields added); IORT Device Name is split (iasl keeps only 3 chars of that field, rest is raw padding bytes).

## Verified from the DT
- APIC: GICD 0x17200000, GICR 0x17260000 + n*0x20000 (8 CPUs), MPIDR n<<8, eff class 0 (A55) / 1 (A78), PMU PPI 7, maintenance PPI 9.
- GTDT: PPIs 13/14/11/12 -> GSIV 29/30/27/26; MMIO timer 0x17420000, frame0 0x17421000/0x17422000, SPIs 8,6 -> 40,38.
- FACP: PSCI via SMC. Tablet profile.
- IORT: apps-smmu 0x15000000+0x100000, global SPI 0x41, 78 context irqs; UFS stream 0x20, USB (dwc3) stream 0x80.
- SPCR: GENI console SE 0x98c000, SPI 0x25c (GSIV 636), 115200.
- DSDT: UFS 0x1d84000/0x1d88000 irq 297; XHCI 0xa600000 irq 165; 8 CPUs.

## Guessed
- PPTT: Kodiak topology reused, cache sizes not in DT. APIC TRBE field and FACP Hypervisor ID copied from Kodiak.
- IORT: named-component padding, cache coherency=1, Model 3, no PMU irqs (offsets now iasl-verified).
- SPCR: interface type 0x11 kept from Kodiak; GENI is not a standard SPCR type.
- DSDT: UFS `_HID` "QCOM24A5" (unverified), no PHY/clock/GDSC methods; USB has HS only.

## Omitted
- MCFG: no PCIe controller node in the DT (only a pcie_anoc/GDSC); omit until one is found.
- DBG2: Kodiak's DBG2 carries USB/UART OEM data for its SEs; GENI has no standard DBG2 subtype. Skipped.
- CSRT, DSDT beyond minimal: not done.

## Compile
```
sudo apt install acpica-tools
iasl -tc APIC.dsl GTDT.dsl FACP.dsl PPTT.dsl IORT.dsl SPCR.dsl   # -> .aml
iasl DSDT_Minimal.asl
```
## Enable in ruanPkg (not done, UEFI tree untouched)
`macOS/uefi/Platforms/Xiaomi/ruanPkg/ruan.dsc` line ~84: uncomment `ruan/AcpiTables.inf`.
`ruan.fdf` lines 94-96: uncomment `INF MdeModulePkg/Universal/Acpi/AcpiTableDxe/AcpiTableDxe.inf`, `.../AcpiPlatformDxe/AcpiPlatformDxe.inf`, `INF RuleOverride = ACPITABLE ruan/AcpiTables.inf`.
Also create `ruan/AcpiTables.inf` listing the .aml (as in Kodiak's platform package) and copy the .aml files there.
