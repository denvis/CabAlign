// CabAlignConfig - settings and setup for CabAlign (OpenXR layer for VPX).
// Edits CabAlign.ini next to the exe (only the keys you change; comments stay), registers the layer and shows
// the log. Build: config\build_config.bat (uses the C# compiler that ships with Windows, .NET Framework 4).
//
// Copyright (c) 2026 Dennis Panzner (denvis). MIT License, see LICENSE.
//
// Command line: [--ini <path>]  use another ini
//               [--shot <folder>] save a PNG of every tab and exit (for the documentation)
//               [--apply Key=Value;Key=Value] set values, save and exit (scripting / tests)
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Forms;
using Microsoft.Win32;

[assembly: System.Reflection.AssemblyTitle("CabAlign Config")]
[assembly: System.Reflection.AssemblyProduct("CabAlign")]
[assembly: System.Reflection.AssemblyDescription("Settings and setup for CabAlign, the VPX cabinet alignment layer")]
[assembly: System.Reflection.AssemblyCompany("Dennis Panzner (denvis)")]
[assembly: System.Reflection.AssemblyCopyright("Copyright (c) 2026 Dennis Panzner (denvis), MIT License")]
[assembly: System.Reflection.AssemblyVersion("1.1.0.0")]

namespace CabAlignConfig
{
   enum Kind { Float, Int, Bool, Key, Choice, Text, Joystick, JoyButton }

   class Setting
   {
      public string Key, Label, Help, Group, Tab;
      public Kind Kind;
      public double Min, Max, Default;
      public int Decimals;
      public string TextDefault;
      public string[] Choices; // Choice: "value|label"
      public Control Editor;
      public string Loaded;    // value as read from the ini (null = missing, default shown)
   }

