using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using Microsoft.Win32;

// Windows 11 look in plain WinForms: Fluent layer colours from the system theme + accent, Segoe UI Variable, rounded cards,
// owner-drawn touch-size controls (48 DIP targets). Real Mica cannot sit behind GDI text, so DWM styles only the frame.
static class Theme
{
    public static bool Dark;
    public static Color Accent, OnAccent, Bg, Card, CardStroke, Text, Text2, Ctl, CtlHover, CtlPress, CtlStroke, Strong, Subtle, SubtleHover, Thumb, Field;

    public static void Load()
    {
        Dark = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme", 1) is int v && v == 0;
        // AccentPalette: 8 RGBA entries, Light3 Light2 Light1 Accent Dark1 Dark2 Dark3 x. Fluent uses Light2 on dark, Dark1 on light.
        var pal = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Explorer\Accent", "AccentPalette", null) as byte[];
        Color P(int i, int def) => pal != null && pal.Length >= 32 ? Color.FromArgb(pal[i * 4], pal[i * 4 + 1], pal[i * 4 + 2]) : Color.FromArgb(def);
        Color H(int rgb) => Color.FromArgb(unchecked((int)0xFF000000) | rgb);
        if (Dark)
        {
            Accent = P(1, unchecked((int)0xFF4CC2FF)); OnAccent = Color.Black;
            Bg = H(0x202020); Card = H(0x2B2B2B); CardStroke = H(0x1D1D1D); Text = Color.White; Text2 = H(0xCFCFCF);
            Ctl = H(0x383838); CtlHover = H(0x3E3E3E); CtlPress = H(0x323232); CtlStroke = H(0x454545); Strong = H(0x9E9E9E);
            Subtle = H(0x2D2D2D); SubtleHover = H(0x292929); Thumb = H(0x454545); Field = H(0x1F1F1F);
        }
        else
        {
            Accent = P(4, unchecked((int)0xFF005FB8)); OnAccent = Color.White;
            Bg = H(0xF3F3F3); Card = H(0xFBFBFB); CardStroke = H(0xE5E5E5); Text = H(0x1A1A1A); Text2 = H(0x5F5F5F);
            Ctl = H(0xFEFEFE); CtlHover = H(0xF6F6F6); CtlPress = H(0xF0F0F0); CtlStroke = H(0xD6D6D6); Strong = H(0x7A7A7A);
            Subtle = H(0xEAEAEA); SubtleHover = H(0xEDEDED); Thumb = Color.White; Field = Color.White;
        }
    }

    // ---- fonts (pixel sizes from DIP, cached per DPI) ----
    static readonly Dictionary<(string, int), Font> fonts = new();
    static string textFam, semiFam, dispFam, iconFam, monoFam;
    static string Pick(params string[] names)
    {
        foreach (var n in names)
            try { using var f = new Font(n, 10f); if (f.Name.Equals(n, StringComparison.OrdinalIgnoreCase)) return n; }
            catch (ArgumentException) { }   // family without a Regular style
        return "Segoe UI";
    }
    static Font Get(string fam, float dip, int dpi)
    {
        int px = (int)Math.Round(dip * dpi / 96f);
        if (!fonts.TryGetValue((fam, px), out var f)) fonts[(fam, px)] = f = new Font(fam, px, GraphicsUnit.Pixel);
        return f;
    }
    public static Font Body(Control c, float dip = 15) => Get(textFam ??= Pick("Segoe UI Variable Text", "Segoe UI"), dip, c.DeviceDpi);
    public static Font Semi(Control c, float dip = 15) => Get(semiFam ??= Pick("Segoe UI Variable Text Semibold", "Segoe UI Semibold"), dip, c.DeviceDpi);
    public static Font Display(Control c, float dip) => Get(dispFam ??= Pick("Segoe UI Variable Display Semibold", "Segoe UI Semibold"), dip, c.DeviceDpi);
    public static Font Icon(Control c, float dip) => Get(iconFam ??= Pick("Segoe Fluent Icons", "Segoe MDL2 Assets"), dip, c.DeviceDpi);
    public static Font Mono(Control c, float dip = 13) => Get(monoFam ??= Pick("Cascadia Mono", "Consolas"), dip, c.DeviceDpi);

    public static int D(Control c, float dip) => (int)Math.Round(dip * c.DeviceDpi / 96f);

