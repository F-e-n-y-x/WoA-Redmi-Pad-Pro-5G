using System;
using System.Drawing;
using System.Windows.Forms;

// Tray left-click flyout, like the Windows 11 quick settings brightness slider: battery, big brightness slider, rotate, USB power.
sealed class Flyout : Form
{
    readonly Slider bar = new();
    readonly Btn rotate, portrait, open;
    readonly Coalesce push;
    readonly Toggle usb = new();
    string battery, battGlyph = "", info;
    long hiddenAt;
    string usbText = "USB power"; bool usbSync;

    public Flyout(Action openMain)
    {
        FormBorderStyle = FormBorderStyle.None; ShowInTaskbar = false; TopMost = true; StartPosition = FormStartPosition.Manual;
        AutoScaleMode = AutoScaleMode.None; KeyPreview = true; Text = "Ruan Fixes";
        SetStyle(ControlStyles.OptimizedDoubleBuffer | ControlStyles.AllPaintingInWmPaint | ControlStyles.ResizeRedraw, true);
        rotate = new Btn("Rotate", () => RotateBy(1), "");
        portrait = new Btn("Portrait", () => RotateTo(0, "reset (portrait, native) (flyout)"), "");
        open = new Btn("", () => { Hide(); openMain(); }, "");
        Controls.AddRange(new Control[] { bar, rotate, portrait, open, usb });
        usb.CheckedChanged += (_, _) =>
        {
            if (usbSync) return;
            if (!usb.Checked && !UsbPower.ConfirmOff(this)) { UsbRead(); return; }
            try { UsbShow(UsbPower.Set(usb.Checked ? UsbPower.On : UsbPower.Off)); }   // manual: ends automatic mode
            catch (Exception ex) { info = ex.Message; UsbRead(); Relayout(); }
        };
        push = new Coalesce(v => { try { Backlight.Set(v); } catch (Exception ex) { Fail(ex); } });
        bar.ValueChanged += (_, _) => { push.Push(bar.Value); Invalidate(); };
        bar.Released += (_, _) => push.Flush();
        Backlight.Changed += (p, _) => { bar.SetSilent(p); bar.Enabled = true; Invalidate(); };
    }

    int D(float v) => Theme.D(this, v);
    void Fail(Exception ex) { bar.Enabled = false; info = ex.Message; Relayout(); }

    void UsbShow(UsbPower.State st)
    {
        usbSync = true; usb.Checked = st.Boost; usbSync = false;
        usb.Enabled = st.CanWrite && st.Read;
        usbText = "USB power · " + (st.Mode == UsbPower.Auto ? "auto" : "manual") + (!st.Boost && (st.Source || st.Usbin) ? " · dock/charger" : "");
        Invalidate();
    }
    // GET: read only, and only when the flyout opens (a user action)
    void UsbRead()
    {
        try { UsbShow(UsbPower.Get()); }
        catch { usb.Enabled = false; usbText = "USB power: needs ruanbatt 1.0.0.5"; Invalidate(); }
    }

    public void ApplyTheme() { BackColor = Theme.Card; if (IsHandleCreated) Theme.Frame(this, 3); Invalidate(true); }

    public void Toggle()
    {
        if (Visible) { Hide(); return; }
        if (Environment.TickCount64 - hiddenAt < 400) return;   // this click is the one that just closed it
        info = null; bar.Enabled = true;
        // Opening the flyout is a user action: one GET (read only), as when the main window opens.
        try { var (p, _) = Backlight.Get(); bar.SetSilent(p); } catch (Exception ex) { bar.Enabled = false; info = ex.Message; }
        var (pct, plugged) = Battery.Level();
        battGlyph = Battery.Glyph(pct, plugged);
        battery = (pct is int v ? $"{v} %" : "Battery level unknown") + (plugged ? "  ·  plugged in" : "");
        UsbRead();
        ApplyTheme();
        Relayout();
        Show(); Activate();
        Theme.Frame(this, 3);
    }

    protected override void OnDeactivate(EventArgs e) { Hide(); hiddenAt = Environment.TickCount64; base.OnDeactivate(e); }
    protected override void OnKeyDown(KeyEventArgs e) { if (e.KeyCode == Keys.Escape) Hide(); base.OnKeyDown(e); }

    void RotateBy(int quarter) { int next = (Rotation.Current() + quarter) % 4; RotateTo(next, $"{next * 90} (flyout)"); }
    void RotateTo(int dmdo, string name) { info = Rotation.Rotate(dmdo, name); Relayout(); }

    int UsbY => D(20) + D(124) + D(56) + D(8);
    int InfoH(int w) => string.IsNullOrEmpty(info) ? 0 :
        TextRenderer.MeasureText(info, Theme.Body(this, 13), new Size(w, 0), TextFormatFlags.WordBreak).Height + D(12);