   static class Native
   {
      [DllImport("kernel32", CharSet = CharSet.Unicode)]
      public static extern int GetPrivateProfileString(string section, string key, string def, StringBuilder buf, int size, string file);
      [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
      public static extern bool WritePrivateProfileString(string section, string key, string value, string file);

      [StructLayout(LayoutKind.Sequential)]
      public struct JOYINFOEX
      {
         public int dwSize, dwFlags, dwXpos, dwYpos, dwZpos, dwRpos, dwUpos, dwVpos, dwButtons, dwButtonNumber, dwPOV, dwReserved1, dwReserved2;
      }
      [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
      public struct JOYCAPS
      {
         public ushort wMid, wPid;
         [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string szPname;
         public int wXmin, wXmax, wYmin, wYmax, wZmin, wZmax, wNumButtons, wPeriodMin, wPeriodMax, wRmin, wRmax, wUmin, wUmax, wVmin, wVmax, wCaps, wMaxAxes, wNumAxes, wMaxButtons;
         [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string szRegKey;
         [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string szOEMVxD;
      }
      [DllImport("winmm")] public static extern int joyGetPosEx(int id, ref JOYINFOEX info);
      [DllImport("winmm", CharSet = CharSet.Unicode)] public static extern int joyGetDevCapsW(IntPtr id, ref JOYCAPS caps, int size);
      [DllImport("user32")] public static extern bool SetProcessDPIAware();

      public static int Buttons(int id)
      {
         var ji = new JOYINFOEX();
         ji.dwSize = Marshal.SizeOf(typeof(JOYINFOEX));
         ji.dwFlags = 0x80; // JOY_RETURNBUTTONS
         return joyGetPosEx(id, ref ji) == 0 ? ji.dwButtons : -1;
      }
      public static string JoyName(int id)
      {
         var c = new JOYCAPS();
         if (joyGetDevCapsW((IntPtr)id, ref c, Marshal.SizeOf(typeof(JOYCAPS))) != 0)
            return null;
         string name = c.szPname;
         if (c.wMid == 0xFAFA && c.wPid >= 0xF0 && c.wPid <= 0xFF)
            name = "Pinscape (" + name + ")";
         return name + ", " + c.wNumButtons + " buttons";
      }
   }

   static class Defs
   {
      static readonly CultureInfo Inv = CultureInfo.InvariantCulture;
      public static List<Setting> All = new List<Setting>();
      static string tab, group;

      static void Tab(string t) { tab = t; }
      static void Group(string g) { group = g; }
      static Setting Add(string key, Kind kind, string label, string help)
      {
         var s = new Setting { Key = key, Kind = kind, Label = label, Help = help, Group = group, Tab = tab, Min = 0, Max = 1000, Decimals = 1 };
         All.Add(s);
         return s;
      }
      static void F(string key, string label, double def, double min, double max, int dec, string help)
      {
         var s = Add(key, Kind.Float, label, help);
         s.Default = def; s.Min = min; s.Max = max; s.Decimals = dec;
      }
      static void I(string key, string label, int def, int min, int max, string help)
      {
         var s = Add(key, Kind.Int, label, help);
         s.Default = def; s.Min = min; s.Max = max; s.Decimals = 0;
      }
      static void B(string key, string label, bool def, string help) { Add(key, Kind.Bool, label, help).Default = def ? 1 : 0; }
      static void K(string key, string label, int vk, string help) { Add(key, Kind.Key, label, help).Default = vk; }
      static void C(string key, string label, int def, string help, params string[] choices)
      {
         var s = Add(key, Kind.Choice, label, help);
         s.Default = def; s.Choices = choices;
      }
      static void T(string key, string label, string def, string help) { Add(key, Kind.Text, label, help).TextDefault = def; }

      static Defs()
      {
         Tab("Controls");
         Group("Keyboard");
         K("AlignKey", "Align (F8)", 0x77, "Aligns the table to the saved position. Never saves anything, safe for guests.");
         K("CheckKey", "Wireframe / check windows (F7)", 0x76, "Short: wireframe and passthrough windows on/off. Hold: place the wireframe at the controller.");
         K("Key", "Align and save (F9)", 0x78, "Short: align. Hold: save the current table position as the reference.");
         K("UiKey", "Menu position (F6)", 0x75, "Short: save the current view as the launcher/menu position. Hold: forget it.");
         F("LongPressSeconds", "Hold time for saving (s)", 3, 0.5, 10, 1, "How long F9 (or its joystick button) must be held to save.");
         F("LockbarLearnSeconds", "Hold time for placing the wireframe (s)", 3, 0.5, 10, 1, "How long F7 must be held to place the wireframe at the controller.");
         Group("Joystick buttons (e.g. Pinscape)");
         Add("JoystickId", Kind.Joystick, "Joystick", "The game controller whose buttons are used. Off = keyboard only.").Default = -1;
         Add("JoystickAlignButton", Kind.JoyButton, "Button for align (F8)", "Button number as Windows shows it (1-32), 0 = off.");
         Add("JoystickCheckButton", Kind.JoyButton, "Button for wireframe (F7)", "Short: windows on/off. Hold: place the wireframe.");
         Add("JoystickButton", Kind.JoyButton, "Button for align and save (F9)", "Short: align. Hold: save the position.");

         Tab("Alignment");
         Group("Automatic");
         B("AutoAlign", "Align automatically when a table starts", true, "As soon as the controller on the cabinet is seen.");
         F("AutoAlignTimeoutSeconds", "Give up after (s)", 60, 0, 600, 0, "0 = keep trying until it works.");
         B("RealignOnResume", "Realign after the headset was put back on", true, "Measures the controller again and realigns.");
         F("ResumeDelaySeconds", "Wait after putting it on (s)", 1.5, 0, 10, 1, "Lets the tracking settle first.");
         B("AlignToLockbar", "Put every table's lockbar onto the wireframe", true, "Off = use the position saved with F9 for all tables.");
         Group("Measurement");
         F("SettleSeconds", "Wait before measuring (s)", 1, 0, 5, 1, "After the key press.");
         F("SampleSeconds", "Measuring time (s)", 1.5, 0.3, 10, 1, "The controller pose is averaged over this time.");
         F("MaxSpreadCm", "Max. jitter (cm)", 1, 0.1, 10, 1, "A measurement is discarded if the controller jitters more.");
         F("StandTiltDeg", "Stand tilt tolerance (degrees)", 5, 0.5, 45, 1, "F8 only aligns when the controller is tilted as stored by the setup (in its stand).");

         Tab("Cabinet");
         Group("Wireframe");
         B("CabinetModel", "Show the cabinet wireframe", true, "Appears together with the check windows (F7).");
         F("CabWidthCm", "Width at the lockbar (cm)", 0, 0, 200, 1, "0 = the width saved with the wireframe (initially 60 cm).");
         F("CabLockbarDepthCm", "Lockbar depth (cm)", 7, 0, 50, 1, "Front edge to back edge, along its slope.");
         F("CabLockbarHeightCm", "Lockbar front height (cm)", 3, 0, 30, 1, "Height of the lockbar's front face.");
         F("CabFrontHeightCm", "Front panel height (cm)", 25, 0, 150, 1, "Below the lockbar, 0 = not drawn.");
         F("CabFrontSetbackCm", "Front panel setback (cm)", 1, -20, 20, 1, "Behind the lockbar's front edge.");
         F("CabRailLengthCm", "Side rail length (cm)", 30, 0, 200, 1, "Along the rail, 0 = not drawn.");
         F("CabRailAngleDeg", "Lockbar and side rail slope (deg)", 15.5, -45, 45, 1, "Rising toward the back.");
         F("CabRailWidthCm", "Side rail width (cm)", 2, 0, 20, 1, "Drawn as two parallel lines.");
         Group("Buttons");
         F("CabFlipperBackCm", "Flipper buttons: behind front edge (cm)", 12, -50, 100, 1, "Center of the buttons on the sides.");
         F("CabFlipperDownCm", "Flipper buttons: below lockbar top (cm)", 8, 0, 100, 1, "0 = not drawn.");
         F("CabStartRightCm", "Start button: right of middle (cm)", -22, -100, 100, 1, "Negative = left.");
         F("CabStartDownCm", "Start button: below lockbar top (cm)", 10, 0, 100, 1, "0 = not drawn.");
         F("CabPlungerRightCm", "Plunger: right of middle (cm)", 22, -100, 100, 1, "Negative = left.");
         F("CabPlungerDownCm", "Plunger: below lockbar top (cm)", 10, 0, 100, 1, "0 = not drawn.");
         F("CabButtonCm", "Button diameter (cm)", 4, 0.5, 20, 1, "");
         Group("Controller mount");
         F("CabControllerBackCm", "Controller behind front edge (cm)", 10, -50, 200, 1, "Where the left controller sits, centered on the cabinet.");
         F("CabControllerUpCm", "Controller above lockbar top (cm)", 4, -50, 100, 1, "");

         Tab("Fine adjustment");
         Group("Wireframe offset (set in VR with Ctrl + keys)");
         F("LockbarAdjustRightCm", "Right (cm)", 0, -200, 200, 1, "");
         F("LockbarAdjustUpCm", "Up (cm)", 0, -200, 200, 1, "");
         F("LockbarAdjustTowardPlayerCm", "Toward the player (cm)", 0, -200, 200, 1, "");
         F("LockbarAdjustYawDeg", "Turn (deg)", 0, -360, 360, 1, "");
         F("LockbarAdjustPitchDeg", "Tilt back/forward (deg)", 0, -90, 90, 1, "");
         F("LockbarAdjustRollDeg", "Tilt left/right (deg)", 0, -90, 90, 1, "");

         Tab("Display");
         Group("Headset");
         C("Debug", "Info panel", 1, "Status, next setup step and recent messages in the headset.",
           "0|Off", "1|On events and during setup", "2|Always");
         B("Sound", "Beeps", true, "Measurement start, success, saved, error.");
         Group("Check windows (F7)");
         C("CheckAnchor", "Windows on", 1, "Where the passthrough windows sit.", "1|the wireframe (real cabinet)", "0|the lockbar computed by VPX");
         F("CheckWindowCm", "Window size (cm)", 8, 1, 50, 1, "");
         B("CheckFront", "Windows on the front face too", true, "");
         F("FrontDropCm", "Front windows below lockbar top (cm)", 6, 0, 50, 1, "");
         F("TopInsetCm", "Top windows behind the front edge (cm)", 3, 0, 30, 1, "");
         F("FrontOutCm", "Front windows in front of VPX lockbar (cm)", 3, 0, 30, 1, "Only when the windows sit on the VPX lockbar.");
         F("CabWindowCm", "Window around each button (cm)", 6, 0, 30, 1, "0 = off.");
         F("CabLineCm", "Wireframe line width (cm)", 0.3, 0.05, 3, 2, "");
         F("StandRingCm", "Controller rings (cm)", 10, 0, 40, 1, "Diameter of the stand and live rings at the controller. 0 = off.");
         Group("Launcher and menu (F12)");
         B("UiAnchor", "Show at a fixed place at the cabinet", true, "Instead of following your view.");
         B("UiOnModel", "Fixed to the wireframe", true, "Off = at the position saved with F6.");
         F("UiModelRightCm", "Eye position: right (cm)", 0, -100, 100, 1, "Assumed eye position, from the lockbar's front top edge.");
         F("UiModelUpCm", "Eye position: up (cm)", 60, -100, 200, 1, "Larger = menu higher.");
         F("UiModelTowardPlayerCm", "Eye position: toward the player (cm)", 30, -100, 200, 1, "Smaller = menu farther away.");
         B("UiOnRails", "Lay the menu flat on the side rails", true, "Needs 'Fixed to the wireframe'.");
         F("UiRailAlongCm", "Menu center up the rails (cm)", 15, 0, 200, 1, "");
         F("UiRailDistanceCm", "VPX menu distance (cm)", 100, 10, 500, 0, "Menu floats above the rails: smaller. Sits inside the cabinet: larger.");
         F("UiMaxDistanceM", "Use the F6 position within (m)", 1, 0.1, 10, 1, "Farther away = normal behavior.");

         Tab("Advanced");
         Group("Advanced");
         T("Process", "Active in programs starting with", "VPinballX", "Other OpenXR programs are not affected.");
         T("VpxIni", "VPX settings file", "%APPDATA%\\VPinballX\\10.9\\VPinballX.ini", "To notice when the table position is changed in VPX.");
         B("ControllerTest", "Controller test (log)", false, "Logs every 2 s how steadily the left controller is tracked.");
      }

      public static string Fmt(double v, int dec)
      {
         return Math.Round(v, Math.Max(dec, 0)).ToString("0.###", Inv);
      }
      public static bool TryNum(string s, out double v)
      {
         v = 0;
         if (s == null) return false;
         s = s.Trim().Replace(',', '.');
         if (s.StartsWith("0x", StringComparison.OrdinalIgnoreCase))
         {
            int h;
            if (int.TryParse(s.Substring(2), NumberStyles.HexNumber, Inv, out h)) { v = h; return true; }
            return false;
         }
         int sp = s.IndexOfAny(new[] { ' ', '\t', ';' });
         if (sp > 0) s = s.Substring(0, sp);
         return double.TryParse(s, NumberStyles.Float, Inv, out v);
      }
   }

   class KeyItem
   {
      public int Vk; public string Name;
      public override string ToString() { return Name; }
   }

   class Preview : Panel
   {
      public Func<string, double> Get;
      public Preview() { DoubleBuffered = true; BackColor = Color.White; }

      protected override void OnPaint(PaintEventArgs e)
      {
         base.OnPaint(e);
         if (Get == null) return;
         var g = e.Graphics;
         g.SmoothingMode = SmoothingMode.AntiAlias;
         double w = Get("CabWidthCm"); if (w <= 0) w = 60;
         double depth = Get("CabLockbarDepthCm"), lh = Get("CabLockbarHeightCm"), fh = Get("CabFrontHeightCm"), sb = Get("CabFrontSetbackCm");
         double rl = Get("CabRailLengthCm"), ra = Get("CabRailAngleDeg") * Math.PI / 180, rw = Get("CabRailWidthCm");
         double fb = Get("CabFlipperBackCm"), fd = Get("CabFlipperDownCm"), btn = Get("CabButtonCm");
         double sr = Get("CabStartRightCm"), sd = Get("CabStartDownCm"), pr = Get("CabPlungerRightCm"), pd = Get("CabPlungerDownCm");
         double cb = Get("CabControllerBackCm"), cu = Get("CabControllerUpCm");
         var lock_ = new Pen(Color.FromArgb(224, 168, 0), 2.5f); var rail = new Pen(Color.FromArgb(47, 128, 237), 2.5f);
         var body = new Pen(Color.Gray, 2f); var but = new Pen(Color.FromArgb(31, 157, 85), 2f); var ctrl = new Pen(Color.FromArgb(124, 92, 214), 2f);
         var font = new Font("Segoe UI", 9f); var ink = Brushes.DimGray;
         int half = ClientSize.Height / 2;

         // side view (top half): x = back (to the right), y = up
         {
            double bx0 = depth * Math.Cos(ra), by0 = depth * Math.Sin(ra); // the lockbar's back edge: tilted like the rails
            double x0 = -10, x1 = Math.Max(bx0 + rl * Math.Cos(ra), cb) + 10, y1 = Math.Max(by0 + rl * Math.Sin(ra), cu) + 8, y0 = -(lh + fh) - 6;
            float s = (float)Math.Min((ClientSize.Width - 20) / (x1 - x0), (half - 30) / (y1 - y0));
            Func<double, double, PointF> P = (bx, uy) => new PointF((float)(10 + (bx - x0) * s), (float)(22 + (y1 - uy) * s));
            g.DrawString("Side view (player on the left)", font, ink, 6, 4);
            g.DrawPolygon(lock_, new[] { P(0, 0), P(bx0, by0), P(bx0, by0 - lh), P(0, -lh) });
            if (fh > 0) g.DrawLine(body, P(sb, -lh), P(sb, -lh - fh));
            if (rl > 0) g.DrawLine(rail, P(bx0, by0), P(bx0 + rl * Math.Cos(ra), by0 + rl * Math.Sin(ra)));
            if (fd > 0) Circle(g, but, P(fb, -fd), (float)(btn / 2 * s));
            if (sd > 0) g.DrawLine(but, P(sb, -sd + btn / 2), P(sb, -sd - btn / 2));
            var c = P(cb, cu); g.DrawEllipse(ctrl, c.X - 3 * s, c.Y - 1.2f * s, 6 * s, 2.4f * s);
            var o = P(0, 0); g.FillEllipse(Brushes.Red, o.X - 4, o.Y - 4, 8, 8);
         }
         // front view (bottom half): x = right, y = up
         {
            double x0 = -w / 2 - 8, x1 = w / 2 + 8, y1 = 8, y0 = -(lh + fh) - 6;
            float s = (float)Math.Min((ClientSize.Width - 20) / (x1 - x0), (half - 30) / (y1 - y0));
            float left = (float)(ClientSize.Width / 2.0 - (x1 - x0) * s / 2);
            Func<double, double, PointF> P = (rx, uy) => new PointF((float)(left + (rx - x0) * s), (float)(half + 22 + (y1 - uy) * s));
            g.DrawString("Front view", font, ink, 6, half + 4);
            g.DrawPolygon(lock_, new[] { P(-w / 2, 0), P(w / 2, 0), P(w / 2, -lh), P(-w / 2, -lh) });
            if (fh > 0) g.DrawRectangle(body, P(-w / 2, -lh).X, P(0, -lh).Y, (float)(w * s), (float)(fh * s));
            if (rl > 0 && rw > 0)
               foreach (int side in new[] { -1, 1 })
               {
                  var a = P(side * w / 2, 0); var b = P(side * (w / 2 - rw), 0);
                  g.DrawLine(rail, a.X, a.Y - 6, a.X, a.Y); g.DrawLine(rail, b.X, b.Y - 6, b.X, b.Y);
               }
            if (sd > 0) Circle(g, but, P(sr, -sd), (float)(btn / 2 * s));
            if (pd > 0) Circle(g, but, P(pr, -pd), (float)(btn / 2 * s));
            if (fd > 0)
               foreach (int side in new[] { -1, 1 })
               {
                  var p = P(side * w / 2, -fd);
                  g.DrawLine(but, p.X, p.Y - (float)(btn / 2 * s), p.X, p.Y + (float)(btn / 2 * s));
               }
            var cc = P(0, cu); g.DrawEllipse(ctrl, cc.X - 3 * s, cc.Y - 1.2f * s, 6 * s, 2.4f * s);
            var o = P(0, 0); g.FillEllipse(Brushes.Red, o.X - 4, o.Y - 4, 8, 8);
            var bl = P(0, -lh - Math.Max(fh, 0));
            g.DrawString("width " + Defs.Fmt(w, 1) + " cm", font, ink, bl.X - 40, bl.Y + 4);
         }
      }
      static void Circle(Graphics g, Pen p, PointF c, float r) { g.DrawEllipse(p, c.X - r, c.Y - r, 2 * r, 2 * r); }
   }

   class MainForm : Form
   {
      const string Section = "CabAlign";
      const string LayerKey = @"SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit";
      readonly string dir, ini;
      readonly ToolTip tips = new ToolTip { AutoPopDelay = 20000 };
      readonly Label status = new Label { AutoSize = false, Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft };
      readonly Button save = new Button { Text = "Save", Width = 110, Height = 30 };
      readonly TabControl tabs = new TabControl { Dock = DockStyle.Fill };
      readonly Dictionary<string, Setting> byKey = new Dictionary<string, Setting>();
      Preview preview;
      Label layerState, filesState;
      TextBox logBox;
      bool loading;
      DateTime iniStamp;
      Timer joyTimer;

      public MainForm(string iniPath)
      {
         ini = Path.GetFullPath(iniPath);
         dir = Path.GetDirectoryName(ini);
         Text = "CabAlign Config - " + ini;
         Font = new Font("Segoe UI", 9f);
         AutoScaleMode = AutoScaleMode.Dpi;
         ClientSize = new Size(980, 700);
         MinimumSize = new Size(820, 560);
         StartPosition = FormStartPosition.CenterScreen;
         try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }
         foreach (var s in Defs.All) byKey[s.Key] = s;

         tabs.TabPages.Add(BuildSetupTab());
         foreach (string t in Defs.All.Select(x => x.Tab).Distinct())
            tabs.TabPages.Add(BuildTab(t));

         var bottom = new TableLayoutPanel { Dock = DockStyle.Bottom, Height = 46, ColumnCount = 3, Padding = new Padding(8, 6, 8, 6) };
         bottom.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
         bottom.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
         bottom.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
         var reload = new Button { Text = "Reload", Width = 110, Height = 30 };
         reload.Click += (a, b) => { if (ConfirmDiscard()) LoadIni(); };
         save.Click += (a, b) => Save(true);
         bottom.Controls.Add(status, 0, 0);
         bottom.Controls.Add(reload, 1, 0);
         bottom.Controls.Add(save, 2, 0);
         Controls.Add(tabs);
         Controls.Add(bottom);
         AcceptButton = null;

         LoadIni();
         Activated += (a, b) => { RefreshSetup(); if (File.Exists(ini) && File.GetLastWriteTimeUtc(ini) != iniStamp && Changed().Count == 0) LoadIni(); };
         FormClosing += (a, e) => { if (!ConfirmDiscard()) e.Cancel = true; };
      }

      // ---------------------------------------------------------------------------------------------- setup tab
      TabPage BuildSetupTab()
      {
         var page = new TabPage("Setup") { Padding = new Padding(12), AutoScroll = true };
         var t = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 7 };
         t.RowStyles.Add(new RowStyle(SizeType.AutoSize));
         t.RowStyles.Add(new RowStyle(SizeType.AutoSize));
         t.RowStyles.Add(new RowStyle(SizeType.AutoSize));
         t.RowStyles.Add(new RowStyle(SizeType.AutoSize));
         t.RowStyles.Add(new RowStyle(SizeType.AutoSize));
         t.RowStyles.Add(new RowStyle(SizeType.AutoSize));
         t.RowStyles.Add(new RowStyle(SizeType.Percent, 100));

         var about = new LinkLabel { Text = "CabAlign by Dennis Panzner (denvis) - MIT License - github.com/denvis/CabAlign", AutoSize = true, Margin = new Padding(3, 0, 3, 8) };
         about.LinkArea = new LinkArea(about.Text.IndexOf("github.com"), "github.com/denvis/CabAlign".Length);
         about.LinkClicked += (a, e) => Open("https://github.com/denvis/CabAlign");
         var logo = typeof(MainForm).Assembly.GetManifestResourceStream("CabAlign.logo.png");
         if (logo != null)
         {
            var head = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false, Margin = new Padding(0) };
            head.Controls.Add(new PictureBox { Image = Image.FromStream(logo), SizeMode = PictureBoxSizeMode.Zoom, Size = new Size(330, 110), Margin = new Padding(0, 0, 0, 2) });
            head.Controls.Add(about);
            t.Controls.Add(head);
         }
         else
            t.Controls.Add(about);
         t.Controls.Add(Heading("OpenXR layer"));
         layerState = new Label { AutoSize = true, Margin = new Padding(3, 4, 3, 8), MaximumSize = new Size(900, 0) };
         var lb = new FlowLayoutPanel { AutoSize = true, Margin = new Padding(0, 0, 0, 10) };
         var reg = new Button { Text = "Register and enable", AutoSize = true };
         var dis = new Button { Text = "Disable", AutoSize = true };
         var rem = new Button { Text = "Remove", AutoSize = true };
         reg.Click += (a, b) => SetLayer(0);
         dis.Click += (a, b) => SetLayer(1);
         rem.Click += (a, b) => SetLayer(-1);
         tips.SetToolTip(reg, "Registers CabAlign.json from this folder for the current Windows user.");
         tips.SetToolTip(dis, "Keeps the registration but turns the layer off.");
         lb.Controls.AddRange(new Control[] { reg, dis, rem });
         var lp = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false };
         lp.Controls.Add(layerState);
         lp.Controls.Add(lb);
         filesState = new Label { AutoSize = true, Margin = new Padding(3, 0, 3, 8), MaximumSize = new Size(900, 0) };
         lp.Controls.Add(filesState);
         t.Controls.Add(lp);

         t.Controls.Add(Heading("First setup in VR"));
         t.Controls.Add(new Label
         {
            AutoSize = true, MaximumSize = new Size(900, 0), Margin = new Padding(3, 4, 3, 10),
            Text = "1. Mount the left controller on the cabinet and enter its position on the Cabinet tab.\n" +
                   "2. Start a table in VR, stand centered in front of the cabinet and look at the controller.\n" +
                   "3. Hold F7 for 3 s: the wireframe is placed at the controller.\n" +
                   "4. Fit the wireframe to the real cabinet with Ctrl + keys (see the README), then press F8.\n" +
                   "5. Press F7 to hide the wireframe. From now on every table aligns by itself."
         });

         var lh = new FlowLayoutPanel { AutoSize = true, Margin = new Padding(0, 6, 0, 0) };
         lh.Controls.Add(Heading("CabAlign.log"));
         foreach (var pair in new[] { Tuple.Create("Refresh", (Action)ReadLog), Tuple.Create("Open log", (Action)(() => Open(Path.Combine(dir, "CabAlign.log")))),
                                      Tuple.Create("Open folder", (Action)(() => Open(dir))), Tuple.Create("README", (Action)(() => Open(Path.Combine(dir, "README.md")))) })
         {
            var b = new Button { Text = pair.Item1, AutoSize = true };
            var act = pair.Item2;
            b.Click += (a, e) => act();
            lh.Controls.Add(b);
         }
         t.Controls.Add(lh);
         logBox = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Both, WordWrap = false, Dock = DockStyle.Fill,
                                Font = new Font("Consolas", 8.5f), BackColor = Color.White, MinimumSize = new Size(0, 160) };
         t.Controls.Add(logBox);
         page.Controls.Add(t);
         return page;
      }

