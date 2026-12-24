// Shots.cs: opens brodalf.exe on a Windows desktop, goes through its tabs,
// menus and dialogs, and saves a screenshot of each, for people to look
// at. It is a test tool only: it is not part of BRODALF and not shipped.
//
// It is also a check, run by CI on every push (.github/workflows/
// ui-screenshots.yml): it exits with 1, and lists what went wrong in
// failures.txt beside the screenshots, when BRODALF crashes or ends by
// itself, stops responding, writes an error to its log (a crash or a fault
// it reports to its developers), does not close when asked, or when a step
// does not get the window, dialog, menu, job, tree item or list row it
// expects. Everything else is the same as before: the screenshots,
// manifest.tsv and driver.log.
//
// It works from outside, as a person would: it sends the window the same
// WM_COMMAND messages its menus and buttons send, presses keys, and copies
// what is on the screen. Every dialog it opens it closes with Cancel or
// No, so it changes nothing, except where a step says so (a quick check,
// a backup to the extra place and to every drive, restores, to show the
// window while a job runs).
//
// Written for the C# 5 compiler in .NET Framework (csc.exe), which every
// Windows PC has:
//   csc /platform:x64 /r:System.Drawing.dll /out:shots.exe Shots.cs
// Then:
//   shots.exe --resolution 1920 1080
//   shots.exe --exe brodalf.exe --db "C:\BrodalfDemo\My backups.brodalf" --ids ids.txt
//             --out shots\en-light --lang en --theme light --pass PASSPHRASE
//             --vhd-dir C:\BrodalfVHD [--extras]
// With --readme it takes only the pictures README.md shows (ReadmePictures;
// readme-pictures.ps1 makes the database for them and runs it).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Microsoft.Win32;

[StructLayout(LayoutKind.Sequential)]
struct RECT { public int Left, Top, Right, Bottom; }

[StructLayout(LayoutKind.Sequential)]
struct TVITEM {
    public uint mask; public IntPtr hItem; public uint state, stateMask; public IntPtr pszText;
    public int cchTextMax, iImage, iSelectedImage, cChildren; public IntPtr lParam;
}

[StructLayout(LayoutKind.Sequential)]
struct LVITEM {
    public uint mask; public int iItem, iSubItem; public uint state, stateMask; public IntPtr pszText;
    public int cchTextMax, iImage; public IntPtr lParam; public int iIndent, iGroupId; public uint cColumns;
    public IntPtr puColumns, piColFmt; public int iGroup;
}

[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
struct DEVMODE {
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
    public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
    public int dmFields, dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
    public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
    public short dmLogPixels;
    public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
    public int dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
}

static class N {
    public delegate bool EnumProc(IntPtr h, IntPtr lp);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lp);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr lp);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int index);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr h, string name);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr wp, IntPtr lp, uint flags, uint ms, out IntPtr result);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")]
    public static extern IntPtr SendMessageTimeoutStr(IntPtr h, uint msg, IntPtr wp, string lp, uint flags, uint ms, out IntPtr result);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageTimeoutW")]
    public static extern IntPtr SendMessageTimeoutSb(IntPtr h, uint msg, IntPtr wp, StringBuilder lp, uint flags, uint ms, out IntPtr result);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern IntPtr GetMenu(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetSubMenu(IntPtr m, int pos);
    [DllImport("user32.dll")] public static extern int GetMenuItemCount(IntPtr m);
    [DllImport("user32.dll")] public static extern uint GetMenuState(IntPtr m, uint id, uint flags);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool EnumDisplaySettings(string dev, int mode, ref DEVMODE dm);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int ChangeDisplaySettings(ref DEVMODE dm, int flags);
    [DllImport("kernel32.dll")] public static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")] public static extern IntPtr VirtualAllocEx(IntPtr p, IntPtr addr, UIntPtr size, uint type, uint protect);
    [DllImport("kernel32.dll")] public static extern bool VirtualFreeEx(IntPtr p, IntPtr addr, UIntPtr size, uint type);
    [DllImport("kernel32.dll")] public static extern bool WriteProcessMemory(IntPtr p, IntPtr addr, byte[] buf, UIntPtr n, out UIntPtr done);
    [DllImport("kernel32.dll")] public static extern bool ReadProcessMemory(IntPtr p, IntPtr addr, byte[] buf, UIntPtr n, out UIntPtr done);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}

// A block of memory in brodalf.exe, for the list and tree messages that
// take a pointer (Windows copies those only for its oldest controls).
class Remote : IDisposable {
    IntPtr proc, mem;
    const int Size = 8192;
    public Remote(int pid) {
        proc = N.OpenProcess(0x0008 | 0x0010 | 0x0020 | 0x0400, false, pid);
        if (proc == IntPtr.Zero) throw new Exception("cannot open brodalf.exe's memory");
        mem = N.VirtualAllocEx(proc, IntPtr.Zero, (UIntPtr)Size, 0x3000, 0x04);
        if (mem == IntPtr.Zero) throw new Exception("cannot allocate in brodalf.exe");
    }
    public IntPtr At(int off) { return new IntPtr(mem.ToInt64() + off); }
    public void Write(int off, byte[] b) { UIntPtr n; N.WriteProcessMemory(proc, At(off), b, (UIntPtr)b.Length, out n); }
    public byte[] Read(int off, int len) { byte[] b = new byte[len]; UIntPtr n; N.ReadProcessMemory(proc, At(off), b, (UIntPtr)len, out n); return b; }
    public void Dispose() {
        if (mem != IntPtr.Zero) N.VirtualFreeEx(proc, mem, UIntPtr.Zero, 0x8000);
        if (proc != IntPtr.Zero) N.CloseHandle(proc);
        mem = proc = IntPtr.Zero;
    }
    public static byte[] Bytes<T>(T s) where T : struct {
        int n = Marshal.SizeOf(typeof(T));
        byte[] b = new byte[n];
        IntPtr p = Marshal.AllocHGlobal(n);
        Marshal.StructureToPtr(s, p, false);
        Marshal.Copy(p, b, 0, n);
        Marshal.FreeHGlobal(p);
        return b;
    }
    public string ReadString(int off, int chars) {
        string s = Encoding.Unicode.GetString(Read(off, chars * 2));
        int z = s.IndexOf('\0');
        return z >= 0 ? s.Substring(0, z) : s;
    }
}

static class Shots {
    const uint WM_COMMAND = 0x0111, WM_CLOSE = 0x0010, WM_SETTEXT = 0x000C, WM_GETTEXT = 0x000D, WM_GETTEXTLENGTH = 0x000E;
    const uint WM_CANCELMODE = 0x001F, BFFM_SETSELECTIONW = 0x0400 + 103;
    const uint WM_USER = 0x0400, TDM_CLICK_BUTTON = WM_USER + 102, MN_GETHMENU = 0x01E1;
    const uint TVM_EXPAND = 0x1102, TVM_GETNEXTITEM = 0x110A, TVM_SELECTITEM = 0x110B, TVM_GETITEMW = 0x113E, TVM_ENSUREVISIBLE = 0x1114;
    const uint LVM_GETITEMCOUNT = 0x1004, LVM_ENSUREVISIBLE = 0x1013, LVM_SETITEMSTATE = 0x102B, LVM_GETITEMTEXTW = 0x1073;
    const uint CB_GETCOUNT = 0x0146, CB_GETLBTEXT = 0x0148, CB_GETLBTEXTLEN = 0x0149, CB_SETCURSEL = 0x014E;
    const int IDOK = 1, IDCANCEL = 2, IDYES = 6, IDNO = 7;
    const byte VK_RETURN = 0x0D, VK_ESCAPE = 0x1B, VK_LEFT = 0x25, VK_UP = 0x26, VK_RIGHT = 0x27, VK_DOWN = 0x28, VK_F10 = 0x79, VK_HOME = 0x24;

    static Dictionary<string, int> ids = new Dictionary<string, int>();
    static string exe, db, outDir, lang = "en", theme = "light", pass = "", vhdDir = "";
    static bool extras, readme; // readme: pictures named as README.md names them
    static Process proc;
    static IntPtr main;
    static int shotNo;
    static StreamWriter manifest, log;
    static HashSet<IntPtr> handled = new HashSet<IntPtr>();

    // What went wrong, in order; the run fails when there is anything here.
    static List<string> failures = new List<string>();
    static string phase = "";
    // Where brodalf.log was when BRODALF last started: what it writes after that is read for errors.
    static string appLog;
    static long appLogAt;
    static Stopwatch unresponsive = new Stopwatch();

    static int Main(string[] args) {
        N.SetProcessDPIAware();
        try {
            if (args.Length == 3 && args[0] == "--resolution") return SetResolution(int.Parse(args[1]), int.Parse(args[2]));
            for (int i = 0; i + 1 < args.Length; i++) {
                if (args[i] == "--exe") exe = args[++i];
                else if (args[i] == "--db") db = args[++i];
                else if (args[i] == "--out") outDir = args[++i];
                else if (args[i] == "--lang") lang = args[++i];
                else if (args[i] == "--theme") theme = args[++i];
                else if (args[i] == "--pass") pass = args[++i];
                else if (args[i] == "--vhd-dir") vhdDir = args[++i];
                else if (args[i] == "--ids") LoadIds(args[++i]);
            }
            foreach (string a in args) if (a == "--extras") extras = true; else if (a == "--readme") readme = true;
            Directory.CreateDirectory(outDir);
            manifest = new StreamWriter(Path.Combine(outDir, "manifest.tsv"), false, new UTF8Encoding(false));
            log = new StreamWriter(Path.Combine(outDir, "driver.log"), false, new UTF8Encoding(false));
            manifest.AutoFlush = log.AutoFlush = true;
            string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            appLog = Path.Combine(Path.Combine(local, "BRODALF"), "brodalf.log");
            Run();
        } catch (Exception e) {
            Fail("the run stopped: " + e);
        } finally {
            try { if (proc != null && !proc.HasExited) { Log("killing brodalf.exe"); proc.Kill(); } } catch (Exception) { }
            if (outDir != null) {
                try { File.WriteAllLines(Path.Combine(outDir, "failures.txt"), failures.ToArray(), new UTF8Encoding(false)); } catch (Exception) { }
                Log(failures.Count == 0 ? "every step did what it should" : failures.Count + " step(s) went wrong:");
                foreach (string f in failures) Log("  " + f);
            }
            if (manifest != null) manifest.Close();
            if (log != null) log.Close();
        }
        return failures.Count == 0 ? 0 : 1;
    }

    // ---- Checks ----------------------------------------------------------

    // BRODALF ended by itself, or was ended because it stopped responding:
    // the rest of the phase is skipped (the next one starts it again).
    class AppGone : Exception { public AppGone(string m) : base(m) { } }

    static void Fail(string what) {
        string s = (phase.Length > 0 ? phase + ": " : "") + what;
        failures.Add(s);
        Log("FAIL: " + s);
        Console.WriteLine("::error::" + s.Replace("\r", " ").Replace("\n", " "));
    }

    // Still running? A crash, or BRODALF closing by itself, fails the step.
    static void Alive(string where) {
        if (proc == null || closing) return;
        if (!proc.HasExited) return;
        int code = proc.ExitCode;
        proc = null;
        main = IntPtr.Zero;
        Fail(string.Format("BRODALF ended by itself ({0}), exit code 0x{1:X8}", where, code));
        CheckAppLog();
        throw new AppGone("BRODALF ended by itself");
    }

    // Does the window answer? It does even while a dialog or menu of its own
    // is open; it does not when its thread is stuck. After 45 seconds of
    // no answer the step fails and BRODALF is ended.
    static void Responsive(string where) {
        if (proc == null || main == IntPtr.Zero) return;
        Alive(where);
        IntPtr r;
        bool ok = N.SendMessageTimeout(main, 0 /* WM_NULL */, IntPtr.Zero, IntPtr.Zero, 2 /* SMTO_ABORTIFHUNG */, 3000, out r) != IntPtr.Zero;
        if (ok) { unresponsive.Reset(); return; }
        if (!N.IsWindow(main)) { Alive(where); return; }
        if (!unresponsive.IsRunning) unresponsive.Start();
        if (unresponsive.ElapsedMilliseconds < 45000) return;
        unresponsive.Reset();
        try { Save(Bounds(main), "not-responding-" + where, "window", IntPtr.Zero); } catch (Exception) { }
        Fail("BRODALF stopped responding for 45 seconds (" + where + "); ended it");
        try { proc.Kill(); proc.WaitForExit(10000); } catch (Exception) { }
        proc = null;
        main = IntPtr.Zero;
        CheckAppLog();
        throw new AppGone("BRODALF stopped responding");
    }

