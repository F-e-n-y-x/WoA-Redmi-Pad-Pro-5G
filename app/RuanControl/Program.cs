using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

static class Program
{
    const string ErrLog = @"C:\ProgramData\ruan\ruancontrol-errors.txt";
    const string ShowEvent = "RuanControl.show";
    [DllImport("user32.dll")] static extern bool AllowSetForegroundWindow(int pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string name);   // -1 = ASFW_ANY: the running instance may take the foreground

    [STAThread]
    static void Main(string[] args)
    {
        bool tray = Array.IndexOf(args, "--tray") >= 0;
        Trace($"start {string.Join(' ', args)} pid {Environment.ProcessId} session {System.Diagnostics.Process.GetCurrentProcess().SessionId}");
        AppDomain.CurrentDomain.ProcessExit += (_, _) => Trace("exit");
        using var single = new Mutex(true, "RuanControl.single", out bool first);
        if (!first)
        {
            Trace("second instance: hand over and exit");
            // Second start without --tray (Start menu, Explorer): bring the running window up.
            if (!tray) try { AllowSetForegroundWindow(-1); using var ev = EventWaitHandle.OpenExisting(ShowEvent); ev.Set(); } catch { }
            return;
        }
        Trace("mutex ok");
        if (tray)   // logon start: the window/tray icon were built before the shell was up and the process died silently (2026-12-10)
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            while (FindWindowW("Shell_TrayWnd", null) == IntPtr.Zero && sw.ElapsedMilliseconds < 60000) Thread.Sleep(500);
            Trace($"shell wait {sw.ElapsedMilliseconds} ms (taskbar {(FindWindowW("Shell_TrayWnd", null) != IntPtr.Zero ? "up" : "NOT up")})");
        }
        using var show = new EventWaitHandle(false, EventResetMode.AutoReset, ShowEvent);
        Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException);
        Application.ThreadException += (_, e) => { Log(e.Exception); MessageBox.Show(e.Exception.Message, "Ruan Fixes", MessageBoxButtons.OK, MessageBoxIcon.Error); };
        AppDomain.CurrentDomain.UnhandledException += (_, e) => Log(e.ExceptionObject as Exception);
        ApplicationConfiguration.Initialize();
        Trace("app config ok");
        Theme.Load();
        Trace("theme ok");
        Application.AddMessageFilter(new TouchPan());
        var form = new MainForm(tray);
        Trace("form ready");
        ThreadPool.RegisterWaitForSingleObject(show, (_, _) => form.BeginInvoke(form.ShowMain), null, -1, false);
        Application.Run(form);
    }

    // Start/exit trail (logon start returned -1 with no error, 2026-12-10). Kept small: reset when over 64 KB.
    const string StartLog = @"C:\ProgramData\ruan\ruancontrol-start.txt";
    public static void Trace(string m)
    {
        try { var f = new FileInfo(StartLog); if (f.Exists && f.Length > 65536) f.Delete(); Directory.CreateDirectory(f.DirectoryName); File.AppendAllText(StartLog, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} {m}\r\n"); } catch { }
    }

    public static void Log(Exception ex)
    {
        try { Directory.CreateDirectory(Path.GetDirectoryName(ErrLog)); File.AppendAllText(ErrLog, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss} {ex}\r\n"); } catch { }
    }
}

// ---- Brightness: ruanbacklight (ACPI\RUAN0004) control device, IOCTL get/set percent (research/buttons-backlight.md) ----
static class Backlight
{
    const uint IoctlGet = 0x80012000, IoctlSet = 0x80012004;
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sa, uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, uint[] inBuf, int inLen, uint[] outBuf, int outLen, out int ret, IntPtr ov);

    public static int? Known;                      // last value read or written; null until the first user action
    public static event Action<int, uint> Changed; // percent, chip level

    // Opening the handle touches no hardware (the driver has no create callback), so it doubles as the presence check.
    public static SafeFileHandle Open()
    {
        var h = CreateFile(@"\\.\RuanBacklight", 0xC0000000 /* GENERIC_READ|WRITE */, 3, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0, IntPtr.Zero);
        if (h.IsInvalid) throw new Exception($"backlight driver not present (\\\\.\\RuanBacklight, error {Marshal.GetLastWin32Error()})");
        return h;
    }
    static uint[] Ioctl(uint code, uint[] inBuf)
    {
        using var h = Open();
        var outBuf = new uint[2];
        if (!DeviceIoControl(h, code, inBuf, inBuf == null ? 0 : 4, outBuf, 8, out _, IntPtr.Zero))
            throw new Exception($"backlight IOCTL failed (error {Marshal.GetLastWin32Error()}); see RuanBacklightStatus");
        return outBuf;
    }
    // GET is a read (it does set up the GENI I2C engine): only on a user action (window/flyout opened, hotkey).
    public static (int pct, uint level) Get() { var r = Ioctl(IoctlGet, null); Known = (int)Math.Min(r[0], 100u); return (Known.Value, r[1]); }
    // SET from a user action (slider, hotkey, power key) and once at logon: Restore() re-applies the last saved value (user, 2026-12-10).
    // Power key only: chip level 0 (dark). ruanbacklight 1.0.0.4+; Known stays, a later Set restores.
    public static void Off() => Ioctl(IoctlSet, new[] { 0xFFFFFFFFu });
    public static void Set(int pct)
    {
        var r = Ioctl(IoctlSet, new[] { (uint)pct }); Known = pct;
        try { File.WriteAllText(SaveFile, pct.ToString()); } catch (Exception ex) { Program.Log(ex); }
        Changed?.Invoke(pct, r[1]);
    }
    // A file, not the registry: on 2026-12-10 both HKCU and HKLM\SOFTWARE writes were lost across a fast reset, files were not.
    const string SaveFile = @"C:\ProgramData\ruan\brightness.txt";
    // Logon: last saved percent, floored at 10 % so a near-black value never comes back. No saved value -> no IOCTL.
    public static void Restore()
    {
        if (File.Exists(SaveFile) && int.TryParse(File.ReadAllText(SaveFile).Trim(), out int v)) { Set(Math.Clamp(v, 10, 100)); Program.Trace($"brightness restored {v} %"); }
        else Program.Trace("brightness: nothing saved");
    }
}