      static Label Heading(string s)
      {
         return new Label { Text = s, AutoSize = true, Font = new Font("Segoe UI", 10.5f, FontStyle.Bold), Margin = new Padding(0, 6, 8, 2) };
      }

      string JsonPath { get { return Path.Combine(dir, "CabAlign.json"); } }

      void RefreshSetup()
      {
         if (layerState == null) return;
         var lines = new List<string>();
         Color col = Color.DarkGreen;
         using (var k = Registry.CurrentUser.OpenSubKey(LayerKey))
         {
            object v = k == null ? null : k.GetValue(JsonPath);
            if (v == null) { lines.Add("Not registered: VPX does not load CabAlign. Click 'Register and enable'."); col = Color.Firebrick; }
            else if (Convert.ToInt32(v) == 0) lines.Add("Registered and enabled: " + JsonPath);
            else { lines.Add("Registered but disabled: " + JsonPath); col = Color.DarkOrange; }
            if (k != null)
               foreach (string n in k.GetValueNames())
                  if (!string.Equals(n, JsonPath, StringComparison.OrdinalIgnoreCase) && n.IndexOf("cabalign", StringComparison.OrdinalIgnoreCase) >= 0)
                  {
                     lines.Add("Another CabAlign is registered too: " + n + (Convert.ToInt32(k.GetValue(n)) == 0 ? " (enabled)" : " (disabled)"));
                     col = Color.DarkOrange;
                  }
         }
         layerState.Text = string.Join("\n", lines);
         layerState.ForeColor = col;
         var f = new List<string>();
         foreach (string n in new[] { "CabAlign.dll", "CabAlign.json", "CabAlign.ini" })
            if (!File.Exists(Path.Combine(dir, n))) f.Add(n + " is missing in " + dir);
         f.Add(File.Exists(Path.Combine(dir, "CabAlign.dat")) ? "Calibration (CabAlign.dat): saved." : "Calibration (CabAlign.dat): none yet - do the first setup in VR.");
         filesState.Text = string.Join("\n", f);
      }

