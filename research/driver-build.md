# Building Windows ARM64 KMDF drivers on Linux (no VM)

Status 2026-12-03: works. A minimal KMDF 1.33 driver (`windows/tools/kmdf/hello/`) builds to an
ARM64 `.sys` (imports ntoskrnl.exe + WDFLDR.SYS), gets test-signed, and gets a signed `.cat`.
**hello loads on the tablet (26100.1) since the fix in §3**; before it, every driver failed with Code 39.

Route: clang-cl + lld-link (Debian clang 21) with the official WDK/SDK **NuGet packages**. Each
package is a plain zip, so no VM, Visual Studio or EWDK ISO is needed. Signing uses osslsigncode 2.9.
`.cat` files come from our own `makecat.py`.

## 1. One-time setup (downloads live in /DATA/tank/ruan-win/buildenv, untrusted)

```sh
BE=/DATA/tank/ruan-win/buildenv; mkdir -p $BE/dl && cd $BE
V=10.0.26100.6584
for p in microsoft.windows.wdk.arm64 microsoft.windows.sdk.cpp microsoft.windows.sdk.cpp.arm64; do
  curl -sSL -o dl/$p.$V.nupkg https://api.nuget.org/v3-flatcontainer/$p/$V/$p.$V.nupkg; done
for p in wdk.arm64 sdk.cpp sdk.cpp.arm64; do mkdir -p x/$p; (cd x/$p && 7z x -y ../../dl/microsoft.windows.$p.$V.nupkg); done
# The Windows headers include names in the wrong case, so make case-fix symlinks:
K="/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"; . "$K/env.sh"
python3 -I "$K/casefix.py" $BE/casefix $WI/km/crt $WI/km $WI/shared $SI/shared $W/Include/wdf/kmdf/1.33
```

The download is about 310 MB. Where things are:
- km headers: `x/wdk.arm64/c/Include/10.0.26100.0/{km,km/crt,shared}`
- KMDF headers (1.15 to 1.35): `x/wdk.arm64/c/Include/wdf/kmdf/`
- km libs (ntoskrnl, hal, hidclass, HidSpiCx, msgpioclxstub, ...): `x/wdk.arm64/c/Lib/10.0.26100.0/km/ARM64`
- KMDF libs: `x/wdk.arm64/c/Lib/wdf/kmdf/ARM64/1.33`

Most of `shared/` (sal.h, specstrings.h, driverspecs.h) is in the **SDK** package, not the WDK package.

**Re-run casefix.py whenever you add an include dir** (for example spb, hid, gpio headers for the
touch driver). Pass it every include dir in -I order. A missing case symlink looks like a missing header.

## 2. Build + sign

```sh
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"
./build.sh hello ruanhello        # <dir> <name>: compiles <dir>/*.c, needs <dir>/<name>.inf
# extra flags or libs for a real driver:
EXTRA_CFLAGS="/DFOO" EXTRA_LIBS="hidclass.lib" ./build.sh /DATA/tank/ruan-win/touch/ruan-bb ruanbb
```

Output goes to `<dir>/out/`: `<name>.sys` (signed), `.inf`, `.cat` (signed), `.pdb`, and `ruantest.cer`.

What build.sh does (flags are in `env.sh`):
1. `clang-cl --target=aarch64-pc-windows-msvc /kernel /GS- /Zc:wchar_t- -D_ARM64_ -DARM64 -D_WIN64 -D_KERNEL_MODE -DNTDDI_VERSION=0x0A000010 -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33 /imsvc casefix /imsvc km/crt /imsvc km /imsvc shared(WDK,SDK) /imsvc wdf/kmdf/1.33`
2. `lld-link /machine:arm64 /driver /subsystem:native,10.00 /entry:FxDriverEntry /nodefaultlib bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib wmilib.lib wdfldr.lib wdfdriverentry.lib`. lld-link matches lib names case-sensitively, so use lowercase.
3. Test cert: created once in `/DATA/tank/ruan-win/buildenv/cert/` (a self-signed RSA-2048 key with the codeSigning EKU, saved as ruantest.pfx/.crt/.cer, empty pfx password).
4. `osslsigncode sign -pkcs12 ruantest.pfx -pass '' -h sha256 -in x.sys -out x.sys.signed`
5. `python3 -I makecat.py out.cat x.sys x.inf`: writes an unsigned CTL catalog. Its layout is copied from an MS SDK catalog: v1, SHA1 member hashes, PE Authenticode hash for .sys, flat SHA1 for .inf, OSAttr `2:10.0`.
6. Sign the .cat with osslsigncode the same way as step 4.
7. Self-check: `osslsigncode verify -CAfile ruantest.crt -in x.cat` and `osslsigncode verify -catalog x.cat -in x.sys` both print `Succeeded`. osslsigncode cannot verify the .inf member, so check it by hand: its tag equals `sha1sum x.inf` in upper case.

Edit the INF **before** build.sh. Any INF change after the catalog is made breaks the catalog.

## 3. Fixed 2026-12-03: Code 39 / 0xC0000018 and the cert