// ---- USB-C port power (PM7250B OTG boost): ruanbatt 1.0.0.5+ \\.\RuanUsbPower (research/usb-dock.md §6) ----
static class UsbPower
{
    const uint IoctlGet = 0x80022000, IoctlSet = 0x80022004;
    public const int Off = 0, On = 1, Auto = 2;
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sa, uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, byte[] inBuf, int inLen, byte[] outBuf, int outLen, out int ret, IntPtr ov);

    // RUAN_USBPWR in ruanbatt.c: 11 ULONGs + CHAR last[64]
    public sealed record State(int Mode, bool Boost, bool Source, bool Usbin, int Fault, int Retries, bool GaveUp, bool CanWrite, bool Read, uint Raw1, uint Raw2, string Last)
    {
        public string Summary => !Read ? "Registers not readable." : !CanWrite ? "No write access to the boost (DCDC not owned by EE 0)." :
            Boost ? "On: the tablet powers the USB-C port (5 V)." : Source || Usbin ? "Off: a dock, charger or PC powers the port." : "Off: no power on the port.";
        public string ModeText => Mode == Auto ? "automatic" : Mode == On ? "manual on" : "manual off";
        public string Detail => $"Mode {ModeText}. Last: {Last}." + (Fault != 0 ? $" Fault bits {Fault}." : "") + (GaveUp ? " Gave up after 3 fault retries (re-plug or switch on)." : Retries > 0 ? $" Retries {Retries}/3." : "") +
            $"\nregs 40/10/52/53 = {Raw1:X8}, t06/t0b/t44/u10 = {Raw2:X8}";
    }

    static State Call(uint code, int? mode)
    {
        using var h = CreateFile(@"\\.\RuanUsbPower", 0xC0000000 /* GENERIC_READ|WRITE */, 3, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0, IntPtr.Zero);
        if (h.IsInvalid) throw new Exception($"USB power control not present (needs ruanbatt 1.0.0.5: \\\\.\\RuanUsbPower, error {Marshal.GetLastWin32Error()}).");
        var outBuf = new byte[108]; var inBuf = mode is int m ? BitConverter.GetBytes(m) : null;
        if (!DeviceIoControl(h, code, inBuf, inBuf?.Length ?? 0, outBuf, outBuf.Length, out _, IntPtr.Zero))
        {
            int err = Marshal.GetLastWin32Error();
            throw new Exception(err switch
            {
                170 => "Not switched on: a dock, charger or PC already powers the USB-C port (never two sources on VBUS).",
                21 => "The driver cannot switch the boost (no write access); see the battery driver status.",
                5 => "Access denied: Ruan Fixes must run as administrator.",
                _ => $"USB power IOCTL failed (error {err}); see the battery driver status.",
            });
        }
        uint U(int i) => BitConverter.ToUInt32(outBuf, 4 * i);
        string last = Encoding.ASCII.GetString(outBuf, 44, 64).Split('\0')[0];
        return new State((int)U(1), U(2) != 0, U(3) != 0, U(4) != 0, (int)U(6), (int)(U(7) & 0xFF), (U(7) & 0x100) != 0, (U(8) & 1) != 0, (U(8) & 2) != 0, U(9), U(10), last);
    }
    // GET reads PMIC status registers only; called on user actions and while the USB page is open.
    public static State Get() => Call(IoctlGet, null);
    public static State Set(int mode) => Call(IoctlSet, mode);

    // Turning the port off also drops USB Ethernet, so SSH/RDP over it.
    public static bool ConfirmOff(IWin32Window owner) => MessageBox.Show(owner,
        "Turn USB power off?\n\nEverything on the OTG adapter or unpowered hub loses power: keyboard, mouse, USB Ethernet, and with it Remote Desktop and SSH over that adapter.",
        "Ruan Fixes", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) == DialogResult.Yes;
}

// A finger drag fires a value per pixel: send at most every 50 ms, plus the last value on release (I2C writes stay few).
sealed class Coalesce
{
    readonly System.Windows.Forms.Timer timer = new() { Interval = 50 };
    readonly Action<int> send; int pending = -1;
    public Coalesce(Action<int> send) { this.send = send; timer.Tick += (_, _) => { if (pending >= 0) Flush(); else timer.Stop(); }; }
    public void Push(int v) { pending = v; if (!timer.Enabled) { Flush(); timer.Start(); } }
    // pending is cleared on every attempt, so a failed SET is not retried (writes stay tied to user input).
    public void Flush() { int v = pending; pending = -1; if (v >= 0 && v != Backlight.Known) send(v); }
}

// ---- Rotation: research/rotation.md §3 (BasicDisplay offers Rotate90/180/270; DMDO_n = n*90 deg counter-clockwise) ----
static class Rotation
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct DEVMODE   // Marshal.SizeOf must be 220 (DEVMODEW)
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields;
        public int dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
        public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency,
            dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplaySettingsW(string dev, int mode, ref DEVMODE dm);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int ChangeDisplaySettingsExW(string dev, ref DEVMODE dm, IntPtr hwnd, uint flags, IntPtr lp);
    [DllImport("user32.dll")] static extern int GetDisplayConfigBufferSizes(uint flags, out uint paths, out uint modes);
    [DllImport("user32.dll")] static extern int QueryDisplayConfig(uint flags, ref uint nPaths, byte[] paths, ref uint nModes, byte[] modes, IntPtr topology);
    [DllImport("user32.dll")] static extern int SetDisplayConfig(uint nPaths, byte[] paths, uint nModes, byte[] modes, uint flags);
    public const string Log = @"C:\ProgramData\ruan\rotation-log.txt";

    public static int Current()
    {
        var dm = new DEVMODE { dmSize = 220 };
        return Marshal.SizeOf<DEVMODE>() == 220 && EnumDisplaySettingsW(null, -1, ref dm) ? dm.dmDisplayOrientation & 3 : 0;
    }

    // ChangeDisplaySettingsEx result: 0 OK, 1 restart needed, -1 failed, -2 bad mode; -99 = could not read the current mode.
    static int RotateCds(int dmdo)
    {
        if (Marshal.SizeOf<DEVMODE>() != 220) return -98;
        var dm = new DEVMODE { dmSize = 220 };
        if (!EnumDisplaySettingsW(null, -1 /* ENUM_CURRENT_SETTINGS */, ref dm)) return -99;
        if (((dm.dmDisplayOrientation ^ dmdo) & 1) != 0) (dm.dmPelsWidth, dm.dmPelsHeight) = (dm.dmPelsHeight, dm.dmPelsWidth);
        dm.dmDisplayOrientation = dmdo;
        dm.dmFields = 0x80 | 0x80000 | 0x100000;   // DM_DISPLAYORIENTATION | DM_PELSWIDTH | DM_PELSHEIGHT
        return ChangeDisplaySettingsExW(null, ref dm, IntPtr.Zero, 0x1 /* CDS_UPDATEREGISTRY */, IntPtr.Zero);
    }

    // Fallback: CCD API. DISPLAYCONFIG_PATH_INFO is 72 bytes, targetInfo.rotation at +40 (1 = identity .. 4 = 270); mode info 64 bytes.
    static int RotateCcd(int dmdo)
    {
        const uint QdcOnlyActive = 2, Apply = 0x80, UseSupplied = 0x20, Save = 0x200, AllowChanges = 0x400;
        int rc = GetDisplayConfigBufferSizes(QdcOnlyActive, out uint np, out uint nm);
        if (rc != 0) return rc;
        var paths = new byte[72 * np]; var modes = new byte[64 * nm];
        rc = QueryDisplayConfig(QdcOnlyActive, ref np, paths, ref nm, modes, IntPtr.Zero);
        if (rc != 0 || np == 0) return rc != 0 ? rc : -97;
        BitConverter.GetBytes(dmdo + 1).CopyTo(paths, 40);   // shortcut: first active path only (the panel is the only display)
        return SetDisplayConfig(np, paths, nm, modes, Apply | UseSupplied | Save | AllowChanges);
    }

    // Returns the result line shown in the UI; the same line goes to the rotation log with the session id.
    public static string Rotate(int dmdo, string name)
    {
        int cds = RotateCds(dmdo), ccd = 0;
        string line = $"{name}: ChangeDisplaySettingsEx rc={cds}";
        if (cds != 0 && cds != 1) { ccd = RotateCcd(dmdo); line += $", SetDisplayConfig fallback rc={ccd}"; }
        bool ok = cds == 0 || (cds != 1 && ccd == 0);
        try { File.AppendAllText(Log, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss} session {Process.GetCurrentProcess().SessionId} {line}\r\n"); } catch { }
        return line + (ok ? " (OK)" : cds == 1 ? " (restart needed)" : " (failed)");
    }
}