      void SetLayer(int value)
      {
         try
         {
            if (value < 0)
            {
               using (var k = Registry.CurrentUser.OpenSubKey(LayerKey, true))
                  if (k != null) k.DeleteValue(JsonPath, false);
            }
            else
            {
               if (!File.Exists(JsonPath)) { MessageBox.Show(this, "CabAlign.json not found in " + dir, "CabAlign"); return; }
               using (var k = Registry.CurrentUser.CreateSubKey(LayerKey))
                  k.SetValue(JsonPath, value, RegistryValueKind.DWord);
            }
         }
         catch (Exception ex) { MessageBox.Show(this, ex.Message, "CabAlign"); }
         RefreshSetup();
      }

      void ReadLog()
      {
         string p = Path.Combine(dir, "CabAlign.log");
         try
         {
            if (!File.Exists(p)) { logBox.Text = "No log yet. It appears after VPX was started in VR with the layer enabled."; return; }
            string[] all;
            using (var fs = new FileStream(p, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            using (var r = new StreamReader(fs, Encoding.Default))
               all = r.ReadToEnd().Replace("\r\n", "\n").Split('\n');
            logBox.Text = string.Join("\r\n", all.Skip(Math.Max(0, all.Length - 200)));
            logBox.SelectionStart = logBox.TextLength;
            logBox.ScrollToCaret();
         }
         catch (Exception ex) { logBox.Text = ex.Message; }
      }

      static void Open(string path)
      {
         try { Process.Start(path); } catch (Exception ex) { MessageBox.Show(ex.Message, "CabAlign"); }
      }

      // ---------------------------------------------------------------------------------------------- settings tabs
      TabPage BuildTab(string name)
      {
         var page = new TabPage(name) { Padding = new Padding(8) };
         var scroll = new Panel { Dock = DockStyle.Fill, AutoScroll = true };
         var t = new TableLayoutPanel { AutoSize = true, ColumnCount = 3, Location = new Point(4, 4) };
         t.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
         t.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
         t.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
         string group = null;
         foreach (var s in Defs.All.Where(x => x.Tab == name))
         {
            if (s.Group != group)
            {
               group = s.Group;
               var h = Heading(group);
               t.Controls.Add(h);
               t.SetColumnSpan(h, 3);
            }
            var label = new Label { Text = s.Label, AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(12, 6, 10, 6) };
            Control ed = MakeEditor(s);
            s.Editor = ed;
            var help = new Label { Text = s.Help, AutoSize = true, ForeColor = Color.DimGray, Anchor = AnchorStyles.Left, MaximumSize = new Size(name == "Cabinet" ? 250 : 380, 0), Margin = new Padding(8, 6, 3, 6) };
            tips.SetToolTip(label, s.Key + (s.Help.Length > 0 ? ": " + s.Help : ""));
            tips.SetToolTip(ed, s.Key);
            t.Controls.Add(label);
            t.Controls.Add(ed);
            t.Controls.Add(help);
         }
         scroll.Controls.Add(t);
         if (name == "Cabinet")
         {
            var split = new SplitContainer { Dock = DockStyle.Fill, FixedPanel = FixedPanel.Panel2, SplitterWidth = 6 };
            preview = new Preview { Dock = DockStyle.Fill, BorderStyle = BorderStyle.FixedSingle, Get = Value };
            split.Panel1.Controls.Add(scroll);
            split.Panel2.Controls.Add(preview);
            page.Controls.Add(split);
            page.Layout += (a, b) => { int w = Math.Max(260, page.ClientSize.Width - 640); if (split.Width > w + 100) split.SplitterDistance = split.Width - w; };
            var hint = new Label { Dock = DockStyle.Bottom, Height = 22, ForeColor = Color.DimGray, Text = "All in cm from the red point: the middle of the lockbar's front top edge. Takes effect on the next VPX start." };
            page.Controls.Add(hint);
         }
         else
            page.Controls.Add(scroll);
         return page;
      }

      Control MakeEditor(Setting s)
      {
         switch (s.Kind)
         {
            case Kind.Float:
            case Kind.Int:
            {
               var n = new NumericUpDown { Width = 90, DecimalPlaces = s.Decimals, Minimum = (decimal)s.Min, Maximum = (decimal)s.Max,
                                           Increment = (decimal)Math.Pow(10, -Math.Min(s.Decimals, 1)), TextAlign = HorizontalAlignment.Right, Anchor = AnchorStyles.Left };
               n.ValueChanged += (a, b) => Touched();
               n.KeyUp += (a, b) => Touched();
               return n;
            }
            case Kind.Bool:
            {
               var c = new CheckBox { AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(3, 6, 3, 3) };
               c.CheckedChanged += (a, b) => Touched();
               return c;
            }
            case Kind.Text:
            {
               var tb = new TextBox { Width = 340, Anchor = AnchorStyles.Left };
               tb.TextChanged += (a, b) => Touched();
               return tb;
            }
            case Kind.Key:
            {
               var cb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 120, Anchor = AnchorStyles.Left };
               cb.Items.Add(new KeyItem { Vk = 0, Name = "Off" });
               for (int i = 1; i <= 12; i++) cb.Items.Add(new KeyItem { Vk = 0x6F + i, Name = "F" + i });
               cb.SelectedIndexChanged += (a, b) => Touched();
               return cb;
            }
            case Kind.Choice:
            {
               var cb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 260, Anchor = AnchorStyles.Left };
               foreach (string c in s.Choices) cb.Items.Add(c.Split('|')[1]);
               cb.SelectedIndexChanged += (a, b) => Touched();
               return cb;
            }
            case Kind.Joystick:
            {
               var cb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 340, Anchor = AnchorStyles.Left };
               cb.Items.Add(new KeyItem { Vk = -1, Name = "Off" });
               for (int i = 0; i < 16; i++)
               {
                  if (Native.Buttons(i) < 0) continue;
                  cb.Items.Add(new KeyItem { Vk = i, Name = i + ": " + (Native.JoyName(i) ?? "joystick") });
               }
               cb.SelectedIndexChanged += (a, b) => Touched();
               return cb;
            }
            default: // JoyButton: number + detect
            {
               var p = new FlowLayoutPanel { AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(0), WrapContents = false };
               var n = new NumericUpDown { Width = 60, Minimum = 0, Maximum = 32, TextAlign = HorizontalAlignment.Right };
               var b = new Button { Text = "Detect", AutoSize = true, Margin = new Padding(6, 0, 0, 0) };
               n.ValueChanged += (a, e) => Touched();
               b.Click += (a, e) => Detect(n, b);
               tips.SetToolTip(b, "Click, then press the cabinet button within 6 seconds.");
               p.Controls.Add(n);
               p.Controls.Add(b);
               p.Tag = n;
               return p;
            }
         }
      }