    public static GraphicsPath Round(Rectangle r, int rad)
    {
        var p = new GraphicsPath(); int d = Math.Max(1, Math.Min(rad * 2, Math.Min(r.Width, r.Height)));
        p.AddArc(r.X, r.Y, d, d, 180, 90); p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90); p.AddArc(r.X, r.Bottom - d, d, d, 90, 90); p.CloseFigure();
        return p;
    }
    public static void FillRound(Graphics g, Rectangle r, int rad, Color fill, Color? stroke = null)
    {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using var path = Round(r, rad);
        using (var b = new SolidBrush(fill)) g.FillPath(b, path);
        if (stroke is Color s) using (var pen = new Pen(s)) g.DrawPath(pen, path);
    }
    public static void Glyph(Graphics g, Control c, string glyph, Rectangle r, Color col, float dip = 20) =>
        TextRenderer.DrawText(g, glyph, Icon(c, dip), r, col, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);

    // ---- DWM frame: dark title bar, round corners, Mica (caption) / acrylic backdrop ----
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr h, int attr, ref int v, int size);
    public static void Frame(Form f, int backdrop)
    {
        if (!f.IsHandleCreated) return;
        int dark = Dark ? 1 : 0, round = 2;
        DwmSetWindowAttribute(f.Handle, 20, ref dark, 4);        // DWMWA_USE_IMMERSIVE_DARK_MODE
        DwmSetWindowAttribute(f.Handle, 33, ref round, 4);       // DWMWA_WINDOW_CORNER_PREFERENCE = round
        DwmSetWindowAttribute(f.Handle, 38, ref backdrop, 4);    // DWMWA_SYSTEMBACKDROP_TYPE (2 Mica, 3 acrylic); ignored before 22H2
    }

    [DllImport("uxtheme.dll", CharSet = CharSet.Unicode)] static extern int SetWindowTheme(IntPtr h, string app, string idList);
    // Native scroll bars (text boxes, lists) follow the theme: DarkMode_Explorer draws them dark on Windows 10 1809+/11.
    public static void ScrollTheme(Control c) { if (c.IsHandleCreated) SetWindowTheme(c.Handle, Dark ? "DarkMode_Explorer" : "Explorer", null); }

    // Re-colour standard controls in a tree after a theme or DPI change; owner-drawn ones just repaint.
    public static void Apply(Control root)
    {
        foreach (Control c in root.Controls)
        {
            if (c is Row) c.BackColor = Card;
            if (c is Stack) c.BackColor = Bg;
            if (c is TextBoxBase || c is ListBox || c is Box) { c.BackColor = Field; c.ForeColor = Text; }
            if (c is TextBoxBase || c is ListBox) ScrollTheme(c);
            if (c is TextBoxBase) c.Font = Mono(c);
            if (c is ListBox lb) { lb.Font = Body(c); lb.ItemHeight = Math.Min(255, D(c, 44)); }
            Apply(c);
        }
        root.PerformLayout(); root.Invalidate(true);
    }
}

// ---- touch: pan a Stack with a finger, wherever the drag starts (buttons, cards); sliders and text boxes keep their drags ----
sealed class TouchPan : IMessageFilter
{
    const int WM_GESTURE = 0x119, WM_MOUSEMOVE = 0x200, WM_LBUTTONDOWN = 0x201, WM_LBUTTONUP = 0x202, GID_PAN = 4, GF_BEGIN = 1;
    [DllImport("user32.dll")] static extern IntPtr GetMessageExtraInfo();
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr h, ref Point p);
    [DllImport("user32.dll")] static extern bool GetGestureInfo(IntPtr h, ref GESTUREINFO gi);
    [DllImport("user32.dll")] static extern bool CloseGestureInfoHandle(IntPtr h);
    [StructLayout(LayoutKind.Sequential)]
    struct GESTUREINFO { public int cbSize, dwFlags, dwID; public IntPtr hwndTarget; public short x, y; public int dwInstanceID, dwSequenceID; public long ullArguments; public int cbExtraArgs; }

    Stack target; int startY, lastY, gestY; bool down, panning;

    static Stack FindStack(IntPtr hwnd)
    {
        for (var c = Control.FromChildHandle(hwnd); c != null; c = c.Parent)
        {
            if (c is Slider || c is TextBoxBase || c is ListBox) return null;
            if (c is Stack s) return s;
        }
        return null;
    }
    static int ScreenY(ref Message m)
    {
        var p = new Point((short)(long)m.LParam, (short)((long)m.LParam >> 16));
        ClientToScreen(m.HWnd, ref p); return p.Y;
    }

    public bool PreFilterMessage(ref Message m)
    {
        switch (m.Msg)
        {
            case WM_LBUTTONDOWN:   // promoted from touch/pen: extra info signature 0xFF5157xx
                down = ((long)GetMessageExtraInfo() & 0xFFFFFF00) == 0xFF515700 && (target = FindStack(m.HWnd)) != null;
                panning = false; if (down) startY = lastY = ScreenY(ref m);
                return false;
            case WM_MOUSEMOVE:
                if (!down) return false;
                if (((long)m.WParam & 1) == 0) { down = false; return false; }   // MK_LBUTTON gone
                int y = ScreenY(ref m);
                if (!panning && Math.Abs(y - startY) > Theme.D(target, 10))
                {
                    panning = true;
                    var c = Control.FromChildHandle(m.HWnd); if (c != null) c.Capture = false;   // the pressed button lets go, no click
                }
                if (!panning) return false;
                target.ScrollBy(lastY - y); lastY = y;
                return true;
            case WM_LBUTTONUP:
                if (!down) return false;
                down = false;
                if (panning) { panning = false; return true; }
                return false;
            case WM_GESTURE:       // legacy pan gesture (if Windows sends it instead of promoted mouse moves)
                var gi = new GESTUREINFO { cbSize = Marshal.SizeOf<GESTUREINFO>() };
                if (!GetGestureInfo(m.LParam, ref gi) || gi.dwID != GID_PAN) return false;
                var st = FindStack(m.HWnd); if (st == null) return false;
                if ((gi.dwFlags & GF_BEGIN) == 0) st.ScrollBy(gestY - gi.y);
                gestY = gi.y; CloseGestureInfoHandle(m.LParam);
                return true;
        }
        return false;
    }
}

