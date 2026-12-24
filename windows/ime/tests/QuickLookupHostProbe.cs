// PLAN-087 T-04 C# STA real-host TSF quick-lookup probe (prebuilt in Prepare; no compilers here).
// Drives official TSF ITfKeystrokeMgr simulation (KeyDown Ctrl+Shift+L and
// SimulatePreservedKey) on the real focused ITfContext of WinForms (in-process)
// or Notepad (on its TIP thread via a prebuilt thread-bound test hook DLL).
// This enters the same TIP OnKeyDown/OnPreservedKey -> OpenQuickLookupFromContext
// -> ql-broker -> shared panel pipeline while remaining immune to external
// WH_KEYBOARD_LL hooks swallowing OS hardware input. Escape on panel uses the
// panel's real widget MCP autoui_keyboard handler (verified in T-03).
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Automation;
using System.Windows.Automation.Text;
using System.Windows.Forms;

public static class QuickLookupHostProbe {
    [ComImport, Guid("71C6E74C-0F28-11D8-A82A-00065B84435C"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface ProfileManager {
        [PreserveSig] int ActivateProfile(uint type, ushort language, ref Guid cls, ref Guid profile, IntPtr layout, uint flags);
    }

    [DllImport("ole32.dll")] static extern int CoCreateInstance(ref Guid rclsid, IntPtr pUnkOuter, uint dwClsContext, ref Guid riid, out IntPtr ppv);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint from, uint to, bool attach);
    [DllImport("user32.dll")] static extern IntPtr SetFocus(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetFocus();
    [DllImport("user32.dll")] static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint flags);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder sb, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder sb, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern bool SetWindowText(IntPtr h, string text);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr CreateWindowExW(uint ex, string cls, string text, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint ms, IntPtr result);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern bool DestroyWindow(IntPtr h);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] static extern bool SetKeyboardState(byte[] state);
    [DllImport("user32.dll")] static extern bool GetKeyboardState(byte[] state);
    [DllImport("user32.dll", SetLastError=true)] static extern IntPtr SetWindowsHookExW(int idHook, IntPtr lpfn, IntPtr hMod, uint dwThreadId);
    [DllImport("user32.dll", SetLastError=true)] static extern bool UnhookWindowsHookEx(IntPtr hhk);
    [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode, ExactSpelling=true)] static extern IntPtr LoadLibraryW(string fileName);
    [DllImport("kernel32.dll", CharSet=CharSet.Ansi, ExactSpelling=true)] static extern IntPtr GetProcAddress(IntPtr hModule, string name);
    [DllImport("kernel32.dll")] static extern bool FreeLibrary(IntPtr hModule);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("kernel32.dll")] static extern uint GetCurrentProcessId();

    delegate bool EnumProc(IntPtr h, IntPtr lp);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lp);

    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }

    delegate int TmActivateFn(IntPtr self, out uint tid);
    delegate int TmGetFocusFn(IntPtr self, out IntPtr dim);
    delegate int DimGetTopFn(IntPtr self, out IntPtr pic);
    delegate int KsmKeyFn(IntPtr self, IntPtr wparam, IntPtr lparam, out int eaten);
    delegate int KsmSimFn(IntPtr self, IntPtr pic, ref Guid rguid, out int eaten);

    static readonly JavaScriptSerializer Json = new JavaScriptSerializer { MaxJsonLength = 8 * 1024 * 1024 };
    static List<Dictionary<string, object>> Checks = new List<Dictionary<string, object>>();
    static int Failures = 0;
    static List<Delegate> ComAlive = new List<Delegate>();
    static IntPtr WfTm = IntPtr.Zero, WfKsm = IntPtr.Zero;
    static Guid LookupKeyId = new Guid("b7c3e91a-6f2d-4a85-9e41-3d8c5a70f2b6");
    static Guid TmClsid = new Guid("529a9e6b-6587-4f23-ab9e-9c7d683e3c50");
    static Guid TmIid = new Guid("aa80e801-2021-11d2-93e0-0060b067b86e");
    static Guid KsmIid = new Guid("aa80e7f0-2021-11d2-93e0-0060b067b86e");
    static Dictionary<string, object> InstDoc = null;
    static string LastTriggerInfo = "";

    static void Check(bool ok, string name, object detail) {
        Checks.Add(new Dictionary<string, object> { { "ok", ok }, { "name", name }, { "detail", detail == null ? "" : detail.ToString() } });
        if (!ok) Failures++;
    }

    static int MarkT0 = Environment.TickCount;
    static void Mark(string label) { Console.WriteLine("QL_T label=" + label + " ms=" + (Environment.TickCount - MarkT0)); Console.Out.Flush(); }

    static void Pump(int ms) {
        int end = Environment.TickCount + ms;
        while (Environment.TickCount < end) { Application.DoEvents(); Thread.Sleep(15); }
    }

    static string WTitle(IntPtr h) {
        var sb = new StringBuilder(512);
        GetWindowText(h, sb, sb.Capacity);
        return sb.ToString();
    }

    static string WClass(IntPtr h) {
        var sb = new StringBuilder(128);
        GetClassNameW(h, sb, sb.Capacity);
        return sb.ToString();
    }

    static long ToLong(object v) {
        if (v == null) return 0;
        try { return Convert.ToInt64(v); } catch { return 0; }
    }

    static string SafeStr(Dictionary<string, object> d, string key) {
        if (d == null || !d.ContainsKey(key) || d[key] == null) return "";
        return Convert.ToString(d[key]);
    }

    static bool SafeBool(Dictionary<string, object> d, string key) {
        return (d != null && d.ContainsKey(key) && d[key] is bool) ? (bool)d[key] : false;
    }

    static long SafeLong(Dictionary<string, object> d, string key) {
        return (d != null && d.ContainsKey(key)) ? ToLong(d[key]) : 0;
    }

    static List<Dictionary<string, object>> ItemsOf(Dictionary<string, object> st) {
        var list = new List<Dictionary<string, object>>();
        if (st == null || !st.ContainsKey("items") || st["items"] == null) return list;
        foreach (var o in st["items"] as IEnumerable) {
            var d = o as Dictionary<string, object>;
            if (d != null) list.Add(d);
        }
        return list;
    }

    static string ReadLogTail(int maxBytes) {
        string path = Path.Combine(Path.GetTempPath(), "autoime-host.log");
        if (!File.Exists(path)) return "";
        try {
            using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
                long len = fs.Length;
                long start = len > maxBytes ? len - maxBytes : 0;
                fs.Seek(start, SeekOrigin.Begin);
                byte[] buf = new byte[len - start];
                int off = 0;
                while (off < buf.Length) { int r = fs.Read(buf, off, buf.Length - off); if (r <= 0) break; off += r; }
                return Encoding.UTF8.GetString(buf, 0, off);
            }
        } catch { return ""; }
    }

    static int LogCountForPid(uint pid, string token) {
        string needlePid = "pid=" + pid.ToString() + " ";
        string all = ReadLogTail(4 * 1024 * 1024);
        int n = 0;
        foreach (string line in all.Split('\n')) if (line.Contains(needlePid) && line.Contains(token)) n++;
        return n;
    }

    static bool StagedDllLoaded(uint pid, string stageDir) {
        string target = Path.Combine(stageDir, "autoime_ime.dll").ToLowerInvariant();
        string all = ReadLogTail(16 * 1024 * 1024).ToLowerInvariant();
        string needlePid = "pid=" + pid.ToString() + " ";
        foreach (string line in all.Split('\n')) {
            if (line.Contains(needlePid) && line.Contains("dll attach module=") && line.Contains(target)) return true;
        }
        return false;
    }

    static bool LogTailContains(string needle) { return ReadLogTail(4 * 1024 * 1024).Contains(needle); }

    static string ReadServiceLog(string install) {
        try {
            string stateDir = SafeStr(InstDoc, "state_dir");
            string lp = Path.Combine(stateDir, "service.log");
            if (!File.Exists(lp)) return "";
            using (var fs = new FileStream(lp, FileMode.Open, FileAccess.Read, FileShare.ReadWrite)) {
                using (var sr = new StreamReader(fs, Encoding.UTF8)) return sr.ReadToEnd();
            }
        } catch { return ""; }
    }

    static Dictionary<string, string> SnapshotHashes(string dir) {
        var res = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        try {
            foreach (var f in Directory.GetFiles(dir, "*", SearchOption.AllDirectories)) {
                string fn = Path.GetFileName(f);
                if (fn.EndsWith(".log") || fn.EndsWith(".tmp") || fn.StartsWith(".autoime-") || fn.IndexOf("lock", StringComparison.OrdinalIgnoreCase) >= 0 || fn == "CURRENT" || fn.StartsWith("MANIFEST-") || fn.StartsWith("LOG")) continue;
                using (var sha = SHA256.Create())
                using (var fs = new FileStream(f, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                    res[f.Substring(dir.Length)] = BitConverter.ToString(sha.ComputeHash(fs));
            }
        } catch { }
        return res;
    }

    static bool HashesEqual(Dictionary<string, string> a, Dictionary<string, string> b, out string diff) {
        foreach (var k in a.Keys) if (!b.ContainsKey(k) || b[k] != a[k]) { diff = k; return false; }
        foreach (var k in b.Keys) if (!a.ContainsKey(k)) { diff = k; return false; }
        diff = "";
        return true;
    }

    static string HttpPostLocal(int port, string path, string body, int timeoutMs) {
        var req = (HttpWebRequest)WebRequest.Create("http://127.0.0.1:" + port.ToString() + path);
        req.Proxy = null;
        req.Method = "POST";
        req.ContentType = "application/json";
        byte[] data = Encoding.UTF8.GetBytes(body);
        req.ContentLength = data.Length;
        req.Timeout = timeoutMs;
        req.ReadWriteTimeout = timeoutMs;
        req.KeepAlive = false;
        using (var st = req.GetRequestStream()) st.Write(data, 0, data.Length);
        using (var resp = (HttpWebResponse)req.GetResponse())
        using (var sr = new StreamReader(resp.GetResponseStream(), Encoding.UTF8)) return sr.ReadToEnd();
    }

    static DateTime LastFocusWriteUtc(string path) {
        try { return File.Exists(path) ? File.GetLastWriteTimeUtc(path) : DateTime.MinValue; } catch { return DateTime.MinValue; }
    }

    static string LastFocusFilePath(string install) {
        return Path.Combine(SafeStr(InstDoc, "state_dir"), "last-focus.json");
    }

    static bool PanelHostInfo(out int port, out string token) {
        port = 0; token = "";
        try {
            string stateDir = SafeStr(InstDoc, "state_dir");
            string phPath = Path.Combine(stateDir, "panel-host.json");
            if (!File.Exists(phPath)) return false;
            var ph = Json.Deserialize<Dictionary<string, object>>(File.ReadAllText(phPath, Encoding.UTF8));
            port = (int)SafeLong(ph, "port");
            token = SafeStr(ph, "token");
            return port > 0 && token.Length > 0;
        } catch { return false; }
    }

    static Dictionary<string, object> PanelState(string broker, string install) {
        int port; string token;
        if (PanelHostInfo(out port, out token)) {
            try {
                string body = "{\"token\":" + Json.Serialize(token) + "}";
                string resp = HttpPostLocal(port, "/observe", body, 800);
                var d = Json.Deserialize<Dictionary<string, object>>(resp);
                if (d != null) {
                    d["panel_host_alive"] = true;
                    d["running"] = SafeBool(d, "panel_open");
                    return d;
                }
            } catch { }
        }
        return new Dictionary<string, object> { { "ok", false }, { "running", false } };
    }

    static long PanelLong(string broker, string install, string key) {
        var d = PanelState(broker, install);
        return SafeLong(d, key);
    }

    static void RunBrokerClose(string broker, string install) {
        int port; string token;
        if (PanelHostInfo(out port, out token)) {
            try {
                string body = "{\"token\":" + Json.Serialize(token) + ",\"action\":\"close\",\"value\":\"\"}";
                HttpPostLocal(port, "/ui", body, 400);
                return;
            } catch { }
        }
    }

    static string McpEscape(int port) {
        if (port <= 0) return "no_mcp_port";
        try {
            byte[] body = Encoding.UTF8.GetBytes("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"autoui_keyboard\",\"arguments\":{\"key\":\"Escape\"}}}");
            var req = (HttpWebRequest)WebRequest.Create("http://127.0.0.1:" + port.ToString() + "/mcp");
            req.Proxy = null;
            req.Method = "POST";
            req.ContentType = "application/json";
            req.ContentLength = body.Length;
            req.Timeout = 2500;
            req.ReadWriteTimeout = 2500;
            req.KeepAlive = false;
            using (var st = req.GetRequestStream()) st.Write(body, 0, body.Length);
            using (var resp = (HttpWebResponse)req.GetResponse())
            using (var sr = new StreamReader(resp.GetResponseStream(), Encoding.UTF8)) {
                string s = sr.ReadToEnd();
                return s.Length > 160 ? s.Substring(0, 160) : s;
            }
        } catch (Exception ex) { return "mcp_err:" + ex.GetType().Name; }
    }

    static Dictionary<string, object> ReadLastFocus(string install) {
        try {
            string lf = Path.Combine(SafeStr(InstDoc, "state_dir"), "last-focus.json");
            if (!File.Exists(lf)) return null;
            return Json.Deserialize<Dictionary<string, object>>(File.ReadAllText(lf, Encoding.UTF8));
        } catch { return null; }
    }

    static bool FocusWin(IntPtr h) {
        uint cur = GetCurrentThreadId();
        for (int i = 0; i < 6; i++) {
            if (GetForegroundWindow() == h) return true;
            IntPtr fg = GetForegroundWindow();
            uint fp, tp;
            uint ft = fg != IntPtr.Zero ? GetWindowThreadProcessId(fg, out fp) : 0;
            uint tt = GetWindowThreadProcessId(h, out tp);
            bool a1 = ft != 0 && ft != cur && AttachThreadInput(cur, ft, true);
            bool a2 = tt != 0 && tt != cur && AttachThreadInput(cur, tt, true);
            keybd_event(0x87, 0, 0, UIntPtr.Zero);
            keybd_event(0x87, 0, 2, UIntPtr.Zero);
            ShowWindow(h, 9);
            BringWindowToTop(h);
            SetForegroundWindow(h);
            if (a2) AttachThreadInput(cur, tt, false);
            if (a1) AttachThreadInput(cur, ft, false);
            Pump(30);
        }
        return GetForegroundWindow() == h;
    }

    static bool FocusTarget(IntPtr h) { return FocusWin(h); }

    static bool FocusEdit(IntPtr formHwnd, IntPtr editHwnd) {
        uint cur = GetCurrentThreadId();
        for (int i = 0; i < 8; i++) {
            FocusWin(formHwnd);
            uint ep, tt = GetWindowThreadProcessId(editHwnd, out ep);
            bool a2 = tt != 0 && tt != cur && AttachThreadInput(cur, tt, true);
            SetFocus(editHwnd);
            Application.DoEvents();
            if (a2) AttachThreadInput(cur, tt, false);
            if (GetForegroundWindow() == formHwnd && GetFocus() == editHwnd) return true;
            Pump(20);
        }
        return GetForegroundWindow() == formHwnd && GetFocus() == editHwnd;
    }

    // ---- In-process TSF keystroke manager (WinForms host) ----
    static bool EnsureWfTsf(out string err) {
        err = "";
        if (WfTm != IntPtr.Zero && WfKsm != IntPtr.Zero) return true;
        IntPtr ptm = IntPtr.Zero;
        Guid clsid = TmClsid, iid = TmIid;
        int hr = CoCreateInstance(ref clsid, IntPtr.Zero, 1, ref iid, out ptm);
        if (hr != 0 || ptm == IntPtr.Zero) { err = "CoCreateInstance hr=0x" + hr.ToString("X8"); return false; }
        Guid ksmId = KsmIid;
        IntPtr pksm = IntPtr.Zero;
        hr = Marshal.QueryInterface(ptm, ref ksmId, out pksm);
        if (hr != 0 || pksm == IntPtr.Zero) { err = "QI ksm hr=0x" + hr.ToString("X8"); return false; }
        IntPtr vt = Marshal.ReadIntPtr(ptm);
        var act = (TmActivateFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vt, 3 * IntPtr.Size), typeof(TmActivateFn));
        ComAlive.Add(act);
        uint tid;
        int hrAct = act(ptm, out tid);
        WfTm = ptm;
        WfKsm = pksm;
        return true;
    }

    static IntPtr WfFocusedContext() {
        if (WfTm == IntPtr.Zero) return IntPtr.Zero;
        IntPtr vt = Marshal.ReadIntPtr(WfTm);
        var gf = (TmGetFocusFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vt, 7 * IntPtr.Size), typeof(TmGetFocusFn));
        ComAlive.Add(gf);
        IntPtr dim = IntPtr.Zero, pic = IntPtr.Zero;
        int hr = gf(WfTm, out dim);
        if (hr == 0 && dim != IntPtr.Zero) {
            IntPtr vt2 = Marshal.ReadIntPtr(dim);
            var gt = (DimGetTopFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vt2, 6 * IntPtr.Size), typeof(DimGetTopFn));
            ComAlive.Add(gt);
            gt(dim, out pic);
            Marshal.Release(dim);
        }
        return pic;
    }

    static bool WfSimPreservedOnCurrent(out int hrOut, out int eatenOut) {
        hrOut = -1; eatenOut = 0;
        if (WfKsm == IntPtr.Zero) return false;
        IntPtr pic = WfFocusedContext();
        if (pic == IntPtr.Zero) return false;
        IntPtr vtK = Marshal.ReadIntPtr(WfKsm);
        var sp = (KsmSimFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vtK, 16 * IntPtr.Size), typeof(KsmSimFn));
        ComAlive.Add(sp);
        Guid kid = LookupKeyId;
        int se = 0;
        int shr = sp(WfKsm, pic, ref kid, out se);
        Marshal.Release(pic);
        hrOut = shr; eatenOut = se;
        return (shr == 0 && se != 0);
    }

    static bool WfKeyDownChord(IntPtr formHwnd, IntPtr targetHwnd, out string info) {
        string eerr;
        if (!EnsureWfTsf(out eerr)) { info = eerr; return false; }
        FocusEdit(formHwnd, targetHwnd);
        int fgBefore = GetForegroundWindow() == formHwnd && GetFocus() == targetHwnd ? 1 : 0;
        int hrP, eatenP;
        bool okP = WfSimPreservedOnCurrent(out hrP, out eatenP);
        info = "method=tsf_sim_preserved_key fgFocusBefore=" + fgBefore + " hrP=0x" + hrP.ToString("X8") + " eaten=" + eatenP;
        return okP;
    }

    // ---- Out-of-process Notepad TSF TIP thread bridge ----
    class NpClient : IDisposable {
        public IntPtr Hwnd;
        public uint Pid;
        public uint MainTid;
        public uint TipTid;
        public IntPtr TipHwnd;
        public string HookOut;
        IntPtr hookLib, hookFn;
        string broker, install, stageDir;
        bool ownNp, ownHookOut;
        string ownTmpFile;
        HashSet<IntPtr> beforeWins;
        TextPattern tp;
        AutomationElement docEl;
        ValuePattern vp;

        public NpClient(string brokerArg, string installArg, string stageDirArg) {
            broker = brokerArg; install = installArg; stageDir = stageDirArg;
            string usePre = Environment.GetEnvironmentVariable("QL_USE_PRESPAWN_NP");
            if (usePre == "1") {
                HookOut = Environment.GetEnvironmentVariable("QL_NP_HOOK_OUT");
                string pidEnv = Environment.GetEnvironmentVariable("QL_NOTEPAD_PID");
                if (!string.IsNullOrEmpty(pidEnv)) uint.TryParse(pidEnv, out Pid);
                ownNp = false;
            }
            if (Pid == 0) {
                ownNp = true;
                HookOut = Path.Combine(Path.GetTempPath(), "ql-np-hookout-" + Guid.NewGuid().ToString("N") + ".txt");
                ownHookOut = true;
                beforeWins = new HashSet<IntPtr>();
                EnumWindows(delegate(IntPtr h, IntPtr l) { beforeWins.Add(h); return true; }, IntPtr.Zero);
                ownTmpFile = Path.Combine(Path.GetTempPath(), "ql-notepad-" + Guid.NewGuid().ToString("N") + ".txt");
                File.WriteAllText(ownTmpFile, "seed", new UTF8Encoding(false));
                var psi = new ProcessStartInfo("notepad.exe", "\"" + ownTmpFile + "\" --multiInst") { UseShellExecute = false };
                ProcessStartInfoSetEnv(psi, HookOut);
                var p = Process.Start(psi);
                Pid = (uint)p.Id;
                Mark("np spawned pid=" + Pid);
            }
        }

        void ProcessStartInfoSetEnv(ProcessStartInfo psi, string hookOutPath) {
            psi.EnvironmentVariables["QL_NP_HOOK_OUT"] = hookOutPath;
            string st = Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR");
            string rg = Environment.GetEnvironmentVariable("AUTOIME_RESOURCES_DIR");
            string sf = Environment.GetEnvironmentVariable("AUTOIME_SETTINGS_FILE");
            string ee = Environment.GetEnvironmentVariable("AUTOIME_ENGINE_EXE");
            string rd = Environment.GetEnvironmentVariable("AUTOIME_RIME_DLL");
            string sd = Environment.GetEnvironmentVariable("AUTOIME_RIME_SHARED_DATA_DIR");
            if (!string.IsNullOrEmpty(st)) psi.EnvironmentVariables["AUTOIME_RIME_USER_DATA_DIR"] = st;
            if (!string.IsNullOrEmpty(rg)) psi.EnvironmentVariables["AUTOIME_RESOURCES_DIR"] = rg;
            if (!string.IsNullOrEmpty(sf)) psi.EnvironmentVariables["AUTOIME_SETTINGS_FILE"] = sf;
            if (!string.IsNullOrEmpty(ee)) psi.EnvironmentVariables["AUTOIME_ENGINE_EXE"] = ee;
            if (!string.IsNullOrEmpty(rd)) psi.EnvironmentVariables["AUTOIME_RIME_DLL"] = rd;
            if (!string.IsNullOrEmpty(sd)) psi.EnvironmentVariables["AUTOIME_RIME_SHARED_DATA_DIR"] = sd;
        }

        public bool Connect(out string err) {
            err = "";
            int findDeadline = Environment.TickCount + (ownNp ? 7000 : 12000);
            while (Environment.TickCount < findDeadline && Hwnd == IntPtr.Zero) {
                EnumWindows(delegate(IntPtr h, IntPtr l) {
                    if (!IsWindowVisible(h) || Hwnd != IntPtr.Zero) return true;
                    uint wp;
                    GetWindowThreadProcessId(h, out wp);
                    if (wp != Pid) return true;
                    string c = WClass(h);
                    if (c == "Notepad" || WTitle(h).Length > 0) Hwnd = h;
                    return true;
                }, IntPtr.Zero);
                if (Hwnd == IntPtr.Zero && ownNp && beforeWins != null) {
                    EnumWindows(delegate(IntPtr h, IntPtr l) {
                        if (!IsWindowVisible(h) || Hwnd != IntPtr.Zero || beforeWins.Contains(h)) return true;
                        if (WClass(h) == "Notepad") { uint wp; GetWindowThreadProcessId(h, out wp); Pid = wp; Hwnd = h; }
                        return true;
                    }, IntPtr.Zero);
                }
                if (Hwnd == IntPtr.Zero) Pump(50);
            }
            Mark("np window found hwnd=" + Hwnd);
            if (Hwnd == IntPtr.Zero) { err = "notepad window not found for pid=" + Pid; return false; }
            MainTid = GetWindowThreadProcessId(Hwnd, out Pid);
            ShowWindow(Hwnd, 9);
            FocusWin(Hwnd);
            if (hookLib == IntPtr.Zero) {
                string hookDll = Environment.GetEnvironmentVariable("QL_TSFT_HOOK_DLL");
                if (string.IsNullOrEmpty(hookDll) || !File.Exists(hookDll)) { err = "QL_TSFT_HOOK_DLL missing: " + hookDll; return false; }
                hookLib = LoadLibraryW(hookDll);
                int loadErr = hookLib == IntPtr.Zero ? Marshal.GetLastWin32Error() : 0;
                hookFn = hookLib != IntPtr.Zero ? GetProcAddress(hookLib, "QlCallWndProc") : IntPtr.Zero;
                int gpErr = hookFn == IntPtr.Zero ? Marshal.GetLastWin32Error() : 0;
                if (hookFn == IntPtr.Zero) { err = "hook load/export failed lib=" + hookLib + " loadErr=" + loadErr + " gpErr=" + gpErr + " path=" + hookDll; return false; }
            }

            ActivateTipIfNeeded();
            if (!BindUiA()) { err = "UIA TextPattern not found hwnd=" + Hwnd + " cls=" + (Hwnd != IntPtr.Zero ? WClass(Hwnd) : "") + " title=" + (Hwnd != IntPtr.Zero ? WTitle(Hwnd) : "") + " pid=" + Pid; return false; }
            FocusHost();
            if (!EnsureTipThread()) { err = "TIP thread with AutoInput not found"; return false; }
            return true;
        }

        void ActivateTipIfNeeded() {
            try {
                var mgr = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
                var cls = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
                var prof = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
                mgr.ActivateProfile(1, 0x0804, ref cls, ref prof, IntPtr.Zero, 0x10000004);
            } catch { }
            Pump(60);
        }

        bool BindUiA() {
            for (int i = 0; i < 15; i++) {
                List<IntPtr> cands = new List<IntPtr>();
                EnumWindows(delegate(IntPtr h, IntPtr l) {
                    uint wp; GetWindowThreadProcessId(h, out wp);
                    if (IsWindowVisible(h) && WClass(h) == "Notepad") {
                        if (wp == Pid || ownTmpFile != null && WTitle(h).Contains(Path.GetFileName(ownTmpFile))) cands.Add(h);
                    }
                    return true;
                }, IntPtr.Zero);
                if (Hwnd != IntPtr.Zero && IsWindow(Hwnd) && !cands.Contains(Hwnd)) cands.Insert(0, Hwnd);
                foreach (var cand in cands) {
                    try {
                        var root = AutomationElement.FromHandle(cand);
                        var cond = new OrCondition(new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Document),
                                                   new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Edit));
                        foreach (AutomationElement el in root.FindAll(TreeScope.Descendants, cond)) {
                            object p;
                            if (el.TryGetCurrentPattern(TextPattern.Pattern, out p) && p != null) {
                                Hwnd = cand;
                                MainTid = GetWindowThreadProcessId(Hwnd, out Pid);
                                docEl = el;
                                tp = (TextPattern)p;
                                object v;
                                el.TryGetCurrentPattern(ValuePattern.Pattern, out v);
                                vp = v as ValuePattern;
                                return true;
                            }
                        }
                    } catch { }
                }
                if (cands.Count > 0) { Hwnd = cands[0]; ShowWindow(Hwnd, 9); FocusWin(Hwnd); }
                Pump(120);
            }
            return false;
        }

        void SetBodyViaUia(string text) {
            for (int i = 0; i < 6; i++) {
                try {
                    if (vp != null) { vp.SetValue(text); Pump(40); return; }
                } catch { }
                Pump(80);
            }
        }

        public string PutBody(string text) {
            for (int i = 0; i < 2; i++) {
                SetBodyViaUia(text);
                string sr = SelectText(text);
                if (sr == ("sel=" + text.Length.ToString())) return "OK";
                Pump(40);
            }
            return "SEL_FAIL:" + Body().Replace("\r", " ").Replace("\n", " ");
        }

        public string Body() {
            try { return tp != null ? tp.DocumentRange.GetText(-1).TrimEnd('\r', '\n') : ""; } catch { return ""; }
        }

        public string SelectText(string sel) {
            try {
                if (tp == null) return "NO_TP";
                if (sel.Length == 0) {
                    var r0 = tp.DocumentRange;
                    r0.MoveEndpointByRange(TextPatternRangeEndpoint.Start, tp.DocumentRange, TextPatternRangeEndpoint.End);
                    r0.MoveEndpointByRange(TextPatternRangeEndpoint.End, tp.DocumentRange, TextPatternRangeEndpoint.End);
                    r0.Select();
                } else {
                    var f = tp.DocumentRange.FindText(sel, false, false);
                    if (f == null) return "NOT_FOUND";
                    f.Select();
                }
                int n = 0;
                foreach (var r in tp.GetSelection()) n += r.GetText(-1).Length;
                return "sel=" + n.ToString();
            } catch (Exception ex) { return "selErr=" + ex.GetType().Name; }
        }

        public string CollapseCaret() {
            return SelectText("");
        }

        public void FocusHost() {
            FocusWin(Hwnd);
            try { if (docEl != null) docEl.SetFocus(); } catch { }
        }

        string HookOutPath { get { return HookOut; } }

        string[] ReadHookLines() {
            try { return File.Exists(HookOut) ? File.ReadAllLines(HookOut) : new string[0]; } catch { return new string[0]; }
        }

        bool SendOnThread(uint tid, IntPtr targetWnd, uint mode, out string line) {
            line = "";
            IntPtr hk = SetWindowsHookExW(4, hookFn, hookLib, tid);
            if (hk == IntPtr.Zero) { line = "hook_install_failed"; return false; }
            int beforeN = ReadHookLines().Length;
            try {
                SendMessageTimeout(targetWnd, 0x8000 + 0x517u, new IntPtr((long)mode), IntPtr.Zero, 2, 250, IntPtr.Zero);
            } finally {
                UnhookWindowsHookEx(hk);
            }
            string[] lns = ReadHookLines();
            if (lns.Length > beforeN) { line = lns[lns.Length - 1]; return true; }
            return false;
        }

        bool EnsureTipThread() {
            for (int attempt = 0; attempt < 6 && TipTid == 0; attempt++) {
                var byTid = new Dictionary<uint, IntPtr>();
                EnumWindows(delegate(IntPtr h, IntPtr l) {
                    uint wp; uint t = GetWindowThreadProcessId(h, out wp);
                    if (wp == Pid && !byTid.ContainsKey(t)) byTid[t] = h;
                    return true;
                }, IntPtr.Zero);
                string fallbackTidLine = "";
                foreach (var kv in byTid) {
                    string line;
                    SendOnThread(kv.Key, kv.Value, 99, out line);
                    if (line.Length == 0) continue;
                    if (line.Contains("clsid1=02e1e367") && line.Contains("picFromFocus=1")) {
                        TipTid = kv.Key; TipHwnd = kv.Value; break;
                    }
                    if (fallbackTidLine.Length == 0 && line.Contains("clsid1=") && !line.Contains("clsid1=00000000") && line.Contains("picFromFocus=1")) {
                        fallbackTidLine = line;
                        TipTid = kv.Key; TipHwnd = kv.Value;
                    }
                }
                if (TipTid != 0) break;
                ActivateTipIfNeeded();
                FocusHost();
                Pump(100);
            }
            return TipTid != 0;
        }

        void HoldForegroundBegin(out uint cur, out bool a1, out uint ft, out bool a2) {
            cur = GetCurrentThreadId();
            uint fp; IntPtr fg = GetForegroundWindow();
            ft = fg != IntPtr.Zero ? GetWindowThreadProcessId(fg, out fp) : 0;
            a1 = ft != 0 && ft != cur && AttachThreadInput(cur, ft, true);
            uint tpPid;
            uint tt = GetWindowThreadProcessId(Hwnd, out tpPid);
            a2 = tt != 0 && tt != cur && AttachThreadInput(cur, tt, true);
            ShowWindow(Hwnd, 9); BringWindowToTop(Hwnd); SetForegroundWindow(Hwnd);
            try { if (docEl != null) docEl.SetFocus(); } catch { }
        }

        void HoldForegroundEnd(uint cur, bool a1, uint ft, bool a2) {
            if (a2) {
                uint tpPid;
                uint tt = GetWindowThreadProcessId(Hwnd, out tpPid);
                if (tt != 0) AttachThreadInput(cur, tt, false);
            }
            if (a1) AttachThreadInput(cur, ft, false);
        }

        IntPtr FindLiveWindowOnTid(uint tid) {
            IntPtr best = IntPtr.Zero, any = IntPtr.Zero;
            EnumWindows(delegate(IntPtr h, IntPtr l) {
                uint wp; uint t = GetWindowThreadProcessId(h, out wp);
                if (t == tid) {
                    if (any == IntPtr.Zero) any = h;
                    if (IsWindowVisible(h) && best == IntPtr.Zero) best = h;
                }
                return true;
            }, IntPtr.Zero);
            return best != IntPtr.Zero ? best : any;
        }

        public bool TriggerLookup(out string detail) {
            string lastLine = "", method = "tsf_keydown";
            bool dispatched = false;
            for (int round = 0; round < 4; round++) {
                if (TipTid == 0 && !EnsureTipThread()) { detail = "tip thread not found"; continue; }
                IntPtr liveWnd = FindLiveWindowOnTid(TipTid);
                if (liveWnd == IntPtr.Zero) { TipTid = 0; continue; }
                uint cur = GetCurrentThreadId();
                uint fp; IntPtr fg = GetForegroundWindow();
                uint ft; bool a1, a2;
                ft = fg != IntPtr.Zero ? GetWindowThreadProcessId(fg, out fp) : 0;
                a1 = ft != 0 && ft != cur && AttachThreadInput(cur, ft, true);
                a2 = MainTid != 0 && MainTid != cur && AttachThreadInput(cur, MainTid, true);
                SetForegroundWindow(Hwnd); BringWindowToTop(Hwnd);
                IntPtr wf = GetFocus();
                if (wf == IntPtr.Zero || GetWindowThreadProcessId(wf, out fp) != Pid) {
                    try { if (docEl != null) docEl.SetFocus(); } catch { }
                }

                IntPtr hk = SetWindowsHookExW(4, hookFn, hookLib, TipTid);
                int oldN = ReadHookLines().Length;
                if (hk != IntPtr.Zero) {
                    try {
                        uint mode = (round % 2 == 0) ? 1u : 0u;
                        SendMessageTimeout(liveWnd, 0x8000 + 0x517u, new IntPtr((long)mode), IntPtr.Zero, 2, 450, IntPtr.Zero);
                    } finally {
                        UnhookWindowsHookEx(hk);
                    }
                }
                if (a2) AttachThreadInput(cur, MainTid, false);
                if (a1) AttachThreadInput(cur, ft, false);

                string[] lns = ReadHookLines();
                if (lns.Length > oldN) {
                    lastLine = lns[lns.Length - 1];
                    dispatched = lastLine.Contains("eaten=1") && lastLine.Contains("hr=0x00000000");
                    method = round % 2 == 0 ? "tsf_keydown" : "tsf_sim_preserved_key";
                    if (dispatched) break;
                }
            }
            detail = "method=" + method + " hook=" + lastLine;
            LastTriggerInfo = detail;
            return dispatched;
        }

        public int BurstLookup(int count) {
            if (TipTid == 0) EnsureTipThread();
            uint cur = GetCurrentThreadId();
            uint fp; IntPtr fg = GetForegroundWindow();
            uint ft = fg != IntPtr.Zero ? GetWindowThreadProcessId(fg, out fp) : 0;
            bool a1 = ft != 0 && ft != cur && AttachThreadInput(cur, ft, true);
            bool a2 = MainTid != 0 && MainTid != cur && AttachThreadInput(cur, MainTid, true);
            SetForegroundWindow(Hwnd); BringWindowToTop(Hwnd);
            try { if (docEl != null) docEl.SetFocus(); } catch { }

            int fired = 0, linesWritten = 0, misses = 0;
            long t0 = System.Diagnostics.Stopwatch.GetTimestamp();
            for (int i = 0; i < count; i++) {
                IntPtr wnd = FindLiveWindowOnTid(TipTid);
                if (wnd == IntPtr.Zero) { misses++; continue; }
                IntPtr hk = SetWindowsHookExW(4, hookFn, hookLib, TipTid);
                int oldN = ReadHookLines().Length;
                if (hk != IntPtr.Zero) {
                    try { SendMessageTimeout(wnd, 0x8000 + 0x517u, new IntPtr(0), IntPtr.Zero, 2, 120, IntPtr.Zero); }
                    finally { UnhookWindowsHookEx(hk); }
                } else { misses++; continue; }
                string[] lns = ReadHookLines();
                if (lns.Length > oldN) {
                    linesWritten++;
                    if (lns[lns.Length - 1].Contains("eaten=1")) fired++;
                } else { misses++; }
                Thread.Sleep(4);
            }
            long spanMs = (System.Diagnostics.Stopwatch.GetTimestamp() - t0) * 1000 / System.Diagnostics.Stopwatch.Frequency;
            LastTriggerInfo = "burst_span_ms=" + spanMs + " lines_written=" + linesWritten + " misses=" + misses;
            if (a2) AttachThreadInput(cur, MainTid, false);
            if (a1) AttachThreadInput(cur, ft, false);
            return fired;
        }

        public void Dispose() {
            bool leaveOpen = Environment.GetEnvironmentVariable("QL_LEAVE_NP_OPEN") == "1";
            if (ownNp && Pid != 0 && !leaveOpen) {
                try { PostMessage(Hwnd, 0x0010, IntPtr.Zero, IntPtr.Zero); Thread.Sleep(200); } catch { }
                try { var p = Process.GetProcessById((int)Pid); if (p != null && !p.HasExited) p.Kill(); } catch { }
                try { if (ownTmpFile != null) File.Delete(ownTmpFile); } catch { }
            }
            if (ownHookOut) { try { File.Delete(HookOut); } catch { } }
            if (hookLib != IntPtr.Zero) { FreeLibrary(hookLib); hookLib = IntPtr.Zero; }
        }
    }

    static string ResourceVer(string key) {
        try {
            var rv = InstDoc["resource_versions"] as Dictionary<string, object>;
            if (rv != null && rv.ContainsKey(key)) return Convert.ToString(rv[key]);
        } catch { }
        return key == "en-zh" ? "2026.11.02-39cfb96" : "18.0.0+";
    }

    delegate void PutBodyDel(string t);
    delegate void SelectTextDel(string s);
    delegate string ReadBodyDel();
    delegate bool TriggerLookupDel(string label, out string detail);
    delegate int BurstDel(int count);

    static Dictionary<string, object> WaitPanelOk(string broker, string install, string query, long minIntent, string expectedSource, int timeoutMs) {
        Dictionary<string, object> st = null;
        int deadline = Environment.TickCount + timeoutMs;
        while (Environment.TickCount < deadline) {
            st = PanelState(broker, install);
            if (st != null && SafeBool(st, "running") && SafeStr(st, "lookup_state") == "ok" && SafeStr(st, "shown_query") == query
                && SafeLong(st, "intent_seq") > minIntent && SafeLong(st, "item_count") > 0
                && SafeLong(st, "hwnd") != 0 && IsWindow(new IntPtr(SafeLong(st, "hwnd")))) {
                if (expectedSource == null || SafeStr(st, "source") == expectedSource) return st;
            }
            Pump(35);
        }
        return st;
    }

    static void RunHostA(uint hostPid, string broker, string install, string stageDir, string profileDir,
                         IntPtr hostRootHwnd, PutBodyDel putBody, SelectTextDel selectText, ReadBodyDel readBody,
                         TriggerLookupDel trigger, BurstDel burst) {
        long baseI = PanelLong(broker, install, "intent_seq");
        var hBefore = SnapshotHashes(profileDir);
        int comp0 = LogCountForPid(hostPid, "StartComposition");
        int l0 = LogCountForPid(hostPid, "lookup_handoff status=launched");

        // 1. Minimal selection "bank" inside longer body -> minimal text to shared panel, body unchanged
        string body1 = "xx bank yy";
        putBody(body1);
        selectText("bank");
        string info1 = "";
        trigger("bank", out info1);
        var st1 = WaitPanelOk(broker, install, "bank", baseI, null, 3200);
        var items1 = ItemsOf(st1);
        string head = items1.Count > 0 ? SafeStr(items1[0], "head") : "";
        string gloss = items1.Count > 0 ? SafeStr(items1[0], "gloss") : "";
        string cite = items1.Count > 0 ? SafeStr(items1[0], "cite") : "";
        string enVer = ResourceVer("en-zh");
        Check(st1 != null && SafeStr(st1, "lookup_state") == "ok" && head == "bank" && gloss.Length > 0 && cite.Contains(enVer),
              "TSF Ctrl+Shift+L on selected bank renders gloss and versioned citation",
              "head=" + head + " cite=" + cite + " state=" + (st1 != null ? SafeStr(st1, "lookup_state") : "null") + " trig=" + info1);
        int l1 = LogCountForPid(hostPid, "lookup_handoff status=launched");
        Check(l1 > l0, "TSF logged launched handoff from this host PID", l0.ToString() + " -> " + l1.ToString());
        IntPtr panelHwnd1 = st1 != null ? new IntPtr(SafeLong(st1, "hwnd")) : IntPtr.Zero;
        Check(panelHwnd1 != IntPtr.Zero && IsWindow(panelHwnd1), "shared panel native window valid", panelHwnd1.ToInt64());
        long originHwndVal = st1 != null ? SafeLong(st1, "origin_hwnd") : 0;
        long expectedOrigin = hostRootHwnd != IntPtr.Zero ? GetAncestor(hostRootHwnd, 2).ToInt64() : 0;
        Check(originHwndVal != 0 && (originHwndVal == hostRootHwnd.ToInt64() || originHwndVal == expectedOrigin || GetAncestor(new IntPtr(originHwndVal), 2).ToInt64() == expectedOrigin),
              "panel origin_hwnd recorded as invoking host window", "origin=" + originHwndVal + " host=" + hostRootHwnd.ToInt64());
        Check(readBody() == body1, "host body unchanged after lookup 1", readBody().Replace("\r", " "));
        Mark("A step1 done");
        long svcPid1 = st1 != null ? SafeLong(st1, "last_service_pid") : 0;

        // 2. Chinese classical selection -> zh-reference source, same shared service PID
        string body2 = "古文 学而时习之 注";
        putBody(body2);
        selectText("学而时习之");
        string info2 = "";
        trigger("zh", out info2);
        long iBefore2 = st1 != null ? SafeLong(st1, "intent_seq") : baseI;
        var st2 = WaitPanelOk(broker, install, "学而时习之", iBefore2, "zh-reference", 3200);
        var items2 = ItemsOf(st2);
        string head2 = items2.Count > 0 ? SafeStr(items2[0], "head") : "";
        string cite2 = items2.Count > 0 ? SafeStr(items2[0], "cite") : "";
        Check(st2 != null && SafeStr(st2, "lookup_state") == "ok" && head2 == "学而时习之" && cite2.Contains(ResourceVer("zh-reference")) && SafeStr(st2, "source") == "zh-reference",
              "TSF Chinese selection queries zh-reference with versioned gloss", "head=" + head2 + " src=" + (st2 != null ? SafeStr(st2, "source") : "null") + " cite=" + cite2 + " trig=" + info2);
        Check(svcPid1 != 0 && st2 != null && SafeLong(st2, "last_service_pid") == svcPid1, "both lookups share one service process PID", svcPid1);
        Check(readBody() == body2, "Chinese body text unchanged by lookup", readBody());
        Mark("A step2 done");

        // 3. Rapid burst/repeat chords -> at most one handoff and one panel intent
        putBody(body1);
        selectText("bank");
        int lBeforeBurst = LogCountForPid(hostPid, "lookup_handoff status=launched");
        long iBeforeBurst = PanelLong(broker, install, "intent_seq");
        int countArgUsed = 4;
        int debBefore = LogCountForPid(hostPid, "lookup_handoff status=debounced");
        int fired = burst(countArgUsed);
        Pump(450);
        int lAfterBurst = LogCountForPid(hostPid, "lookup_handoff status=launched");
        int debDelta = LogCountForPid(hostPid, "lookup_handoff status=debounced") - debBefore;
        long iAfterBurst = PanelLong(broker, install, "intent_seq");
        Check(fired == countArgUsed && (lAfterBurst - lBeforeBurst) <= 1 && (iAfterBurst - iBeforeBurst) <= 1 && debDelta >= countArgUsed - 1,
              "rapid burst chords all delivered to TSF within debounce window and at most one handoff and one intent",
              "fired=" + fired + " launched_delta=" + (lAfterBurst - lBeforeBurst) + " intent_delta=" + (iAfterBurst - iBeforeBurst) + " debounced_delta=" + debDelta + " " + LastTriggerInfo);

        Mark("A step3 burst done");
        // 4. Empty collapsed selection -> zero launch and zero panel view update
        selectText("");
        int lBeforeEmpty = LogCountForPid(hostPid, "lookup_handoff status=launched");
        int rejBefore = LogCountForPid(hostPid, "lookup_handoff status=local_reject");
        long vBeforeEmpty = PanelLong(broker, install, "view_seq");
        string info4 = "";
        trigger("empty", out info4);
        Pump(120);
        int lAfterEmpty = LogCountForPid(hostPid, "lookup_handoff status=launched");
        int rejAfter = LogCountForPid(hostPid, "lookup_handoff status=local_reject");
        long vAfterEmpty = PanelLong(broker, install, "view_seq");
        Check(lAfterEmpty == lBeforeEmpty && vBeforeEmpty == vAfterEmpty && rejAfter > rejBefore,
              "empty selection rejected locally with zero handoff and zero view update",
              "launched_delta=" + (lAfterEmpty - lBeforeEmpty) + " view_delta=" + (vAfterEmpty - vBeforeEmpty) + " local_reject_delta=" + (rejAfter - rejBefore) + " trig=" + info4);

        int comp1 = LogCountForPid(hostPid, "StartComposition");
        Check(comp1 == comp0, "lookup chords never started preedit composition", comp0 + " -> " + comp1);
        var hAfter = SnapshotHashes(profileDir);
        string diff;
        Check(HashesEqual(hBefore, hAfter, out diff), "Rime user data/learning unchanged across lookups", diff);
    }

    static IntPtr formHwndRoot(IntPtr h) { return h == IntPtr.Zero ? IntPtr.Zero : GetAncestor(h, 2); }

    static int WfFastBurst(IntPtr formHwnd, IntPtr boxHwnd, int count, out long spanMs) {
        spanMs = 0;
        string eerr;
        if (!EnsureWfTsf(out eerr)) return 0;
        FocusEdit(formHwnd, boxHwnd);
        IntPtr pic = WfFocusedContext();
        if (pic == IntPtr.Zero) return 0;
        IntPtr vtK = Marshal.ReadIntPtr(WfKsm);
        var sp = (KsmSimFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vtK, 16 * IntPtr.Size), typeof(KsmSimFn));
        ComAlive.Add(sp);
        int fired = 0;
        long t0 = System.Diagnostics.Stopwatch.GetTimestamp();
        Guid kid = LookupKeyId;
        for (int i = 0; i < count; i++) {
            int e = 0;
            int hr = sp(WfKsm, pic, ref kid, out e);
            if (hr == 0 && e != 0) fired++;
            Thread.Sleep(6);
        }
        Marshal.Release(pic);
        long dt = System.Diagnostics.Stopwatch.GetTimestamp() - t0;
        spanMs = dt * 1000 / System.Diagnostics.Stopwatch.Frequency;
        return fired;
    }

    static void RunHostB(uint hostPid, string broker, string install, string profileDir, IntPtr originHwnd, int mcpPort,
                         PutBodyDel putBody, SelectTextDel selectText, ReadBodyDel readBody, TriggerLookupDel trigger,
                         Action extraPasswordTest) {
        int comp0 = LogCountForPid(hostPid, "StartComposition");
        var hBefore = SnapshotHashes(profileDir);
        long baseI = PanelLong(broker, install, "intent_seq");

        string info0 = "";
        trigger("bank_initial", out info0);
        var stb = WaitPanelOk(broker, install, "bank", -1, null, 3500);
        long svcPidB0 = stb != null ? SafeLong(stb, "last_service_pid") : 0;
        IntPtr panelHwnd = stb != null ? new IntPtr(SafeLong(stb, "hwnd")) : IntPtr.Zero;
        Mark("B after initial lookup");
        Check(stb != null && SafeStr(stb, "lookup_state") == "ok" && SafeStr(stb, "shown_query") == "bank" && IsWindow(panelHwnd),
              "B initial TSF lookup shows bank on shared panel", "state=" + (stb != null ? SafeStr(stb, "lookup_state") : "null") + " trig=" + info0);

        if (extraPasswordTest != null) extraPasswordTest();
        Mark("B after password test");

        var hAfter = SnapshotHashes(profileDir);
        string diffB;
        Check(HashesEqual(hBefore, hAfter, out diffB), "Rime user dictionary/learning files unchanged in B", diffB);
        int comp1 = LogCountForPid(hostPid, "StartComposition");
        Check(comp1 == comp0, "B chords never started IME preedit composition", comp0 + " -> " + comp1);

        // Escape close on panel via real widget MCP keyboard handler + focus return to origin host
        string lfPath = LastFocusFilePath(install);
        DateTime lfBeforeWrite = LastFocusWriteUtc(lfPath);
        long intentBeforeEsc = stb != null ? SafeLong(stb, "intent_seq") : 0;
        Check(IsWindow(panelHwnd), "panel window valid before Escape close in B", panelHwnd.ToInt64());
        FocusTarget(panelHwnd);
        Pump(80);
        string mcpRes = McpEscape(mcpPort);
        Mark("B after McpEscape call");
        int closeDeadline = Environment.TickCount + 3000;
        Dictionary<string, object> lf = null;
        bool closedOk = false;
        while (Environment.TickCount < closeDeadline) {
            DateTime wt = LastFocusWriteUtc(lfPath);
            if (wt > lfBeforeWrite) {
                lf = ReadLastFocus(install);
                if (lf != null && SafeLong(lf, "close_seq") >= 1 && !IsWindowVisible(panelHwnd)) { closedOk = true; break; }
            }
            Pump(30);
        }
        if (lf == null) lf = ReadLastFocus(install);
        bool focusReturnedFlag = SafeBool(lf, "focus_returned");
        IntPtr fgAfter = GetForegroundWindow();
        bool fgRootMatch = GetAncestor(fgAfter, 2) == GetAncestor(originHwnd, 2) || fgAfter == originHwnd;
        Check(closedOk && (focusReturnedFlag || fgRootMatch),
              "Escape closes panel and returns focus to original host window",
              "closed=" + closedOk + " is_window=" + IsWindow(panelHwnd) + " focus_returned=" + focusReturnedFlag + " fgMatch=" + fgRootMatch + " lf_close_seq=" + SafeLong(lf, "close_seq") + " mcp=" + mcpRes);
        Check(!string.IsNullOrEmpty(readBody()), "body non-empty after Escape close", readBody());

        Mark("B before reopen");
        // Reopen via TSF shortcut on same service process
        putBody("bank");
        selectText("bank");
        string info3 = "";
        Mark("B reopen trigger begin fgOk=" + (GetForegroundWindow() == formHwndRoot(originHwnd)));
        trigger("reopen", out info3);
        Mark("B reopen trigger end");
        var st3 = WaitPanelOk(broker, install, "bank", -1, null, 3500);
        Mark("B reopen wait end");
        Check(st3 != null && SafeStr(st3, "lookup_state") == "ok" && SafeStr(st3, "shown_query") == "bank"
              && SafeLong(st3, "last_service_pid") == svcPidB0 && svcPidB0 != 0 && SafeLong(st3, "item_count") > 0,
              "TSF lookup reopens shared panel on same service after Escape close", "state=" + (st3 != null ? SafeStr(st3, "lookup_state") : "null") + " trig=" + info3);
    }

    static int MainWinForms(string mode, string broker, string install, string stageDir, string profileDir) {
        Form form = new Form { Width = 760, Height = 360, Text = "QLProbeWinFormsHost", StartPosition = FormStartPosition.CenterScreen, TopMost = true };
        TextBox box = new TextBox { Multiline = true, AcceptsReturn = true, AcceptsTab = true, Dock = DockStyle.Fill };
        form.Controls.Add(box);
        form.Show();
        form.Activate();
        box.Focus();
        Pump(60);
        IntPtr formHwnd = form.Handle, boxHwnd = box.Handle;
        IntPtr pwHwnd = IntPtr.Zero;
        try {
            var mgr = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
            var cls = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
            var prof = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
            int hr = mgr.ActivateProfile(1, 0x0804, ref cls, ref prof, IntPtr.Zero, 0x10000004);
            FocusEdit(formHwnd, boxHwnd);
            string tsfErr;
            EnsureWfTsf(out tsfErr);
            Pump(80);
            FocusEdit(formHwnd, boxHwnd);
            bool loaded = StagedDllLoaded(GetCurrentProcessId(), stageDir);
            Check(loaded, "staged TSF DLL loaded in WinForms host PID before chord", "hrAct=" + hr + " pid=" + GetCurrentProcessId() + " loaded=" + loaded);

            PutBodyDel putW = delegate(string t) { FocusEdit(formHwnd, boxHwnd); box.Text = t; box.SelectionStart = 0; box.SelectionLength = t.Length; FocusEdit(formHwnd, boxHwnd); };
            SelectTextDel selW = delegate(string s) {
                int len = s.Length;
                int idx = len > 0 ? (box.Text ?? "").IndexOf(s, StringComparison.Ordinal) : -1;
                if (idx < 0) idx = 0;
                box.SelectionStart = idx;
                box.SelectionLength = len;
                Application.DoEvents();
            };
            ReadBodyDel readW = delegate() { return box.Text ?? ""; };
            TriggerLookupDel trigW = delegate(string label, out string detail) { return WfKeyDownChord(formHwnd, boxHwnd, out detail); };

            if (mode == "winforms-b") {
                putW("bank"); selW("bank");
                Action pwTest = delegate() {
                    pwHwnd = CreateWindowExW(0, "EDIT", "", 0x50000020u, 10, 10, 320, 30, formHwnd, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
                    try {
                        string pwSecret = "QLPW" + Guid.NewGuid().ToString("N");
                        SetWindowText(pwHwnd, pwSecret);
                        uint cur = GetCurrentThreadId();
                        uint wp; uint wt = GetWindowThreadProcessId(pwHwnd, out wp);
                        bool att = wt != 0 && wt != cur && AttachThreadInput(cur, wt, true);
                        SetFocus(pwHwnd);
                        Pump(40);
                        bool fok = GetFocus() == pwHwnd && GetForegroundWindow() == formHwnd;
                        SendMessage(pwHwnd, 0xB1, IntPtr.Zero, new IntPtr(-1));
                        uint selfPid = GetCurrentProcessId();
                        int lp0 = LogCountForPid(selfPid, "lookup_handoff status=launched");
                        int rc0 = LogCountForPid(selfPid, "lookup_handoff status=restricted_or_comp");
                        long vp0 = PanelLong(broker, install, "view_seq");
                            string detail = "";
                        bool dispatched = WfKeyDownChord(formHwnd, pwHwnd, out detail);
                        Pump(420);
                        int lp1 = LogCountForPid(selfPid, "lookup_handoff status=launched");
                        int rc1 = LogCountForPid(selfPid, "lookup_handoff status=restricted_or_comp");
                        long vp1 = PanelLong(broker, install, "view_seq");
                        if (att) AttachThreadInput(cur, wt, false);
                        bool pwIntact = WTitle(pwHwnd) == pwSecret;
                        bool inSvcLog = ReadServiceLog(install).Contains(pwSecret);
                        bool inHostLog = LogTailContains(pwSecret);
                        bool focusInDispatch = detail.Contains("fgFocusBefore=1");
                        Check(focusInDispatch && lp1 == lp0 && vp0 == vp1 && pwIntact,
                              "ES_PASSWORD focused field refuses lookup with zero handoff/view change",
                              "focusInDispatch=" + focusInDispatch + " lp " + lp0 + "->" + lp1 + " view " + vp0 + "->" + vp1 + " tsf_sensitive_gate_logs " + rc0 + "->" + rc1 + " pw_intact=" + pwIntact + " " + detail);
                        Check(!inSvcLog && !inHostLog, "password text never appears in service or IME host log", "in_svc=" + inSvcLog + " in_ime=" + inHostLog);
                    } finally {
                        if (pwHwnd != IntPtr.Zero) { DestroyWindow(pwHwnd); pwHwnd = IntPtr.Zero; }
                        FocusEdit(formHwnd, boxHwnd);
                    }
                };
                // RunHostB does initial bank trigger itself; pass no-op pre-trigger body set via putW
                RunHostB(GetCurrentProcessId(), broker, install, profileDir, formHwnd, (int)ToLong(InstDoc["panel_mcp_port"]),
                         putW, selW, readW, trigW, pwTest);
            } else {
                RunHostA(GetCurrentProcessId(), broker, install, stageDir, profileDir, formHwnd, putW, selW, readW, trigW,
                         delegate(int count) {
                             long span;
                             int okC = WfFastBurst(formHwnd, boxHwnd, count, out span);
                             LastTriggerInfo = "burst_span_ms=" + span;
                             return okC;
                         });
            }
        } catch (Exception ex) {
            Check(false, "WinForms probe unhandled exception", ex.GetType().FullName + " 0x" + ex.HResult.ToString("X8") + " " + ex.Message);
        } finally {
            Mark("wf finally close begin");
            try { RunBrokerClose(broker, install); } catch { }
            try { form.Close(); } catch { }
            form.Dispose();
            Mark("wf finally close end");
        }
        return Failures == 0 ? 0 : 1;
    }

    static int MainNotepad(string mode, string broker, string install, string stageDir, string profileDir) {
        using (var np = new NpClient(broker, install, stageDir)) {
            try {
                string err;
                bool conn = np.Connect(out err);
                Check(conn, "Notepad session connected (UIA document + TIP thread)", err + " pid=" + np.Pid + " tipTid=" + np.TipTid);
                if (!conn) return 1;
                bool dllLoaded = StagedDllLoaded(np.Pid, stageDir);
                Check(dllLoaded, "staged TSF DLL loaded in Notepad host PID before lookup", np.Pid);

                PutBodyDel putN = delegate(string t) { np.PutBody(t); np.FocusHost(); };
                SelectTextDel selN = delegate(string s) { np.SelectText(s); };
                ReadBodyDel readN = delegate() { return np.Body(); };
                TriggerLookupDel trigN = delegate(string label, out string detail) { return np.TriggerLookup(out detail); };

                if (mode == "notepad-b") {
                    // Ensure clean body before B initial trigger
                    np.PutBody("bank");
                    np.SelectText("bank");
                    np.FocusHost();
                    RunHostB(np.Pid, broker, install, profileDir, np.Hwnd, (int)ToLong(InstDoc["panel_mcp_port"]),
                             putN, selN, readN, trigN, null);
                } else {
                    RunHostA(np.Pid, broker, install, stageDir, profileDir, np.Hwnd, putN, selN, readN, trigN,
                             delegate(int count) { return np.BurstLookup(count); });
                }
            } catch (Exception ex) {
                Check(false, "Notepad probe unhandled exception", ex.GetType().FullName + " 0x" + ex.HResult.ToString("X8") + " " + ex.Message);
            } finally {
                RunBrokerClose(broker, install);
            }
        }
        return Failures == 0 ? 0 : 1;
    }

    static List<Dictionary<string, object>> JointSnaps = new List<Dictionary<string, object>>();
    static bool JointEscapeOk = false;
    static bool JointEscapeClosed = false;

    static int RunJointMode(string mode, string broker, string install, string stageDir, string profileDir) {
        using (var np = new NpClient(broker, install, stageDir)) {
            try {
                string err;
                if (!np.Connect(out err)) { Check(false, "joint Notepad connect", err); return 1; }
                bool dllLoaded = StagedDllLoaded(np.Pid, stageDir);
                Check(dllLoaded, "joint Notepad loaded staged autoime_ime.dll", np.Pid);

                if (mode == "joint-concurrent-fire") {
                    string syncDir = Environment.GetEnvironmentVariable("QL_JOINT_SYNC_DIR") ?? Path.GetTempPath();
                    Directory.CreateDirectory(syncDir);
                    string readyF = Path.Combine(syncDir, "np-ready.flag");
                    string goF = Path.Combine(syncDir, "np-fire.go");
                    try { if (File.Exists(readyF)) File.Delete(readyF); } catch { }
                    try { if (File.Exists(goF)) File.Delete(goF); } catch { }
                    string pr = np.PutBody("bank");
                    np.SelectText("bank");
                    np.FocusHost();
                    File.WriteAllText(readyF, "ready " + np.Pid.ToString(), new UTF8Encoding(false));
                    int goDeadline = Environment.TickCount + 5000;
                    while (!File.Exists(goF) && Environment.TickCount < goDeadline) { Application.DoEvents(); Thread.Sleep(3); }
                    string fireDetail = "";
                    bool fired = np.TriggerLookup(out fireDetail);
                    Environment.SetEnvironmentVariable("QL_LEAVE_NP_OPEN", "1");
                    File.WriteAllText(Path.Combine(syncDir, "np-fired.flag"), "pid=" + np.Pid.ToString() + " " + fireDetail, new UTF8Encoding(false));
                    Check(pr == "OK" && fired, "joint concurrent Notepad TSF trigger fired on barrier release", "bodySet=" + pr + " trig=" + fireDetail);
                    return Failures == 0 ? 0 : 1;
                }

                if (mode == "joint-preselect") {
                    string r = np.PutBody("bank");
                    np.SelectText("bank");
                    np.FocusHost();
                    Check(r == "OK" && np.Body() == "bank", "joint cold host preselected bank", r + " body=" + np.Body());
                    return Failures == 0 ? 0 : 1;
                }

                if (mode == "joint-fire") {
                    // Fast single lookup trigger for concurrent cold-spawn race (Python polls broker/service)
                    np.FocusHost();
                    np.SelectText("bank");
                    string detail = "";
                    bool fired = np.TriggerLookup(out detail);
                    Check(fired, "joint cold TSF chord dispatched", detail);
                    return Failures == 0 ? 0 : 1;
                }

                string query = mode == "joint-a" ? "bank" : (mode == "joint-zh" ? "学而时习之" : "𠮷");
                np.PutBody(query);
                np.SelectText(query);
                np.FocusHost();
                long i0 = PanelLong(broker, install, "intent_seq");
                string snapDetail = "";
                bool snapFired = np.TriggerLookup(out snapDetail);
                var st = WaitPanelOk(broker, install, query, i0, null, 3200);
                IntPtr ph = st != null ? new IntPtr(SafeLong(st, "hwnd")) : IntPtr.Zero;
                string body = np.Body();
                var snap = new Dictionary<string, object> {
                    { "query", query }, { "hwnd", ph.ToInt64() }, { "lookup_state", st != null ? SafeStr(st, "lookup_state") : "null" },
                    { "source", st != null ? SafeStr(st, "source") : null }, { "resource_version", st != null && st.ContainsKey("resource_version") ? st["resource_version"] : null },
                    { "last_service_pid", st != null ? SafeLong(st, "last_service_pid") : 0 },
                    { "intent_seq", st != null ? SafeLong(st, "intent_seq") : 0 },
                    { "item_count", st != null ? SafeLong(st, "item_count") : 0 },
                    { "items", st != null && st.ContainsKey("items") ? st["items"] : null },
                    { "body_unchanged", body == query }, { "panel_hwnd_valid", ph != IntPtr.Zero && IsWindow(ph) },
                    { "trigger_detail", snapDetail }
                };
                JointSnaps.Add(snap);
                Check(snapFired && SafeStr(snap, "lookup_state") == "ok" && (bool)snap["body_unchanged"] && (bool)snap["panel_hwnd_valid"],
                      "joint Notepad lookup ok and body unchanged: " + (query.Length <= 2 ? query : "zh"), "state=" + SafeStr(snap, "lookup_state") + " trig=" + snapDetail);

                if (mode == "joint-rare") {
                    int mcpPort = (int)ToLong(InstDoc["panel_mcp_port"]);
                    string lfPath = LastFocusFilePath(install);
                    DateTime lfBefore = LastFocusWriteUtc(lfPath);
                    FocusTarget(ph);
                    Pump(80);
                    McpEscape(mcpPort);
                    int dl = Environment.TickCount + 3000;
                    Dictionary<string, object> lf = null;
                    while (Environment.TickCount < dl) {
                        if (LastFocusWriteUtc(lfPath) > lfBefore) {
                            lf = ReadLastFocus(install);
                            if (lf != null && SafeLong(lf, "close_seq") >= 1 && !IsWindowVisible(ph)) break;
                        }
                        Pump(30);
                    }
                    if (lf == null) lf = ReadLastFocus(install);
                    JointEscapeClosed = !IsWindowVisible(ph) && lf != null && SafeLong(lf, "close_seq") >= 1;
                    IntPtr fg = GetForegroundWindow();
                    bool fgMatch = fg == np.Hwnd || GetAncestor(fg, 2) == np.Hwnd || GetAncestor(np.Hwnd, 2) == fg;
                    JointEscapeOk = JointEscapeClosed && (SafeBool(lf, "focus_returned") || fgMatch);
                    Check(JointEscapeOk, "joint Escape closed panel and returned focus to Notepad",
                          "focus_returned=" + SafeBool(lf, "focus_returned") + " fgMatch=" + fgMatch + " lf_origin=" + SafeLong(lf, "origin_hwnd") + " np=" + np.Hwnd.ToInt64());
                }
            } catch (Exception ex) {
                Check(false, "joint mode exception", ex.GetType().FullName + " 0x" + ex.HResult.ToString("X8"));
            }
        }
        return Failures == 0 ? 0 : 1;
    }

    [DllImport("kernel32.dll", ExactSpelling=true)] static extern void ExitProcess(uint exitCode);

    static int MainInner(string[] args) {
        int t0 = Environment.TickCount;
        string mode = args.Length > 0 ? args[0] : "winforms-a";
        string broker = args[1], install = args[2], stageDir = args[3], outJson = args[4];
        string profileDir = Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR") ?? "";
        InstDoc = Json.Deserialize<Dictionary<string, object>>(File.ReadAllText(install, Encoding.UTF8));

        int modeCode = 0;
        try {
            if (mode.StartsWith("joint-")) modeCode = RunJointMode(mode, broker, install, stageDir, profileDir);
            else if (mode.StartsWith("notepad")) modeCode = MainNotepad(mode, broker, install, stageDir, profileDir);
            else modeCode = MainWinForms(mode, broker, install, stageDir, profileDir);
        } catch (Exception ex) {
            Check(false, "outer probe exception", ex.GetType().FullName + " " + ex.Message);
        }

        int failures = Failures;
        int elapsed = Environment.TickCount - t0;
        var result = new Dictionary<string, object> {
            { "ok", failures == 0 && modeCode == 0 && elapsed <= 10000 }, { "mode", mode }, { "failures", failures },
            { "mode_code", modeCode }, { "elapsed_ms", elapsed }, { "checks", Checks },
            { "snapshots", JointSnaps }, { "escape_ok", JointEscapeOk }, { "escape_closed", JointEscapeClosed }
        };
        try { File.WriteAllText(outJson, Json.Serialize(result), new UTF8Encoding(false)); } catch { }
        Console.WriteLine("PROBE_RESULT ok=" + result["ok"] + " failures=" + failures + " mode_code=" + modeCode + " ms=" + elapsed);
        Console.Out.Flush();
        ExitProcess((bool)result["ok"] ? 0u : 1u);
        return (bool)result["ok"] ? 0 : 1;
    }

    [STAThread]
    public static int Main(string[] args) {
        try { return MainInner(args); }
        catch (Exception ex) {
            string tname = ex.GetType().FullName;
            string outP = args.Length > 4 ? args[4] : Path.Combine(Path.GetTempPath(), "ql-probe-crash.json");
            try { File.WriteAllText(outP, "{\"ok\":false,\"exception_type\":\"" + tname + "\",\"hr\":" + ex.HResult.ToString() + "}"); } catch { }
            Console.WriteLine("PROBE_CRASH type=" + tname + " hr=" + ex.HResult.ToString());
            return 2;
        }
    }
}