    // What BRODALF's log gained since at: shown in this tool's log, so a
    // restore's own words (what it restored, what waits) can be read from
    // the run without its pictures.
    static void LogAppLogSince(string name, long at) {
        if (appLog == null || !File.Exists(appLog)) return;
        try {
            using (FileStream f = new FileStream(appLog, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
                if (f.Length < at) at = 0;
                f.Seek(at, SeekOrigin.Begin);
                string text = new StreamReader(f, Encoding.UTF8).ReadToEnd();
                if (text.Length > 3000) text = text.Substring(text.Length - 3000);
                foreach (string line in text.Split('\n'))
                    if (line.Trim().Length > 0) Log(name + " log: " + line.Trim());
            }
        } catch (IOException e) { Log("could not read BRODALF's log: " + e.Message); }
    }

    // An error in BRODALF's log since it started: a crash, or a fault it
    // reports to its developers (report_error in gui/main.c writes "ERROR:").
    static void CheckAppLog() {
        if (appLog == null || !File.Exists(appLog)) return;
        try {
            using (FileStream f = new FileStream(appLog, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
                if (f.Length < appLogAt) appLogAt = 0; // started again when it grew too big
                f.Seek(appLogAt, SeekOrigin.Begin);
                string text = new StreamReader(f, Encoding.UTF8).ReadToEnd();
                appLogAt = f.Length;
                int n = 0;
                foreach (string line in text.Split('\n')) {
                    if (line.IndexOf("  ERROR: ", StringComparison.Ordinal) < 0) continue;
                    if (++n <= 5) Fail("BRODALF's log says: " + line.Trim());
                }
            }
        } catch (IOException e) { Log("could not read BRODALF's log: " + e.Message); }
    }

    static long AppLogLength() {
        try { return appLog != null && File.Exists(appLog) ? new FileInfo(appLog).Length : 0; } catch (Exception) { return 0; }
    }

    // A phase starts BRODALF itself; whatever happens in it, BRODALF is
    // closed at its end, and the next phase goes on.
    static void Phase(string name, Action body) {
        phase = name;
        Log("---- " + name);
        try {
            body();
        } catch (AppGone) {
        } catch (Exception e) {
            Fail("stopped: " + e.Message);
        } finally {
            try { Stop(); } catch (AppGone) { } catch (Exception e) { Fail("closing BRODALF: " + e.Message); }
            phase = "";
        }
    }

    static void LoadIds(string path) {
        foreach (string line in File.ReadAllLines(path)) {
            int eq = line.IndexOf('=');
            if (eq > 0) ids[line.Substring(0, eq).Trim()] = int.Parse(line.Substring(eq + 1).Trim());
        }
    }

    static int Id(string name) {
        int v;
        if (!ids.TryGetValue(name, out v)) throw new Exception("no ID named " + name + " in the window app's source");
        return v;
    }

    static void Log(string s) {
        string line = DateTime.Now.ToString("HH:mm:ss.fff") + " " + s;
        Console.WriteLine(line);
        if (log != null) log.WriteLine(line);
    }

    // ---- The screen ------------------------------------------------------

    static int SetResolution(int w, int h) {
        DEVMODE dm = new DEVMODE();
        dm.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        int best = -1, bw = 0, bh = 0;
        for (int i = 0; N.EnumDisplaySettings(null, i, ref dm); i++) {
            Console.WriteLine("mode {0}x{1} {2} bit", dm.dmPelsWidth, dm.dmPelsHeight, dm.dmBitsPerPel);
            if (dm.dmPelsWidth <= w && dm.dmPelsHeight <= h && dm.dmBitsPerPel >= 24 && dm.dmPelsWidth * dm.dmPelsHeight > bw * bh) {
                best = i; bw = dm.dmPelsWidth; bh = dm.dmPelsHeight;
            }
        }
        if (best < 0) { Console.WriteLine("no display mode up to {0}x{1}", w, h); return 0; }
        N.EnumDisplaySettings(null, best, ref dm);
        dm.dmFields = 0x00080000 | 0x00100000; // DM_PELSWIDTH | DM_PELSHEIGHT
        int r = N.ChangeDisplaySettings(ref dm, 0);
        Console.WriteLine("display set to {0}x{1}: result {2}; screen now {3}x{4}", bw, bh, r, N.GetSystemMetrics(0), N.GetSystemMetrics(1));
        return 0;
    }

    static Rectangle Bounds(IntPtr h) {
        RECT r;
        if (N.DwmGetWindowAttribute(h, 9 /* DWMWA_EXTENDED_FRAME_BOUNDS */, out r, Marshal.SizeOf(typeof(RECT))) != 0) N.GetWindowRect(h, out r);
        return Rectangle.FromLTRB(r.Left, r.Top, r.Right, r.Bottom);
    }

    static Rectangle OnScreen(Rectangle r) {
        Rectangle screen = new Rectangle(0, 0, N.GetSystemMetrics(0), N.GetSystemMetrics(1));
        r.Intersect(screen);
        return r;
    }

    static string Slug(string name) {
        StringBuilder sb = new StringBuilder();
        foreach (char c in name.ToLowerInvariant()) sb.Append(char.IsLetterOrDigit(c) ? c : '-');
        return sb.ToString();
    }

    static void Save(Rectangle r, string name, string kind, IntPtr h) {
        r = OnScreen(r);
        if (r.Width < 8 || r.Height < 8) { Fail("nothing on the screen to capture for " + name); return; }
        string file = readme && name.StartsWith("gui-") ? name + ".png" : string.Format("{0:000}-{1}.png", ++shotNo, Slug(name));
        using (Bitmap bmp = new Bitmap(r.Width, r.Height, PixelFormat.Format24bppRgb)) {
            using (Graphics g = Graphics.FromImage(bmp)) g.CopyFromScreen(r.Left, r.Top, 0, 0, r.Size);
            bmp.Save(Path.Combine(outDir, file), ImageFormat.Png);
        }
        string title = h != IntPtr.Zero ? Text(h) : "";
        string words = h != IntPtr.Zero ? DialogWords(h) : "";
        manifest.WriteLine(string.Join("\t", new string[] { file, kind, Clean(title), Clean(words), r.Width + "x" + r.Height }));
        Log("shot " + file + (words.Length > 0 ? ": " + Clean(words) : ""));
    }

    static string Clean(string s) { return s.Replace("\t", " ").Replace("\r", " ").Replace("\n", " | "); }

    static void Shot(IntPtr h, string name) {
        Thread.Sleep(500);
        Alive("before the screenshot " + name);
        if (h == IntPtr.Zero || !N.IsWindow(h)) { Fail("no window to capture for " + name); return; }
        Save(Bounds(h), name, Kind(h), h);
    }

    // The window with any menus that are open over it.
    static void ShotWithMenus(string name) {
        Thread.Sleep(500);
        Rectangle r = Bounds(main);
        foreach (IntPtr m in Windows("#32768")) r = Rectangle.Union(r, Bounds(m));
        Save(r, name, "menu", IntPtr.Zero);
    }

    static void ShotTogether(IntPtr a, IntPtr b, string name) {
        Thread.Sleep(500);
        Save(Rectangle.Union(Bounds(a), Bounds(b)), name, "window+dialog", b);
    }

    // ---- Windows -----------------------------------------------------------

    static string ClassOf(IntPtr h) { StringBuilder sb = new StringBuilder(256); N.GetClassName(h, sb, 256); return sb.ToString(); }

    static string Text(IntPtr h) {
        IntPtr len;
        if (N.SendMessageTimeout(h, WM_GETTEXTLENGTH, IntPtr.Zero, IntPtr.Zero, 2, 2000, out len) == IntPtr.Zero) return "";
        StringBuilder sb = new StringBuilder((int)len + 2);
        IntPtr got;
        N.SendMessageTimeoutSb(h, WM_GETTEXT, (IntPtr)((int)len + 1), sb, 2, 2000, out got);
        return sb.ToString();
    }

    static List<IntPtr> Children(IntPtr parent) {
        List<IntPtr> l = new List<IntPtr>();
        N.EnumChildWindows(parent, delegate(IntPtr h, IntPtr lp) { l.Add(h); return true; }, IntPtr.Zero);
        return l;
    }

    // The text a message box or dialog shows (a task dialog draws its own: none).
    static string DialogWords(IntPtr h) {
        if (ClassOf(h) != "#32770") return "";
        StringBuilder sb = new StringBuilder();
        foreach (IntPtr c in Children(h)) {
            string cls = ClassOf(c);
            if ((cls == "Static" || cls == "Button") && N.IsWindowVisible(c)) {
                string t = Text(c);
                if (t.Length > 0) sb.Append(sb.Length > 0 ? " / " : "").Append(t);
            }
        }
        return sb.ToString();
    }

    static string Kind(IntPtr h) {
        if (h == main) return "window";
        if (IsTaskDialog(h)) return "task dialog";
        return "dialog";
    }

    // Windows' own task dialog, or the one BRODALF draws in its place in
    // dark mode (it answers the same messages and marks itself).
    static bool IsTaskDialog(IntPtr h) {
        if (N.GetProp(h, "BrodalfTaskDialog") != IntPtr.Zero) return true;
        bool dui = false, shell = false;
        foreach (IntPtr c in Children(h)) {
            string cls = ClassOf(c);
            if (cls == "DirectUIHWND") dui = true;
            if (cls == "DUIViewWndClassName" || cls == "SHELLDLL_DefView" || cls == "SysTreeView32") shell = true;
        }
        return dui && !shell;
    }

    // One of BRODALF's messages (OK, or OK and Cancel), which it shows as a
    // task dialog (UX review 26): answered with Yes, never with a question's button.
    static bool IsMessage(IntPtr h) { return N.GetProp(h, "BrodalfOk") != IntPtr.Zero; }

    static List<IntPtr> Windows(string cls) {
        List<IntPtr> l = new List<IntPtr>();
        if (proc == null) return l;
        uint want = (uint)proc.Id;
        N.EnumWindows(delegate(IntPtr h, IntPtr lp) {
            uint pid;
            N.GetWindowThreadProcessId(h, out pid);
            if (pid == want && N.IsWindowVisible(h) && ClassOf(h) == cls) l.Add(h);
            return true;
        }, IntPtr.Zero);
        return l;
    }

    // The dialog that has the input now (a dialog over a dialog disables the one under it).
    static IntPtr TopDialog() {
        IntPtr found = IntPtr.Zero;
        foreach (IntPtr d in Windows("#32770")) if (N.IsWindowEnabled(d)) found = d;
        return found;
    }

    static IntPtr WaitDialog(int ms, IntPtr not) {
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < ms) {
            Alive("waiting for a dialog");
            IntPtr d = TopDialog();
            if (d != IntPtr.Zero && d != not) { Thread.Sleep(700); return TopDialog() != IntPtr.Zero ? TopDialog() : d; }
            Thread.Sleep(100);
        }
        return IntPtr.Zero;
    }

    static bool WaitGone(IntPtr h, int ms) {
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < ms) {
            if (!N.IsWindow(h) || !N.IsWindowVisible(h)) return true;
            Thread.Sleep(100);
        }
        return false;
    }

    static void Post(IntPtr h, uint msg, int wp, IntPtr lp) { N.PostMessage(h, msg, (IntPtr)wp, lp); }

    static IntPtr Send(IntPtr h, uint msg, IntPtr wp, IntPtr lp) {
        IntPtr r;
        N.SendMessageTimeout(h, msg, wp, lp, 2, 5000, out r);
        return r;
    }

    static void ClickTask(IntPtr d, int button) { Post(d, TDM_CLICK_BUTTON, button, IntPtr.Zero); }

    // Say yes to one of BRODALF's questions: Yes on a message box, or the
    // yes button of a task dialog (BRODALF gives it the ID IDYES). With no
    // yes to press: OK if ok, else close it as Dismiss does. BRODALF shows
    // its messages as task dialogs too (UX review 26), marked "BrodalfOk":
    // their yes is OK, since a task dialog closes on any ID it is sent
    // and a message with OK and Cancel takes any other for Cancel.
    static void Yes(IntPtr d, bool ok) {
        if (IsMessage(d)) {
            if (ok) { ClickTask(d, IDOK); if (WaitGone(d, 1500)) return; }
            Dismiss(d);
            return;
        }
        if (IsTaskDialog(d)) {
            ClickTask(d, IDYES);
            if (WaitGone(d, 1500)) return;
        } else if (N.GetDlgItem(d, IDYES) != IntPtr.Zero) {
            Post(d, WM_COMMAND, IDYES, IntPtr.Zero);
            return;
        }
        if (ok) Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
        else Dismiss(d);
    }

    // Close a dialog without saying yes to anything: Cancel, else No, else
    // (a message box with one button) OK, else the close box.
    static void Dismiss(IntPtr d) {
        if (d == IntPtr.Zero || !N.IsWindow(d)) return;
        if (IsTaskDialog(d)) {
            ClickTask(d, IDCANCEL);
            if (WaitGone(d, 1500)) return;
            Post(d, WM_CLOSE, 0, IntPtr.Zero);
            if (WaitGone(d, 1500)) return;
        }
        Post(d, WM_COMMAND, IDCANCEL, IntPtr.Zero);
        if (WaitGone(d, 1200)) return;
        if (N.GetDlgItem(d, IDNO) != IntPtr.Zero) {
            Post(d, WM_COMMAND, IDNO, IntPtr.Zero);
            if (WaitGone(d, 1200)) return;
        }
        int buttons = 0;
        foreach (IntPtr c in Children(d)) if (ClassOf(c) == "Button" && N.IsWindowVisible(c)) buttons++;
        if (buttons == 1 && N.GetDlgItem(d, IDOK) != IntPtr.Zero) {
            Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
            if (WaitGone(d, 1200)) return;
        }
        Post(d, WM_CLOSE, 0, IntPtr.Zero);
        if (!WaitGone(d, 1500)) Fail("could not close a dialog: " + Clean(Text(d) + " " + DialogWords(d)));
    }

    static void Foreground(IntPtr h) {
        if (N.GetForegroundWindow() == h) return;
        uint pid;
        uint fg = N.GetWindowThreadProcessId(N.GetForegroundWindow(), out pid);
        uint target = N.GetWindowThreadProcessId(h, out pid);
        uint me = N.GetCurrentThreadId();
        N.AttachThreadInput(me, fg, true);
        N.AttachThreadInput(me, target, true);
        N.ShowWindow(h, 5);
        N.BringWindowToTop(h);
        N.SetForegroundWindow(h);
        N.AttachThreadInput(me, target, false);
        N.AttachThreadInput(me, fg, false);
        Thread.Sleep(200);
        if (N.GetForegroundWindow() != h) Log("the window did not come to the front");
    }

    static void Key(byte vk) {
        bool ext = vk >= 0x21 && vk <= 0x2E;
        byte scan = (byte)N.MapVirtualKey(vk, 0);
        N.keybd_event(vk, scan, ext ? 1u : 0u, UIntPtr.Zero);
        N.keybd_event(vk, scan, (ext ? 1u : 0u) | 2u, UIntPtr.Zero);
        Thread.Sleep(250);
    }

    static void Keys(byte vk, int times) { for (int i = 0; i < times; i++) Key(vk); }

    // Close the open menus, and leave the menu bar: while it is still
    // selected, Windows opens no other menu (a button's menu stays shut).
    static void CloseMenus() {
        for (int i = 0; i < 4 && Windows("#32768").Count > 0; i++) Key(VK_ESCAPE);
        if (Windows("#32768").Count > 0) Fail("a menu stayed open");
        Send(main, WM_CANCELMODE, IntPtr.Zero, IntPtr.Zero);
        Thread.Sleep(300);
    }

    static IntPtr Control(int id, string cls) {
        foreach (IntPtr c in Children(main))
            if (N.GetDlgCtrlID(c) == id && (cls == null || ClassOf(c) == cls)) return c;
        return IntPtr.Zero;
    }

    // ---- The app -------------------------------------------------------------

    static void Registry(string lastTab) { Registry(lastTab, db); }

    static void Registry(string lastTab, string lastDb) {
        using (RegistryKey k = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\BRODALF")) {
            k.SetValue("Language", lang, RegistryValueKind.String);
            k.SetValue("Appearance", theme == "dark" ? 2 : 1, RegistryValueKind.DWord);
            k.SetValue("LastTab", int.Parse(lastTab), RegistryValueKind.DWord);
            k.SetValue("LastCatalog", lastDb, RegistryValueKind.String);
            k.DeleteValue("Interrupted", false);
            k.DeleteValue("OpenLast", false); // asks which database at start, unless a phase says not to
            k.DeleteValue("AskInUse", false); // files in use are shown after a scan (the warning bar's own button turns it off)
        }
        try { Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(@"Software\BRODALF\IgnoredDisks"); } catch (Exception) { }
    }

    static bool closing; // Stop asked BRODALF to close: its ending is no failure

    // A folder of its own for the file that names the last database, for
    // one start: BRODALF then knows of none, as the first time.
    static string stateDir;

    static void Start(string arg) {
        appLogAt = AppLogLength();
        unresponsive.Reset();
        ProcessStartInfo si = new ProcessStartInfo(exe);
        if (arg != null) si.Arguments = "\"" + arg + "\"";
        si.UseShellExecute = false;
        if (stateDir != null) si.EnvironmentVariables["BRODALF_STATE"] = stateDir;
        si.WorkingDirectory = Path.GetDirectoryName(Path.GetFullPath(exe));
        proc = Process.Start(si);
        handled.Clear();
        Stopwatch sw = Stopwatch.StartNew();
        main = IntPtr.Zero;
        while (main == IntPtr.Zero && sw.ElapsedMilliseconds < 30000) {
            Alive("opening");
            List<IntPtr> l = Windows("BrodalfMain");
            if (l.Count > 0) main = l[0];
            else Thread.Sleep(200);
        }
        if (main == IntPtr.Zero) {
            Fail("the BRODALF window did not open within 30 seconds" + (arg != null ? " (with " + arg + ")" : ""));
            try { proc.Kill(); proc.WaitForExit(10000); } catch (Exception) { }
            proc = null;
            throw new AppGone("no window");
        }
        Log("BRODALF is open" + (arg != null ? " with " + arg : ""));
        Thread.Sleep(800);
        Foreground(main);
    }