interface IFlow { int PrefHeight(int width); }

// Vertical scrolling page: children full width (max 1000 DIP), heights from IFlow. No native scroll bar (it stays light in dark mode):
// scrolled by finger (TouchPan), wheel, keyboard focus, or by dragging a thin Fluent-style indicator that shows while scrolling.
class Stack : Panel
{
    int offset, contentH, alpha, dragY = -1;
    bool near;
    long showUntil;
    readonly System.Windows.Forms.Timer fade = new() { Interval = 30 };
    public Stack()
    {
        DoubleBuffered = true; SetStyle(ControlStyles.ResizeRedraw, true);
        fade.Tick += (_, _) =>
        {
            int target = near || dragY >= 0 || Environment.TickCount64 < showUntil ? 255 : 0;
            alpha = target > alpha ? 255 : Math.Max(0, alpha - 24);
            if (alpha == target && target == 0) fade.Stop();
            Invalidate(Bar(true));
        };
    }
    public T Add<T>(T c) where T : Control { Controls.Add(c); Controls.SetChildIndex(c, 0); return c; }  // index 0 = last in z-order: keep insertion order via reverse walk
    int MaxOffset => Math.Max(0, contentH - ClientSize.Height);
    public void ScrollTo(int y)
    {
        y = Math.Clamp(y, 0, MaxOffset);
        showUntil = Environment.TickCount64 + 900; fade.Start();
        if (y == offset) return;
        offset = y; PerformLayout(); Invalidate();
    }
    public void ScrollBy(int dy) => ScrollTo(offset + dy);
    public void EnsureVisible(Control c)
    {
        var r = RectangleToClient(c.RectangleToScreen(c.ClientRectangle)); int m = Theme.D(this, 8);
        if (r.Top < 0) ScrollBy(r.Top - m); else if (r.Bottom > ClientSize.Height) ScrollBy(Math.Min(r.Top, r.Bottom - ClientSize.Height) + m);
    }
    protected override void OnMouseWheel(MouseEventArgs e)
    {
        ScrollBy(-e.Delta * SystemInformation.MouseWheelScrollLines * Theme.D(this, 16) / 120);
        if (e is HandledMouseEventArgs h) h.Handled = true;
    }
    protected override void OnLayout(LayoutEventArgs e)
    {
        int pad = Theme.D(this, 24), w = Math.Min(ClientSize.Width - 2 * pad, Theme.D(this, 1000)), y = Theme.D(this, 8);
        if (w < 50) return;
        for (int i = Controls.Count - 1; i >= 0; i--)
        {
            var c = Controls[i];
            if (!c.Visible) continue;
            if (c is Header h && i != Controls.Count - 1) y += Theme.D(this, h.Big ? 0 : 20);
            int hgt = c is IFlow f ? f.PrefHeight(w) : c.Height;
            c.SetBounds(pad, y - offset, w, hgt);
            y += hgt + Theme.D(this, c is Header ? 8 : 4);
        }
        contentH = y + pad;
        if (offset > MaxOffset) { offset = MaxOffset; PerformLayout(); }
    }

