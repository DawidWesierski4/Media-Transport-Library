// MTL Live Demo launcher: a splash window, then the dashboard in its own Edge app window.
// It starts the demo server (demo.ps1 -Role rx) when it does not answer, and starts the
// streams when they do not run. Build: build_launcher.ps1 (csc of .NET Framework 4).
using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Net;
using System.Threading;
using System.Windows.Forms;

static class MtlLiveDemo {
    const string Url = "http://localhost:8080/";
    static readonly string AppDir = AppDomain.CurrentDomain.BaseDirectory;
    static readonly string DemoDir = Path.GetFullPath(Path.Combine(AppDir, ".."));

    static string Get(string path, int ms) {
        try {
            var r = (HttpWebRequest)WebRequest.Create(Url + path.TrimStart('/'));
            r.Timeout = ms; r.ReadWriteTimeout = ms; r.Proxy = null;
            using (var resp = r.GetResponse()) using (var s = new StreamReader(resp.GetResponseStream())) return s.ReadToEnd();
        } catch { return null; }
    }
    static void Post(string path, int ms) {
        try {
            var r = (HttpWebRequest)WebRequest.Create(Url + path.TrimStart('/'));
            r.Method = "POST"; r.ContentLength = 0; r.Timeout = ms; r.Proxy = null;
            using (r.GetResponse()) { }
        } catch { }
    }

    class Splash : Form {
        public Label Status = new Label();
        public Splash() {
            FormBorderStyle = FormBorderStyle.None; StartPosition = FormStartPosition.CenterScreen;
            Size = new Size(520, 240); BackColor = Color.FromArgb(16, 18, 22); ShowInTaskbar = true; TopMost = true;
            Text = "MTL Live Demo";
            try { Icon = new Icon(Path.Combine(AppDir, "mtl.ico")); } catch { }
            var pic = new PictureBox { Size = new Size(128, 128), Location = new Point(28, 40), SizeMode = PictureBoxSizeMode.Zoom, BackColor = Color.Transparent };
            try { pic.Image = Image.FromFile(Path.Combine(AppDir, "mtl-256.png")); } catch { }
            var title = new Label { Text = "MTL Live Demo", ForeColor = Color.White, Font = new Font("Segoe UI Semibold", 22f), AutoSize = true, Location = new Point(176, 48) };
            var sub = new Label { Text = "15 x UHD SMPTE ST 2110 on Windows\nIntel® Media Transport Library", ForeColor = Color.FromArgb(156, 156, 156), Font = new Font("Segoe UI", 10.5f), AutoSize = true, Location = new Point(180, 96) };
            Status.ForeColor = Color.FromArgb(51, 140, 237); Status.Font = new Font("Segoe UI", 10f); Status.AutoSize = true; Status.Location = new Point(180, 160);
            Controls.AddRange(new Control[] { pic, title, sub, Status });
        }
        protected override void OnPaint(PaintEventArgs e) {
            base.OnPaint(e);
            using (var b = new LinearGradientBrush(new Rectangle(0, 0, Width, 4), Color.FromArgb(51, 140, 237), Color.FromArgb(231, 102, 36), 0f))
                e.Graphics.FillRectangle(b, 0, 0, Width, 4);
        }
    }

    static void Say(Splash f, string t) { try { f.BeginInvoke((Action)(() => f.Status.Text = t)); } catch { } }

    [STAThread]
    static void Main() {
        Application.EnableVisualStyles();
        var splash = new Splash();
        new Thread(() => {
            try { Run(splash); }
            catch (Exception e) { Say(splash, "Error: " + e.Message); Thread.Sleep(5000); }
            try { splash.BeginInvoke((Action)splash.Close); } catch { }
        }) { IsBackground = true }.Start();
        Application.Run(splash);
    }

    static void Run(Splash f) {
        Say(f, "Connecting to the demo server...");
        if (Get("api/state", 1500) == null) {
            Say(f, "Starting the demo server...");
            var psi = new ProcessStartInfo("powershell.exe",
                "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + Path.Combine(DemoDir, "demo.ps1") + "\" -Role rx") {
                UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = DemoDir };
            Process.Start(psi);
            for (int i = 0; i < 40 && Get("api/state", 1000) == null; i++) Thread.Sleep(500);
        }
        string st = Get("api/state", 3000) ?? "";
        if (st.IndexOf("\"running\":true", StringComparison.Ordinal) < 0) {
            Say(f, "Starting 15 streams (sender and receiver)...");
            Post("api/start", 60000);
        }
        Say(f, "Opening the dashboard...");
        string edge = Environment.ExpandEnvironmentVariables(@"%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe");
        if (!File.Exists(edge)) edge = Environment.ExpandEnvironmentVariables(@"%ProgramFiles%\Microsoft\Edge\Application\msedge.exe");
        string profile = Path.Combine(DemoDir, "..", "edge-profile");
        Process.Start(new ProcessStartInfo(edge, "--app=" + Url + "?lite --user-data-dir=\"" + Path.GetFullPath(profile) +
            "\" --start-maximized --no-first-run --no-default-browser-check --disable-features=Translate") { UseShellExecute = false });
        Thread.Sleep(2500);
    }
}