// ---- Battery: ruanbatt (ACPI\RUAN0002) status line, rewritten by the driver every 10 s (research/battery.md) ----
static class Battery
{
    const string BattEnum = @"SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0002";
    public static string Status()
    {
        using var dev = Registry.LocalMachine.OpenSubKey(BattEnum);
        if (dev == null) return "No battery device (ACPI\\RUAN0002): boot uefi-daily.img (DSDT with BAT0).";
        var lines = dev.GetSubKeyNames().Select(id =>
        {
            using var p = dev.OpenSubKey(id + @"\Device Parameters");
            return p?.GetValue("RuanBattStatus") is string v ? $"{id}: {v}" : $"{id}: no RuanBattStatus value (ruanbatt not installed or not started)";
        });
        return string.Join("\r\n", lines);
    }
    // Percent from the driver line (pct=NN), else what Windows reports; plugged = usb=1 / AC online.
    public static (int? pct, bool plugged) Level()
    {
        string s = ""; try { s = Status(); } catch { }
        var m = Regex.Match(s, @"pct=(\d+)");
        var ps = SystemInformation.PowerStatus;
        int? pct = m.Success ? int.Parse(m.Groups[1].Value) : ps.BatteryLifePercent <= 1 ? (int)Math.Round(ps.BatteryLifePercent * 100) : null;
        return (pct, s.Contains("usb=1") || ps.PowerLineStatus == PowerLineStatus.Online);
    }
    public static string Glyph(int? pct, bool plugged) => ((char)((plugged ? 0xEBAB : 0xEBA0) + Math.Clamp((pct ?? 50) / 10, 0, 10))).ToString();
}

sealed class Hotkeys : NativeWindow
{
    [DllImport("user32.dll", SetLastError = true)] static extern bool RegisterHotKey(IntPtr h, int id, uint mods, uint vk);
    [DllImport("user32.dll")] static extern bool UnregisterHotKey(IntPtr h, int id);
    const string Key = @"HKEY_CURRENT_USER\Software\RuanControl";   // not ruan.cfg: UEFI counts unknown keys as bad lines
    public event Action<int> Step;
    public Hotkeys() => CreateHandle(new CreateParams());
    public static bool Wanted { get => Registry.GetValue(Key, "Hotkeys", 1) is not int v || v != 0; set => Registry.SetValue(Key, "Hotkeys", value ? 1 : 0, RegistryValueKind.DWord); }
    // Win+Ctrl+Up/Down, no MOD_NOREPEAT: holding the keys repeats.
    public string Apply(bool on)
    {
        UnregisterHotKey(Handle, 1); UnregisterHotKey(Handle, 2);
        if (!on) return "Off.";
        bool up = RegisterHotKey(Handle, 1, 0x2 | 0x8, 0x26), down = RegisterHotKey(Handle, 2, 0x2 | 0x8, 0x28);
        return up && down ? "Win + Ctrl + Up / Down: brightness ±10 % with an on-screen indicator."
                          : $"Could not register Win + Ctrl + {(up ? "Down" : "Up")} (error {Marshal.GetLastWin32Error()}): another app owns it.";
    }
    protected override void WndProc(ref Message m)
    {
        if (m.Msg == 0x312 /* WM_HOTKEY */) Step?.Invoke((int)m.WParam == 1 ? 10 : -10);
        base.WndProc(ref m);
    }
}