    // Indicator: 3 DIP pill at the right edge, 6 DIP when the pointer is near or dragging it.
    Rectangle Bar(bool hitArea)
    {
        int h = ClientSize.Height;
        if (contentH <= h) return Rectangle.Empty;
        int len = Math.Max(Theme.D(this, 40), h * h / contentH), top = (h - len) * offset / Math.Max(1, MaxOffset);
        int w = hitArea ? Theme.D(this, 16) : near || dragY >= 0 ? Theme.D(this, 6) : Theme.D(this, 3);
        return new Rectangle(ClientSize.Width - w - (hitArea ? 0 : Theme.D(this, 4)), top + (hitArea ? 0 : Theme.D(this, 2)), w, len - (hitArea ? 0 : Theme.D(this, 4)));
    }
    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        var r = Bar(false);
        if (alpha == 0 || r.IsEmpty) return;
        Theme.FillRound(e.Graphics, r, r.Width / 2, Color.FromArgb(alpha * 200 / 255, Theme.Strong));
    }
    protected override void OnMouseMove(MouseEventArgs e)
    {
        bool n = !Bar(true).IsEmpty && e.X >= ClientSize.Width - Theme.D(this, 16);
        if (n != near) { near = n; fade.Start(); Invalidate(Bar(true)); }
        if (dragY >= 0) { int h = ClientSize.Height, len = Bar(true).Height; ScrollTo(offset + (e.Y - dragY) * MaxOffset / Math.Max(1, h - len)); dragY = e.Y; }
        base.OnMouseMove(e);
    }
    protected override void OnMouseLeave(EventArgs e) { near = false; fade.Start(); base.OnMouseLeave(e); }
    protected override void OnMouseDown(MouseEventArgs e)
    {
        var bar = Bar(true);
        if (e.Button == MouseButtons.Left && !bar.IsEmpty && e.X >= bar.X)
        {
            if (e.Y >= bar.Top && e.Y < bar.Bottom) dragY = e.Y;
            else ScrollBy(e.Y < bar.Top ? -ClientSize.Height : ClientSize.Height);   // page up/down like a track click
        }
        base.OnMouseDown(e);
    }
    protected override void OnMouseUp(MouseEventArgs e) { dragY = -1; fade.Start(); base.OnMouseUp(e); }
}

