# One USB-C cable to the PC: network/SSH to Windows, LAN passthrough, live host/device switch (2026-12-04)

Read-only research: web, GitHub, local files and the install WIMs. No tablet use, no build, no commit.
V = verified (file:line, binary bytes or URL). I = inferred.
Untrusted downloads/extracts live in `/DATA/tank/ruan-win/research-src/usbfn/`:
- `wim-kd-20261204/`: kd_8003_5143.dll, kdnet.dll, kdnic.inf/.sys/kdnicctrl.exe from `w3/install-pro.wim` (Win11 Pro ARM64 26100).
- `wim-urs-20261204/`: urssynopsys.inf/.sys, urscx01000.sys, ufxsynopsys.inf/.sys, ufx01000.sys, qcursext.inf.
- `ncm-20261204/src`: github.com/microsoft/NCM-Driver-for-Windows @ 48d9321 (release_21H2, MIT).

Builds on usb-function-rdp.md (UFX inventory, USBFN registry, GenericUsbFn relay), usb-dock.md §6 (ruanbatt OTG
control) and input.md (UEFI host switch). Those findings are not repeated here.

## 0. Correction to usb-function-rdp.md
usb-function-rdp.md says "No network function exists on desktop Windows". **That is wrong for the kernel debugger.**
- V The Pro WIM ships **`/Windows/System32/kd_8003_5143.dll`** and `/Windows/Boot/EFI/kd_8003_5143.dll`, both version 10.0.26100.1.
  Its FileDescription is "Qualcomm Network Kernel Debug Extensibility Module". This is the KDNET-over-USB transport for Synopsys DWC3 in device mode.
- V `kdnic.inf` / `kdnic.sys` (ROOT\KDNIC, "Microsoft Kernel Debug Network Adapter") ship in the DriverStore. When KDNET is active,
  this NIC carries normal OS TCP/IP over the debug link.
- So the tablet can be a USB Ethernet device (CDC-EEM) for the PC **without writing a single driver**: path A below.

## 1. How Windows on ARM does USB function mode and role switching (Q1)

### 1a. Stacks (all inbox in 26100 Pro ARM64, V via `wimlib-imagex dir`)
| Piece | File | Binds to |
|---|---|---|
| UFX class extension | drivers/ufx01000.sys | - |
| DWC3 function client | ufxsynopsys.sys | `ACPI\INT3445`, `URS\PNP0CA1&FUNCTION`, QCOM IDs (QCOM IDs add the missing QcUsbFnSSFilter, see usb-function-rdp.md §1) |
| Function class drivers | genericusbfn.sys | `USBFN\GENERICUSBFN`, `USBFN\IpOverUSB`, `USBFN\MTP` ... |
| URS class extension | drivers/urscx01000.sys | - |
| URS DWC3 client | urssynopsys.sys (39 KB) | `ACPI\QCOM24B6`, `ACPI\PNP0CA1` (urssynopsys.inf `[UrsSynopsys.NTarm64]`, V) |
| Qualcomm URS extension INF | qcursext.inf | `ACPI\QCOMFFE1` → `HKR,,RoleSwitchMode,0x10001,1` (V) |
| Type-C connector framework | UcmCx.sys, UcmUcsiCx.sys, UcmUcsiAcpiClient.sys, UcmTcpciCx.sys | UCSI `PNP0CA0`, TCPCI |

- V urscx01000.sys UTF-16 strings: `RoleSwitchMode`, `\Registry\Machine\System\CurrentControlSet\Control\USB` + `OsDefaultRoleSwitchMode`,
  `DisableVBusManagement`, `&HOST`, `&FUNCTION`, `ACPI\PNP0D15`, `PCI\CC_0C0330`. The meaning of the three values is not public
  (web search found nothing) and was not reverse-engineered here (I: mode select ID-pin vs UCM, and VBUS control on/off).
- V urscx01000.sys verifier strings: "Client driver has not indicated ... supports hardware events. This must be done using
  UrsSetHardwareEventSupport before it can report any hardware events". Also "... not allowed to report a change in support ...
  after the EvtDevicePrepareHardware callback has completed" and "Client driver should have already reported a POHANDLE to UrsCx by now".