// ---- Power key, Android style (user 2026-12-05): press = lock + backlight off, press again = backlight back on (lock screen).
// No sleep state exists here (no S3, no S0ix), so this is the screen-off. ruanbuttons 1.0.0.4+ rewrites "presses pwr=N" in its
// Device Parameters on every key change (chatter already filtered there); RegNotifyChangeKeyValue wakes us on that write.
// Windows' own power-button action must stay "Do nothing" (the driver still reports HID System Power Down).
// Touch input off while the power key has the screen dark (user 2026-12-05: touch still worked with the backlight off).
// Only the HID touch-screen collection(s) under ACPI\RUAN0001 are disabled: the bit-bang SPI controller driver keeps running.
// Not persistent (no CM_DISABLE_PERSIST): a reboot always brings touch back.
static class TouchInput
{
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)] static extern int CM_Get_Device_ID_List_SizeW(out int len, string filter, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)] static extern int CM_Get_Device_ID_ListW(string filter, char[] buf, int len, int flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)] static extern int CM_Locate_DevNodeW(out int dn, string id, int flags);
    [DllImport("cfgmgr32.dll")] static extern int CM_Disable_DevNode(int dn, int flags);
    [DllImport("cfgmgr32.dll")] static extern int CM_Enable_DevNode(int dn, int flags);

    public static void Set(bool on)
    {
        if (CM_Get_Device_ID_List_SizeW(out int len, "HID", 1 /* CM_GETIDLIST_FILTER_ENUMERATOR */) != 0) return;
        var buf = new char[len];
        if (CM_Get_Device_ID_ListW("HID", buf, len, 1) != 0) return;
        foreach (var id in new string(buf).Split('\0'))
        {
            if (!id.StartsWith(@"HID\RUAN0001\", StringComparison.OrdinalIgnoreCase) || CM_Locate_DevNodeW(out int dn, id, 0) != 0) continue;
            int cr = on ? CM_Enable_DevNode(dn, 0) : CM_Disable_DevNode(dn, 0x1 | 0x4 /* ABSOLUTE | UI_NOT_OK */);
            if (cr != 0) Program.Log(new Exception($"touch {(on ? "enable" : "disable")} {id}: CR {cr}"));
        }
    }
}

sealed class PowerKey
{
    const string Path = @"SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0003\0\Device Parameters";
    const string Key = @"HKEY_CURRENT_USER\Software\RuanControl";
    [DllImport("advapi32.dll")] static extern int RegNotifyChangeKeyValue(SafeRegistryHandle h, bool sub, uint filter, IntPtr ev, bool async);
    [DllImport("user32.dll")] static extern bool LockWorkStation();
    public static bool Wanted { get => Registry.GetValue(Key, "PowerKey", 1) is not int v || v != 0; set => Registry.SetValue(Key, "PowerKey", value ? 1 : 0, RegistryValueKind.DWord); }
    readonly Control ui; int? saved; long last;

    public PowerKey(Control ui) { this.ui = ui; try { TouchInput.Set(true); } catch (Exception ex) { Program.Log(ex); } new Thread(Watch) { IsBackground = true, Name = "PowerKey" }.Start(); }

    static long Presses(RegistryKey k)
    {
        var m = Regex.Match(k.GetValue("RuanButtonsStatus") as string ?? "", @"pwr=(\d+)");
        return m.Success ? long.Parse(m.Groups[1].Value) : -1;
    }
    void Watch()
    {
        try
        {
            using var k = Registry.LocalMachine.OpenSubKey(Path);
            if (k == null) return;   // no buttons driver
            long seen = Presses(k);
            while (RegNotifyChangeKeyValue(k.Handle, false, 4 /* REG_NOTIFY_CHANGE_LAST_SET */, IntPtr.Zero, false) == 0)
            {
                long n = Presses(k);
                if (n > seen && seen >= 0) ui.BeginInvoke(Toggle);
                seen = n;   // also follows a counter reset (driver restart)
            }
        }
        catch (Exception ex) { Program.Log(ex); }
    }
    void Toggle()
    {
        if (!Wanted) return;
        long now = Environment.TickCount64;
        if (now - last < 600) return;   // second guard behind the driver's lockout
        last = now;
        try
        {
            if (saved == null)
            {
                saved = Math.Max(Backlight.Known ?? Backlight.Get().pct, 20);   // never restore to a near-black screen
                LockWorkStation();
                Backlight.Off();
                TouchInput.Set(false);
            }
            else { int p = saved.Value; saved = null; TouchInput.Set(true); Backlight.Set(p); }
        }
        catch (Exception ex) { saved = null; try { TouchInput.Set(true); } catch { } Program.Log(ex); }
    }
}

sealed class MainForm : Form
{
    readonly NotifyIcon tray = new() { Text = "Ruan Fixes", Visible = true };
    readonly List<Action> refreshers = new();
    readonly Panel rail = new() { Dock = DockStyle.Left }, host = new() { Dock = DockStyle.Fill };
    readonly List<(NavItem nav, Stack page, Action enter)> pages = new();
    readonly Flyout flyout; readonly Osd osd = new(); readonly Hotkeys hotkeys = new();
    PowerKey powerKey;
    Row espRow; bool exiting, startHidden, loading, placed;
    int autoRestartIdx; // shutdown timers cannot be queried, so remember what we set

    public MainForm(bool hidden)
    {
        startHidden = hidden;
        Text = "Ruan Fixes";
        AutoScaleMode = AutoScaleMode.None;
        StartPosition = FormStartPosition.Manual;
        MinimumSize = new Size(Theme.D(this, 360), Theme.D(this, 480));
        Controls.Add(host); Controls.Add(rail);
        rail.Layout += (_, _) => LayoutRail();
        rail.Paint += (_, e) =>
        {
            if (rail.Width > Theme.D(this, 100))
                TextRenderer.DrawText(e.Graphics, "Ruan Fixes", Theme.Semi(this, 13), new Rectangle(Theme.D(this, 20), 0, rail.Width, Theme.D(this, 56)), Theme.Text2,
                    TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
        };

        Program.Trace("ctor: pages");
        DisplayPage(); BatteryPage(); UsbPage(); RemotePage(); DriversPage(); SystemPage(); LogsPage();
        Program.Trace("ctor: pages ok");

        flyout = new Flyout(ShowMain);
        hotkeys.Step += StepBrightness;
        string hk = hotkeys.Apply(Hotkeys.Wanted);
        hotkeyRow.Desc = hk;

        var menu = new ContextMenuStrip();
        menu.Items.Add("Open Ruan Fixes", null, (_, _) => ShowMain());
        menu.Items.Add("Restart now", null, (_, _) => Safe(RestartNow));
        menu.Items.Add("Exit", null, (_, _) => { exiting = true; tray.Visible = false; Application.Exit(); });
        tray.ContextMenuStrip = menu;
        tray.MouseClick += (_, e) => { if (e.Button == MouseButtons.Left) flyout.Toggle(); };
        tray.DoubleClick += (_, _) => ShowMain();

        Backlight.Changed += (p, l) => { brightBar.SetSilent(p); brightBar.Enabled = true; brightRow.Desc = $"{p} % (chip level {l})"; };
        SystemEvents.UserPreferenceChanged += (_, e) => { if (IsHandleCreated) BeginInvoke(ApplyTheme); };
        SystemEvents.DisplaySettingsChanged += (_, _) => { if (IsHandleCreated) BeginInvoke(Place); };
        Program.Trace("ctor: handle");
        _ = Handle;   // hidden start never creates one, but the show event and system events need BeginInvoke
        Program.Trace("ctor: powerkey");
        powerKey = new PowerKey(this);
        if (hidden)   // logon start: restore the last brightness once, a few seconds after the desktop is up
        {
            var t = new System.Windows.Forms.Timer { Interval = 3000 };
            t.Tick += (_, _) => { t.Dispose(); try { Backlight.Restore(); } catch (Exception ex) { Program.Log(ex); } };
            t.Start();
        }
        ApplyTheme();
        Place();
        Select(0);
        Reload();
    }

    protected override void SetVisibleCore(bool value) => base.SetVisibleCore(!startHidden && value);
    public void ShowMain()
    {
        startHidden = false; Reload();
        if (!placed) Place();
        Show(); if (WindowState == FormWindowState.Minimized) WindowState = FormWindowState.Normal; Activate();
    }
    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        if (!exiting && e.CloseReason == CloseReason.UserClosing) { e.Cancel = true; Hide(); }
        base.OnFormClosing(e);
    }
    protected override void OnHandleCreated(EventArgs e) { base.OnHandleCreated(e); Theme.Frame(this, 2); }
    protected override void OnDpiChanged(DpiChangedEventArgs e) { base.OnDpiChanged(e); ApplyTheme(); }
    protected override void OnResize(EventArgs e)
    {
        int w = ClientSize.Width < Theme.D(this, 640) ? Theme.D(this, 64) : Theme.D(this, 240);
        if (rail.Width != w) rail.Width = w;
        base.OnResize(e);
    }

    // Fit the window to the (possibly rotated) work area: portrait 1600x2560 or landscape.
    void Place()
    {
        var wa = Screen.FromControl(this).WorkingArea; int m = Theme.D(this, 16);
        var size = new Size(Math.Min(Theme.D(this, 880), wa.Width - 2 * m), Math.Min(Theme.D(this, 1200), wa.Height - 2 * m));
        if (!placed || !wa.Contains(Bounds)) Bounds = new Rectangle(wa.X + (wa.Width - size.Width) / 2, wa.Y + (wa.Height - size.Height) / 2, size.Width, size.Height);
        placed = true;
    }

    void ApplyTheme()
    {
        Theme.Load();
        BackColor = rail.BackColor = host.BackColor = Theme.Bg;
        Font = Theme.Body(this);
        foreach (var p in pages) { p.page.BackColor = Theme.Bg; Theme.Apply(p.page); }
        Theme.Apply(rail);
        Theme.Frame(this, 2);
        flyout?.ApplyTheme();
        var old = tray.Icon; tray.Icon = TrayIcon(); old?.Dispose();
        LayoutRail();
    }

    [DllImport("user32.dll")] static extern bool DestroyIcon(IntPtr h);
    Icon TrayIcon()
    {
        var f = Theme.Icon(this, 14);
        if (f.Name == "Segoe UI") return (Icon)SystemIcons.Shield.Clone();
        bool light = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "SystemUsesLightTheme", 0) is int v && v == 1;
        int s = Theme.D(this, 16);
        using var bmp = new Bitmap(s, s);
        using (var g = Graphics.FromImage(bmp))
        {
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
            using var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
            g.DrawString("\uE706", f, light ? Brushes.Black : Brushes.White, new RectangleF(0, 0, s, s), sf);
        }
        IntPtr h = bmp.GetHicon();
        var icon = (Icon)Icon.FromHandle(h).Clone(); DestroyIcon(h);
        return icon;
    }

    // ---- navigation ----
    Stack Page(string glyph, string title, Action enter = null)
    {
        var nav = new NavItem(glyph, title);
        var page = new Stack { Dock = DockStyle.Fill };
        page.Add(new Header(title, true));
        int idx = pages.Count;
        nav.Click += (_, _) => Select(idx);
        pages.Add((nav, page, enter));
        rail.Controls.Add(nav);
        return page;
    }
    void Select(int idx)
    {
        host.SuspendLayout(); host.Controls.Clear(); host.Controls.Add(pages[idx].page); host.ResumeLayout();
        for (int i = 0; i < pages.Count; i++) { pages[i].nav.Selected = i == idx; pages[i].nav.Invalidate(); }
        pages[idx].page.ScrollTo(0);
        if (pages[idx].enter != null) Safe(pages[idx].enter);
    }
    void LayoutRail()
    {
        bool compact = rail.Width <= Theme.D(this, 100);
        int y = Theme.D(this, 56);
        foreach (var (nav, _, _) in pages)
        {
            nav.Compact = compact;
            nav.SetBounds(Theme.D(this, 4), y, rail.Width - Theme.D(this, 8), Theme.D(this, 48));
            y += Theme.D(this, 52);
        }
        rail.Invalidate();
    }

    // ---- entry builders: same get/set contract as before, touch-size controls ----
    void Choice(Segmented box, Func<int> get, Action<int> set)
    {
        box.SelectedIndexChanged += (_, _) => { if (!loading) Safe(() => set(box.SelectedIndex)); };
        refreshers.Add(() => box.SelectedIndex = get());
    }
    void Switch(Toggle t, Func<bool> get, Action<bool> set)
    {
        t.CheckedChanged += (_, _) => { if (!loading) Safe(() => set(t.Checked)); };
        refreshers.Add(() => t.Checked = get());
    }

    void Reload()
    {
        cfg = null;
        try { using var esp = Esp.Mount(); cfg = esp.Read(); espRow.Desc = "ESP found. Changes here apply at the next boot."; }
        catch (Exception ex) { espRow.Desc = "ESP: " + ex.Message; }
        loading = true;
        foreach (var r in refreshers) try { r(); } catch { }
        loading = false;
    }

    void Safe(Action a)
    {
        try { a(); }
        catch (Exception ex) { MessageBox.Show(this, ex.Message, "Ruan Fixes", MessageBoxButtons.OK, MessageBoxIcon.Error); Reload(); }
    }

    // ---- ESP settings ----
    RuanCfg cfg;
    string CfgGet(string key, string def) => cfg?.Get(key, def) ?? def;
    void CfgSet(string key, string value)
    {
        using var esp = Esp.Mount();
        cfg = esp.Read();
        cfg.Set(key, value);
        esp.Write(cfg);
    }

    void OpenCfg()
    {
        var esp = Esp.Mount();
        try { esp.Write(esp.Read()); }   // creates \ruan\ruan.cfg if missing, content unchanged
        catch { esp.Dispose(); throw; }
        var p = Process.Start("notepad.exe", "\"" + esp.CfgPath + "\"");
        // Keep the letter mounted until Notepad closes, then unmount and re-read.
        Task.Run(() => { p.WaitForExit(); esp.Dispose(); BeginInvoke(Reload); });
    }

    // ---- system ----
    void SetAutoRestart(int idx)
    {
        Run("shutdown", "/a", allowFail: true); // fails when nothing is pending
        autoRestartIdx = idx;
        int[] minutes = { 0, 15, 30, 60 };
        if (minutes[idx] > 0) Run("shutdown", $"/r /t {minutes[idx] * 60} /c \"Ruan Fixes auto-restart\"");
    }
    void RestartNow()
    {
        if (MessageBox.Show(Visible ? this : null, "Restart the tablet now?", "Ruan Fixes", MessageBoxButtons.YesNo, MessageBoxIcon.Question) == DialogResult.Yes)
            Run("shutdown", "/r /t 0");
    }

    const string TsKey = @"SYSTEM\CurrentControlSet\Control\Terminal Server";
    static bool RdpEnabled()
    {
        using var k = Registry.LocalMachine.OpenSubKey(TsKey);
        return k?.GetValue("fDenyTSConnections") is int v && v == 0;
    }
    static void SetRdp(bool on)
    {
        using (var k = Registry.LocalMachine.CreateSubKey(TsKey)) k.SetValue("fDenyTSConnections", on ? 0 : 1, RegistryValueKind.DWord);
        // shortcut: English rule group name; localized Windows images need the translated name.
        Run("netsh", $"advfirewall firewall set rule group=\"remote desktop\" new enable={(on ? "Yes" : "No")}");
    }

    // ---- Display page: brightness, orientation, brightness keys ----
    Slider brightBar; Row brightRow, hotkeyRow;
    void DisplayPage()
    {
        var s = Page("\uE7F4", "Display");
        brightBar = new Slider { Enabled = false };
        brightRow = s.Add(new Row("\uE706", "Brightness", "", below: brightBar));
        var push = new Coalesce(v => { try { Backlight.Set(v); } catch (Exception ex) { brightBar.Enabled = false; brightRow.Desc = ex.Message; } });
        brightBar.ValueChanged += (_, _) => { if (!loading) push.Push(brightBar.Value); };
        brightBar.Released += (_, _) => push.Flush();
        refreshers.Add(() =>
        {
            try
            {
                using (Backlight.Open()) { }
                // --tray start (window hidden): no IOCTL at all. A shown window does one GET (read only); brightness is never written without the slider.
                if (startHidden) { brightRow.Desc = "Open this window to read the brightness."; return; }
                var (p, l) = Backlight.Get();
                brightBar.SetSilent(p); brightBar.Enabled = true;
                brightRow.Desc = $"{p} % (chip level {l})";
            }
            catch (Exception ex) { brightBar.Enabled = false; brightRow.Desc = ex.Message; }
        });

        s.Add(new Header("Orientation"));
        const string hint = "Tablet screen only: over Remote Desktop it rotates the remote display, over SSH nothing (the call can still return 0). " +
                            "DMDO_n = n × 90° counter-clockwise; labels get fixed after the first device test. Reset before installing a display driver. " +
                            "Codes: 0 OK, 1 restart, -1 failed, -2 bad mode. Log: " + Rotation.Log;
        Row rot = null;
        void Rot(int dmdo, string name) => rot.Desc = Rotation.Rotate(dmdo, name) + "\n" + hint;
        rot = s.Add(new Row("\uE7AD", "Rotate the screen", hint, below: new Wrap(
            new Btn("0°", () => Rot(0, "0")), new Btn("90°", () => Rot(1, "90")), new Btn("180°", () => Rot(2, "180")), new Btn("270°", () => Rot(3, "270")),
            new Btn("Reset to default", () => Rot(0, "reset (portrait, native)"), "\uE777"))));

        s.Add(new Header("Keyboard"));
        var hk = new Toggle();
        hotkeyRow = s.Add(new Row("\uE765", "Brightness keys", "", right: hk));
        hk.CheckedChanged += (_, _) => { if (!loading) { Hotkeys.Wanted = hk.Checked; hotkeyRow.Desc = hotkeys.Apply(hk.Checked); } };
        refreshers.Add(() => hk.Checked = Hotkeys.Wanted);
    }

    void StepBrightness(int delta)
    {
        try
        {
            int v = Math.Clamp((Backlight.Known ?? Backlight.Get().pct) + delta, 0, 100);
            Backlight.Set(v);
            osd.ShowLevel(v);
        }
        catch (Exception ex) { osd.ShowText("Brightness: " + ex.Message); }
    }

    // ---- Battery page ----
    void BatteryPage()
    {
        Row level = null; TextBox drv = MakeOutput(false);
        void Refresh()
        {
            var (pct, plugged) = Battery.Level();
            var ps = SystemInformation.PowerStatus;
            level.Glyph = Battery.Glyph(pct, plugged);
            level.Title = pct is int p ? $"{p} %{(plugged ? ", plugged in" : "")}" : "Level unknown";
            level.Desc = $"Windows sees: {ps.PowerLineStatus}, {(ps.BatteryLifePercent > 1 ? "unknown" : $"{ps.BatteryLifePercent:P0}")}, {ps.BatteryChargeStatus}";
            drv.Text = Battery.Status();
        }
        var s = Page("\uEBA7", "Battery", Refresh);
        level = s.Add(new Row("\uEBA7", "Battery"));
        s.Add(new Row("\uE9D9", "Driver status", "ruanbatt rewrites this every 10 s.", right: new Btn("Refresh", Refresh, "\uE72C"), below: new Box(drv, 120)));
        s.Add(new Row("\uE946", "Reading the values",
            "Fast charging: chg=fullon/taper with icl well above 500 mA and ibat above +1000 mA.\n" +
            "icl stuck near 500 mA or ibat negative while plugged in: the ADSP fell back (battery.md)."));
    }

    // ---- USB & boot page (ruan.cfg on the ESP; format in windows/RUAN-CONTROL.md) ----
    void UsbPage()
    {
        Stack s = null; Row pwRow = null; var pw = new Toggle(); var auto = new Toggle(); bool sync = false;
        var timer = new System.Windows.Forms.Timer { Interval = 1000 };
        void Put(UsbPower.State st)
        {
            sync = true; pw.Checked = st.Boost; auto.Checked = st.Mode == UsbPower.Auto; sync = false;
            pw.Enabled = auto.Enabled = st.CanWrite && st.Read;
            pwRow.Desc = st.Summary + "\n" + st.Detail;
        }
        void Fail(Exception ex) { pwRow.Desc = ex.Message; pw.Enabled = auto.Enabled = false; timer.Stop(); }
        void Refresh() { try { Put(UsbPower.Get()); } catch (Exception ex) { Fail(ex); } }
        void Apply(int mode)
        {
            try { Put(UsbPower.Set(mode)); }
            catch (Exception ex) { MessageBox.Show(this, ex.Message, "Ruan Fixes", MessageBoxButtons.OK, MessageBoxIcon.Warning); Refresh(); }
        }
        // live status only while this page is on screen (no IOCTL at logon / --tray)
        timer.Tick += (_, _) => { if (Visible && host.Controls.Contains(s)) Refresh(); else timer.Stop(); };
        s = Page("\uE88E", "USB & boot", () => { Refresh(); timer.Start(); });
        s.Add(new Header("USB power now (no restart)"));
        pwRow = s.Add(new Row("\uE945", "Power USB devices", "", right: pw));
        pw.CheckedChanged += (_, _) =>
        {
            if (sync) return;
            if (!pw.Checked && !UsbPower.ConfirmOff(this)) { Refresh(); return; }
            Apply(pw.Checked ? UsbPower.On : UsbPower.Off);   // a manual switch ends automatic mode
        };
        s.Add(new Row("\uE895", "Automatic",
            "On: power the port whenever no dock, charger or PC supplies it, and switch off within a second when one is plugged in. " +
            "Retries 3 times after a boost fault (too many devices). Switching power by hand turns this off. " +
            "While Windows runs this overrides the boot setting below (also otg=off and a PC-link boot).", right: auto));
        auto.CheckedChanged += (_, _) => { if (!sync) Apply(auto.Checked ? UsbPower.Auto : pw.Checked ? UsbPower.On : UsbPower.Off); };

        s.Add(new Header("At next boot (ruan.cfg)"));
        espRow = s.Add(new Row("\uE946", "Boot settings (ruan.cfg on the ESP)", ""));
        var usb = new Segmented("Host", "Debug (PC link)");
        s.Add(new Row("\uE88E", "USB mode at next boot", "Host: keyboard, mouse and Ethernet on the USB-C port. Debug: PC link for logs and pushes.", below: usb));
        Choice(usb, () => CfgGet("usb", "device") == "host" ? 0 : 1, i => CfgSet("usb", i == 0 ? "host" : "device"));
        string[] otgKeys = { "auto", "on", "off" };
        var otg = new Segmented("Auto", "On", "Off");
        s.Add(new Row("\uE945", "USB power at boot (host mode)",
            "Decided once at the boot menu. Auto: 5 V only when no dock or charger powers the port. On: always (never with a powered dock). Off: never.", below: otg));
        Choice(otg, () => Math.Max(0, Array.IndexOf(otgKeys, CfgGet("otg", "auto"))), i => CfgSet("otg", otgKeys[i]));
        var fb = new Toggle();
        s.Add(new Row("\uE7E8", "Restart to fastboot after reset", "Sets the PMIC bootloader mark before Windows starts, so any reset lands in fastboot.", right: fb));
        Switch(fb, () => CfgGet("fastboot_on_reset", "1") == "1", on => CfgSet("fastboot_on_reset", on ? "1" : "0"));
        s.Add(new Row("\uE8E5", "Edit ruan.cfg", "Opens it in Notepad. The ESP drive letter is removed when Notepad closes.", right: new Btn("Open", () => Safe(OpenCfg), "\uE70F")));
    }

    // ---- Remote access page: SSH + RDP status and this tablet's addresses ----
    void RemotePage()
    {
        Row ssh = null, addr = null; var rdp = new Toggle();
        string firstIp = null;
        async void Refresh()
        {
            loading = true; rdp.Checked = RdpEnabled(); loading = false;
            var (_, sc) = await Task.Run(() => RunCapture("sc.exe", "query sshd"));
            ssh.Desc = "Status: " + (sc.Contains("RUNNING") ? "running" : sc.Contains("STOPPED") ? "stopped" : "not installed");
            var ips = Addresses();
            firstIp = ips.FirstOrDefault()?.Split(' ', StringSplitOptions.RemoveEmptyEntries)[0];
            addr.Desc = (ips.Count > 0 ? string.Join("\n", ips) : "none (no network: USB host mode + USB Ethernet needed)") +
                        "\nFrom the PC: ssh -i /DATA/tank/ruan-win/ssh/ruan_ed25519 ruan@" + (firstIp ?? "<address>");
        }
        var s = Page("\uE703", "Remote access", Refresh);
        s.Add(new Row("\uE7F4", "Remote Desktop", "Port 3389. Turning it on also opens the firewall rule group.", right: rdp));
        Switch(rdp, RdpEnabled, SetRdp);
        ssh = s.Add(new Row("\uE756", "SSH server (sshd, port 22)", "", below: new Wrap(
            new Btn("Start", async () => { await Task.Run(() => RunCapture("net.exe", "start sshd")); Refresh(); }, "\uE768"),
            new Btn("Stop", async () => { await Task.Run(() => RunCapture("net.exe", "stop sshd")); Refresh(); }, "\uE71A"),
            new Btn("Refresh", Refresh, "\uE72C"))));
        addr = s.Add(new Row("\uE968", "Addresses", "", right: new Btn("Copy", () =>
            Clipboard.SetText("ssh -i /DATA/tank/ruan-win/ssh/ruan_ed25519 ruan@" + (firstIp ?? "<address>")), "\uE8C8")));
    }

    static List<string> Addresses() => NetworkInterface.GetAllNetworkInterfaces()
        .Where(n => n.OperationalStatus == OperationalStatus.Up && n.NetworkInterfaceType != NetworkInterfaceType.Loopback)
        .SelectMany(n => n.GetIPProperties().UnicastAddresses
            .Where(a => a.Address.AddressFamily == AddressFamily.InterNetwork)
            .Select(a => $"{a.Address}  ({n.Name})"))
        .ToList();

    // ---- Drivers page: .inf files staged in C:\ProgramData\ruan\drivers, installed with pnputil, output logged ----
    const string DriverDir = @"C:\ProgramData\ruan\drivers";
    const string DriverLog = @"C:\ProgramData\ruan\drivers-log.txt";
    void DriversPage()
    {
        var infs = MakeList(); var output = MakeOutput(true);
        void Rescan()
        {
            infs.Items.Clear();
            if (Directory.Exists(DriverDir)) infs.Items.AddRange(Directory.GetFiles(DriverDir, "*.inf", SearchOption.AllDirectories));
            if (infs.Items.Count == 0) output.Text = "No .inf files in " + DriverDir + "\r\n";
        }
        var s = Page("\uEC7A", "Drivers");
        s.Add(new Row("\uEC7A", "Staged drivers", DriverDir, below: new Box(infs, 232)));
        s.Add(new Wrap(
            new Btn("Install selected", () => { if (infs.SelectedItem is string inf) Pnputil(output, $"/add-driver \"{inf}\" /install"); }, "\uE896", accent: true),
            new Btn("Install all", () => Pnputil(output, $"/add-driver \"{DriverDir}\\*.inf\" /subdirs /install")),
            new Btn("Problem devices", () => Pnputil(output, "/enum-devices /problem"), "\uE7BA"),
            new Btn("Rescan folder", Rescan, "\uE72C")));
        s.Add(new Row("\uE9D9", "Output", "Also appended to " + DriverLog, below: new Box(output, 360)));
        Rescan();
    }

    async void Pnputil(TextBox output, string args)
    {
        output.Text = "pnputil " + args + " ...\r\n";
        var (code, text) = await Task.Run(() => RunCapture("pnputil.exe", args));
        string entry = $"{DateTime.Now:yyyy-MM-dd HH:mm:ss} pnputil {args} -> exit {code}\r\n{text}\r\n";
        output.Text = entry;
        try { File.AppendAllText(DriverLog, entry); } catch (Exception ex) { output.AppendText("(log not written: " + ex.Message + ")\r\n"); }
    }

    // ---- System page ----
    void SystemPage()
    {
        var s = Page("\uE770", "System");
        var ar = new Segmented("Off", "15 min", "30 min", "60 min");
        s.Add(new Row("\uE823", "Auto-restart", "One-shot timer (shutdown /r), not re-armed after boot. Windows cannot report a pending timer, so this shows what was last set here.", below: ar));
        Choice(ar, () => autoRestartIdx, SetAutoRestart);
        s.Add(new Row("\uE777", "Restart now", null, right: new Btn("Restart", RestartNow)));
    }

    // ---- Logs page: the app's and installer's text logs in C:\ProgramData\ruan ----
    const string LogDir = @"C:\ProgramData\ruan";
    void LogsPage()
    {
        var files = MakeList(); var view = MakeOutput(true);
        void Rescan()
        {
            files.Items.Clear();
            if (Directory.Exists(LogDir))
                files.Items.AddRange(Directory.GetFiles(LogDir, "*.*").Where(f => f.EndsWith(".txt", StringComparison.OrdinalIgnoreCase) || f.EndsWith(".log", StringComparison.OrdinalIgnoreCase))
                    .OrderByDescending(File.GetLastWriteTime).ToArray<object>());
            view.Text = files.Items.Count == 0 ? "No logs in " + LogDir : "";
        }
        files.SelectedIndexChanged += (_, _) =>
        {
            if (files.SelectedItem is not string f) return;
            try
            {
                using var fs = new FileStream(f, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                if (fs.Length > 65536) fs.Seek(-65536, SeekOrigin.End);
                using var rd = new StreamReader(fs, Encoding.UTF8, true);
                view.Text = rd.ReadToEnd().Replace("\r\n", "\n").Replace("\n", "\r\n");
                view.SelectionStart = view.TextLength; view.ScrollToCaret();
            }
            catch (Exception ex) { view.Text = ex.Message; }
        };
        var s = Page("\uE81C", "Logs", Rescan);
        s.Add(new Row("\uE81C", "Log files", LogDir + " (newest first; the last 64 KB is shown)",
            right: new Btn("Open folder", () => Process.Start("explorer.exe", LogDir), "\uE838"), below: new Box(files, 200)));
        s.Add(new Box(view, 520));
    }

    // ---- helpers ----
    TextBox MakeOutput(bool wrapOff)
    {
        var t = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Both, WordWrap = !wrapOff, BorderStyle = BorderStyle.None };
        t.HandleCreated += (_, _) => Theme.ScrollTheme(t);
        return t;
    }
    ListBox MakeList()
    {
        var lb = new ListBox { DrawMode = DrawMode.OwnerDrawFixed, BorderStyle = BorderStyle.None, IntegralHeight = false, HorizontalScrollbar = true };
        lb.HandleCreated += (_, _) => Theme.ScrollTheme(lb);
        lb.DrawItem += (_, e) =>
        {
            if (e.Index < 0) return;
            bool sel = (e.State & DrawItemState.Selected) != 0;
            using (var b = new SolidBrush(sel ? Theme.Subtle : Theme.Field)) e.Graphics.FillRectangle(b, e.Bounds);
            if (sel) using (var b = new SolidBrush(Theme.Accent)) e.Graphics.FillRectangle(b, e.Bounds.X, e.Bounds.Y + e.Bounds.Height / 4, Theme.D(lb, 3), e.Bounds.Height / 2);
            TextRenderer.DrawText(e.Graphics, lb.Items[e.Index].ToString(), lb.Font, Rectangle.Inflate(e.Bounds, -Theme.D(lb, 12), 0), Theme.Text,
                TextFormatFlags.VerticalCenter | TextFormatFlags.PathEllipsis | TextFormatFlags.NoPrefix);
        };
        return lb;
    }

    static (int code, string text) RunCapture(string exe, string args)
    {
        try { return RunCaptureUnsafe(exe, args); }
        catch (Exception ex) { return (-1, ex.Message); }  // runs on a worker from async void handlers: never throw
    }
    static (int code, string text) RunCaptureUnsafe(string exe, string args)
    {
        using var p = Process.Start(new ProcessStartInfo(exe, args) { CreateNoWindow = true, UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true });
        var err = p.StandardError.ReadToEndAsync();
        string text = p.StandardOutput.ReadToEnd() + err.Result;
        p.WaitForExit();
        return (p.ExitCode, text);
    }

    static void Run(string exe, string args, bool allowFail = false)
    {
        using var p = Process.Start(new ProcessStartInfo(exe, args) { CreateNoWindow = true, UseShellExecute = false });
        p.WaitForExit();
        if (p.ExitCode != 0 && !allowFail) throw new Exception($"{exe} {args} failed (exit {p.ExitCode})");
    }
}