      int SelectedJoystick()
      {
         var cb = (ComboBox)byKey["JoystickId"].Editor;
         var k = cb.SelectedItem as KeyItem;
         return k == null ? -1 : k.Vk;
      }

      void Detect(NumericUpDown target, Button b)
      {
         if (joyTimer != null) return;
         int id = SelectedJoystick();
         if (id < 0) { MessageBox.Show(this, "Choose the joystick first.", "CabAlign"); return; }
         int start = Native.Buttons(id);
         DateTime until = DateTime.Now.AddSeconds(6);
         string old = b.Text;
         joyTimer = new Timer { Interval = 30 };
         joyTimer.Tick += (a, e) =>
         {
            int now = Native.Buttons(id);
            int fresh = now < 0 ? 0 : now & ~Math.Max(start, 0);
            b.Text = "Press... " + Math.Ceiling((until - DateTime.Now).TotalSeconds);
            if (fresh != 0 || DateTime.Now > until)
            {
               joyTimer.Stop(); joyTimer.Dispose(); joyTimer = null;
               b.Text = old;
               if (fresh != 0)
                  for (int i = 0; i < 32; i++)
                     if ((fresh & (1 << i)) != 0) { target.Value = i + 1; break; }
               if (fresh == 0) status.Text = "No button pressed.";
            }
            else if (now >= 0)
               start &= now; // released buttons may be pressed again
         };
         joyTimer.Start();
      }