### 1b. URS ACPI layout (Microsoft sample + Qualcomm)
- V MS "USB Dual Role Driver Stack Architecture"
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-dual-role-driver-stack-architecture):
  - Parent `Device(URS0)` holds `_HID` and the controller MMIO in `_CRS` (plus ID-pin GpioInts on micro-AB; none on Type-C).
  - Child `USB0` has `Name(_ADR, 0)` (host) and child `UFN0` has `Name(_ADR, 1)` (function). Each child's `_CRS` has the controller interrupt.
    The same IRQ may appear in both, "Exclusive".
  - Children get the HW IDs `URS\<HID>&HOST` and `URS\<HID>&FUNCTION`. "The URS driver never loads the Function and Host stacks ... simultaneously."
  - "The URS driver expects a software interface that allows control of VBus over the connector. This interface is SoC-specific."
- V Lahaina `Silicium-ACPI/Silicon/Qualcomm/Lahaina/Decompiled/DSDT_MTP.dsl`:
  - L13405 `Device(URS0)`: `_HID "QCOM1A8B"`, `_CID {"PNP0CA1","QCOMFFE1"}`, `_CCA 0`, `_DEP {PEP0, UCS0}`, `Memory32Fixed 0x0A600000/0xFFFFF`.
  - L13433 `USB0 _ADR 0`.
  - L13612 `UFN0 _ADR 1` with `_S0W 3`, `RHUB/PRT1 _UPC/_PLD`, and IRQs `0xA5` (165) Shared + `0xA2` (162) SharedAndWake.
  - UFN0 `_DSM`s: UUID `fe56cfeb-49d5-4378-a8a2-2978dbe54ad2` (fn1 returns 0x20) and `18de299f-9476-4fc9-b43b-8aeb713ed751` (fn1 returns 0x39).
  - V the first GUID's bytes are in **ufx01000.sys** and the second's in **ufxsynopsys.sys**, so both are Microsoft UFX `_DSM`s,
    not Qualcomm ones. Their meaning is undocumented: copy them verbatim.
  - L14448 `UCS0 _HID "QCOM1AA4"` = Qualcomm's pmic_glink UCM client (ADSP). Not usable on ruan: no ADSP in Windows.