    // Close BRODALF as a person would, answering what it asks; it must
    // close within 30 seconds and end with exit code 0.
    static void Stop() {
        if (proc == null) return;
        Alive("before it was asked to close");
        closing = true;
        try {
            Dismiss(TopDialog());
            Post(main, WM_CLOSE, 0, IntPtr.Zero);
            Stopwatch sw = Stopwatch.StartNew();
            int n = 0;
            while (!proc.HasExited && sw.ElapsedMilliseconds < 30000) {
                IntPtr d = TopDialog();
                if (d != IntPtr.Zero && n < 3 && !proc.HasExited) {
                    Shot(d, "closing-question-" + (++n));
                    Yes(d, false);
                }
                Thread.Sleep(300);
            }
            if (!proc.HasExited) {
                Fail("BRODALF did not close within 30 seconds of being asked; ended it");
                proc.Kill();
                proc.WaitForExit(10000);
            } else if (proc.ExitCode != 0) {
                Fail(string.Format("BRODALF closed with exit code 0x{0:X8}", proc.ExitCode));
            }
            CheckAppLog();
        } finally {
            closing = false;
            proc = null;
            main = IntPtr.Zero;
        }
    }

    static bool Busy() {
        IntPtr stop = Control(Id("ID_BTN_STOP"), "Button");
        bool busy = stop != IntPtr.Zero && N.IsWindowVisible(stop);
        if (busy) sawBusy = true;
        return busy;
    }

    // Wait until no job runs and nothing asks anything, for a moment. A
    // question that comes up meanwhile is captured, then answered No or
    // Cancel. Still busy at the end of ms: the step fails.
    static void WaitIdle(string tag, int ms) {
        Stopwatch sw = Stopwatch.StartNew(), calm = Stopwatch.StartNew(), ping = Stopwatch.StartNew();
        int n = 0;
        while (sw.ElapsedMilliseconds < ms) {
            Alive(tag);
            if (ping.ElapsedMilliseconds > 1000) { Responsive(tag); ping.Restart(); }
            IntPtr d = TopDialog();
            if (d != IntPtr.Zero) {
                Thread.Sleep(600);
                d = TopDialog();
                if (d != IntPtr.Zero) {
                    Shot(d, tag + "-question-" + (++n));
                    Dismiss(d);
                }
                calm.Restart();
                continue;
            }
            if (Busy() || Windows("#32768").Count > 0) calm.Restart();
            if (calm.ElapsedMilliseconds > 1500) return;
            Thread.Sleep(150);
        }
        string what = Windows("#32768").Count > 0 ? "a menu stayed open" : Busy() ? "a job was still running" : "a question kept coming back";
        Fail("still busy after " + (ms / 1000) + " seconds (" + tag + "): " + what);
        CloseMenus();
    }

    static void Command(string id) {
        WaitIdle("before-" + Slug(id), 30000);
        Post(main, WM_COMMAND, Id(id), IntPtr.Zero);
    }

    // A step already said what went wrong: the rest of it is skipped.
    class StepFailed : Exception { public StepFailed(string m) : base(m) { } }

    // A button a person can press: there, shown and not greyed.
    static IntPtr Button(string id) {
        IntPtr b = Control(Id(id), null);
        if (b == IntPtr.Zero) { Fail("there is no " + id + " button"); throw new StepFailed(id); }
        if (!N.IsWindowVisible(b) || !N.IsWindowEnabled(b)) {
            Fail("the " + id + " button (" + Text(b) + ") is " + (N.IsWindowVisible(b) ? "greyed" : "hidden"));
            throw new StepFailed(id);
        }
        return b;
    }

    static void Click(string id) {
        WaitIdle("before-" + Slug(id), 30000);
        IntPtr b = Button(id);
        Post(main, WM_COMMAND, Id(id) | (0 /* BN_CLICKED */ << 16), b);
    }

    // A button pressed at once, even while a job runs (Stop).
    static void ClickNow(string id) {
        IntPtr b = Button(id);
        Post(main, WM_COMMAND, Id(id) | (0 /* BN_CLICKED */ << 16), b);
    }

    // One step: what goes wrong in it fails it, and the run goes on with
    // the next step. BRODALF ending ends the phase.
    static void Step(string name, Action body) { Step(name, body, null); }

    static void Step(string name, Action body, Action cleanup) {
        try {
            body();
        } catch (AppGone) {
            throw;
        } catch (StepFailed) {
            if (cleanup != null) cleanup();
        } catch (Exception e) {
            Fail(name + ": " + e.Message);
            if (cleanup != null) cleanup();
        }
    }

    // Wait for a menu of BRODALF's to open.
    static bool WaitMenu(int ms) {
        Stopwatch sw = Stopwatch.StartNew();
        while (Windows("#32768").Count == 0 && sw.ElapsedMilliseconds < ms) { Alive("waiting for a menu"); Thread.Sleep(100); }
        return Windows("#32768").Count > 0;
    }

    // The right-click menu of a control, opened from the keyboard (Shift+F10 sends the same message).
    static void ContextMenu(string name, string id, string cls) {
        Step(name, delegate {
            WaitIdle(name, 30000);
            Foreground(main);
            IntPtr c = Control(Id(id), cls);
            if (c == IntPtr.Zero) { Fail("no " + id + " for " + name); return; }
            N.PostMessage(main, 0x007B /* WM_CONTEXTMENU */, c, (IntPtr)(-1));
            if (!WaitMenu(5000)) { Fail("no right-click menu came up for " + name); return; }
            ShotWithMenus(name);
            CloseMenus();
            WaitIdle(name + "-after", 10000);
        }, CloseMenus);
    }

    // Every tab, one screenshot each.
    static readonly string[] tabNames = { "primary-database", "next-backup", "local-backups", "starred", "encryption", "restore" };
    static void AllTabs(string prefix) {
        for (int i = 0; i < 6; i++) { Tab(i); Shot(main, prefix + "tab-" + (i + 1) + "-" + tabNames[i]); }
        Tab(0);
    }

    // Start BRODALF on a database (or none), capture what it says on the
    // way in, close what it asks. It must say something (asked).
    static void OpenAndCapture(string name, string arg, string lastDb, bool asks) {
        Registry("0", lastDb);
        Start(arg);
        Stopwatch sw = Stopwatch.StartNew();
        int n = 0;
        while (sw.ElapsedMilliseconds < 25000 && n < 4) {
            IntPtr d = WaitDialog(4000, IntPtr.Zero);
            if (d == IntPtr.Zero) break;
            Shot(d, name + (n == 0 ? "" : "-then-" + (n + 1)));
            if (n == 0) ShotTogether(main, d, name + "-over-the-window");
            n++;
            Dismiss(d);
            Thread.Sleep(800);
        }
        if (asks && n == 0) Fail("BRODALF said nothing when " + name.Replace('-', ' '));
        WaitIdle(name, 30000);
        Shot(main, name + "-the-window-after");
        Stop();
    }

    // A command that opens a dialog: capture it and what follows it (up to
    // three in a row), saying no to each.
    static void DialogStep(string name, string id, bool button) {
        Step(name, delegate {
            if (button) Click(id); else Command(id);
            // Windows' folder picker can take more than 8 seconds to come up
            // the first time on a CI runner, so this waits longer.
            IntPtr d = WaitDialog(20000, IntPtr.Zero);
            if (d == IntPtr.Zero) {
                Fail("no dialog came up for " + name + " (" + id + ")" + (Windows("#32768").Count > 0 ? ": a menu did" : ""));
                Shot(main, name + "-no-dialog");
                CloseMenus();
                return;
            }
            for (int i = 1; i <= 3 && d != IntPtr.Zero; i++) {
                Shot(d, i == 1 ? name : name + "-then-" + i);
                Dismiss(d);
                d = WaitDialog(1500, IntPtr.Zero);
            }
            WaitIdle(name + "-after", 20000);
        });
    }

    // Settings acts only on OK (UX review 17): what were buttons that acted
    // at once are ticks now, and ticking one leaves the window open.
    static void SettingsWaitForOk() {
        Step("settings-ticks-wait-for-ok", delegate {
            Click("ID_BTN_SECURITY");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            if (d == IntPtr.Zero) { Fail("no Settings window came up"); return; }
            foreach (string id in new string[] { "IDC_SET_LOCK", "IDC_SET_UNIGNORE" }) {
                IntPtr c = N.GetDlgItem(d, Id(id));
                if (c == IntPtr.Zero) { Fail("Settings has no " + id); continue; }
                int kind = N.GetWindowLong(c, -16) & 0xF; // GWL_STYLE, the button kind
                if (kind != 3) Fail(id + " is not a tick box (button kind " + kind + "), so it may act before OK");
            }
            IntPtr lk = N.GetDlgItem(d, Id("IDC_SET_LOCK"));
            if (lk != IntPtr.Zero && N.IsWindowEnabled(lk)) {
                Foreground(d);
                Send(lk, 0x00F5, IntPtr.Zero, IntPtr.Zero); // BM_CLICK
                Thread.Sleep(400);
                if (!N.IsWindow(d) || !N.IsWindowVisible(d)) Fail("ticking Forget the passphrase closed Settings");
                else if (Send(lk, 0x00F0, IntPtr.Zero, IntPtr.Zero) != (IntPtr)1) Fail("Forget the passphrase did not tick");
                Shot(d, "settings-forget-ticked");
            } else Log("settings: Forget the passphrase is greyed (no passphrase held), so only its kind was checked");
            Post(d, WM_COMMAND, IDCANCEL, IntPtr.Zero);
            if (!WaitGone(d, 5000)) Fail("Settings did not close on Cancel");
            WaitIdle("settings-after", 20000);
        });
    }

    // A command that opens a menu of its own (a list of drives to choose
    // from): capture it, close it without choosing.
    static void MenuStep(string name, string id, bool button) {
        Step(name, delegate {
            if (button) Click(id); else Command(id);
            if (!WaitMenu(8000)) {
                IntPtr d = TopDialog();
                Fail("no menu came up for " + name + " (" + id + ")" + (d != IntPtr.Zero ? ": a dialog did" : ""));
                if (d != IntPtr.Zero) { Shot(d, name + "-no-menu"); Dismiss(d); }
                return;
            }
            ShotWithMenus(name);
            CloseMenus();
            WaitIdle(name + "-after", 20000);
        }, CloseMenus);
    }

    static void Tab(int i) {
        WaitIdle("before-tab-" + (i + 1), 30000);
        Post(main, WM_COMMAND, Id("ID_M_TAB_FIRST") + i, IntPtr.Zero);
        Thread.Sleep(700);
    }

    // ---- The tree and lists ----------------------------------------------------

    static string TreeText(Remote rm, IntPtr tree, IntPtr item) {
        TVITEM it = new TVITEM();
        it.mask = 0x0001 | 0x0010; // TVIF_TEXT | TVIF_HANDLE
        it.hItem = item;
        it.pszText = rm.At(1024);
        it.cchTextMax = 1000;
        rm.Write(0, Remote.Bytes(it));
        Send(tree, TVM_GETITEMW, IntPtr.Zero, rm.At(0));
        return rm.ReadString(1024, 1000);
    }

    static IntPtr TreeChild(Remote rm, IntPtr tree, IntPtr parent, string starts) {
        IntPtr item = parent == IntPtr.Zero ? Send(tree, TVM_GETNEXTITEM, (IntPtr)0, IntPtr.Zero) : Send(tree, TVM_GETNEXTITEM, (IntPtr)4, parent);
        while (item != IntPtr.Zero) {
            string t = TreeText(rm, tree, item);
            if (starts == null || t.StartsWith(starts, StringComparison.OrdinalIgnoreCase)) return item;
            item = Send(tree, TVM_GETNEXTITEM, (IntPtr)1, item);
        }
        return IntPtr.Zero;
    }

    // Select backup root / folder / ... / file in the tree, by the start of each name.
    static bool TreeSelect(params string[] path) {
        IntPtr tree = Control(Id("ID_TREE"), "SysTreeView32");
        if (tree == IntPtr.Zero) { Fail("no folder tree"); return false; }
        using (Remote rm = new Remote(proc.Id)) {
            IntPtr item = IntPtr.Zero;
            for (int i = 0; i < path.Length; i++) {
                if (item != IntPtr.Zero) { Send(tree, TVM_EXPAND, (IntPtr)2, item); Thread.Sleep(400); }
                IntPtr next = TreeChild(rm, tree, item, path[i]);
                if (next == IntPtr.Zero) { Fail("not in the folder tree: " + string.Join("/", path, 0, i + 1)); return false; }
                item = next;
            }
            Send(tree, TVM_SELECTITEM, (IntPtr)9, item);
            Send(tree, TVM_ENSUREVISIBLE, IntPtr.Zero, item);
            Thread.Sleep(600);
            return true;
        }
    }

    // Select backup root / folder / ... and then, if the last name is a file,
    // that file in the file list beside the tree (the tree holds folders only).
    static bool Select(params string[] path) {
        IntPtr tree = Control(Id("ID_TREE"), "SysTreeView32");
        if (tree == IntPtr.Zero) { Fail("no folder tree"); return false; }
        if (path.Length > 1) {
            using (Remote rm = new Remote(proc.Id)) {
                IntPtr item = IntPtr.Zero;
                for (int i = 0; i < path.Length - 1; i++) {
                    if (item != IntPtr.Zero) { Send(tree, TVM_EXPAND, (IntPtr)2, item); Thread.Sleep(400); }
                    item = TreeChild(rm, tree, item, path[i]);
                    if (item == IntPtr.Zero) break;
                }
                if (item != IntPtr.Zero) {
                    Send(tree, TVM_EXPAND, (IntPtr)2, item);
                    Thread.Sleep(400);
                    if (TreeChild(rm, tree, item, path[path.Length - 1]) == IntPtr.Zero) {
                        string[] folder = new string[path.Length - 1];
                        Array.Copy(path, folder, folder.Length);
                        return TreeSelect(folder) && ListSelect("ID_FILES", path[path.Length - 1]);
                    }
                }
            }
        }
        return TreeSelect(path);
    }

    static string ListText(Remote rm, IntPtr lv, int row, int col) {
        LVITEM it = new LVITEM();
        it.iSubItem = col;
        it.pszText = rm.At(1024);
        it.cchTextMax = 1000;
        rm.Write(0, Remote.Bytes(it));
        Send(lv, LVM_GETITEMTEXTW, (IntPtr)row, rm.At(0));
        return rm.ReadString(1024, 1000);
    }

    // Select the first row whose first column starts with starts (null: the first row).
    static bool ListSelect(string listId, string starts) {
        IntPtr lv = Control(Id(listId), "SysListView32");
        if (lv == IntPtr.Zero) { Fail("no list " + listId); return false; }
        using (Remote rm = new Remote(proc.Id)) {
            int n = (int)Send(lv, LVM_GETITEMCOUNT, IntPtr.Zero, IntPtr.Zero);
            for (int row = 0; row < n; row++) {
                if (starts != null && !ListText(rm, lv, row, 0).StartsWith(starts, StringComparison.OrdinalIgnoreCase)) continue;
                LVITEM it = new LVITEM();
                it.stateMask = it.state = 0x0003; // LVIS_SELECTED | LVIS_FOCUSED
                rm.Write(0, Remote.Bytes(it));
                Send(lv, LVM_SETITEMSTATE, (IntPtr)row, rm.At(0));
                Send(lv, LVM_ENSUREVISIBLE, (IntPtr)row, IntPtr.Zero);
                Thread.Sleep(500);
                return true;
            }
        }
        Fail("no row" + (starts != null ? " starting " + starts : "") + " in " + listId);
        return false;
    }