      // ---------------------------------------------------------------------------------------------- values
      static string ReadRaw(string file, string key)
      {
         var sb = new StringBuilder(1024);
         Native.GetPrivateProfileString(Section, key, "\u0001", sb, sb.Capacity, file);
         string v = sb.ToString();
         return v == "\u0001" ? null : v;
      }

      void LoadIni()
      {
         loading = true;
         foreach (var s in Defs.All)
         {
            s.Loaded = File.Exists(ini) ? ReadRaw(ini, s.Key) : null;
            SetEditor(s, s.Loaded);
         }
         iniStamp = File.Exists(ini) ? File.GetLastWriteTimeUtc(ini) : DateTime.MinValue;
         loading = false;
         RefreshSetup();
         ReadLog();
         Touched();
         if (!File.Exists(ini)) status.Text = "CabAlign.ini not found: Save creates it with the values shown.";
      }

      void SetEditor(Setting s, string raw)
      {
         double v;
         bool has = Defs.TryNum(raw, out v);
         if (!has) v = s.Default;
         switch (s.Kind)
         {
            case Kind.Float:
            case Kind.Int:
            {
               var n = (NumericUpDown)s.Editor;
               n.Value = (decimal)Math.Max(s.Min, Math.Min(s.Max, Math.Round(v, s.Decimals)));
               break;
            }
            case Kind.Bool: ((CheckBox)s.Editor).Checked = v != 0; break;
            case Kind.Text: ((TextBox)s.Editor).Text = raw == null ? s.TextDefault : raw.Trim(); break;
            case Kind.Key:
            case Kind.Joystick:
            {
               var cb = (ComboBox)s.Editor;
               KeyItem match = cb.Items.Cast<KeyItem>().FirstOrDefault(k => k.Vk == (int)v);
               if (match == null)
               {
                  match = new KeyItem { Vk = (int)v, Name = s.Kind == Kind.Key ? "0x" + ((int)v).ToString("X2") : (int)v + ": not connected" };
                  cb.Items.Add(match);
               }
               cb.SelectedItem = match;
               break;
            }
            case Kind.Choice:
            {
               var cb = (ComboBox)s.Editor;
               int i = Array.FindIndex(s.Choices, c => c.Split('|')[0] == ((int)v).ToString(CultureInfo.InvariantCulture));
               cb.SelectedIndex = Math.Max(0, i);
               break;
            }
            case Kind.JoyButton:
               ((NumericUpDown)((Control)s.Editor).Tag).Value = (decimal)Math.Max(0, Math.Min(32, (int)v));
               break;
         }
      }