class FControl : Control
{
    protected bool hover, pressed;
    public FControl()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw |
                 ControlStyles.SupportsTransparentBackColor, true);
    }
    protected int D(float v) => Theme.D(this, v);
    protected override void OnMouseEnter(EventArgs e) { hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { hover = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnMouseDown(MouseEventArgs e) { pressed = true; Focus(); Invalidate(); base.OnMouseDown(e); }
    protected override void OnMouseUp(MouseEventArgs e) { pressed = false; Invalidate(); base.OnMouseUp(e); }
    protected override void OnMouseCaptureChanged(EventArgs e) { pressed = false; Invalidate(); base.OnMouseCaptureChanged(e); }
    protected override void OnGotFocus(EventArgs e)
    {
        Invalidate(); base.OnGotFocus(e);
        if (MouseButtons != MouseButtons.None) return;   // keyboard focus only: a tap must not move the control under the finger
        for (var p = Parent; p != null; p = p.Parent) if (p is Stack s) { s.EnsureVisible(this); break; }   // Tab moves the page with the focus
    }
    protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
    protected override void OnEnabledChanged(EventArgs e) { Invalidate(); base.OnEnabledChanged(e); }
    protected void FocusRing(Graphics g, Rectangle r, int rad)
    {
        if (!Focused || !ShowFocusCues) return;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using var p = Theme.Round(Rectangle.Inflate(r, -1, -1), rad); using var pen = new Pen(Theme.Text, D(2)); g.DrawPath(pen, p);
    }
}

// Page title or section title.
sealed class Header : FControl, IFlow
{
    public readonly bool Big;
    public Header(string text, bool big = false) { Text = text; Big = big; }
    public int PrefHeight(int w) => D(Big ? 64 : 28);
    protected override void OnPaint(PaintEventArgs e) =>
        TextRenderer.DrawText(e.Graphics, Text, Big ? Theme.Display(this, 28) : Theme.Semi(this, 15), ClientRectangle, Theme.Text,
            TextFormatFlags.Left | TextFormatFlags.Bottom | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPadding);
}

// Settings card (Windows 11 Settings style): glyph, title, wrapped description, a control at the right and/or one below.
sealed class Row : Panel, IFlow
{
    string glyph, title, desc; readonly Control right, below;
    public Row(string glyph, string title, string desc = null, Control right = null, Control below = null)
    {
        this.glyph = glyph; this.title = title; this.desc = desc; this.right = right; this.below = below;
        DoubleBuffered = true; SetStyle(ControlStyles.ResizeRedraw, true);
        if (right != null) Controls.Add(right);
        if (below != null) Controls.Add(below);
    }
    public string Glyph { get => glyph; set { glyph = value; Invalidate(); } }
    public string Title { get => title; set { title = value; Relayout(); } }
    public string Desc { get => desc; set { if (desc == value) return; desc = value; Relayout(); } }
    void Relayout() { Parent?.PerformLayout(); PerformLayout(); Invalidate(); }
    int D(float v) => Theme.D(this, v);
    int TextX => glyph == null ? D(16) : D(56);

    // Right control drops under the text when the card is too narrow for both.
    bool Stacked(int w) => right != null && w - TextX - Pref(right).Width - D(32) < D(180);
    Size Pref(Control c) => c is IFlow ? new Size(D(200), 0) : c.GetPreferredSize(Size.Empty);
    int BelowH(int w) => below is IFlow f ? f.PrefHeight(w) : below.GetPreferredSize(Size.Empty).Height;
    int TextW(int w) => Math.Max(D(60), w - TextX - D(16) - (right != null && !Stacked(w) ? Pref(right).Width + D(16) : 0));
    int TextH(int w)
    {
        int h = TextRenderer.MeasureText(title ?? "", Theme.Body(this), new Size(TextW(w), 0), TextFormatFlags.WordBreak).Height;
        if (!string.IsNullOrEmpty(desc)) h += TextRenderer.MeasureText(desc, Theme.Body(this, 13), new Size(TextW(w), 0), TextFormatFlags.WordBreak).Height + D(2);
        return h;
    }
    public int PrefHeight(int w)
    {
        int h = Math.Max(D(48), TextH(w));
        if (right != null) h = Stacked(w) ? h + D(12) + Pref(right).Height : Math.Max(h, Pref(right).Height);
        if (below != null) h += D(12) + BelowH(w - TextX - D(16));
        return h + D(32);
    }
    protected override void OnLayout(LayoutEventArgs e)
    {
        int w = Width, top = D(16), th = Math.Max(D(48), TextH(w)), y = top + th;
        if (right != null)
        {
            var s = Pref(right);
            if (Stacked(w)) { right.SetBounds(TextX, y + D(12), s.Width, s.Height); y += D(12) + s.Height; }
            else { int rh = Math.Max(th, s.Height); right.SetBounds(w - D(16) - s.Width, top + (rh - s.Height) / 2, s.Width, s.Height); y = top + rh; }
        }
        if (below != null)
        {
            int bw = w - TextX - D(16);
            below.SetBounds(TextX, y + D(12), bw, BelowH(bw));
        }
    }
    protected override void OnPaintBackground(PaintEventArgs e)
    {
        e.Graphics.Clear(Parent?.BackColor ?? Theme.Bg);
        Theme.FillRound(e.Graphics, new Rectangle(0, 0, Width - 1, Height - 1), D(6), BackColor, Theme.CardStroke);
    }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; int top = D(16), w = TextW(Width), th = Math.Max(D(48), TextH(Width)), textH = TextH(Width);
        int y = top + (th - textH) / 2;
        if (glyph != null) Theme.Glyph(g, this, glyph, new Rectangle(D(16), top + (th - D(24)) / 2, D(24), D(24)), Theme.Text);
        var flags = TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix;
        int h1 = TextRenderer.MeasureText(title ?? "", Theme.Body(this), new Size(w, 0), flags).Height;
        TextRenderer.DrawText(g, title, Theme.Body(this), new Rectangle(TextX, y, w, h1), Theme.Text, BackColor, flags);
        if (!string.IsNullOrEmpty(desc))
        {
            int h2 = TextRenderer.MeasureText(desc, Theme.Body(this, 13), new Size(w, 0), flags).Height;
            TextRenderer.DrawText(g, desc, Theme.Body(this, 13), new Rectangle(TextX, y + h1 + D(2), w, h2), Theme.Text2, BackColor, flags);
        }
    }
}