    static bool ComboSelect(string comboId, string contains) {
        IntPtr cb = Control(Id(comboId), "ComboBox");
        if (cb == IntPtr.Zero) { Fail("no " + comboId); return false; }
        int n = (int)Send(cb, CB_GETCOUNT, IntPtr.Zero, IntPtr.Zero);
        for (int i = 0; i < n; i++) {
            int len = (int)Send(cb, CB_GETLBTEXTLEN, (IntPtr)i, IntPtr.Zero);
            StringBuilder sb = new StringBuilder(Math.Max(len, 0) + 2);
            IntPtr r;
            N.SendMessageTimeoutSb(cb, CB_GETLBTEXT, (IntPtr)i, sb, 2, 2000, out r);
            if (sb.ToString().IndexOf(contains, StringComparison.OrdinalIgnoreCase) < 0) continue;
            Send(cb, CB_SETCURSEL, (IntPtr)i, IntPtr.Zero);
            Post(main, WM_COMMAND, Id(comboId) | (1 /* CBN_SELCHANGE */ << 16), cb);
            Thread.Sleep(800);
            return true;
        }
        Fail("nothing with " + contains + " in " + comboId);
        return false;
    }

    static void SetText(IntPtr h, string text) {
        IntPtr r;
        N.SendMessageTimeoutStr(h, WM_SETTEXT, IntPtr.Zero, text, 2, 3000, out r);
    }

    // ---- Menus ---------------------------------------------------------------------

    // How many Down presses reach item pos of a menu (separators are skipped).
    static int DownsTo(IntPtr menu, int pos) {
        int n = 0;
        for (int i = 0; i < pos; i++) if ((N.GetMenuState(menu, (uint)i, 0x400) & 0x800) == 0) n++; // MF_BYPOSITION, MF_SEPARATOR
        return n;
    }

    static List<int> SubmenuPositions(IntPtr menu) {
        List<int> l = new List<int>();
        int n = N.GetMenuItemCount(menu);
        for (int i = 0; i < n; i++) if (N.GetSubMenu(menu, i) != IntPtr.Zero) l.Add(i);
        return l;
    }

    // Open each menu of the menu bar, and the menus inside them.
    static void MenuBar(string prefix, int only) {
        Step(prefix + "menus", delegate {
            WaitIdle(prefix + "menus", 30000);
            Foreground(main);
            IntPtr bar = N.GetMenu(main);
            if (bar == IntPtr.Zero) { Fail("the window has no menu bar"); return; }
            int count = only > 0 ? only : N.GetMenuItemCount(bar);
            if (only == 0 && count != 4) Fail("the menu bar has " + count + " menus, not File, View, Tools and Help");
            Key(VK_F10);
            Key(VK_DOWN);
            for (int m = 0; m < count; m++) {
                if (m > 0) { Key(VK_RIGHT); }
                if (!WaitMenu(2000)) { Fail("menu " + (m + 1) + " of the menu bar did not open"); break; }
                string[] names = { "file", "view", "tools", "help" };
                string name = prefix + "menu-" + (m < names.Length ? names[m] : m.ToString());
                ShotWithMenus(name);
                IntPtr sub = N.GetSubMenu(bar, m);
                int at = 0;
                foreach (int pos in SubmenuPositions(sub)) {
                    int downs = DownsTo(sub, pos);
                    Keys(VK_DOWN, downs - at);
                    at = downs;
                    Key(VK_RIGHT);
                    if (Windows("#32768").Count < 2) Fail(name + ": the menu inside it at " + pos + " did not open");
                    ShotWithMenus(name + "-submenu-" + pos);
                    Key(VK_LEFT);
                }
                // Back to the top, so Right moves to the next menu, not into a submenu.
                if (at > 0) Keys(VK_UP, at);
            }
            CloseMenus();
        }, CloseMenus);
    }

    // A button that opens a menu under itself.
    static void ButtonMenu(string name, string id, bool submenus) { ButtonMenu(name, id, submenus, null); }

    // firstItem: also choose the menu's first item and capture the dialog
    // it opens. With nothing to list, the button says so in a message.
    static void ButtonMenu(string name, string id, bool submenus, string firstItem) {
        Step(name, delegate {
            WaitIdle(name, 30000);
            Foreground(main);
            Click(id);
            if (!WaitMenu(5000)) {
                IntPtr d = WaitDialog(1500, IntPtr.Zero);
                if (d != IntPtr.Zero) { Shot(d, name + "-message"); Dismiss(d); } else Fail("no menu and no message came up for " + name);
                return;
            }
            ShotWithMenus(name);
            if (firstItem != null) {
                Key(VK_DOWN);
                Key(VK_RETURN);
                IntPtr d = WaitDialog(8000, IntPtr.Zero);
                if (d != IntPtr.Zero) { Shot(d, firstItem); Dismiss(d); } else Fail("no dialog came from the first item of " + name);
                WaitIdle(name + "-after", 10000);
                return;
            }
            if (submenus) {
                IntPtr m = Send(Windows("#32768")[0], MN_GETHMENU, IntPtr.Zero, IntPtr.Zero);
                int at = -1;
                foreach (int pos in SubmenuPositions(m)) {
                    int downs = DownsTo(m, pos);
                    Keys(VK_DOWN, downs - at);
                    at = downs;
                    Key(VK_RIGHT);
                    ShotWithMenus(name + "-submenu-" + pos);
                    Key(VK_LEFT);
                }
            }
            CloseMenus();
            WaitIdle(name + "-after", 10000);
        }, CloseMenus);
    }

    // ---- Plugging a disk in: a virtual disk, attached and detached ---------------

    static void Diskpart(string script) {
        string path = Path.Combine(vhdDir, script);
        if (!File.Exists(path)) { Fail("no diskpart script " + path); return; }
        ProcessStartInfo si = new ProcessStartInfo("diskpart.exe", "/s \"" + path + "\"");
        si.UseShellExecute = false;
        si.RedirectStandardOutput = true;
        si.CreateNoWindow = true;
        using (Process p = Process.Start(si)) {
            string o = p.StandardOutput.ReadToEnd();
            p.WaitForExit(60000);
            Log("diskpart " + script + ": exit " + p.ExitCode + " " + Clean(o.Trim()).Replace("  ", " "));
            if (p.ExitCode != 0) Fail("diskpart " + script + " failed with exit code " + p.ExitCode);
        }
    }