**Symptom:** all four drivers failed with Code 39, problem status 0xC0000018 (STATUS_CONFLICTING_ADDRESSES),
Kernel-PnP 219, `sc start` = error 487. **Cause:** lld-link sets `IMAGE_DLLCHARACTERISTICS_TERMINAL_SERVER_AWARE`
(0x8000) even with `/driver`, and the kernel image loader rejects a .sys that has it. **Fix:** `/tsaware:no` in env.sh
(DllCharacteristics 0x8160 -> 0x0160, as in Microsoft's ARM64 drivers 0x4160 minus GUARD_CF).
Evidence (hello loaded as a plain kernel service with `sc create/start`, one header change each, re-signed):
| image | result |
|---|---|
| old build; INIT fixed only; `/base:0x1C0000000`; `/guard:cf`; NOT_PAGED on sections; GuardFlags 0 | 487 |
| only bit 0x8000 cleared | RUNNING |
| rebuilt with `/tsaware:no` | RUNNING |
| copy of Microsoft buttonconverter.sys (control) | RUNNING |
| unsigned hello (control) | 577 (signature), so CI runs after the mapping check |
Also fixed: `/section:INIT,d` in lld-link *replaces* the flags (INIT was 0x02000020, no read/execute). Now
`/section:INIT,erd` = 0x62000020 like Microsoft's. It was not the load failure, but it was wrong.

**Cert:** the first test cert was self-signed with `CA:TRUE`. pnputil then fails with 0x80096019
TRUST_E_BASIC_CONSTRAINTS ("A certificate's basic constraint extension has not been observed"). During setup this
was hidden because the RTC read 2024-04-01, before the cert's NotBefore: the packages failed with 0x800B0101 and
went in only as "unsigned, install anyway" (ruanbatt not even that). build.sh now makes a `CA:FALSE` cert with
NotBefore 2020-01-01, NotAfter 2039. The old cert is kept in /DATA/tank/ruan-win/buildenv/cert.old-catrue-20261203
(sha1 ED4CF654...7D28); the new one is sha1 37BAA456...225A.
Both certs still go into Root **and** TrustedPublisher. Without TrustedPublisher a non-interactive pnputil fails.

On device 2026-12-03 ~19:06: new cert in Root + TrustedPublisher, the four packages installed (oem5-8) and all four
devices **Started**. Then `pnputil /restart-device ACPI\RUAN0002\0` hung (device Stopped) and the tablet dropped off
the network. Cause in ruanbatt: BtIoctl passed a WDF request's IRP to BatteryClassIoctl, which completes or pends it
itself, so WDF never saw the request finish and stop/remove waits on it. Fixed (1.0.0.3) the simbatt way:
`WdfDeviceInitAssignWdmIrpPreprocessCallback(IRP_MJ_DEVICE_CONTROL)` hands battc the raw IRP, no WDF queue. Not yet
tested on the device.
Touch package: the repo build.sh copied firmware from a missing `drivers/fw/`, so `set -e` stopped before the
3-file catalog was made, and pnputil said "hash not present in the catalog". It now copies /DATA/tank/ruan-win/touch/fw.

**makecat.py member order (fixed 19:3x):** members were sorted by their DER bytes (length first). Windows looks a
file up by hash in a hash-sorted list, so pnputil failed with E000024B "hash not present in the catalog" whenever the
hashes happened to be out of order (ruanbatt 1.0.0.3). Members are now sorted by hash.
ruanbatt 1.0.0.3 is staged only (oem9, `pnputil /add-driver` without /install), because restarting RUAN0002 under
1.0.0.2 froze the tablet (Event 41/6008). Staging does not switch a device that already has a driver: it changes only
when the device is reinstalled, or when 1.0.0.2 is not running (for example after a boot with the old driver failing).

## 4. On the device

```bat
bcdedit /set testsigning on            & rem then reboot
certutil -addstore Root ruantest.cer
certutil -addstore TrustedPublisher ruantest.cer
pnputil /add-driver ruanhello.inf /install
devcon install ruanhello.inf Root\RuanHello   & rem hello is root-enumerated; devcon.exe (ARM64) is in x/wdk.arm64/c/tools/10.0.26100.0/ARM64/. Real drivers bind to their ACPI HWID instead
```

With testsigning on, the kernel accepts the embedded test signature. PnP accepts the package only with a CA:FALSE
signer (see §3) that is in Root + TrustedPublisher. DbgPrintEx output shows as `ruanhello: DriverEntry`
in DbgView or kd.

## Notes / limits
- The hello INF uses `[Manufacturer] NTarm64.10.0...16299`, `KmdfLibraryVersion = 1.33`, `CatalogFile=`.
  There is no stampinf step: set DriverVer by hand.
- Bump `DriverVer` for every rebuilt package, so pnputil ranks it above the installed one.
- No /INTEGRITYCHECK, no CFG (`/guard:cf`), no InfVerif/ApiValidator run. None of these are needed for test-signed loading.
- If a VM is ever needed (InfVerif, Inf2Cat, kd), the alternative is the EWDK ISO in a Windows VM. libvirt/qemu and KVM (vmx) are available on this PC.