// Rounded field holding a text box or list, fixed DIP height.
sealed class Box : Panel, IFlow
{
    readonly float dip;
    public Box(Control c, float dip) { this.dip = dip; c.Dock = DockStyle.Fill; Controls.Add(c); DoubleBuffered = true; SetStyle(ControlStyles.ResizeRedraw, true); }
    public int PrefHeight(int w) => Theme.D(this, dip);
    protected override void OnLayout(LayoutEventArgs e)
    {
        var pad = new Padding(Theme.D(this, 10), Theme.D(this, 8), Theme.D(this, 4), Theme.D(this, 8));
        if (Padding != pad) Padding = pad;
        base.OnLayout(e);
    }
    protected override void OnPaintBackground(PaintEventArgs e)
    {
        e.Graphics.Clear(Parent?.BackColor ?? Theme.Bg);
        Theme.FillRound(e.Graphics, new Rectangle(0, 0, Width - 1, Height - 1), Theme.D(this, 4), Theme.Field, Theme.CtlStroke);
    }
}

// Buttons that wrap onto more lines when narrow.
sealed class Wrap : Control, IFlow
{
    public Wrap(params Control[] items) { foreach (var c in items) Controls.Add(c); }
    int Place(int w, bool apply)
    {
        int gap = Theme.D(this, 8), x = 0, y = 0, lineH = 0;
        foreach (Control c in Controls)
        {
            var s = c.GetPreferredSize(Size.Empty);
            if (x > 0 && x + s.Width > w) { x = 0; y += lineH + gap; lineH = 0; }
            if (apply) c.SetBounds(x, y, s.Width, s.Height);
            x += s.Width + gap; lineH = Math.Max(lineH, s.Height);
        }
        return y + lineH;
    }
    public int PrefHeight(int w) => Place(w, false);
    public override Size GetPreferredSize(Size p) => new(Theme.D(this, 200), PrefHeight(Theme.D(this, 200)));
    protected override void OnLayout(LayoutEventArgs e) => Place(Width, true);
}

sealed class Btn : FControl
{
    public string Glyph; public bool Accent;
    public Btn(string text, Action click = null, string glyph = null, bool accent = false)
    {
        Text = text; Glyph = glyph; Accent = accent; TabStop = true;
        if (click != null) Click += (_, _) => click();
    }
    public override Size GetPreferredSize(Size p)
    {
        int tw = TextRenderer.MeasureText(Text, Theme.Body(this)).Width;
        return new Size(Math.Max(D(48), tw + D(32) + (Glyph != null ? D(28) : 0)), D(48));
    }
    protected override void OnKeyDown(KeyEventArgs e) { if (e.KeyCode is Keys.Space or Keys.Enter) OnClick(EventArgs.Empty); base.OnKeyDown(e); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; var r = new Rectangle(0, 0, Width - 1, Height - 1);
        Color fill = Accent ? (pressed ? ControlPaint.Dark(Theme.Accent, 0.05f) : hover ? ControlPaint.Light(Theme.Accent, 0.1f) : Theme.Accent)
                            : pressed ? Theme.CtlPress : hover ? Theme.CtlHover : Theme.Ctl;
        if (!Enabled) fill = Theme.Subtle;
        Theme.FillRound(g, r, D(4), fill, Accent ? null : Theme.CtlStroke);
        Color fg = !Enabled ? Theme.Strong : Accent ? Theme.OnAccent : pressed ? Theme.Text2 : Theme.Text;
        int tw = TextRenderer.MeasureText(Text, Theme.Body(this)).Width, gw = Glyph != null ? D(28) : 0, x = (Width - tw - gw) / 2;
        if (Glyph != null) Theme.Glyph(g, this, Glyph, new Rectangle(x, 0, D(20), Height), fg, 16);
        TextRenderer.DrawText(g, Text, Theme.Body(this), new Rectangle(x + gw, 0, tw + 2, Height), fg, TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
        FocusRing(g, r, D(4));
    }
}

// Fluent toggle switch with "On"/"Off" text; 48 DIP tall hit area.
sealed class Toggle : FControl
{
    bool on;
    public event EventHandler CheckedChanged;
    public Toggle() { TabStop = true; }
    public bool Checked { get => on; set { if (on == value) return; on = value; Invalidate(); CheckedChanged?.Invoke(this, EventArgs.Empty); } }
    public override Size GetPreferredSize(Size p) => new(D(104), D(48));
    protected override void OnClick(EventArgs e) { Checked = !Checked; base.OnClick(e); }
    protected override void OnKeyDown(KeyEventArgs e) { if (e.KeyCode is Keys.Space or Keys.Enter) Checked = !Checked; base.OnKeyDown(e); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; int tw = D(40), th = D(20), x = Width - tw - D(4), y = (Height - th) / 2;
        TextRenderer.DrawText(g, on ? "On" : "Off", Theme.Body(this), new Rectangle(0, 0, x - D(12), Height), Enabled ? Theme.Text : Theme.Strong,
            TextFormatFlags.Right | TextFormatFlags.VerticalCenter);
        var track = new Rectangle(x, y, tw, th);
        Color knob;
        if (on && Enabled) { Theme.FillRound(g, track, th / 2, hover ? ControlPaint.Light(Theme.Accent, 0.1f) : Theme.Accent); knob = Theme.OnAccent; }
        else { Theme.FillRound(g, track, th / 2, hover ? Theme.SubtleHover : Theme.Bg, Theme.Strong); knob = Theme.Strong; }
        int k = pressed ? D(14) : hover ? D(14) : D(12), kx = on ? x + tw - D(4) - k : x + D(4);
        using (var b = new SolidBrush(knob)) g.FillEllipse(b, kx, y + (th - k) / 2, k, k);
        FocusRing(g, Rectangle.Inflate(track, D(3), D(3)), th / 2 + D(3));
    }
}

// Large slider: 6 DIP track, 28 DIP thumb, whole 48 DIP height grabs. Pan gesture blocked so a finger drag moves the thumb.
sealed class Slider : FControl
{
    int val; bool drag;
    public int Minimum = 0, Maximum = 100;
    public event EventHandler ValueChanged, Released;
    public Slider() { TabStop = true; }
    public int Value { get => val; set { value = Math.Clamp(value, Minimum, Maximum); if (val == value) return; val = value; Invalidate(); ValueChanged?.Invoke(this, EventArgs.Empty); } }
    public void SetSilent(int v) { val = Math.Clamp(v, Minimum, Maximum); Invalidate(); }
    public override Size GetPreferredSize(Size p) => new(D(240), D(48));

