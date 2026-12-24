# Restart hang (~10 min, then reset) — root cause (2026-12-10 evening)

[V] The shutdown hang is a **bugcheck 0xA0 / 0xF0** ("failed to complete a power transition in time"): Arg2 6 (shutdown/reset), Arg3 0xd.
Minidumps in `C:\Windows\Minidump` (12-07 ×2, 12-09, 12-10 04:42): all four show the same blocked thread:
`nt!KeWaitForSingleObject` ← **`qcsubsys7280+0x220bc`** (installed sha256 44ac9d58…, same as /DATA/tank/ruan-win/modem/m2/qcsubsys7280).
(The 12-10 04:07 dump is a different crash, 0x1000007E in ufxsynopsys: agy's uefi-all3 USB-function work. Not related.)
Analysis: WinDbg ARM64 cdb copied to the tablet at `C:\ruan\dbg` (from the windbg msixbundle), symbols in `C:\ruan\sym`;
`cdb -z <dmp> -c ".load C:\ruan\dbg\winext\ext.dll;!analyze -v;q"` (the gallery `!analyze` fails without the .load).

## Disassembly (llvm-objdump; rea/rizin not available)
- Function 0x140021cb0 (size 0x5e0): gets the WDF context of its handle argument, needs ctx+0xad8 != 0, sets ctx+0xad0 = 1, calls two
  WDF functions (table offsets 0x9c8 / 0x9d0) on ctx+0xad8, logs WPP id 221, then
  `KeWaitForSingleObject(ctx+0x4e8, 0, 0, 0, NULL)`: **an endless wait, no timeout**.
- The only `KeSetEvent(ctx+0x4e8)` is in function 0x1400d57f0 (PAGE section; WPP ids 537/538), a WDF callback on the same context.
- Registry strings in the driver (maybe useful knobs, not yet traced): `ChildRemovalTimeout`, `DisableTimeoutForWaitStates`, `TestTimeout`,
  `ForceSendPmicShutdownEnabled`, `RPE_PreShutdownClientList`, `WaitForD0Entry`.

## Bisect test T1 (2026-12-10 ~19:40)
uefi-all4, modem **never started** this boot (RuanMpssBoot disabled, SMEM 428/435 = 0), ruanwddm off → `shutdown /r /f /t 0`:
**still hung: 616 s to fastboot** [V]. So a running/crashed modem is not required for the hang.
Instances of the `qcsubsys` service: Service Manager (QCOM0A1E), Modem/AMSS (QCOM0A1C), ADSP (QCOM0A1B), Dependency (QCOM0A20), WPSS (QCOM0AE2).
The GPU-only image restarted in 18 s (no AMSS device). Prime suspect: the QCOM0A1C (modem) instance whose subsystem Windows never booted
itself (PIL), so it never gets the state callback 0x1400d57f0 that sets the event.

## Next
1. T2: `pnputil /disable-device "ACPI\QCOM0A1C\2&DABA3FF&0"` then restart; fast = the modem instance is the culprit.
2. Then find which notification sets ctx+0x4e8 (what calls 0x1400d57f0), and either deliver it (ruanipab / ACPI) or drop the AMSS device
   from the shutdown path (only if the modem boot does not need it).