- V ruan DT (`macOS/docs/hardware/private/ruan-live.dts` L732-771), `ssusb@a600000`:
  - `interrupt-names` dp_hs_phy_irq, **pwr_event_irq** (SPI 0x82 = GSIV 162, the same as Lahaina's A2), ss_phy_irq, dm_hs_phy_irq.
  - Core irq SPI 0x85 = GSIV 165. `usb-role-switch`.
  - I: ruan's layout is the Lahaina one.
- V uke's README/DSDT (input.md L25): a bare PNP0CA1 URS gave DPC_WATCHDOG_VIOLATION in host mode. That makes the inbox urssynopsys risky on this SoC family.

### 1c. How a role change is triggered (coordinator question)
- V DDI (WDK headers in `buildenv/x/wdk.arm64/c/Include/10.0.26100.0/km/urs/1.0/`):
  - `UrsTypes.h`: `URS_ROLE {UrsRoleNone, UrsRoleHost, UrsRoleFunction}` (L50-54).
  - `UrsTypes.h`: `URS_HARDWARE_EVENT {None, Detach, IdGround, IdFloat, PortTypeDfp, PortTypeUfp}` (L57-63).
  - `UrsDevice.h` L78-83: `URS_CONFIG {Size, HostInterfaceType, EvtUrsFilterRemoveResourceRequirements, EvtUrsSetRole}`.
  - `UrsDevice.h` L87: `URS_CONFIG_INIT(Config, HostInterfaceType, EvtFilter)`.
  - Functions: `UrsDeviceInitInitialize`, `UrsDeviceInitialize`, `UrsIoResourceListAppendDescriptor`, `UrsReportHardwareEvent`,
    `UrsSetPoHandle`, `UrsSetHardwareEventSupport` (L119-270). Stub lib: `Lib/.../km/ARM64/urs/1.0/UrsCxStub.lib`. All are in our NuGet WDK.
- V MS docs:
  - "Client driver must call this to report hardware events such as ID-pin interrupts". PortTypeDfp/Ufp are for Type-C and
    "not to be used directly by the URS client driver"
    (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ursdevice/nf-ursdevice-ursreporthardwareevent).
  - "The URS class extension invokes [EVT_URS_SET_ROLE] when it requires the client driver to change the role of the controller"
    (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ursdevice/nc-ursdevice-evt_urs_set_role).
  - On Type-C, "this decision is made by the client driver for the connector ... reports the results to UCM, which then sends the
    results to the role-switch drivers"
    (https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/dual-role-controller-bringup-for-a-usb-type-c-system).
- **There is no public "manual role" API for the inbox urssynopsys.** The two supported role sources are an ID-pin interrupt
  (in the URS client) and a UCM connector (UcmCx client: `UcmConnectorTypeCAttach` / `UcmConnectorDataDirectionChanged`,
  UcmManager.h L307/L528, V).
  - How UcmCx finds "its" URS device is not documented. Lahaina only shows `_DEP {UCS0}`; the UCM→URS link needs RE (I).
  - **Our own URS client is the clean manual hook:** report `UrsHardwareEventIdGround` → URS loads the host stack, and
    `UrsHardwareEventIdFloat` → function stack (I: OTG semantics, ID grounded = A-device = host). Trigger it from an IOCTL instead of a GPIO ISR.

## 2. Function-side network drivers for Windows 11 ARM64 (Q2)
| Option | Status on 26100 ARM64 | Host sees (Linux) | Licence |
|---|---|---|---|
| **KDNET-EEM** (kd_8003_5143.dll) + KDNIC | V inbox (System32 + Boot/EFI) | `045e:064d` CDC-EEM → **cdc_eem** (class 02/0C/07) | Windows component |
| MS **UsbNcmFnSample** (function-side NCM, NetAdapterCx + DMF + kusbfnclasslib) | Source only, must be built + test-signed. MS: "basis of the actual implementation of the NCM drivers officially shipped with Windows 11" (README) | CDC-NCM → **cdc_ncm** | MIT (V LICENSE) |
| GenericUsbFn bulk relay (usb-function-rdp.md §3c) | V inbox genericusbfn.sys, plus our user-mode relay on both ends | vendor 0xFF, libusb | ours |
| IpOverUsbSvc / RNDIS function / MTP responder | V absent from desktop images. MS: "Function drivers are not available on Windows 10 for desktop editions" (dual-role architecture page) | - | - |
| Belcarra USBLAN | host-side only (commercial) | - | - |

- KDNET-EEM descriptors, V bytes in kd_8003_5143.dll (`.rdata` 0xca18-0xcacb):
  - Dev `12 01 0002 00 00 00 40 5e04 4406` = **045e:0644**, config with iface **ff/ff/ff**, 2 bulk 512.
    This is "VirtEth" mode with MS OS descriptor `MSFT100` / `WINUSB` / DeviceInterfaceGUID `{627fab51-6def-46cc-9331-c430ba8d9905}`, for Windows hosts. **No Linux driver binds it.**
  - Dev `...5e04 4d06` = **045e:064d**, iface **02/0C/07 (CDC EEM)**, 2 bulk 512 (HS).
  - Dev `12 01 0003 ...5e04 5f06` = **045e:065f**, EEM SuperSpeed (bulk 1024 + SS companion).
  - Strings: "KdNet EEM", "KdNet VirtEth", "EEM", "VIRTETH", "[%s:%d] EEM-MODE SET_CONTROL_LINE_STATE", "Synopsys Controller Speed", "USB-Link-Status Cable On".
- EEM vs VirtEth selection: V for x64 (tandasat blog, https://tandasat.github.io/blog/windows/2023/03/21/setting-up-kdnet-over-usb-eem-for-bootloader-and-hyper-v-debugging.html):
  `bcdedit /set loadoptions EEM`. I for ARM: the ASCII token "EEM" sits next to the mode strings in kd_8003_5143.dll.
- UsbNcmFnSample binds `USBFN\UsbNcm`. Its INF (V `function/UsbNcmFnSample.inf`) writes `USBFN\Associations\UsbNcm`
  (InterfaceList UsbNcmComm+UsbNcmData, class 02/0D/00), `Interfaces\UsbNcmComm` (descriptor bytes incl. CDC header/union/ECM/NCM,
  interrupt EP 0x81) and `Alternates\UsbNcmData` (alt 0 empty, alt 1 bulk 0x82/0x03 512).
  - It does **not** set `CurrentConfiguration` / `Configurations\<x>\InterfaceList` or VID/PID. Those come from the MS USBFN registry doc
    (https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-registry-settings-for-a-function-controller-driver).
    The doc says InterfaceList may name Associations.
  - V our WDK NuGet has km `kusbfnclasslib.h/.lib`, `usbfnioctl.h`, netcx kmdf adapter 2.0-2.5. Building C++ + DMF (git submodule, large)
    with clang-cl is **unproven** (I: days of porting the vcxproj).

## 3. KDNET over USB on ARM64 Synopsys (Q3)
- V MS page (https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/setting-up-kernel-mode-debugging-over-usb-eem-arm-kdnet):
  - Requirements: target "Synopsys USB 3.0 controller connected to an USB type C port", Win10 20H2+.
  - "ARM devices use ACPI DBG2 table for configuring the debugger, where the busparams points to the DBG2 table entry".
  - `kdnet.exe 169.254.255.255 50005` → key. Resulting `bcdedit /dbgsettings`: `busparams 1, debugtype NET, hostip 169.254.255.255, port 50005, dhcp No`.
  - "The 169.254.255.255 IP address is used for all USB EMM connections."
  - Troubleshooting: the target shows the controller "reserved for use by the Windows kernel debugger".
- V Snapdragon prior art:
  - woa-pipa (Xiaomi Pad 6, SM8250), https://github.com/nishant713/woa-pipa: "Kernel debugging over USB works (KDNET-EEM via
    kd_8003_5143.dll, DBG2 has USB0)". BCD is set with phase9_kdnet.ps1 over UEFI mass storage.
  - OSR: "KDNET EEM ... works just fine on the Snapdragons we have" (https://community.osr.com/t/debugging-drivers-on-arm-machines/58882).
- **DBG2 template, V parsed from `Silicium-ACPI/Silicon/Qualcomm/{Kodiak,Lahaina,Waipio}/DBG2.aml`:**
  - entry 0: UART 0x8000/0x0013.
  - entries 1..4: **Port Type 0x8003 (net), Subtype 0x5143 ('QC')**. Namepath `\_SB.URS0` (or `URS1`/`USB1`). Two GAS BARs: both 0x0A600000, sizes 0xFFFFF and 0x1000.
  - OEM data 148 bytes, decoded as u32: `5, 'FIX2', 3,` then 3 × {flags, offset, AND-mask, OR-value}, then signature `'USBC'` near the end (+ a controller index 0/1).
    - Kodiak entry 1 (HS variant): `{0x200, 0xC700, 0xFFFFFFF8, 0}` = **DCFG.DEVSPD = 0 (high speed)**;
      `{0x200, 0xF8810, 0, 0x10100000}` = **QSCRATCH HS_PHY_CTRL |= SW_SESSVLD_SEL (b28) | UTMI_OTG_VBUS_VALID (b20)**;
      `{0x200, 0xF88B4, 0, 0xDEB}` = unknown QSCRATCH reg, copy as is.
    - Entry 3 (SS variant): `{0x200, 0xC704, 0xFFFFE1FF, 0}` = DCTL U1/U2 enables cleared, then the same two writes.
    - The offsets are V against ruan's own kernel `drivers/usb/dwc3/dwc3-msm-core.c`: L93 `QSCRATCH_REG_OFFSET 0xF8800`, L114 `HS_PHY_CTRL_REG +0x10`,
      L115-116 the two bits, L6161-6166 `dwc3_override_vbus_status()`. The field semantics (flags/AND/OR) are I.
    - **So kd_8003_5143 applies the VBUS-valid override itself.** That closes the "hidden risk" of usb-function-rdp.md §3d for path A (I until tested).
  - ruan DT: max HS, no SS PHY. Use the **Kodiak entry-1 bytes** (DCFG = HS). Strong I: busparams is the 0-based DBG2 index. MS's kdnet.exe
    example lists busparams 1-4, which matches Lahaina/Waipio's 5 entries (0 = UART, 1-4 = USB). So keep a dummy entry 0 and use
    busparams=1. ruan's DSDT has no `\_SB.UARD`; check whether the DBG2 spec's namepath `"."` (device not in namespace) is accepted for the dummy.
- KDNIC = a normal NIC for the OS:
  - V MS NDIS blog (https://learn.microsoft.com/en-us/archive/blogs/ndis/kernel-debugging-over-the-network): "This virtual NIC ... is only
    enabled once kernel debugging over networking is enabled. When it's enabled, it carries your normal traffic (TCPIP, etc.)".
    `bcdedit -set loadoptions NO_KDNIC` turns it off.
  - V kdnet.dll strings: `KdNic`, `\REGISTRY\MACHINE\SYSTEM\CURRENTCONTROLSET\SERVICES\kdnet\kdnic`, `NO_KDNIC`, `NO_DHCP`, DHCP client messages.
  - V the installed tablet already has ROOT\KDNIC (coordinator).
  - **I / first test:** KDNIC passes TCP/IP with **no WinDbg attached**. The blog implies it, but nobody states it for USB-EEM. Throughput is unknown
    (polled KD transport over USB 2.0): fine for SSH, maybe sluggish for RDP.
- Linux host: `cdc_eem` binds 045e:064d by class (no quirks needed, I). There is **no Linux WinDbg**. For real kernel debugging, run WinDbg in a Windows VM
  bridged to the usb interface (KDNET is plain UDP to port 50005, encrypted with the key) (I). SSH/RDP do not need a debugger.
- Costs of `debug on` (I): KD owns the controller for the whole boot (no host mode in that session); debug-mode boot (some DRM/anti-cheat refuse).
  Behaviour on bugcheck with no debugger attached is not checked: keep AutoReboot=0 as now.

## 4. Alternatives (Q4)
- USB serial (ACM) function: no inbox CDC-ACM function driver on desktop (V: absent from the genericusbfn/usbfn INF list in usb-function-rdp.md §1).
  It would be our own UFX class driver. Worse than the GenericUsbFn relay, which already carries TCP.
- Lumia-era IpOverUsb: Windows 10 Mobile only (IpOverUsbSvc). V absent from desktop images. It was TCP port forwarding, not a NIC.
- "SSH over USB to a WoA phone": the only public Snapdragon WoA route found is KDNET-EEM (woa-pipa, OSR). No WOA-Project/Aloha
  UsbNcmFn port was found (searches 2026-12-04: GitHub/web, terms UsbNcmFn/usbfn/RNDIS function/WoA). Telegram groups not reachable.

## 5. Recommendation for ruan

### Path A (now, no driver code): KDNET-EEM + KDNIC on a "PC link" boot
UEFI / ACPI (RAM-only test image, e.g. `out/uefi-pclink.img`):
1. Add **DBG2** only for the PC-link entry. Best: RuanTest installs it at run time (EFI_ACPI_TABLE_PROTOCOL) only when MENU_WIN_DEBUG
   is chosen: one image, and the menu decides. Otherwise a separate pclink image **without the host entry**: with DBG2 present, the
   host entry would boot and KD would take the controller back from `UsbHostSwitch(TRUE)`. Table: Kodiak's DBG2 with entry 0 (UART dummy) and entry 1 = 0x8003/0x5143, BARs 0x0A600000
   (0xFFFFF, 0x1000), Kodiak entry-1 OEM bytes unchanged, **namepath `\_SB.USB0`** (the existing PNP0D10 node in DSDT_TOUCH.asl L40-51).
   The debugger then reserves USB0, so usbxhci never touches 0x0A600000 in this boot (I). Fix the table checksum (Kodiak's is 0: iasl reports "Incorrect checksum").
2. RuanTest: in the PC-link Windows entry ("Windows (USB debug: PC link)", RuanTest.c L1279), **no `UsbHostSwitch(TRUE)`**, OTG boost off
   (as usb-dock.md item 6), core left in device mode with HS PHY clocks on (as after the MSD window today).

Windows (once, over SSH or offline):
```
bcdedit /dbgsettings net hostip:169.254.255.255 port:50005 key:1.2.3.4 busparams:1
bcdedit /set {dbgsettings} dhcp no
bcdedit /set {current} loadoptions EEM        & rem else 045e:0644 VirtEth, which Linux can't use
bcdedit /debug {current} on
reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanbatt\Parameters /v OtgAuto /t REG_DWORD /d 0 /f   & rem path per usb-dock.md §6
```
- Run the bcdedit block in a **uefi-daily** boot, never E2b (E2b sessions lose writes, STATE.md 12-04 18:00; BCD is a hive too).
  Reboot once and check `bcdedit /enum {current}` and `bcdedit /dbgsettings` before the first PC-link test.
  `loadoptions` **replaces** existing options: check `/enum` first and append `EEM` to anything already there.
- The KDNIC network will likely be "Public" (unidentified DHCP network): `Set-NetConnectionProfile -InterfaceAlias "<KDNIC alias>" -NetworkCategory Private`,
  or check that the sshd/RDP firewall rules cover Public. Otherwise "lsusb OK, DHCP OK, SSH refused" looks like a link failure.
- **Gate test 1, boot with no host:** the DBG2 image with the cable unplugged (or the PC asleep). V kd_8003_5143 has `KdUsbFnWaitForConnection`
  ("Connect Status: %x, Connect:%d"); whether it times out is unknown. Time the boot. If it waits forever, PC-link boots need the cable in.
- **Gate test 2, before this is the daily setting:** `debug on` + an image **without** DBG2 (normal host boot) must boot normally, with KD init
  failing quietly (I). If it hangs, use a second BCD loader entry with debug on (`bcdedit /copy {current} /d "Windows PC link"`) and
  pick it in the boot manager. RuanTest cannot pick BCD entries today.
- KDNIC gets its address by DHCP from the PC (below). OpenSSH server is already set up (STATE.md, 12-03 evening).

Linux PC (this host). Pass = `lsusb` shows **045e:064d** and `ip link` shows a new cdc_eem interface (`usb0`/`enx…`):
```
# NAT ("tablet gets internet through the PC"), example subnet 10.77.0.0/24
ip addr add 10.77.0.1/24 dev usb0 && ip link set usb0 up
dnsmasq --interface=usb0 --bind-interfaces --dhcp-range=10.77.0.10,10.77.0.50,12h --dhcp-option=6,1.1.1.1
sysctl -w net.ipv4.ip_forward=1
nft add table ip ruan; nft add chain ip ruan post '{ type nat hook postrouting priority 100; }'
nft add rule ip ruan post ip saddr 10.77.0.0/24 oifname != "usb0" masquerade
ssh ruan@10.77.0.10   # or the leased address
# LAN passthrough instead (tablet gets a real LAN IP from the router): bridge usb0 into the PC's LAN bridge
ip link set usb0 master br0   # only if the PC's NIC is already in br0; no dnsmasq then
```
- Give the interface a stable name with a udev rule on `ATTRS{idVendor}=="045e", ATTRS{idProduct}=="064d"`. NetworkManager: mark it
  unmanaged or make a "shared" profile (that does DHCP + NAT by itself).
- Firewall: allow UDP 50005 only if WinDbg is used later.
- Fail modes: nothing on lsusb (PHY/VBUS override/clock: read QSCRATCH 0xA6F8810 in UEFI before handoff). 045e:0644 (no EEM load option).
  Interface up but no DHCP (KDNIC not bound: check "Microsoft Kernel Debug Network Adapter" in Device Manager → show hidden devices).

### Path B (target: live switch from Ruan Fixes): own URS client "ruanurs" + UFX + NCM function
ACPI (new DSDT variant, replaces USB0 at the same address; RAM-only test first: the c_usbfn class is BootCritical):
```
Device (URS0) {
    Name (_HID, "RUAN0007")              // ours, so neither urssynopsys nor QcUsbFnSSFilter binds
    Name (_UID, 0)  Name (_CCA, 0)
    Name (_CRS, ResourceTemplate () { Memory32Fixed (ReadWrite, 0x0A600000, 0x00100000) })
    Method (_STA) { Return (0x0F) }
    Device (USB0) { Name (_ADR, 0)
        Name (_CRS, ResourceTemplate () { Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 165 } }) }
    Device (UFN0) { Name (_ADR, 1)  Name (_S0W, 3)
        Name (_CRS, ResourceTemplate () {
            Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 165 }
            Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake) { 162 } })   // pwr_event_irq, optional
        // _DSM: copy Lahaina UFN0's two _DSMs (fe56cfeb… → ufx01000, 18de299f… → ufxsynopsys) verbatim
    }
}
```
Children get `URS\RUAN0007&HOST` / `&FUNCTION` per the MS page, **or** `URS\VEN_RUAN&DEV_0007&HOST` (V urscx format string
`URSCX:ACPI\VEN_%.4S&DEV_%.4S`). Read the real IDs in Device Manager before freezing the INF. urscx also carries `ACPI\PNP0D15` /
`PCI\CC_0C0330`, which may be compatible IDs it gives the host child, so usbxhci might bind with no INF of ours (I). RUAN0007 is unused (grep, 2026-12-04). Our INF adds those IDs with Needs/Includes of `usbxhci.inf` and of
`ufxsynopsys.inf` section `Install` (not `Install_Qualcomm`): the documented "host/function driver package" route (dual-role architecture page).

Driver `ruanurs.sys` (KMDF 1.15+, links UrsCxStub.lib; our clang-cl chain, driver-build.md):
- `EvtDriverDeviceAdd`: `UrsDeviceInitInitialize(DeviceInit)` → `WdfDeviceCreate` → `URS_CONFIG_INIT(&c, UrsHostInterfaceTypeXhci, EvtFilter)`,
  `c.EvtUrsSetRole = EvtSetRole` → `UrsDeviceInitialize`.
- `EvtDevicePrepareHardware`: map 0x0A600000 (GCTL 0xC110, DCFG 0xC700, QSCRATCH 0xF8810).
  Call `UrsSetHardwareEventSupport(dev, TRUE)` **here** (V verifier string).
  PoFx: register (WDF_POWER_FRAMEWORK_SETTINGS, `EvtDeviceWdmPostPoFxRegisterDevice`) and pass the POHANDLE to `UrsSetPoHandle` (V verifier string: required).
- `EvtFilter(dev, reqList, HostRes, FuncRes)`: append the memory descriptor to both role lists via `UrsIoResourceListAppendDescriptor`
  (I: children need the MMIO, and only the parent owns it in ACPI). The IRQs already sit in the children's `_CRS`.
- `EvtSetRole(Role)`, called by urscx after it has torn down the old child stack (I):
  - Host: QSCRATCH HS_PHY_CTRL &= ~(b20|b28); GCTL PrtCapDir = 1 (+ U2EXIT_LFPS b2 as Qualcomm's SynopsysInitHostConfig, input.md);
    then ask ruanbatt for the boost (below).
  - Function: boost off **first**; GCTL PrtCapDir = 2; DCFG.DEVSPD = 0 (HS); QSCRATCH HS_PHY_CTRL |= b20|b28 (the same as the DBG2 OEM ops and dwc3-msm L6161).
  - None: boost off, PrtCapDir unchanged.
  - Before coding: dump GCTL/GUSB2PHYCFG/QSCRATCH 0x10/0x30 in RuanTest in both UEFI modes (device after MSD, host after UsbHostSwitch)
    and replay any difference. UEFI's UsbConfig StartController may set more than PrtCapDir (input.md L20-30).
- Control device `\\.\RuanUsbRole` (admin only, as RuanUsbPower): `IOCTL_RUANROLE_SET {1=host, 2=device}` →
  `UrsReportHardwareEvent(dev, UrsHardwareEventIdGround | UrsHardwareEventIdFloat)`. `IOCTL_RUANROLE_GET` returns the current role.
  The last role goes in Parameters\Role, and PrepareHardware reports it at start (so the boot role = UEFI menu choice or the last choice).
- VBUS: the simplest choice is to leave it to the **app**, which already talks to ruanbatt `\\.\RuanUsbPower`
  (Program.cs L86-109; IOCTLs 0x80022000/0x80022004, ruanbatt.c L50-51).
  - Order: to device = RuanUsbPower off + OtgAuto 0 → RuanUsbRole device.
  - To host = RuanUsbRole host → RuanUsbPower auto/on.
  - Must stay true: **never boost while in function role**. ruanbatt auto mode turns the boost on when the port looks empty, and a
    replugged PC cable looks empty for a moment (usb-dock.md §6 rules). The driver-to-driver alternative is ruanurs opening RuanUsbPower in EvtSetRole: later.
- Function payload: registry `USBFN` (VID 0x1209/PID test, `CurrentConfiguration=ncm`, `Configurations\ncm\InterfaceList=UsbNcm`) plus
  UsbNcmFnSample built and signed → Linux `cdc_ncm` → the same dnsmasq/NAT/bridge as path A.
  - Fallback if the NCM build stalls: `InterfaceList=GenericUsbFn` plus the TCP relay of usb-function-rdp.md §3c (SSH/RDP only, no LAN passthrough).
- Ruan Fixes: a "USB mode: Host / PC link" segmented control on the USB page. Show the role from GET and refuse "Host" while the PC is
  attached (Rp seen: RuanBattStatus `otg=`).

Path B unknowns, in test order (all RAM-only images):
1. urscx starts the child on ACPI `RUAN0007` with our client (no inbox HID): I. The DPC watchdog on uke was urssynopsys, not urscx.
2. Function stack enumerates on Linux with ufxsynopsys + our QSCRATCH bits (045e/1209 VID in `lsusb`).
3. Function → host → function round trip without a reboot: does xHCI come back (HCRST after PrtCapDir) and does ufx re-attach?
4. Whether a UCM client would be cleaner (real Type-C attach from PM7250B TYPEC 0x150B) needs RE of the UcmCx→urscx link and of
   `RoleSwitchMode`. Not needed for a manual switch.

### What must stay true for today's host-mode (OTG) boots
- Default image/menu unchanged: DSDT_TOUCH USB0 PNP0D10, `UsbHostSwitch(TRUE)` last before StartImage, no DBG2 table, BCD `debug off`
  (or the gate test above passed).
- Never source VBUS in a device-mode boot or role (boost off before device mode, OtgAuto 0).
- Path B replaces USB0 by URS0 only in its own test image until the round-trip test passes.

## Sources
- MS: KDNET USB EEM https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/setting-up-kernel-mode-debugging-over-usb-eem-arm-kdnet
- MS: dual-role architecture https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-dual-role-driver-stack-architecture
- MS: Type-C dual-role bring-up https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/dual-role-controller-bringup-for-a-usb-type-c-system
- MS: UrsReportHardwareEvent https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ursdevice/nf-ursdevice-ursreporthardwareevent ,
  EVT_URS_SET_ROLE https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ursdevice/nc-ursdevice-evt_urs_set_role
- MS: USBFN registry https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-registry-settings-for-a-function-controller-driver
- MS NDIS blog on KDNIC https://learn.microsoft.com/en-us/archive/blogs/ndis/kernel-debugging-over-the-network
- MS NCM driver (host + function, MIT) https://github.com/microsoft/NCM-Driver-for-Windows
- tandasat, KDNET over USB EEM (x64, `loadoptions EEM`) https://tandasat.github.io/blog/windows/2023/03/21/setting-up-kdnet-over-usb-eem-for-bootloader-and-hyper-v-debugging.html
- woa-pipa (Xiaomi Pad 6) https://github.com/nishant713/woa-pipa ; OSR thread https://community.osr.com/t/debugging-drivers-on-arm-machines/58882

## Not checked
- urscx `RoleSwitchMode` / `OsDefaultRoleSwitchMode` / `DisableVBusManagement` semantics, and the UcmCx→urscx binding (no RE done).
- KDNIC throughput, and whether it passes traffic with no debugger attached (first device test).
- Whether KdUsbFnWaitForConnection blocks boot with no host attached.
- Exact meaning of the DBG2 OEM op flags (0x100/0x200) and of QSCRATCH+0xB4 = 0xDEB.
- Building UsbNcmFnSample (C++/DMF) with clang-cl; ruan PHY/clock state after a live role switch.