    [DllImport("user32.dll")] static extern bool SetGestureConfig(IntPtr h, int reserved, int n, int[] cfg, int size);
    protected override void OnHandleCreated(EventArgs e) { SetGestureConfig(Handle, 0, 1, new[] { 4 /* GID_PAN */, 0, 1 /* block GC_PAN */ }, 12); base.OnHandleCreated(e); }

    int R => D(14);
    void SetFromX(int x) { int l = R, w = Math.Max(1, Width - 2 * R); Value = Minimum + (int)Math.Round((double)(x - l) * (Maximum - Minimum) / w); }
    protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); if (!Enabled || e.Button != MouseButtons.Left) return; drag = true; Capture = true; SetFromX(e.X); }
    protected override void OnMouseMove(MouseEventArgs e) { if (drag) SetFromX(e.X); base.OnMouseMove(e); }
    protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); if (drag) { drag = false; Released?.Invoke(this, EventArgs.Empty); } }
    protected override void OnMouseCaptureChanged(EventArgs e) { base.OnMouseCaptureChanged(e); if (drag) { drag = false; Released?.Invoke(this, EventArgs.Empty); } }
    protected override void OnMouseWheel(MouseEventArgs e) { Value += Math.Sign(e.Delta) * 5; Released?.Invoke(this, EventArgs.Empty); if (e is HandledMouseEventArgs h) h.Handled = true; }
    protected override bool IsInputKey(Keys k) => k is Keys.Left or Keys.Right or Keys.Up or Keys.Down || base.IsInputKey(k);
    protected override void OnKeyDown(KeyEventArgs e)
    {
        int step = e.KeyCode is Keys.Left or Keys.Down ? -1 : e.KeyCode is Keys.Right or Keys.Up ? 1 : e.KeyCode == Keys.PageUp ? 10 : e.KeyCode == Keys.PageDown ? -10 : 0;
        if (step != 0) { Value += step; Released?.Invoke(this, EventArgs.Empty); }
        base.OnKeyDown(e);
    }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; g.SmoothingMode = SmoothingMode.AntiAlias;
        int cy = Height / 2, th = D(6), l = R, w = Width - 2 * R;
        int x = l + (int)Math.Round((double)(val - Minimum) * w / Math.Max(1, Maximum - Minimum));
        Theme.FillRound(g, new Rectangle(l, cy - th / 2, w, th), th / 2, Enabled ? Theme.Strong : Theme.Subtle);
        if (Enabled) Theme.FillRound(g, new Rectangle(l, cy - th / 2, Math.Max(th, x - l), th), th / 2, Theme.Accent);
        var outer = new Rectangle(x - R, cy - R, 2 * R, 2 * R);
        using (var b = new SolidBrush(Theme.Thumb)) g.FillEllipse(b, outer);
        using (var p = new Pen(Theme.CtlStroke)) g.DrawEllipse(p, outer);
        int ir = drag ? D(7) : hover ? D(9) : D(8);
        using (var b = new SolidBrush(Enabled ? Theme.Accent : Theme.Strong)) g.FillEllipse(b, x - ir, cy - ir, 2 * ir, 2 * ir);
        FocusRing(g, Rectangle.Inflate(outer, D(3), D(3)), R + D(3));
    }
}