    // 360 DIP wide, bottom-right above the taskbar of the screen under the cursor (re-placed after a rotation).
    void Relayout()
    {
        int pad = D(20), w = D(360), inner = w - 2 * pad;
        open.SetBounds(w - pad - D(48), pad, D(48), D(48));
        bar.SetBounds(pad + D(36), pad + D(60), inner - D(36) - D(48), D(48));
        int half = (inner - D(8)) / 2, by = pad + D(124);
        rotate.SetBounds(pad, by, half, D(56)); portrait.SetBounds(pad + half + D(8), by, half, D(56));
        usb.SetBounds(w - pad - D(104), UsbY, D(104), D(48));
        int h = UsbY + D(48) + InfoH(inner) + pad;
        var wa = Screen.FromPoint(Cursor.Position).WorkingArea;
        Bounds = new Rectangle(wa.Right - w - D(12), wa.Bottom - h - D(12), w, h);
        Invalidate();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; int pad = D(20), inner = Width - 2 * pad;
        Theme.Glyph(g, this, battGlyph, new Rectangle(pad, pad, D(24), D(48)), Theme.Text);
        TextRenderer.DrawText(g, battery, Theme.Semi(this), new Rectangle(pad + D(36), pad, inner - D(36) - D(56), D(48)), Theme.Text,
            TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
        Theme.Glyph(g, this, "", new Rectangle(pad, pad + D(60), D(24), D(48)), Theme.Text);
        TextRenderer.DrawText(g, bar.Enabled ? bar.Value.ToString() : "–", Theme.Semi(this), new Rectangle(Width - pad - D(44), pad + D(60), D(44), D(48)), Theme.Text,
            TextFormatFlags.Right | TextFormatFlags.VerticalCenter);
        Theme.Glyph(g, this, "\uE88E", new Rectangle(pad, UsbY, D(24), D(48)), Theme.Text);
        TextRenderer.DrawText(g, usbText, Theme.Body(this), new Rectangle(pad + D(36), UsbY, inner - D(36) - D(108), D(48)), Theme.Text,
            TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
        if (!string.IsNullOrEmpty(info))
            TextRenderer.DrawText(g, info, Theme.Body(this, 13), new Rectangle(pad, UsbY + D(48) + D(12), inner, InfoH(inner)), Theme.Text2,
                TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix);
    }
}

// Brightness OSD like the Windows 11 volume pill: bottom-centre, never takes focus, fades out after 1.5 s.
sealed class Osd : Form
{
    readonly Timer timer = new() { Interval = 1500 };
    int val; string text;

    public Osd()
    {
        FormBorderStyle = FormBorderStyle.None; ShowInTaskbar = false; StartPosition = FormStartPosition.Manual; AutoScaleMode = AutoScaleMode.None;
        SetStyle(ControlStyles.OptimizedDoubleBuffer | ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint | ControlStyles.ResizeRedraw, true);
        timer.Tick += (_, _) => { timer.Stop(); Hide(); };
    }
    protected override bool ShowWithoutActivation => true;
    protected override CreateParams CreateParams
    {
        get { var cp = base.CreateParams; cp.ExStyle |= 0x08000000 /* NOACTIVATE */ | 0x80 /* TOOLWINDOW */ | 0x8 /* TOPMOST */; return cp; }
    }
    int D(float v) => Theme.D(this, v);

    public void ShowLevel(int v) { val = v; text = null; Pop(); }
    public void ShowText(string s) { text = s; Pop(); }

    void Pop()
    {
        BackColor = Theme.Card;
        int w = text == null ? D(260) : Math.Min(D(520), TextRenderer.MeasureText(text, Theme.Body(this)).Width + D(72));
        var wa = Screen.FromPoint(Cursor.Position).WorkingArea;
        Bounds = new Rectangle(wa.X + (wa.Width - w) / 2, wa.Bottom - D(56) - D(48), w, D(56));
        if (!Visible) { Show(); Theme.Frame(this, 3); }
        Invalidate(); timer.Stop(); timer.Start();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; int pad = D(16);
        Theme.Glyph(g, this, "", new Rectangle(pad, 0, D(24), Height), Theme.Text);
        int x = pad + D(36);
        if (text != null)
        {
            TextRenderer.DrawText(g, text, Theme.Body(this), new Rectangle(x, 0, Width - x - pad, Height), Theme.Text, TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
            return;
        }
        int numW = D(36), tw = Width - x - pad - numW - D(12), th = D(4), cy = Height / 2;
        Theme.FillRound(g, new Rectangle(x, cy - th / 2, tw, th), th / 2, Theme.Strong);
        Theme.FillRound(g, new Rectangle(x, cy - th / 2, Math.Max(th, tw * val / 100), th), th / 2, Theme.Accent);
        TextRenderer.DrawText(g, val.ToString(), Theme.Semi(this), new Rectangle(Width - pad - numW, 0, numW, Height), Theme.Text,
            TextFormatFlags.Right | TextFormatFlags.VerticalCenter);
    }
}
