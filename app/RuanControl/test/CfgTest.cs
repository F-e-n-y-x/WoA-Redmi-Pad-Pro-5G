using System;
static class T
{
    static void Eq(string a, string b) { if (a != b) throw new Exception($"expected [{b}] got [{a}]"); }
    static void Main()
    {
        var c = new RuanCfg("# boot\r\nusb=device\r\nfoo = bar\r\nmenu_timeout=3\r\n");
        Eq(c.Get("usb"), "device"); Eq(c.Get("foo"), "bar"); Eq(c.Get("x", "d"), "d");
        c.Set("usb", "host"); c.Set("fastboot_on_reset", "0");
        Eq(c.ToString(), "# boot\r\nusb=host\r\nfoo = bar\r\nmenu_timeout=3\r\nfastboot_on_reset=0\r\n");
        var e = new RuanCfg(""); e.Set("usb", "host"); Eq(e.ToString(), "usb=host\r\n");
        var n = new RuanCfg("#usb=host\nusb=device"); Eq(n.Get("usb"), "device"); n.Set("usb", "host"); Eq(n.ToString(), "#usb=host\nusb=host\n");
        Console.WriteLine("CfgTest OK");
    }
}