// Segmented choice (replaces combo boxes): equal segments, selected one in accent.
sealed class Segmented : FControl, IFlow
{
    readonly string[] items; int sel = -1;
    public event EventHandler SelectedIndexChanged;
    public Segmented(params string[] items) { this.items = items; TabStop = true; }
    public int SelectedIndex { get => sel; set { if (sel == value) return; sel = value; Invalidate(); SelectedIndexChanged?.Invoke(this, EventArgs.Empty); } }
    public int PrefHeight(int w) => D(48);
    public override Size GetPreferredSize(Size p)
    {
        int max = 0; foreach (var s in items) max = Math.Max(max, TextRenderer.MeasureText(s, Theme.Body(this)).Width);
        return new Size(items.Length * (max + D(32)), D(48));
    }
    int SegAt(int x) => Math.Clamp(x * items.Length / Math.Max(1, Width), 0, items.Length - 1);
    protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); if (ClientRectangle.Contains(e.Location)) SelectedIndex = SegAt(e.X); }
    protected override bool IsInputKey(Keys k) => k is Keys.Left or Keys.Right || base.IsInputKey(k);
    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (e.KeyCode == Keys.Left && sel > 0) SelectedIndex = sel - 1;
        if (e.KeyCode == Keys.Right && sel < items.Length - 1) SelectedIndex = sel + 1;
        base.OnKeyDown(e);
    }
    protected override void OnMouseMove(MouseEventArgs e) { Invalidate(); base.OnMouseMove(e); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; var r = new Rectangle(0, 0, Width - 1, Height - 1);
        Theme.FillRound(g, r, D(4), Theme.Ctl, Theme.CtlStroke);
        var mouse = PointToClient(Cursor.Position);
        for (int i = 0; i < items.Length; i++)
        {
            int x0 = i * Width / items.Length, x1 = (i + 1) * Width / items.Length;
            var seg = new Rectangle(x0 + D(3), D(3), x1 - x0 - D(6), Height - D(7));
            if (i == sel) Theme.FillRound(g, seg, D(3), Theme.Accent);
            else if (hover && SegAt(mouse.X) == i) Theme.FillRound(g, seg, D(3), pressed ? Theme.CtlPress : Theme.CtlHover);
            TextRenderer.DrawText(g, items[i], i == sel ? Theme.Semi(this) : Theme.Body(this), seg, i == sel ? Theme.OnAccent : Theme.Text,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis);
        }
        FocusRing(g, r, D(4));
    }
}

// Left navigation rail item (NavigationView look): glyph + label, accent pill when selected.
sealed class NavItem : FControl
{
    public readonly string Glyph; public bool Selected, Compact;
    public NavItem(string glyph, string text) { Glyph = glyph; Text = text; TabStop = true; }
    protected override void OnKeyDown(KeyEventArgs e) { if (e.KeyCode is Keys.Space or Keys.Enter) OnClick(EventArgs.Empty); base.OnKeyDown(e); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics; var r = new Rectangle(D(4), D(2), Width - D(8), Height - D(4));
        if (Selected || hover) Theme.FillRound(g, r, D(4), Selected ? Theme.Subtle : Theme.SubtleHover);
        if (Selected) Theme.FillRound(g, new Rectangle(r.X, Height / 2 - D(9), D(3), D(18)), D(2), Theme.Accent);
        Theme.Glyph(g, this, Glyph, new Rectangle(r.X + D(12), 0, D(24), Height), Theme.Text);
        if (!Compact)
            TextRenderer.DrawText(g, Text, Theme.Body(this), new Rectangle(r.X + D(52), 0, r.Width - D(56), Height), Theme.Text,
                TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        FocusRing(g, r, D(4));
    }
}
