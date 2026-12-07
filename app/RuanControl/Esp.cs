using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

// Finds the Windows ESP by GPT partition GUID and mounts it on a free drive letter while in use.
public sealed class Esp : IDisposable
{
    public static readonly Guid EspPartitionId = new("BA4E4483-4AB9-4A8B-AB1B-AAEEA688EE9C");
    static readonly Guid EspType = new("C12A7328-F81F-11D2-BA4B-00A0C93EC93B");

    public string Root { get; }          // e.g. "R:\"
    public string CfgPath => Path.Combine(Root, "ruan", "ruan.cfg");

    Esp(string root) => Root = root;

    public static Esp Mount()
    {
        string vol = FindVolume() ?? throw new IOException("ESP (partition " + EspPartitionId + ") not found");
        uint used = GetLogicalDrives();
        for (char c = 'Z'; c >= 'G'; c--)
        {
            if ((used & (1u << (c - 'A'))) != 0) continue;
            string root = c + ":\\";
            if (!SetVolumeMountPoint(root, vol)) throw new Win32Exception();
            return new Esp(root);
        }
        throw new IOException("no free drive letter");
    }

    public void Dispose() => DeleteVolumeMountPoint(Root);

    public RuanCfg Read() => new(File.Exists(CfgPath) ? File.ReadAllText(CfgPath) : "");

    public void Write(RuanCfg cfg)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(CfgPath));
        string tmp = CfgPath + ".tmp";
        File.WriteAllText(tmp, cfg.ToString(), new UTF8Encoding(false));
        File.Move(tmp, CfgPath, true);
    }

    // Partition id match wins; else a lone volume with the ESP type GUID.
    static string FindVolume()
    {
        var sb = new StringBuilder(64);
        string byType = null; int typeHits = 0;
        var h = FindFirstVolume(sb, sb.Capacity);
        if (h == (IntPtr)(-1)) return null;
        try
        {
            do
            {
                string vol = sb.ToString(); // "\\?\Volume{...}\"
                var info = PartInfo(vol.TrimEnd('\\'));
                if (info == null) continue;
                if (info.Value.id == EspPartitionId) return vol;
                if (info.Value.type == EspType) { byType = vol; typeHits++; }
            } while (FindNextVolume(h, sb, sb.Capacity));
        }
        finally { FindVolumeClose(h); }
        return typeHits == 1 ? byType : null;
    }

    static (Guid type, Guid id)? PartInfo(string dev)
    {
        using var f = CreateFile(dev, 0, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
        if (f.IsInvalid) return null;
        var buf = new byte[256];
        if (!DeviceIoControl(f, 0x70048 /* IOCTL_DISK_GET_PARTITION_INFO_EX */, IntPtr.Zero, 0, buf, buf.Length, out _, IntPtr.Zero)) return null;
        if (BitConverter.ToInt32(buf, 0) != 1) return null; // PARTITION_STYLE_GPT
        return (new Guid(buf.AsSpan(32, 16)), new Guid(buf.AsSpan(48, 16)));
    }

    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr FindFirstVolume(StringBuilder name, int len);
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool FindNextVolume(IntPtr h, StringBuilder name, int len);
    [DllImport("kernel32")] static extern bool FindVolumeClose(IntPtr h);
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool SetVolumeMountPoint(string mount, string vol);
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool DeleteVolumeMountPoint(string mount);
    [DllImport("kernel32")] static extern uint GetLogicalDrives();
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr inBuf, int inLen, byte[] outBuf, int outLen, out int ret, IntPtr ov);
}
