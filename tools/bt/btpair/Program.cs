// btpair: pair / unpair / show one Bluetooth device by WinRT DeviceInformation id (as printed by bt-scan.ps1).
// Usage: btpair.exe <device id> [pair|unpair|info]. Pairing accepts every request (ConfirmOnly / Just Works / pin match).
using Windows.Devices.Enumeration;

if (args.Length < 1) { Console.WriteLine("usage: btpair <device id> [pair|unpair|info]"); return 2; }
string mode = args.Length > 1 ? args[1] : "pair";
var di = await DeviceInformation.CreateFromIdAsync(args[0]);
Console.WriteLine($"device '{di.Name}' paired={di.Pairing.IsPaired} canPair={di.Pairing.CanPair} level={di.Pairing.ProtectionLevel}");
if (mode == "info") return 0;
if (mode == "unpair") { var u = await di.Pairing.UnpairAsync(); Console.WriteLine($"unpair: {u.Status}"); return u.Status == DeviceUnpairingResultStatus.Unpaired ? 0 : 1; }
var c = di.Pairing.Custom;
c.PairingRequested += (_, e) => { Console.WriteLine($"request: {e.PairingKind} pin='{e.Pin}' -> accept"); e.Accept(); };
var r = await c.PairAsync(DevicePairingKinds.ConfirmOnly | DevicePairingKinds.ConfirmPinMatch | DevicePairingKinds.DisplayPin, DevicePairingProtectionLevel.None);
Console.WriteLine($"pair: {r.Status} protection={r.ProtectionLevelUsed}");
return r.Status == DevicePairingResultStatus.Paired || r.Status == DevicePairingResultStatus.AlreadyPaired ? 0 : 1;