    static bool WaitDrive(string root, bool present, int ms) {
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < ms) {
            if (Directory.Exists(root) == present) return true;
            Thread.Sleep(250);
        }
        return false;
    }

    static void Plug(string script, string root, bool present) {
        Diskpart(script);
        if (!WaitDrive(root, present, 20000)) Fail(root + (present ? " did not appear" : " did not go away") + " after " + script);
    }

    // ---- The run --------------------------------------------------------------------------

    // The pictures in README.md, of a window small enough that its text can
    // be read there.
    static void ReadmePictures() {
        Phase("readme", delegate {
            Registry("0");
            Start(db);
            N.SetWindowPos(main, IntPtr.Zero, 60, 40, 1120, 800, 0x0004 | 0x0010); // SWP_NOZORDER | SWP_NOACTIVATE
            WaitIdle("on-opening", 90000);
            Foreground(main);
            if (Select("Documents", "Letters", "Letter to the landlord")) Shot(main, "gui-files");
            Step("search", delegate {
                IntPtr search = Control(Id("ID_SEARCH"), "Edit");
                SetText(search, "tax 2025");
                Thread.Sleep(1500);
                Shot(main, "gui-search");
                SetText(search, "");
                Thread.Sleep(1000);
            });
            Tab(1);
            Shot(main, "gui-next-backup");
            Tab(2);
            if (ListSelect("ID_LOCAL_LIST", "Blue")) Shot(main, "gui-local-backups");
            Step("back-up-menu", delegate {
                Click("ID_BTN_BACKUP");
                if (!WaitMenu(5000)) { Fail("no menu of drives"); return; }
                Thread.Sleep(500);
                // The top of the window with the menu, not all of it.
                Rectangle w = Bounds(main), m = Bounds(Windows("#32768")[0]);
                Save(Rectangle.FromLTRB(w.Left, w.Top, Math.Max(w.Right, m.Right), Math.Max(w.Top + 330, m.Bottom + 12)), "gui-back-up-menu", "menu", IntPtr.Zero);
                CloseMenus();
                WaitIdle("back-up-menu-after", 10000);
            }, CloseMenus);
            DialogStep("gui-drive-details", "ID_LOCAL_EDIT", false);
            DialogStep("gui-files-at-risk", "ID_BTN_RISK", true);
            Tab(4);
            Shot(main, "gui-encryption");
            // Red comes back from the sister's: what a restore of the photos
            // asks before it starts.
            Step("restore-plan", delegate {
                Tab(0);
                if (!TreeSelect("Pictures")) return;
                Tab(5);
                Click("ID_REST_SEL");
                IntPtr d = WaitDialog(8000, IntPtr.Zero);
                for (int i = 0; i < 4 && d != IntPtr.Zero; i++) {
                    if (N.GetProp(d, "BrodalfRestorePlan") != IntPtr.Zero) { Shot(d, "gui-restore-plan"); Dismiss(d); return; }
                    if (IsFolderPicker(d)) { string to = Path.Combine(Path.GetDirectoryName(db), "Restored"); Directory.CreateDirectory(to); PickFolder(d, to); }
                    else Yes(d, true);
                    WaitGone(d, 5000);
                    d = WaitDialog(5000, IntPtr.Zero);
                }
                Fail("no restore plan came up");
            });
            // Every drive in its box: a file still says which one to fetch.
            Plug("detach-blue.txt", @"B:\", false);
            Thread.Sleep(3000);
            WaitIdle("blue-unplugged", 60000);
            Tab(0);
            if (Select("Pictures", "2025 Holiday", "IMG_0001")) Shot(main, "gui-file-details");
        });
    }

    static void Run() {
        N.SetCursorPos(N.GetSystemMetrics(0) - 2, N.GetSystemMetrics(1) / 2);
        if (readme) { ReadmePictures(); return; }
        Log(string.Format("{0} {1}, screen {2}x{3}", lang, theme, N.GetSystemMetrics(0), N.GetSystemMetrics(1)));
        string here = Path.GetDirectoryName(db);

        // 1. Started with no database named: the question it asks, then
        //    the window with none open.
        Phase("start-up", delegate {
            Registry("0");
            Start(null);
            IntPtr d = WaitDialog(20000, IntPtr.Zero);
            if (d != IntPtr.Zero) {
                Shot(d, "start-which-database");
                ShotTogether(main, d, "start-which-database-over-the-window");
                ClickTask(d, IDCANCEL);
                if (!WaitGone(d, 3000)) Fail("the start-up question did not close with Cancel");
            } else Fail("no start-up question (which database to open)");
            Thread.Sleep(1000);
            d = TopDialog();
            if (d != IntPtr.Zero) { Shot(d, "start-after-cancel"); Dismiss(d); }
            Shot(main, "no-database-open");
            MenuBar("no-database-", 1);
        });

        // 1a. The very first start, with no database known: no question,
        //     the window's own start screen offers New and Open (UX review
        //     0.20.0, 17).
        Phase("start-up-the-first-time", delegate {
            Registry("0", "");
            stateDir = Path.Combine(Path.GetTempPath(), "brodalf-first-start");
            try { if (Directory.Exists(stateDir)) Directory.Delete(stateDir, true); Directory.CreateDirectory(stateDir); }
            catch (Exception e) { Fail("could not make " + stateDir + ": " + e.Message); stateDir = null; return; }
            try {
                Start(null);
                IntPtr d = WaitDialog(8000, IntPtr.Zero);
                if (d != IntPtr.Zero) {
                    Shot(d, "start-up-the-first-time-asked");
                    Fail("BRODALF asked which database to use at its very first start, over a window that offers the same");
                    Dismiss(d);
                }
                IntPtr nw = Control(Id("ID_M_NEW_DB"), null);
                if (nw == IntPtr.Zero || !N.IsWindowVisible(nw)) Fail("the first start shows no New database button");
                Shot(main, "start-up-the-first-time");
            } finally { stateDir = null; }
        });

        // 1b. What goes wrong on the way in: the last database was moved
        //     away, a database file that is damaged.
        Phase("error-last-database-moved-away", delegate {
            OpenAndCapture("error-last-database-moved-away", null, Path.Combine(here, "Moved away.brodalf"), true);
        });
        Phase("error-a-damaged-database-file", delegate {
            OpenAndCapture("error-a-damaged-database-file", Path.Combine(here, "Damaged.brodalf"), db, true);
        });

        // 1c. A database with nothing in it yet: every tab empty.
        Phase("empty-database", delegate {
            string empty = Path.Combine(here, "Empty.brodalf");
            if (!File.Exists(empty)) { Fail("no empty database at " + empty); return; }
            Registry("0", empty);
            Start(empty);
            WaitIdle("empty-on-opening", 60000);
            Foreground(main);
            AllTabs("empty-");
            ButtonMenu("empty-button-back-up", "ID_BTN_BACKUP", false);
            ButtonMenu("empty-button-check-drive", "ID_BTN_CHECK", false);
            ButtonMenu("empty-button-drives", "ID_BTN_DRIVES", false);
            DialogStep("empty-view-status-of-every-drive", "ID_M_STATUS_ALL", false);
            DialogStep("empty-view-files-short-of-copies", "ID_M_RISK", false);
            // File > Close database (UX review 19): the window goes back to none open.
            Step("file-close-database", delegate {
                WaitIdle("before-close-database", 30000);
                Command("ID_M_CLOSE_DB");
                IntPtr d = WaitDialog(3000, IntPtr.Zero);
                if (d != IntPtr.Zero) { Shot(d, "file-close-database-asks"); Dismiss(d); }
                Thread.Sleep(800);
                IntPtr open = Control(Id("ID_M_OPEN_DB"), null);
                if (open == IntPtr.Zero || !N.IsWindowVisible(open)) Fail("File > Close database left a database open (no Open a database button)");
                if (Text(main).IndexOf("Empty", StringComparison.OrdinalIgnoreCase) >= 0) Fail("the title still names the closed database: " + Text(main));
                Shot(main, "file-close-database");
            });
        });

        // 1d. Open the last database at start (UX review 19): no question.
        Phase("start-up-opens-the-last-database", delegate {
            string empty = Path.Combine(here, "Empty.brodalf");
            Registry("0", empty);
            using (RegistryKey k = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\BRODALF"))
                k.SetValue("OpenLast", 1, RegistryValueKind.DWord);
            Start(null);
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            if (d != IntPtr.Zero) {
                Shot(d, "start-up-opens-the-last-database-asked");
                Fail("BRODALF asked at start although Open the last database is on");
                Dismiss(d);
            }
            WaitIdle("start-up-opens-the-last-database", 60000);
            if (Text(main).IndexOf("Empty", StringComparison.OrdinalIgnoreCase) < 0) Fail("the last database did not open at start: " + Text(main));
            Shot(main, "start-up-opens-the-last-database");
            using (RegistryKey k = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\BRODALF"))
                k.DeleteValue("OpenLast", false);
        });

        // 1e. A first passphrase: the recovery sheet is offered once, and
        //     Not now is not followed by a second offer (UX review 0.19.0, 30).
        string first = Path.Combine(here, "First passphrase.brodalf");
        Phase("first-passphrase", delegate {
            string empty = Path.Combine(here, "Empty.brodalf");
            if (!File.Exists(empty)) { Fail("no empty database at " + empty); return; }
            File.Copy(empty, first, true);
            Registry("4", first);
            Start(first);
            WaitIdle("first-passphrase-opening", 60000);
            Foreground(main);
            Tab(4);
            Step("first-passphrase-asks-once", delegate {
                Click("ID_ENC_PASS");
                IntPtr d = WaitDialog(8000, IntPtr.Zero);
                if (d == IntPtr.Zero) { Fail("no passphrase dialog came up (ID_ENC_PASS)"); return; }
                IntPtr e1 = N.GetDlgItem(d, Id("IDC_PASS_EDIT")), e2 = N.GetDlgItem(d, Id("IDC_PASS_EDIT2"));
                if (e1 == IntPtr.Zero || e2 == IntPtr.Zero) { Fail("the first passphrase dialog has no two passphrase boxes"); Dismiss(d); return; }
                SetText(e1, "four unrelated words");
                SetText(e2, "four unrelated words");
                Thread.Sleep(400);
                Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
                if (!WaitGone(d, 8000)) { Fail("the first passphrase dialog did not close on OK"); Dismiss(d); return; }
                IntPtr q = WaitDialog(8000, IntPtr.Zero);
                if (q == IntPtr.Zero) { Fail("no offer of a recovery sheet after a first passphrase"); return; }
                Shot(q, "first-passphrase-sheet-offer");
                if (IsTaskDialog(q)) ClickTask(q, IDNO); else Dismiss(q);
                if (!WaitGone(q, 5000)) { Fail("the recovery sheet offer did not close on Not now"); Dismiss(q); }
                IntPtr again = WaitDialog(4000, IntPtr.Zero);
                if (again != IntPtr.Zero) {
                    Shot(again, "first-passphrase-asked-again");
                    Fail("after Not now the recovery sheet was offered again straight away");
                    Dismiss(again);
                }
                WaitIdle("first-passphrase-after", 20000);
                Shot(main, "first-passphrase-not-now");
            });
        });
        try { if (File.Exists(first)) File.Delete(first); } catch (Exception e) { Fail("could not remove " + first + ": " + e.Message); }

        // 2. Started with the sample database.
        Phase("sample-database", SampleDatabase);

        // 4. A backup root that is not where it was (moved, or its drive not plugged in).
        string projects = Path.Combine(here, @"Data\Projects");
        string moved = projects + " (moved)";
        Phase("a-backup-root-is-missing", delegate {
            if (Directory.Exists(projects)) Directory.Move(projects, moved);
            OpenAndCapture("error-a-backup-root-is-missing", db, db, true);
        });
        try { if (Directory.Exists(moved)) Directory.Move(moved, projects); } catch (Exception e) { Fail("could not put back " + projects + ": " + e.Message); }

        // 5. The database opened with none of its files here and no drive
        //    plugged in (as on a new PC): everything is faded, and each file
        //    says which drives hold it. Then the red drive is plugged in.
        NoLocalData();

        // 6. The three questions that wait in the warning bar after a scan
        //    or a backup, on a database of their own.
        WaitingQuestions();
    }

    static void SampleDatabase() {
        Registry("0");
        Start(db);
        WaitIdle("on-opening", 90000);
        Foreground(main);
        Shot(main, "tab-1-primary-database");
        if (Select("Documents", "Taxes", "2023")) Shot(main, "tab-1-a-folder-selected");
        if (Select("Documents", "Taxes", "2023", "Tax return 2023")) Shot(main, "tab-1-a-file-selected");
        if (Select("Documents", "Letters", "Car insurance")) Shot(main, "tab-1-a-deleted-file-selected");
        if (Select("Photos", "2023", "Holiday", "IMG_0001")) Shot(main, "tab-1-a-changed-file-selected");
        IntPtr search = Control(Id("ID_SEARCH"), "Edit");
        if (search != IntPtr.Zero) {
            SetText(search, "receipt");
            Thread.Sleep(1500);
            Shot(main, "tab-1-search-receipt");
            SetText(search, "");
            Thread.Sleep(1000);
        } else Fail("no search box");
        if (TreeSelect("Documents", "Letters")) ContextMenu("tab-1-right-click-a-folder", "ID_TREE", "SysTreeView32");
        if (Select("Photos", "2023", "Holiday", "IMG_0001")) ContextMenu("tab-1-right-click-a-changed-file", "ID_FILES", "SysListView32");
        Tab(0);
        string[] tabs = tabNames;
        for (int i = 1; i < 6; i++) {
            Tab(i);
            Shot(main, "tab-" + (i + 1) + "-" + tabs[i]);
            if (i == 1 && ComboSelect("ID_NEXT_FOR", "Red")) Shot(main, "tab-2-next-backup-for-the-red-drive");
            if (i == 2 && ListSelect("ID_LOCAL_LIST", "Blue")) Shot(main, "tab-3-blue-drive-selected");
            if (i == 3 && ListSelect("ID_PLACE_LIST", null)) Shot(main, "tab-4-extra-place-selected");
            if (i == 4 && ListSelect("ID_ENC_LIST", null)) Shot(main, "tab-5-encrypted-folder-selected");
        }

        // A smaller window, as on a 1366 by 768 laptop screen.
        Rectangle full = Bounds(main);
        N.SetWindowPos(main, IntPtr.Zero, 0, 0, 1280, 720, 0x0004 | 0x0010); // SWP_NOZORDER | SWP_NOACTIVATE
        for (int i = 0; i < 6; i++) { Tab(i); Shot(main, "small-window-tab-" + (i + 1) + "-" + tabs[i]); }
        N.SetWindowPos(main, IntPtr.Zero, full.Left, full.Top, full.Width, full.Height, 0x0004 | 0x0010);
        Tab(0);
        Thread.Sleep(500);

        MenuBar("", 0);
        DialogStep("button-settings", "ID_BTN_SECURITY", true);
        SettingsWaitForOk();
        ButtonMenu("button-drives", "ID_BTN_DRIVES", false);
        ButtonMenu("button-drives-first", "ID_BTN_DRIVES", false, "button-drives-a-drive-s-details");
        ButtonMenu("button-back-up", "ID_BTN_BACKUP", false);
        ButtonMenu("button-check-drive", "ID_BTN_CHECK", false);

        // The dialogs, from the menus.
        DialogStep("file-new-database", "ID_M_NEW_DB", false);
        DialogStep("file-recover-the-database", "ID_M_RECOVER_DB", false);
        DialogStep("file-print-a-recovery-sheet", "ID_M_SHEET", false);
        DialogStep("view-status-of-every-drive", "ID_M_STATUS_ALL", false);
        DialogStep("view-files-short-of-copies", "ID_M_RISK", false);
        DialogStep("view-largest-files", "ID_M_LARGEST", false);
        DialogStep("view-older-versions-using-the-most-space", "ID_M_VERSIONS", false);
        DialogStep("view-deleted-files", "ID_M_DELETED", false);
        // The buttons that act on a pick stay off until a row is picked (UX
        // review 10); the first restores all of them until then.
        Step("deleted-files-buttons-wait-for-a-pick", delegate {
            Command("ID_M_DELETED");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            if (d == IntPtr.Zero) { Fail("no deleted files dialog"); return; }
            IntPtr files = N.GetDlgItem(d, Id("IDC_DEL_FILES"));
            if (!N.IsWindowEnabled(files) || Text(files).IndexOf("all", StringComparison.OrdinalIgnoreCase) < 0)
                Fail("with nothing picked the restore button is off, or reads \"" + Text(files) + "\"");
            if (N.IsWindowEnabled(N.GetDlgItem(d, Id("IDC_DEL_FORGET")))) Fail("Forget selected is on with nothing picked");
            string ack = Text(N.GetDlgItem(d, Id("IDC_DEL_ACK")));
            if (ack.IndexOf("all", StringComparison.OrdinalIgnoreCase) < 0) Fail("with nothing picked the seen button reads \"" + ack + "\"");
            IntPtr lv = N.GetDlgItem(d, Id("IDC_DEL_LIST"));
            using (Remote rm = new Remote(proc.Id)) {
                if ((int)Send(lv, LVM_GETITEMCOUNT, IntPtr.Zero, IntPtr.Zero) > 0) {
                    LVITEM it = new LVITEM();
                    it.stateMask = it.state = 0x0003;
                    rm.Write(0, Remote.Bytes(it));
                    Send(lv, LVM_SETITEMSTATE, IntPtr.Zero, rm.At(0));
                    Thread.Sleep(500);
                    if (!N.IsWindowEnabled(files)) Fail("Restore selected stays off after a row is picked");
                    Shot(d, "deleted-files-one-picked");
                } else Fail("the deleted files list is empty");
            }
            Dismiss(d);
            WaitIdle("deleted-files-buttons-after", 20000);
        });
        DialogStep("view-damaged-files", "ID_M_DAMAGED", false);
        // Closing the window while a dialog is open says what to do about
        // that dialog, not to wait for the status bar (UX review 0.19.0, 29).
        Step("close-while-a-dialog-is-open", delegate {
            Click("ID_BTN_SECURITY");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            if (d == IntPtr.Zero) { Fail("Settings did not open"); return; }
            Post(main, WM_CLOSE, 0, IntPtr.Zero);
            IntPtr m = WaitDialog(5000, d);
            if (m == IntPtr.Zero || m == d) { Fail("closing the window with Settings open said nothing"); Dismiss(d); return; }
            Shot(m, "close-while-a-dialog-is-open");
            if (DialogWords(m).IndexOf("status bar", StringComparison.OrdinalIgnoreCase) >= 0)
                Fail("closing with a dialog open points to the status bar, which never says the job is done");
            Dismiss(m);
            WaitGone(m, 3000);
            Dismiss(d);
            WaitIdle("close-while-a-dialog-is-open-after", 20000);
        });
        DialogStep("view-files-in-use", "ID_M_IN_USE", false);
        DialogStep("view-files-the-restore-left-alone", "ID_M_CONFLICTS", false);
        DialogStep("tools-bit-rot-scan", "ID_M_BITROT", false);
        DialogStep("tools-add-a-backup-root", "ID_M_ADD_FOLDER", false);
        if (TreeSelect("Photos")) DialogStep("tools-change-where-a-root-is", "ID_M_RELOCATE", false);
        if (TreeSelect("Photos", "2024")) DialogStep("tools-encrypt-what-is-selected", "ID_M_ENCRYPT", false);
        if (TreeSelect("Documents", "Letters")) DialogStep("tools-restore-what-is-selected", "ID_M_RESTORE", false);
        DialogStep("file-open-a-database", "ID_M_OPEN_DB", false);
        // These two list the drives in a menu of their own.
        MenuStep("tools-check-a-drive", "ID_M_CHECK", false);
        MenuStep("tools-all-disks", "ID_M_DRIVES", false);
        DialogStep("tools-restore-deleted-files", "ID_M_RESTORE_DELETED", false);
        DialogStep("help-what-the-file-list-shows", "ID_M_LEGEND", false);
        DialogStep("help-about", "ID_M_ABOUT", false);

        // The dialogs, from the buttons on the tabs.
        Tab(0);
        DialogStep("tab-1-what-to-leave-out", "ID_DB_SKIP", true);
        DialogStep("tab-1-add-a-backup-root", "ID_DB_ADD", true);
        // The lists and rarer tools are under More (UX review 16): its
        // menu, then each as its menu item does it.
        MenuStep("tab-1-more", "ID_DB_MORE", true);
        DialogStep("tab-1-deleted-files", "ID_DB_DELETED", false);
        DialogStep("tab-1-older-versions", "ID_DB_VERSIONS", false);
        DialogStep("tab-1-export", "ID_DB_EXPORT", false);
        Tab(1);
        ComboSelect("ID_NEXT_FOR", "Blue");
        DialogStep("tab-2-files-changed-on-it", "ID_NEXT_CHANGED", true);
        DialogStep("tab-2-short-of-copies", "ID_NEXT_RISK", true);
        // Blue is a folder on the same disk as the backup roots, so a backup
        // to it gains no copy that counts: Next backup says so and greys its
        // button, as for a drive where nothing fits (critique 0.25.0, W5).
        Step("tab-2-blue-on-the-files-disk", delegate {
            WaitIdle("before-tab-2-blue-on-the-files-disk", 30000);
            IntPtr nb = Control(Id("ID_NEXT_BACKUP"), "Button");
            if (nb != IntPtr.Zero && N.IsWindowVisible(nb) && N.IsWindowEnabled(nb))
                Fail("tab-2-blue-on-the-files-disk: the ID_NEXT_BACKUP button (" + Text(nb) + ") is on for a drive whose copies do not count");
            Shot(main, "tab-2-blue-on-the-files-disk");
        });
        Tab(2);
        if (ListSelect("ID_LOCAL_LIST", "Blue")) {
            // Its own menu on a right click, and Test the drive... under
            // More (UX review 6: messages point to both). Four buttons, the
            // rest in More (UX review 0.20.0, 6): sent as More sends them.
            ContextMenu("tab-3-right-click-blue", "ID_LOCAL_LIST", "SysListView32");
            ButtonMenu("tab-3-more", "ID_LOCAL_MORE", false);
            DialogStep("tab-3-name-and-where-it-is-kept", "ID_LOCAL_EDIT", false);
            DialogStep("tab-3-compress-copies", "ID_LOCAL_COMPRESS", false);
            DialogStep("tab-3-test-the-drive", "ID_LOCAL_TEST", false);
            // One plain question with named choices, no "I understand"
            // tick box: Found it undoes it (UX review 0.19.0, 31).
            Step("tab-3-mark-lost-or-broken", delegate {
                Command("ID_LOCAL_LOST");
                IntPtr d = WaitDialog(8000, IntPtr.Zero);
                if (d == IntPtr.Zero) { Fail("no question came up for Mark lost or broken..."); return; }
                Shot(d, "tab-3-mark-lost-or-broken");
                if (!IsTaskDialog(d)) Fail("Mark lost or broken... does not ask with named choices");
                IntPtr tick = N.GetDlgItem(d, Id("TD_ID_CHECK"));
                if (N.GetProp(d, "BrodalfTaskDialog") != IntPtr.Zero && tick != IntPtr.Zero && N.IsWindowVisible(tick))
                    Fail("marking a drive lost has a tick box to tick");
                Dismiss(d);
                IntPtr again = WaitDialog(1500, IntPtr.Zero);
                if (again != IntPtr.Zero) {
                    Shot(again, "tab-3-mark-lost-or-broken-then");
                    Fail("Cancel on Mark lost or broken... was followed by another question");
                    Dismiss(again);
                }
                WaitIdle("tab-3-mark-lost-or-broken-after", 20000);
            });
            DialogStep("tab-3-files-changed-since", "ID_LOCAL_CHANGED", false);
        }
        DialogStep("tab-3-status-of-every-drive", "ID_LOCAL_STATUS", false);
        // Set up a drive...: a list of the plugged-in drives with their
        // size and free space, and Other folder... last (UX review 13).
        Step("tab-3-set-up-a-drive", delegate {
            Click("ID_LOCAL_ADD");
            if (!WaitMenu(8000)) {
                IntPtr d = TopDialog();
                Fail("no list of drives came up for Set up a drive..." + (d != IntPtr.Zero ? ": a dialog did" : ""));
                if (d != IntPtr.Zero) { Shot(d, "tab-3-set-up-a-drive-no-menu"); Dismiss(d); }
                return;
            }
            ShotWithMenus("tab-3-set-up-a-drive");
            IntPtr m = Send(Windows("#32768")[0], MN_GETHMENU, IntPtr.Zero, IntPtr.Zero);
            int count = N.GetMenuItemCount(m);
            if (count < 3) Fail("the list of drives has " + count + " lines, not a heading, the drives and Other folder...");
            // Up from nothing picks the last line: Other folder..., which
            // opens the folder picker as before.
            Key(VK_UP);
            Key(VK_RETURN);
            IntPtr f = WaitDialog(8000, IntPtr.Zero);
            if (f == IntPtr.Zero) Fail("Other folder... opened no folder picker");
            else { Shot(f, "tab-3-set-up-a-drive-other-folder"); Dismiss(f); }
            WaitIdle("tab-3-set-up-a-drive-after", 20000);
        }, CloseMenus);
        Tab(3);
        if (ListSelect("ID_PLACE_LIST", null)) {
            DialogStep("tab-4-change-its-size-limit", "ID_PLACE_LIMIT", true);
            DialogStep("tab-4-description-and-details", "ID_PLACE_EDIT", true);
            DialogStep("tab-4-mark-lost", "ID_PLACE_LOST", true);
            // Backs up the starred files to it at once (nothing to ask).
            JobStep("tab-4-back-up-to-it", 620, delegate { Click("ID_PLACE_BACKUP"); });
        }
        Tab(3);
        DialogStep("tab-4-add-an-extra-place", "ID_PLACE_ADD", true);
        Tab(4);
        DialogStep("tab-5-recovery-key", "ID_ENC_KEY", true);
        DialogStep("tab-5-recovery-sheet", "ID_ENC_SHEET", true);
        // The sheet is saved to print, and the save starts in Documents,
        // not in the database's folder inside a backup root (UX review 15).
        Step("tab-5-recovery-sheet-saves-in-documents", delegate {
            string docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
            Click("ID_ENC_SHEET");
            bool seen = false;
            for (int i = 0; i < 3 && !seen; i++) {
                IntPtr d = WaitDialog(8000, IntPtr.Zero);
                if (d == IntPtr.Zero) break;
                string name = null;
                // Windows may hide the .html of the name (known extensions
                // hidden), so the save is told by its title too.
                bool isSave = Text(d).IndexOf("recovery sheet", StringComparison.OrdinalIgnoreCase) >= 0;
                foreach (IntPtr c in Children(d))
                    if (ClassOf(c) == "Edit" && (Text(c).EndsWith(".html", StringComparison.OrdinalIgnoreCase) ||
                                                 (isSave && Text(c).IndexOf("recovery sheet", StringComparison.OrdinalIgnoreCase) >= 0)))
                        name = Text(c);
                if (name == null && isSave) name = "";
                if (name != null) {
                    seen = true;
                    Shot(d, "tab-5-recovery-sheet-save-dialog");
                    // The name box holds the whole path, or the name alone
                    // with the folder in the address bar.
                    bool inDocs = name.StartsWith(docs, StringComparison.OrdinalIgnoreCase);
                    foreach (IntPtr c in Children(d))
                        if (Text(c).IndexOf(docs, StringComparison.OrdinalIgnoreCase) >= 0 ||
                            Text(c).EndsWith(": " + Path.GetFileName(docs), StringComparison.OrdinalIgnoreCase)) inDocs = true;
                    if (!inDocs) Fail("the recovery sheet's save does not start in " + docs + " (" + name + ")");
                    Dismiss(d);
                } else if (IsTaskDialog(d)) {
                    ClickTask(d, 601); // Leave the recovery key off: straight to where it is saved
                    WaitGone(d, 3000);
                } else Dismiss(d);
            }
            if (!seen) Fail("Save the recovery sheet to print... showed no place to save it");
            WaitIdle("tab-5-recovery-sheet-saves-in-documents-after", 20000);
        });
        DialogStep("tab-5-encrypt-the-database-file", "ID_ENC_CATALOG", true);
        // Set up an encrypted drive...: the same list of drives as Set up
        // a drive... (UX review 13), with encryption ticked when one is set up.
        Step("tab-5-set-up-an-encrypted-drive", delegate {
            Click("ID_ENC_DRIVE");
            if (!WaitMenu(8000)) {
                IntPtr d = TopDialog();
                Fail("no list of drives came up for Set up an encrypted drive..." + (d != IntPtr.Zero ? ": a dialog did" : ""));
                if (d != IntPtr.Zero) { Shot(d, "tab-5-set-up-an-encrypted-drive-no-menu"); Dismiss(d); }
                return;
            }
            ShotWithMenus("tab-5-set-up-an-encrypted-drive");
            CloseMenus();
            WaitIdle("tab-5-set-up-an-encrypted-drive-after", 20000);
        }, CloseMenus);
        DialogStep("tab-5-encrypt-a-folder", "ID_ENC_PICK", true);
        WrongPassphrase();
        ChangePassphrase();
        Tab(5);
        DialogStep("tab-6-restore-everything", "ID_REST_ALL", true);
        DialogStep("tab-6-restore-deleted-files", "ID_REST_DELETED", true);
        Tab(0);

        // Plugging in: the red drive (known, not plugged in so far), then a new disk.
        PlugIn();

        if (extras) {
            // Switching the appearance while the window is open.
            Command("ID_M_THEME_DARK");
            Thread.Sleep(1200);
            Shot(main, "switched-to-dark-while-open-tab-1");
            Tab(2);
            Shot(main, "switched-to-dark-while-open-tab-3");
            Command("ID_M_THEME_LIGHT");
            Thread.Sleep(1200);
            Shot(main, "switched-back-to-light-tab-3");
            Tab(0);
        }

        // With the red drive plugged in: the buttons' drive menus, and a check.
        ButtonMenu("red-plugged-in-button-back-up", "ID_BTN_BACKUP", false);
        ButtonMenu("red-plugged-in-button-check-drive", "ID_BTN_CHECK", false);
        Tab(2);
        if (ListSelect("ID_LOCAL_LIST", "Red")) {
            // A quick check starts at once (nothing to ask).
            JobStep("tab-3-red-quick-check", delegate { Command("ID_LOCAL_VERIFY"); });
            Tab(2);
            // One copy on it damaged in place: the full check finds it, and
            // its result offers the backup that writes it again (UX review 14).
            bool damaged = DamageACopy(@"R:\");
            if (ListSelect("ID_LOCAL_LIST", "Red")) JobStep("check-the-red-drive", delegate { Click("ID_LOCAL_CHECK"); });
            if (damaged) Step("check-result-offers-the-repair", delegate {
                IntPtr b = Control(Id("ID_BTN_JOB2"), null);
                string t = b != IntPtr.Zero ? Text(b) : "";
                if (b == IntPtr.Zero || !N.IsWindowVisible(b) || t.IndexOf("Red") < 0)
                    Fail("after a check that found a damaged copy on Red, the job panel offers no backup to Red (" + t + ")");
            });
            Tab(2);
            Shot(main, "tab-3-after-checking-the-red-drive");
        }

        // Then a backup to every plugged-in drive, to show the window while a job runs.
        BackupAll();

        // A full check of the red drive, now that it holds more, to see one running.
        Tab(2);
        if (ListSelect("ID_LOCAL_LIST", "Red")) JobStep("full-check-of-red", delegate { Click("ID_LOCAL_CHECK"); });
        // A job stopped with the Stop button.
        Tab(2);
        if (ListSelect("ID_LOCAL_LIST", "Blue")) StoppedJob("check-of-blue-stopped");
        // The red drive pulled out while it is being checked.
        Tab(2);
        if (ListSelect("ID_LOCAL_LIST", "Red")) PulledOut("red-pulled-out-during-a-check");

        // A restore of a whole backup root goes into a folder of its name in
        // the one chosen, which already holds a different IMG_0001.jpg.
        Restore("restore-photos", @"C:\BrodalfRestore", "Photos");
        RestoreResult(@"C:\BrodalfRestore\Photos");
        DialogStep("after-restore-files-left-alone", "ID_M_CONFLICTS", false);
        Restore("restore-photos-again", @"C:\BrodalfRestore", "Photos");
        // A deleted letter put back where it was (UX review 7).
        PutBack("put-back-a-deleted-letter", @"C:\BrodalfDemo\Data\Documents\Letters\Car insurance.docx", "Documents", "Letters", "Car insurance");

        // A bit-rot scan, to show a scan running.
        JobStep("bit-rot-scan", delegate { Command("ID_M_BITROT"); });
    }

    // What the first restore of Photos put in dest: every photo, in the
    // folders they were in, and the different IMG_0001.jpg left as it was.
    static void RestoreResult(string dest) {
        string[] want = { @"2023\Holiday\IMG_0002.jpg", @"2023\Holiday\IMG_0040.jpg", @"2024\Garden\IMG_1001.jpg", @"2024\Birthday\IMG_2005.jpg" };
        foreach (string w in want)
            if (!File.Exists(Path.Combine(dest, w))) Fail("the restore did not put back " + w + " in " + dest);
        string kept = Path.Combine(dest, @"2023\Holiday\IMG_0001.jpg");
        try {
            if (File.ReadAllText(kept).Trim() != "a different picture") Fail("the restore overwrote " + kept);
        } catch (Exception e) { Fail("cannot read " + kept + " after the restore: " + e.Message); }
    }

    static void NoLocalData() {
        string here = Path.GetDirectoryName(db);
        string[] away = { "Data", @"Drives\Blue", @"Drives\Gray", @"Cloud\OneDrive" };
        List<string> moved = new List<string>();
        Phase("no-local-data", delegate {
            foreach (string a in away) {
                string from = Path.Combine(here, a);
                if (Directory.Exists(from)) { Directory.Move(from, from + " (away)"); moved.Add(from); }
            }
            Registry("0", db);
            Start(db);
            Stopwatch sw = Stopwatch.StartNew();
            for (int n = 0; sw.ElapsedMilliseconds < 25000 && n < 4; n++) {
                IntPtr d = WaitDialog(4000, IntPtr.Zero);
                if (d == IntPtr.Zero) break;
                Shot(d, "no-local-data-on-opening" + (n == 0 ? "" : "-then-" + (n + 1)));
                Dismiss(d);
                Thread.Sleep(800);
            }
            WaitIdle("no-local-data", 60000);
            Foreground(main);
            Shot(main, "no-local-data-tab-1");
            if (Select("Documents", "Letters")) Shot(main, "no-local-data-letters");
            if (Select("Documents", "Letters", "Lease agreement")) Shot(main, "no-local-data-a-faded-file-selected");
            if (Select("Photos", "2023", "Holiday")) Shot(main, "no-local-data-holiday-photos");
            if (Select("Documents", "Letters", "Lease agreement")) ContextMenu("no-local-data-right-click-a-faded-file", "ID_FILES", "SysListView32");
            if (TreeSelect("Documents")) Shot(main, "no-local-data-a-backup-root-selected");
            Tab(2);
            Shot(main, "no-local-data-tab-3-local-backups");
            Tab(0);
            DialogStep("no-local-data-help-what-the-file-list-shows", "ID_M_LEGEND", false);

            // The red drive plugged in: what it holds is no longer faded.
            Plug("attach-red.txt", @"R:\", true);
            Thread.Sleep(3000);
            IntPtr q = WaitDialog(3000, IntPtr.Zero);
            if (q != IntPtr.Zero) { Shot(q, "no-local-data-red-plugged-in-question"); Dismiss(q); }
            WaitIdle("no-local-data-red", 60000);
            Tab(0);
            if (Select("Documents", "Letters")) Shot(main, "no-local-data-red-plugged-in-letters");
            if (Select("Documents", "Letters", "Lease agreement")) Shot(main, "no-local-data-red-plugged-in-a-file-selected");
            if (Select("Photos", "2023", "Holiday")) Shot(main, "no-local-data-red-plugged-in-holiday-photos");
            Plug("detach-red.txt", @"R:\", false);
            Thread.Sleep(1500);
        });
        foreach (string from in moved) {
            try { Directory.Move(from + " (away)", from); } catch (Exception e) { Fail("could not put back " + from + ": " + e.Message); }
        }
    }

    static void WrongPassphrase() {
        Step("wrong-passphrase", delegate {
            Click("ID_ENC_PASS");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            if (d == IntPtr.Zero) { Fail("no passphrase dialog came up (ID_ENC_PASS)"); return; }
            IntPtr cur = N.GetDlgItem(d, Id("IDC_PASS_CUR"));
            if (cur != IntPtr.Zero && N.IsWindowVisible(cur)) {
                // One dialog asks for the current passphrase (wrong here) and the new one twice;
                // it says in place that the current one is not right.
                SetText(cur, "not the passphrase");
                SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), "a new passphrase");
                SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT2")), "a new passphrase");
                Thread.Sleep(300);
                Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
                Thread.Sleep(4000);
                if (!N.IsWindow(d) || !N.IsWindowVisible(d)) { Fail("the passphrase dialog closed on a wrong current passphrase"); return; }
                Shot(d, "tab-5-wrong-passphrase");
                Dismiss(d);
                WaitIdle("after-wrong-passphrase", 20000);
                return;
            }
            if (!IsPassphrase(d)) { Fail("the passphrase dialog has no passphrase box"); Dismiss(d); return; }
            SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), "not the passphrase");
            Thread.Sleep(300);
            Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
            WaitGone(d, 5000);
            IntPtr e = WaitDialog(6000, IntPtr.Zero);
            if (e == IntPtr.Zero) Fail("nothing said the passphrase was wrong");
            for (int i = 1; i <= 3 && e != IntPtr.Zero; i++) {
                Shot(e, "tab-5-wrong-passphrase" + (i > 1 ? "-" + i : ""));
                Dismiss(e);
                e = WaitDialog(1500, IntPtr.Zero);
            }
            WaitIdle("after-wrong-passphrase", 20000);
        });
    }

    // Answer what a job asks before it starts: the passphrase is entered,
    // a question answered with goAhead (the button that starts the job),
    // anything else captured and closed.
    static void AnswerJobQuestions(string name, IntPtr d, int goAhead) {
        for (int i = 1; i <= 4 && d != IntPtr.Zero; i++) {
            if (IsPassphrase(d)) {
                Shot(d, name + "-passphrase");
                SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), pass);
                Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
            } else {
                Shot(d, name + "-question-" + i);
                GoAhead(d, goAhead);
            }
            if (!WaitGone(d, 5000)) Fail(name + ": a question did not close when answered");
            d = NextDialogOrBusy(3000);
        }
    }

    // Say go ahead to a question before a job, with the button that starts
    // it: IDYES on most, "Back up anyway" (620) on the warnings before a
    // backup. Each step names it: a task dialog closes on any ID it is
    // sent, and BRODALF takes one it did not offer for no; and the button
    // windows a task dialog draws do not carry BRODALF's IDs, so the driver
    // cannot ask the question which ones it has.
    static void GoAhead(IntPtr d, int id) {
        if (IsTaskDialog(d)) {
            ClickTask(d, id);
            if (WaitGone(d, 1500)) return;
        }
        Yes(d, false);
    }

    // Start a check, capture it running, press Stop, capture what it says.
    static void StoppedJob(string name) {
        Step(name, delegate {
            WaitIdle("before-" + name, 30000);
            Foreground(main);
            Click("ID_LOCAL_CHECK");
            IntPtr d = NextDialogOrBusy(5000);
            AnswerJobQuestions(name, d, IDYES);
            if (!Busy()) { Log(name + ": over before Stop could be pressed"); Shot(main, name + "-over-too-soon"); return; }
            Thread.Sleep(150);
            Shot(main, name + "-running");
            // While it runs, Files at risk still opens (from the last
            // figures) and Back up... does not (UX review 0.19.0, 11).
            bool before = Busy();
            IntPtr riskButton = Control(Id("ID_BTN_RISK"), "Button"), backupButton = Control(Id("ID_BTN_BACKUP"), "Button");
            bool riskOn = riskButton != IntPtr.Zero && N.IsWindowEnabled(riskButton);
            bool backupOn = backupButton != IntPtr.Zero && N.IsWindowEnabled(backupButton);
            if (before && Busy()) {
                if (!riskOn) Fail(name + ": Files at risk... is off while a job runs");
                if (backupOn) Fail(name + ": Back up... is on while a job runs");
            }
            if (!Busy()) { Log(name + ": over before Stop could be pressed"); return; }
            // The job can end between the look above and the press: then
            // there is nothing to stop, which is no failure of the app.
            IntPtr stopButton = Control(Id("ID_BTN_STOP"), "Button");
            if (stopButton == IntPtr.Zero || !N.IsWindowVisible(stopButton)) { Log(name + ": over before Stop could be pressed"); return; }
            ClickNow("ID_BTN_STOP");
            Thread.Sleep(400);
            Shot(main, name + "-stopping");
            WaitIdle(name, 60000);
            Shot(main, name + "-after");
            NoTwinButtons(name);
        });
    }

    // The job panel's buttons and the log's own button never read the
    // same while they do different things (UX review 18: two "Show the log").
    static void NoTwinButtons(string name) {
        string[] ids = { "ID_BTN_JOB1", "ID_BTN_JOB2", "ID_BTN_LOGTOGGLE" };
        List<string> seen = new List<string>();
        foreach (string id in ids) {
            IntPtr b = Control(Id(id), null);
            if (b == IntPtr.Zero || !N.IsWindowVisible(b)) continue;
            string t = Text(b).Replace("&", "");
            if (t.Length == 0) continue;
            if (seen.Contains(t)) Fail(name + ": two buttons under the tabs both read \"" + t + "\"");
            seen.Add(t);
        }
    }

    // Start a check of the selected drive (the red one), unplug it under the check.
    static void PulledOut(string name) {
        Step(name, delegate {
            WaitIdle("before-" + name, 30000);
            Foreground(main);
            Click("ID_LOCAL_CHECK");
            IntPtr d = NextDialogOrBusy(5000);
            for (int i = 1; i <= 3 && d != IntPtr.Zero; i++) {
                if (IsPassphrase(d)) { SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), pass); Post(d, WM_COMMAND, IDOK, IntPtr.Zero); }
                else { Yes(d, false); }
                WaitGone(d, 5000);
                d = NextDialogOrBusy(3000);
            }
            Plug("detach-red.txt", @"R:\", false);
            Thread.Sleep(1500);
            Shot(main, name);
            WaitIdle(name, 120000);
            Shot(main, name + "-after");
            NoTwinButtons(name);
            Tab(2);
            Shot(main, "tab-3-red-unplugged-again");
            ListSelect("ID_LOCAL_LIST", "Red");
            Shot(main, "tab-3-red-unplugged-selected");
            Tab(1);
            ComboSelect("ID_NEXT_FOR", "Red");
            Shot(main, "tab-2-next-backup-for-red-unplugged");
            Tab(0);
            Shot(main, "tab-1-with-red-unplugged");
        });
    }

    static void ChangePassphrase() {
        Step("change-passphrase", delegate {
            Click("ID_ENC_PASS");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            if (d == IntPtr.Zero) { Fail("no passphrase dialog came up (ID_ENC_PASS)"); return; }
            Shot(d, "tab-5-change-passphrase-enter-the-current-one");
            IntPtr cur = N.GetDlgItem(d, Id("IDC_PASS_CUR"));
            if (cur != IntPtr.Zero && N.GetDlgItem(d, Id("IDC_PASS_EDIT2")) != IntPtr.Zero) {
                // The ticks under the new one as it is typed, and Show.
                SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), "too short");
                Thread.Sleep(400);
                Shot(d, "tab-5-change-passphrase-too-short");
                SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), "four unrelated words");
                SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT2")), "four unrelated words");
                Thread.Sleep(400);
                Shot(d, "tab-5-change-passphrase-ready");
                IntPtr show = N.GetDlgItem(d, Id("IDC_PASS_SHOW"));
                if (show != IntPtr.Zero) {
                    Post(show, 0x00F5, 0, IntPtr.Zero); // BM_CLICK
                    Thread.Sleep(400);
                    Shot(d, "tab-5-change-passphrase-shown");
                } else Fail("the passphrase dialog has no Show box");
                Dismiss(d);
                WaitIdle("after-passphrase", 20000);
                return;
            }
            IntPtr edit = N.GetDlgItem(d, Id("IDC_PASS_EDIT"));
            if (edit != IntPtr.Zero && N.GetDlgItem(d, Id("IDC_PASS_EDIT2")) == IntPtr.Zero) {
                SetText(edit, pass);
                Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
                WaitGone(d, 5000);
                IntPtr d2 = WaitDialog(8000, IntPtr.Zero);
                if (d2 != IntPtr.Zero) { Shot(d2, "tab-5-change-passphrase-the-new-one"); Dismiss(d2); }
                else Fail("no dialog asked for the new passphrase");
            } else { Fail("the passphrase dialog has no passphrase box"); Dismiss(d); }
            WaitIdle("after-passphrase", 20000);
        });
    }

    static void PlugIn() {
        Step("plug-in-the-red-drive", delegate {
            Plug("attach-red.txt", @"R:\", true);
            Thread.Sleep(3000);
            WaitIdle("red-drive-plugged-in", 60000);
            Shot(main, "red-drive-plugged-in");
            Tab(2);
            Shot(main, "tab-3-with-the-red-drive-plugged-in");
            if (ListSelect("ID_LOCAL_LIST", "Red")) {
                Click("ID_LOCAL_BACKUP");
                IntPtr d = WaitDialog(10000, IntPtr.Zero);
                for (int i = 1; i <= 3 && d != IntPtr.Zero; i++) {
                    // Passphrase questions are answered; the backup itself is not started.
                    IntPtr edit = N.GetDlgItem(d, Id("IDC_PASS_EDIT"));
                    if (edit != IntPtr.Zero && N.GetDlgItem(d, Id("IDC_PASS_EDIT2")) == IntPtr.Zero) {
                        Shot(d, "back-up-to-the-red-drive-passphrase");
                        SetText(edit, pass);
                        Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
                        WaitGone(d, 5000);
                    } else {
                        Shot(d, "back-up-to-the-red-drive" + (i > 1 ? "-" + i : ""));
                        Dismiss(d);
                    }
                    d = WaitDialog(2500, IntPtr.Zero);
                }
                // If no question came, the backup started: let it finish.
                WaitIdle("after-red-drive", 120000);
            }
        });
        Step("plug-in-a-new-disk", delegate {
            Tab(2);
            Diskpart("attach-new.txt");
            IntPtr q = WaitDialog(30000, IntPtr.Zero);
            string asked = "";
            if (q != IntPtr.Zero) {
                asked = DialogWords(q);
                Shot(q, "new-disk-plugged-in");
                ClickTask(q, 640);
                WaitGone(q, 3000);
                IntPtr label = WaitDialog(8000, IntPtr.Zero);
                if (label != IntPtr.Zero) { Shot(label, "new-disk-set-it-up"); Dismiss(label); }
                else Fail("no dialog to name the new disk after Set it up");
            } else Fail("no question when a new disk was plugged in");
            // Asked once: Windows can say a disk arrived twice (attaching a
            // virtual disk does), and the second look for drives must not
            // ask about the same disk again.
            NotAskedAgain("after-new-disk", asked, 10000);
            WaitIdle("after-new-disk", 30000);
            Plug("detach-new.txt", @"N:\", false);
            Thread.Sleep(2000);
            WaitIdle("new-disk-unplugged", 30000);
            Tab(0);
        });
    }

    // Fails when, within ms, the question already answered (its words and
    // buttons, as DialogWords reads them) comes up again. Any other
    // question is left for WaitIdle.
    static void NotAskedAgain(string tag, string words, int ms) {
        if (words.Length == 0) return;
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < ms) {
            Alive(tag);
            IntPtr d = TopDialog();
            if (d != IntPtr.Zero) {
                Thread.Sleep(600);
                d = TopDialog();
                if (d == IntPtr.Zero) continue;
                if (DialogWords(d) != words) return;
                Shot(d, tag + "-asked-again");
                Fail(tag + ": the same question came up again after it was answered");
                Dismiss(d);
                return;
            }
            Thread.Sleep(150);
        }
    }

    // After a question is answered: the next question, or none once the job runs.
    static IntPtr NextDialogOrBusy(int ms) {
        Stopwatch sw = Stopwatch.StartNew();
        while (sw.ElapsedMilliseconds < ms) {
            Alive("waiting for a job");
            IntPtr d = TopDialog();
            if (d != IntPtr.Zero) { Thread.Sleep(600); d = TopDialog(); if (d != IntPtr.Zero) return d; }
            if (Busy()) return IntPtr.Zero;
            Thread.Sleep(50);
        }
        return IntPtr.Zero;
    }

    static bool IsPassphrase(IntPtr d) {
        return N.GetDlgItem(d, Id("IDC_PASS_EDIT")) != IntPtr.Zero && N.GetDlgItem(d, Id("IDC_PASS_EDIT2")) == IntPtr.Zero;
    }

    // A job ran: the Stop button showed, or the window wrote to its log
    // (a job too quick to be seen running still says what it did).
    static bool sawBusy;
    static bool JobRan(long logAt) { return sawBusy || AppLogLength() > logAt; }

    // Start a job and let it run: a passphrase question is answered, a
    // question answered with goAhead (IDYES, or 620 for a backup's "Back up
    // anyway"), anything else is captured and cancelled. Captures the
    // window while the job runs. No job at all fails the step.
    // Damages one backed-up copy on a drive in place (same size and date):
    // a full check must find it. The drive's own files are left alone.
    static bool DamageACopy(string root) {
        string pick = null;
        long best = long.MaxValue;
        try {
            foreach (string f in Directory.GetFiles(root, "*", SearchOption.AllDirectories)) {
                string low = f.ToLowerInvariant();
                if (low.Contains(".brodalf") || low.Contains("brodalf.media") || low.EndsWith(".log") || low.EndsWith(".txt") ||
                    low.EndsWith(".html") || low.Contains("system volume information") || low.Contains("test") ||
                    low.Contains(".versions") || low.Contains("brodalf-tmp")) continue;
                long n = new FileInfo(f).Length;
                if (n >= 64 && n < best) { best = n; pick = f; }
            }
            if (pick == null) { Log("no copy on " + root + " to damage"); return false; }
            DateTime when = File.GetLastWriteTimeUtc(pick);
            using (FileStream fs = new FileStream(pick, FileMode.Open, FileAccess.ReadWrite)) {
                fs.Seek(fs.Length / 2, SeekOrigin.Begin);
                int b = fs.ReadByte();
                fs.Seek(fs.Length / 2, SeekOrigin.Begin);
                fs.WriteByte((byte)(b ^ 0xFF));
            }
            File.SetLastWriteTimeUtc(pick, when);
            Log("damaged a copy on " + root + ": " + pick);
            return true;
        } catch (Exception e) {
            Log("could not damage a copy on " + root + ": " + e.Message);
            return false;
        }
    }

    static void JobStep(string name, Action start) { JobStep(name, IDYES, start); }

    static void JobStep(string name, int goAhead, Action start) {
        Step(name, delegate {
            WaitIdle("before-" + name, 30000);
            Foreground(main);
            long logAt = AppLogLength();
            sawBusy = false;
            start();
            IntPtr d = WaitDialog(4000, IntPtr.Zero);
            if (Busy()) sawBusy = true;
            AnswerJobQuestions(name, d, goAhead);
            if (Busy()) sawBusy = true;
            Running(name);
            WaitIdle(name + "-finished", 240000);
            Shot(main, name + "-finished");
            if (!JobRan(logAt)) Fail("no job ran for " + name);
            List<string> offers = new List<string>();
            foreach (string id in new string[] { "ID_BTN_JOB1", "ID_BTN_JOB2" }) {
                IntPtr b = Control(Id(id), null);
                if (b != IntPtr.Zero && N.IsWindowVisible(b) && Text(b).Length > 0) offers.Add(Text(b).Replace("&", ""));
            }
            Log(name + ": the job panel offers " + (offers.Count > 0 ? string.Join(", ", offers.ToArray()) : "nothing"));
        });
    }

    static void Running(string name) {
        Stopwatch sw = Stopwatch.StartNew();
        int shots = 0;
        long[] at = { 150, 1200, 3500 };
        while (sw.ElapsedMilliseconds < 60000 && shots < at.Length) {
            Alive(name + " running");
            if (TopDialog() != IntPtr.Zero) break;
            bool busy = Busy();
            if (busy) sawBusy = true;
            if (!busy && sw.ElapsedMilliseconds > 1500) break;
            if (sw.ElapsedMilliseconds >= at[shots] && busy) Shot(main, name + "-running-" + (++shots));
            Thread.Sleep(50);
        }
        if (shots == 0) Log(name + ": over before it could be captured running");
    }

    // A folder picker: Windows' own (the one Explorer's dialogs use, UX
    // review 39), or its old folder tree where that cannot be made.
    static bool IsFolderPicker(IntPtr d) {
        foreach (IntPtr c in Children(d)) {
            string cls = ClassOf(c);
            if (cls == "SysTreeView32" || cls == "DUIViewWndClassName") return true;
        }
        return false;
    }

    // Choose dest in a folder picker: typed in its folder box (in the
    // combo box with the ID 1148, or an edit box with the ID 1152) and OK;
    // if that only went into the folder, OK again chooses it. The old tree
    // has no box: it is pointed at dest.
    static void PickFolder(IntPtr d, string dest) {
        IntPtr box = IntPtr.Zero;
        foreach (IntPtr c in Children(d)) {
            int id = N.GetDlgCtrlID(c);
            string cls = ClassOf(c);
            if (cls == "Edit" && (id == 1152 || N.GetDlgCtrlID(N.GetParent(c)) == 1148)) { box = c; break; }
        }
        if (box == IntPtr.Zero) {
            using (Remote rm = new Remote(proc.Id)) {
                rm.Write(0, Encoding.Unicode.GetBytes(dest + "\0"));
                Send(d, BFFM_SETSELECTIONW, (IntPtr)1, rm.At(0));
            }
            Thread.Sleep(800);
            Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
            return;
        }
        SetText(box, dest);
        Thread.Sleep(500);
        Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
        // A folder that is already there is only gone into by the first OK,
        // and its name may stay in the box: with the box empty, OK chooses
        // the folder the picker is in, which is dest by then.
        for (int i = 0; i < 2 && !WaitGone(d, 3000) && N.IsWindow(d); i++) {
            if (N.IsWindow(box)) SetText(box, "");
            Thread.Sleep(300);
            Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
        }
    }

    // A restore: the folder picker is pointed at dest.
    // Restore one deleted file from Tools > Restore what is selected...: the
    // first question offers to put it back where it was, which this takes.
    // The file must then be back in its folder, with no folder picker asked.
    static void PutBack(string name, string want, params string[] path) {
        Step(name, delegate {
            Tab(0);
            if (!Select(path)) { Fail(name + ": the deleted file is not in the list"); return; }
            long logAt = AppLogLength();
            sawBusy = false;
            Command("ID_M_RESTORE");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            bool offered = false;
            for (int i = 1; i <= 6 && d != IntPtr.Zero; i++) {
                if (IsFolderPicker(d)) {
                    Shot(d, name + "-a-folder-picker");
                    Fail(name + ": a folder picker came up although the file was to go back where it was");
                    Dismiss(d);
                    return;
                }
                if (N.GetProp(d, "BrodalfRestoreWaits") != IntPtr.Zero) {
                    Shot(d, name + "-a-restore-waits");
                    ClickTask(d, 631);
                } else if (IsPassphrase(d)) {
                    SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), pass);
                    Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
                } else if (!offered && IsTaskDialog(d) && !IsMessage(d)) {
                    Shot(d, name + "-where-should-it-go");
                    ClickTask(d, 4401);
                    offered = true;
                } else {
                    Shot(d, name + "-question-" + i);
                    Yes(d, true);
                }
                if (!WaitGone(d, 5000)) Fail(name + ": a dialog did not close when answered");
                d = NextDialogOrBusy(3000);
            }
            if (!offered) Fail(name + ": nothing offered to put the deleted file back where it was");
            Running(name);
            WaitIdle(name + "-finished", 240000);
            Shot(main, name + "-finished");
            if (!JobRan(logAt)) Fail("no job ran for " + name);
            if (!File.Exists(want)) Fail(name + ": " + want + " is not back where it was");
        });
    }

    static void Restore(string name, string dest, params string[] treePath) {
        Step(name, delegate {
            Tab(0);
            if (!TreeSelect(treePath)) return;
            Tab(5);
            long logAt = AppLogLength();
            sawBusy = false;
            Click("ID_REST_SEL");
            IntPtr d = WaitDialog(8000, IntPtr.Zero);
            bool picked = false, planned = false;
            for (int i = 1; i <= 6 && d != IntPtr.Zero; i++) {
                bool picker = IsFolderPicker(d);
                if (N.GetProp(d, "BrodalfRestoreWaits") != IntPtr.Zero) {
                    // An earlier restore waits for a drive that is not
                    // plugged in: this one is something else.
                    Shot(d, name + "-a-restore-waits");
                    Log(name + ": a restore waits: " + DialogWords(d).Replace("\r", " ").Replace("\n", " / "));
                    ClickTask(d, 631);
                } else if (N.GetProp(d, "BrodalfLinks") == (IntPtr)4320) {
                    // 40 photos changed at once (make-sample.ps1) and were
                    // backed up: as they were before, or as backed up last?
                    // The last button: as backed up last.
                    Shot(d, name + "-many-files-had-changed");
                    ClickTask(d, 4330);
                } else if (IsPassphrase(d)) {
                    Shot(d, name + "-passphrase");
                    SetText(N.GetDlgItem(d, Id("IDC_PASS_EDIT")), pass);
                    Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
                } else if (picker) {
                    Shot(d, name + "-where-to");
                    PickFolder(d, dest);
                    picked = true;
                } else {
                    Shot(d, name + "-question-" + i);
                    // Which drives a restore needs names drives, or says
                    // that it needs none; never a list of "(none)".
                    if (DialogWords(d).Contains("(none)\n") || DialogWords(d).Contains("(none)\r"))
                        Fail(name + ": the restore's question lists its drives as \"(none)\"");
                    // After the folder is chosen, one question has it all
                    // (UX review 0.20.0, 8): the plan, and for files
                    // already where restored files would go a Keep both
                    // tick, left unticked here so they are left alone. Its
                    // buttons say what they do (UX review 0.19.0, 27):
                    // "Restore ... to ..." is IDYES, "Don't restore" IDNO.
                    // It marks itself.
                    if (N.GetProp(d, "BrodalfRestorePlan") != IntPtr.Zero) { Log(name + " plan: " + DialogWords(d).Replace("\r", " ").Replace("\n", " / ")); ClickTask(d, IDYES); planned = true; }
                    else if (picked && IsTaskDialog(d) && !IsMessage(d) && DialogWords(d).Contains("would go")) {
                        Fail(name + ": files in the way are asked about apart from the restore's own question");
                        Dismiss(d);
                    }
                    else if (picked && !IsTaskDialog(d) && N.GetDlgItem(d, IDOK) != IntPtr.Zero && N.GetDlgItem(d, IDCANCEL) != IntPtr.Zero &&
                             N.GetDlgItem(d, IDYES) == IntPtr.Zero) {
                        Fail(name + ": a question after the folder was chosen asks with OK and Cancel, not with what the buttons do");
                        Yes(d, true);
                    }
                    else Yes(d, true);
                }
                if (!WaitGone(d, 5000)) Fail(name + ": a dialog did not close when answered");
                d = NextDialogOrBusy(3000);
            }
            if (!picked) Fail(name + ": no folder picker came up to say where to restore to");
            Log(name + (planned ? ": the restore plan asked with named buttons" : ": no restore plan was shown"));
            Running(name);
            WaitIdle(name + "-finished", 240000);
            Shot(main, name + "-finished-restore-tab");
            LogAppLogSince(name, logAt);
            if (picked && !JobRan(logAt)) Fail("no restore ran for " + name);
        });
    }

    // Answer what Back up to every drive asks before it starts: the
    // passphrase, and go ahead on its warnings.
    static void BackupQuestions(string name) {
        IntPtr d = WaitDialog(10000, IntPtr.Zero);
        for (int i = 1; i <= 4 && d != IntPtr.Zero; i++) {
            IntPtr edit = N.GetDlgItem(d, Id("IDC_PASS_EDIT"));
            if (edit != IntPtr.Zero && N.GetDlgItem(d, Id("IDC_PASS_EDIT2")) == IntPtr.Zero) {
                Shot(d, name + "-passphrase");
                SetText(edit, pass);
                Post(d, WM_COMMAND, IDOK, IntPtr.Zero);
            } else if (IsTaskDialog(d) && !IsMessage(d)) {
                Shot(d, name + "-question-" + i);
                GoAhead(d, 620); // Back up anyway
            } else {
                Shot(d, name + "-question-" + i);
                Yes(d, true);
            }
            if (!WaitGone(d, 5000)) Fail(name + ": a question did not close when answered");
            d = NextDialogOrBusy(3000);
        }
    }

    // ---- The questions that wait in the warning bar ---------------------------
    //
    // Files in use, links to folders no backup root holds, and files bigger
    // than every drive come back in the warning bar after a scan or backup
    // (UX review 17). make-sample.ps1 makes "Waiting questions.brodalf" for
    // them: one backup root, Waiting\Files, with a file bigger than its only
    // drive, a small virtual disk at T:. Here a file in it is held open and
    // a link to a folder outside it is made; the scan must then put up the
    // first two, and a backup to T: the third, and their buttons must put
    // them away.
    static void WaitingQuestions() {
        string here = Path.GetDirectoryName(db);
        string wdb = Path.Combine(here, "Waiting questions.brodalf");
        string files = Path.Combine(here, @"Waiting\Files");
        string outside = @"C:\BrodalfOutside";
        string link = Path.Combine(files, "Shared");
        if (!File.Exists(wdb)) { Fail("there is no " + wdb + " (make-sample.ps1 makes it)"); return; }
        Phase("questions-that-wait-in-the-warning-bar", delegate {
            FileStream held = null;
            try {
                Directory.CreateDirectory(outside);
                File.WriteAllText(Path.Combine(outside, "Shared notes.txt"), "kept outside every backup root");
                if (!Directory.Exists(link)) Junction(link, outside);
                // Rewritten and kept open with no sharing, as a program that
                // keeps its file locked does: the scan cannot read it.
                held = new FileStream(Path.Combine(files, "Open all day.xlsx"), FileMode.Create, FileAccess.ReadWrite, FileShare.None);
                byte[] b = new byte[30000];
                new Random(17).NextBytes(b);
                held.Write(b, 0, b.Length);
                held.Flush();
                Registry("0", wdb);
                Start(wdb);
                WaitIdle("waiting-questions-on-opening", 90000);
                JobStep("waiting-questions-scan", delegate { Command("ID_M_SCAN"); });
                Step("warning-bar-after-the-scan", delegate {
                    ExpectWarning("inuse:", true, "a file another program holds open");
                    ExpectWarning("links:", true, "a link to a folder no backup root holds");
                    Shot(main, "warning-bar-a-file-in-use-and-a-link");
                    PressWarning("links:", 1, "Don't ask again");
                    ExpectWarning("links:", false, "the link, after Don't ask again");
                    Shot(main, "warning-bar-after-don-t-ask-again-on-the-link");
                });
                held.Close();
                held = null;
                Step("waiting-questions-plug-in-t", delegate {
                    Plug("attach-tiny.txt", @"T:\", true);
                    Thread.Sleep(3000);
                    WaitIdle("waiting-questions-t-plugged-in", 60000);
                });
                Step("waiting-questions-backup", delegate {
                    long logAt = AppLogLength();
                    sawBusy = false;
                    // It asks nothing first (no passphrase, nothing to warn
                    // about); what it says when done (T: is full) is
                    // captured and closed.
                    Command("ID_M_BACKUP_ALL");
                    Thread.Sleep(1500);
                    WaitIdle("waiting-questions-backup-finished", 240000);
                    if (!JobRan(logAt)) Fail("no backup ran to T:");
                });
                Step("warning-bar-after-the-backup", delegate {
                    ExpectWarning("toobig:", true, "a file bigger than the only drive");
                    Shot(main, "warning-bar-a-file-bigger-than-every-drive");
                    PressWarning("toobig:", 0, "Leave it out");
                    ExpectWarning("toobig:", false, "the file too big, after Leave it out");
                });
                // The link stays put away after the next scan too.
                JobStep("waiting-questions-scan-again", delegate { Command("ID_M_SCAN"); });
                Step("warning-bar-after-scanning-again", delegate {
                    ExpectWarning("links:", false, "the link it was told not to ask about again");
                });
            } finally {
                if (held != null) held.Close();
            }
        });
        try { if (Directory.Exists(link)) Directory.Delete(link); } catch (Exception e) { Fail("could not take away the link " + link + ": " + e.Message); }
        if (vhdDir.Length > 0) Diskpart("detach-tiny.txt");
    }

    // A junction at link that leads to target, as mklink /J makes one.
    static void Junction(string link, string target) {
        ProcessStartInfo si = new ProcessStartInfo("cmd.exe", "/c mklink /J \"" + link + "\" \"" + target + "\"");
        si.UseShellExecute = false;
        si.CreateNoWindow = true;
        si.RedirectStandardOutput = true;
        using (Process p = Process.Start(si)) {
            string o = p.StandardOutput.ReadToEnd();
            p.WaitForExit(30000);
            if (p.ExitCode != 0 || !Directory.Exists(link)) Fail("mklink /J " + link + " failed (" + Clean(o.Trim()) + ")");
        }
    }

    // The warnings up now, read from the warning bar's own text (gui/main.c,
    // warn_layout): each key, with the row it shows in, or -1 when it waits
    // under "more warnings".
    static Dictionary<string, int> Warnings() {
        Dictionary<string, int> d = new Dictionary<string, int>();
        IntPtr bar = Control(Id("ID_WARNBAR"), null);
        if (bar == IntPtr.Zero) { Fail("there is no warning bar"); return d; }
        foreach (string line in Text(bar).Split('\n')) {
            int tab = line.IndexOf('\t'), row;
            if (tab < 0) continue;
            d[line.Substring(tab + 1)] = int.TryParse(line.Substring(0, tab), out row) ? row : -1;
        }
        return d;
    }

    static string WarningKey(string prefix) {
        foreach (string k in Warnings().Keys) if (k.StartsWith(prefix, StringComparison.Ordinal)) return k;
        return null;
    }

    static void ExpectWarning(string prefix, bool up, string what) {
        string key = null;
        Stopwatch sw = Stopwatch.StartNew();
        while (true) {
            key = WarningKey(prefix);
            if ((key != null) == up || sw.ElapsedMilliseconds > 6000) break;
            Thread.Sleep(250);
        }
        if (up && key == null)
            Fail("the warning bar shows nothing for " + what + " (it holds: " + string.Join(", ", new List<string>(Warnings().Keys).ToArray()) + ")");
        if (!up && key != null) Fail("the warning bar still shows " + key + ": " + what);
    }

    // Press button k of the warning whose key starts with prefix, after
    // bringing it into view with "more warnings" if it waits there.
    static void PressWarning(string prefix, int k, string what) {
        WaitIdle("before-pressing-" + Slug(what), 30000);
        string key = WarningKey(prefix);
        if (key == null) { Fail("there is no warning to press " + what + " on"); return; }
        int row = Warnings()[key];
        if (row < 0) {
            MoreWarnings();
            Dictionary<string, int> now = Warnings();
            row = now.ContainsKey(key) ? now[key] : -1;
            Shot(main, "warning-bar-more-warnings-shown");
        }
        if (row < 0) { Fail(key + " stays under \"more warnings\" after that link is clicked"); return; }
        int id = Id("ID_WARN_BTN0") + row * 2 + k;
        IntPtr b = Control(id, null);
        if (b == IntPtr.Zero || !N.IsWindowVisible(b) || !N.IsWindowEnabled(b)) { Fail("the " + what + " button on " + key + " is not there"); return; }
        Log("pressing \"" + Text(b) + "\" on " + key);
        Post(main, WM_COMMAND, id | (0 /* BN_CLICKED */ << 16), b);
        Thread.Sleep(1000);
    }

    // Press "N more warnings", the link button under the rows shown.
    static void MoreWarnings() {
        IntPtr bar = Control(Id("ID_WARNBAR"), null), more = Control(Id("ID_WARN_MORE"), null);
        if (bar == IntPtr.Zero || !N.IsWindowVisible(bar)) { Fail("no warning bar to find \"more warnings\" in"); return; }
        if (more == IntPtr.Zero || !N.IsWindowVisible(more) || !N.IsWindowEnabled(more)) { Fail("the warning bar has no \"more warnings\" to press"); return; }
        Log("pressing \"" + Text(more) + "\"");
        // As a click does it, so that the button itself must work.
        Post(more, 0x0201 /* WM_LBUTTONDOWN */, 1, (IntPtr)((4 << 16) | 8));
        Post(more, 0x0202 /* WM_LBUTTONUP */, 0, (IntPtr)((4 << 16) | 8));
        Thread.Sleep(800);
    }

    static void BackupAll() {
        Step("back-up-to-every-drive", delegate {
            Tab(0);
            long logAt = AppLogLength();
            sawBusy = false;
            Command("ID_M_BACKUP_ALL");
            BackupQuestions("back-up-to-every-drive");
            Stopwatch sw = Stopwatch.StartNew();
            int shots = 0;
            long[] at = { 800, 3000, 7000 };
            while (sw.ElapsedMilliseconds < 120000 && shots < at.Length) {
                Alive("backup running");
                if (TopDialog() != IntPtr.Zero) break;
                bool busy = Busy();
                if (busy) sawBusy = true;
                if (!busy && sw.ElapsedMilliseconds > 2000) break;
                if (sw.ElapsedMilliseconds >= at[shots] && busy) Shot(main, "backup-running-" + (++shots));
                Thread.Sleep(100);
            }
            WaitIdle("backup-finished", 240000);
            Shot(main, "backup-finished");
            LogAppLogSince("back-up-to-every-drive", logAt);
            if (!JobRan(logAt)) Fail("no backup ran after Back up to every drive");
            Tab(1);
            Shot(main, "backup-finished-tab-2-next-backup");
            Tab(2);
            Shot(main, "backup-finished-tab-3-local-backups");
        });
    }
}