      // the editor's value as it would be written to the ini
      string EditorText(Setting s)
      {
         switch (s.Kind)
         {
            case Kind.Float:
            case Kind.Int: return Defs.Fmt((double)((NumericUpDown)s.Editor).Value, s.Decimals);
            case Kind.Bool: return ((CheckBox)s.Editor).Checked ? "1" : "0";
            case Kind.Text: return ((TextBox)s.Editor).Text.Trim();
            case Kind.Key:
            {
               var k = ((ComboBox)s.Editor).SelectedItem as KeyItem;
               return k == null || k.Vk == 0 ? "0" : "0x" + k.Vk.ToString("X2");
            }
            case Kind.Joystick:
            {
               var k = ((ComboBox)s.Editor).SelectedItem as KeyItem;
               return k == null ? "-1" : k.Vk.ToString(CultureInfo.InvariantCulture);
            }
            case Kind.Choice: return s.Choices[Math.Max(0, ((ComboBox)s.Editor).SelectedIndex)].Split('|')[0];
            default: return ((int)((NumericUpDown)((Control)s.Editor).Tag).Value).ToString(CultureInfo.InvariantCulture);
         }
      }

      double Value(string key)
      {
         double v;
         return Defs.TryNum(EditorText(byKey[key]), out v) ? v : 0;
      }

      // what the layer currently gets for this key (file value or its default), in the same text form
      string Effective(Setting s)
      {
         if (s.Kind == Kind.Text) return s.Loaded == null ? s.TextDefault : s.Loaded.Trim();
         double v;
         if (!Defs.TryNum(s.Loaded, out v)) v = s.Default;
         switch (s.Kind)
         {
            case Kind.Bool: return v != 0 ? "1" : "0";
            case Kind.Key: return (int)v == 0 ? "0" : "0x" + ((int)v).ToString("X2");
            case Kind.Float: return Defs.Fmt(v, s.Decimals);
            default: return ((int)v).ToString(CultureInfo.InvariantCulture);
         }
      }

      List<Setting> Changed()
      {
         return Defs.All.Where(s => s.Editor != null && EditorText(s) != Effective(s)).ToList();
      }

      void Touched()
      {
         if (loading) return;
         int n = Changed().Count;
         status.Text = n == 0 ? "No unsaved changes." : n + (n == 1 ? " unsaved change." : " unsaved changes.") + " Changes take effect on the next VPX start.";
         status.ForeColor = n == 0 ? Color.DimGray : Color.DarkOrange;
         save.Enabled = n > 0 || !File.Exists(ini);
         if (preview != null) preview.Invalidate();
         // F-key conflicts
         var used = new Dictionary<string, string>();
         foreach (var s in Defs.All.Where(x => x.Kind == Kind.Key && x.Editor != null))
         {
            string t = EditorText(s);
            if (t == "0") continue;
            if (used.ContainsKey(t)) { status.Text = "Warning: '" + s.Label + "' uses the same key as '" + used[t] + "'. " + status.Text; status.ForeColor = Color.Firebrick; }
            else used[t] = s.Label;
         }
      }

      bool ConfirmDiscard()
      {
         if (Changed().Count == 0) return true;
         var r = MessageBox.Show(this, "Save your changes to CabAlign.ini?", "CabAlign", MessageBoxButtons.YesNoCancel);
         if (r == DialogResult.Cancel) return false;
         if (r == DialogResult.Yes) return Save(true);
         return true;
      }

      public bool Save(bool interactive)
      {
         var ch = Changed();
         if (!File.Exists(ini))
            ch = Defs.All.ToList(); // new file: write everything
         // keys the layer changed meanwhile (e.g. fine adjustment in VR) and the user did not touch stay as they are
         var conflicts = ch.Where(s => File.Exists(ini) && ReadRaw(ini, s.Key) != s.Loaded).ToList();
         if (conflicts.Count > 0 && interactive)
         {
            var r = MessageBox.Show(this, "CabAlign.ini was changed outside this window for:\n" + string.Join(", ", conflicts.Select(c => c.Key)) +
               "\n\nOverwrite them with the values shown here?", "CabAlign", MessageBoxButtons.YesNo);
            if (r == DialogResult.No) ch = ch.Except(conflicts).ToList();
         }
         try
         {
            foreach (var s in ch)
               if (!Native.WritePrivateProfileString(Section, s.Key, EditorText(s), ini))
                  throw new IOException("Could not write " + ini + " (error " + Marshal.GetLastWin32Error() + ")");
         }
         catch (Exception ex)
         {
            if (interactive) MessageBox.Show(this, ex.Message, "CabAlign"); else Console.Error.WriteLine(ex.Message);
            return false;
         }
         LoadIni();
         bool vpx = Process.GetProcesses().Any(p => { try { return p.ProcessName.StartsWith("VPinballX", StringComparison.OrdinalIgnoreCase); } catch { return false; } });
         status.Text = "Saved " + ch.Count + (ch.Count == 1 ? " value." : " values.") + (vpx ? " VPX is running: restart it to use them." : "");
         status.ForeColor = Color.DarkGreen;
         return true;
      }

      // --apply Key=Value;Key=Value
      public bool Apply(string list)
      {
         foreach (string pair in list.Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries))
         {
            int eq = pair.IndexOf('=');
            Setting s;
            if (eq < 1 || !byKey.TryGetValue(pair.Substring(0, eq).Trim(), out s)) { Console.Error.WriteLine("Unknown setting: " + pair); return false; }
            SetEditor(s, pair.Substring(eq + 1));
         }
         return Save(false);
      }

      public void Shots(string folder)
      {
         Directory.CreateDirectory(folder);
         CreateControl();
         Show();
         foreach (TabPage p in tabs.TabPages)
         {
            tabs.SelectedTab = p;
            Application.DoEvents();
            using (var bmp = new Bitmap(Width, Height))
            {
               DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
               bmp.Save(Path.Combine(folder, "config-" + p.Text.ToLowerInvariant().Replace(' ', '-') + ".png"));
            }
         }
      }
   }

   static class Program
   {
      [STAThread]
      static int Main(string[] args)
      {
         try { Native.SetProcessDPIAware(); } catch { }
         System.Threading.Thread.CurrentThread.CurrentCulture = CultureInfo.InvariantCulture; // decimal point, like the ini
         Application.EnableVisualStyles();
         Application.SetCompatibleTextRenderingDefault(false);
         string exeDir = Path.GetDirectoryName(Application.ExecutablePath);
         string ini = Path.Combine(exeDir, "CabAlign.ini");
         if (!File.Exists(ini) && File.Exists(Path.Combine(exeDir, "..", "CabAlign.ini")))
            ini = Path.Combine(exeDir, "..", "CabAlign.ini"); // run from the config folder of the repo
         string shot = null, apply = null;
         for (int i = 0; i < args.Length; i++)
         {
            if (args[i] == "--ini" && i + 1 < args.Length) ini = args[++i];
            else if (args[i] == "--shot" && i + 1 < args.Length) shot = args[++i];
            else if (args[i] == "--apply" && i + 1 < args.Length) apply = args[++i];
         }
         var f = new MainForm(ini);
         if (apply != null) return f.Apply(apply) ? 0 : 1;
         if (shot != null) { f.Shots(shot); return 0; }
         Application.Run(f);
         return 0;
      }
   }
}
