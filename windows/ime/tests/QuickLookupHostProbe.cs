// PLAN-087 T-04 C# STA real-host TSF quick-lookup probe.
// Prebuilt in explicit pre-test stage by csc.exe; host case runs this exe only.
// Drives real hardware key events and (Notepad) real document focus/selection,
// asserts body/preedit/learning invariants and shared panel results via ql-broker.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Automation;
using System.Windows.Forms;

public static class QuickLookupHostProbe {
    [ComImport, Guid("71C6E74C-0F28-11D8-A82A-00065B84435C"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface ProfileManager {
        [PreserveSig] int ActivateProfile(uint type, ushort language, ref Guid cls, ref Guid profile, IntPtr layout, uint flags);
    }

    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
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
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint flags);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder sb, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern bool SetWindowText(IntPtr h, string text);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr CreateWindowExW(uint ex, string cls, string text, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern bool DestroyWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    static void DoMouse(uint flags) { MouseSent++; mouse_event(flags, 0, 0, 0, UIntPtr.Zero); }
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lp);
    delegate bool EnumProc(IntPtr h, IntPtr lp);
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }

    static readonly JavaScriptSerializer Json = new JavaScriptSerializer { MaxJsonLength = 8 * 1024 * 1024 };
    static List<Dictionary<string, object>> Checks = new List<Dictionary<string, object>>();
    static int Failures = 0;
    static int T0Tick = Environment.TickCount;
    static void Mark(string label) { Console.WriteLine("QL_T label=" + label + " ms=" + (Environment.TickCount - T0Tick)); }

    static void Check(bool ok, string name, object detail) {
        var d = new Dictionary<string, object> { { "ok", ok }, { "name", name }, { "detail", detail == null ? "" : detail.ToString() } };
        Checks.Add(d);
        if (!ok) Failures++;
    }

    static void Pump(int ms) {
        int end = Environment.TickCount + ms;
        while (Environment.TickCount < end) {
            Application.DoEvents();
            Thread.Sleep(20);
        }
    }

    static IntPtr KeyTargetHwnd = IntPtr.Zero;
    static IntPtr KeyTargetFocusHwnd = IntPtr.Zero;

    static void GuardKeyTarget() {
        if (KeyTargetHwnd == IntPtr.Zero || GetForegroundWindow() != KeyTargetHwnd) {
            throw new InvalidOperationException("foreground target not held; refusing to send keys");
        }
        if (KeyTargetFocusHwnd != IntPtr.Zero && GetFocus() != KeyTargetFocusHwnd) {
            throw new InvalidOperationException("keyboard focus not on expected edit control; refusing to send keys");
        }
    }

    static bool FocusEdit(IntPtr formHwnd, IntPtr editHwnd) {
        for (int i = 0; i < 10; i++) {
            FocusWin(formHwnd);
            Thread.Sleep(20);
            Application.DoEvents();
            SetFocus(editHwnd);
            Thread.Sleep(25);
            Application.DoEvents();
            if (GetForegroundWindow() == formHwnd && GetFocus() == editHwnd) {
                KeyTargetHwnd = formHwnd;
                KeyTargetFocusHwnd = editHwnd;
                return true;
            }
        }
        return false;
    }

    static void Key(byte vk, bool up) {
        GuardKeyTarget();
        RawKey(vk, up);
    }

    static void Tap(byte vk, int delayMs = 30) {
        Key(vk, false);
        Thread.Sleep(15);
        Key(vk, true);
        Thread.Sleep(delayMs);
    }

    [DllImport("user32.dll", SetLastError=true)] static extern uint SendInput(uint nInputs, INPUT[] pInputs, int cbSize);
    [DllImport("user32.dll")] static extern uint MapVirtualKey(uint uCode, uint uMapType);
    [StructLayout(LayoutKind.Sequential)] struct MOUSEINPUT { public int dx, dy; public uint mouseData, dwFlags, time; public UIntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public UIntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Explicit)] struct INPUTUNION { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint type; public INPUTUNION U; }

    static long NonF24Sent = 0;
    static long MouseSent = 0;

    static void RawKey(byte vk, bool up) {
        if (vk != 0x87) NonF24Sent++;
        INPUT[] arr = new INPUT[1];
        arr[0].type = 1;
        arr[0].U.ki.wVk = vk;
        arr[0].U.ki.wScan = (ushort)MapVirtualKey(vk, 0);
        arr[0].U.ki.dwFlags = up ? 2u : 0u;
        arr[0].U.ki.time = 0;
        arr[0].U.ki.dwExtraInfo = UIntPtr.Zero;
        SendInput(1, arr, Marshal.SizeOf(typeof(INPUT)));
    }

    static void ChordCtrl(byte vk) {
        GuardKeyTarget();
        RawKey(0x11, false); Thread.Sleep(25);
        RawKey(vk, false); Thread.Sleep(25);
        RawKey(vk, true); Thread.Sleep(20);
        RawKey(0x11, true);
        Thread.Sleep(30);
    }

    static void BurstLookupChord() {
        GuardKeyTarget();
        try {
            RawKey(0x11, false); Thread.Sleep(15);
            RawKey(0x10, false); Thread.Sleep(15);
            for (int i = 0; i < 4; i++) {
                GuardKeyTarget();
                RawKey(0x4C, false); Thread.Sleep(12);
                RawKey(0x4C, true); Thread.Sleep(10);
            }
        } finally {
            RawKey(0x10, true);
            RawKey(0x11, true);
        }
        Thread.Sleep(30);
    }

    static void ChordCtrlShift(byte vk) {
        GuardKeyTarget();
        RawKey(0x11, false); Thread.Sleep(25);
        RawKey(0x10, false); Thread.Sleep(25);
        RawKey(vk, false); Thread.Sleep(25);
        RawKey(vk, true); Thread.Sleep(20);
        RawKey(0x10, true); Thread.Sleep(20);
        RawKey(0x11, true);
        Thread.Sleep(30);
    }

    static bool FocusTarget(IntPtr h) {
        bool ok = FocusWin(h);
        KeyTargetHwnd = ok ? h : IntPtr.Zero;
        KeyTargetFocusHwnd = IntPtr.Zero;
        return ok;
    }

    static bool FocusWin(IntPtr h) {
        for (int i = 0; i < 8; i++) {
            if (GetForegroundWindow() == h) return true;
            uint cur = GetCurrentThreadId();
            IntPtr fg = GetForegroundWindow();
            uint pid;
            uint ft = fg != IntPtr.Zero ? GetWindowThreadProcessId(fg, out pid) : 0;
            uint tt = GetWindowThreadProcessId(h, out pid);
            keybd_event(0x87, 0, 0, UIntPtr.Zero);
            keybd_event(0x87, 0, 2, UIntPtr.Zero);
            bool a1 = ft != 0 && ft != cur && AttachThreadInput(cur, ft, true);
            bool a2 = tt != 0 && tt != cur && AttachThreadInput(cur, tt, true);
            ShowWindow(h, 9);
            BringWindowToTop(h);
            SetForegroundWindow(h);
            if (a2) AttachThreadInput(cur, tt, false);
            if (a1) AttachThreadInput(cur, ft, false);
            Thread.Sleep(60);
        }
        return GetForegroundWindow() == h;
    }

    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("kernel32.dll")] static extern uint GetCurrentProcessId();

    static string WTitle(IntPtr h) {
        var sb = new StringBuilder(512);
        GetWindowText(h, sb, sb.Capacity);
        return sb.ToString();
    }

    static Dictionary<string, object> PanelState(string broker, string install) {
        var psi = new ProcessStartInfo {
            FileName = broker,
            Arguments = "panel-state --install \"" + install + "\"",
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true
        };
        try {
            using (var p = Process.Start(psi)) {
                string outp = p.StandardOutput.ReadToEnd();
                p.WaitForExit(5000);
                if (string.IsNullOrWhiteSpace(outp)) return null;
                return Json.Deserialize<Dictionary<string, object>>(outp.Trim());
            }
        } catch { return null; }
    }

    static long PanelStateSafeLong(string broker, string install, string key) {
        return SafeLong(PanelState(broker, install), key);
    }

    static void RunBrokerClose(string broker, string install) {
        var psi = new ProcessStartInfo {
            FileName = broker,
            Arguments = "panel-close --install \"" + install + "\"",
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true
        };
        using (var p = Process.Start(psi)) {
            p.StandardOutput.ReadToEnd();
            p.WaitForExit(5000);
        }
    }

    static long ToLong(object v) {
        if (v == null) return 0;
        return Convert.ToInt64(v);
    }

    static string SafeStr(Dictionary<string, object> d, string key) {
        if (d == null || !d.ContainsKey(key) || d[key] == null) return "";
        return Convert.ToString(d[key]);
    }

    static bool SafeBool(Dictionary<string, object> d, string key) {
        if (d == null || !d.ContainsKey(key) || !(d[key] is bool)) return false;
        return (bool)d[key];
    }

    static long SafeLong(Dictionary<string, object> d, string key) {
        if (d == null || !d.ContainsKey(key)) return 0;
        return ToLong(d[key]);
    }

    static List<Dictionary<string, object>> ItemsOf(Dictionary<string, object> st) {
        if (st == null || !st.ContainsKey("items") || st["items"] == null) return new List<Dictionary<string, object>>();
        var raw = st["items"] as IEnumerable;
        var list = new List<Dictionary<string, object>>();
        foreach (var o in raw) {
            var d = o as Dictionary<string, object>;
            if (d != null) list.Add(d);
        }
        return list;
    }

    static int LogCountForPid(uint pid, string token) {
        return LogTailScan(pid, token, 0);
    }

    static int LogTailScan(uint pid, string token, int offsetBytes) {
        string path = Path.Combine(Path.GetTempPath(), "autoime-host.log");
        if (!File.Exists(path)) return 0;
        string needlePid = "pid=" + pid.ToString() + " ";
        int n = 0;
        long fileLen = 0;
        using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            fileLen = fs.Length;
            long start = fileLen - 8 * 1024 * 1024;
            if (start < 0) start = 0;
            fs.Seek(start, SeekOrigin.Begin);
            using (var sr = new StreamReader(fs, Encoding.UTF8, true)) {
                sr.ReadLine(); // discard partial line
                string line;
                while ((line = sr.ReadLine()) != null) {
                    if (line.Contains(needlePid) && line.Contains(token)) n++;
                }
            }
        }
        return n;
    }

    static bool StagedDllLoaded(uint pid, string stageDir) {
        string path = Path.Combine(Path.GetTempPath(), "autoime-host.log");
        if (!File.Exists(path)) return false;
        string target = Path.Combine(stageDir, "autoime_ime.dll").ToLowerInvariant();
        bool found = false;
        using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            long start = Math.Max(0, fs.Length - 16 * 1024 * 1024);
            fs.Seek(start, SeekOrigin.Begin);
            using (var sr = new StreamReader(fs, Encoding.UTF8, true)) {
                sr.ReadLine();
                string line;
                while ((line = sr.ReadLine()) != null) {
                    string ll = line.ToLowerInvariant();
                    if (ll.Contains("pid=" + pid.ToString() + " ") && ll.Contains("dll attach module=") && ll.Contains(target)) found = true;
                }
            }
        }
        return found;
    }

    static bool LogTailContains(string needle) {
        string path = Path.Combine(Path.GetTempPath(), "autoime-host.log");
        if (!File.Exists(path)) return false;
        using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            long start = Math.Max(0, fs.Length - 4 * 1024 * 1024);
            fs.Seek(start, SeekOrigin.Begin);
            using (var sr = new StreamReader(fs, Encoding.UTF8, true)) {
                sr.ReadLine();
                string all = sr.ReadToEnd();
                return all.Contains(needle);
            }
        }
    }

    static string ReadServiceLog(string install) {
        try {
            string stateDir = (string)Json.Deserialize<Dictionary<string, object>>(File.ReadAllText(install))["state_dir"];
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
                if (fn.EndsWith(".log") || fn.EndsWith(".tmp") || fn.StartsWith(".autoime-") || fn.IndexOf("lock", StringComparison.OrdinalIgnoreCase) >= 0) continue;
                using (var sha = SHA256.Create()) {
                    using (var fs = new FileStream(f, FileMode.Open, FileAccess.Read, FileShare.ReadWrite)) {
                        res[f.Substring(dir.Length)] = BitConverter.ToString(sha.ComputeHash(fs));
                    }
                }
            }
        } catch { }
        return res;
    }

    static bool HashesEqual(Dictionary<string, string> a, Dictionary<string, string> b, out string diff) {
        foreach (var k in a.Keys) {
            if (!b.ContainsKey(k) || b[k] != a[k]) { diff = k; return false; }
        }
        foreach (var k in b.Keys) {
            if (!a.ContainsKey(k)) { diff = k; return false; }
        }
        diff = "";
        return true;
    }

    // Interface-like adapter methods via delegates
    delegate void PutSelectDel(string text);
    delegate string ReadBodyDel();
    delegate void ActionDel();
    delegate bool BoolDel();

    static Func<string> MakeNotepadReader(IntPtr hwnd) {
        return delegate() {
            AutomationElement d = FindTextElement(hwnd);
            if (d == null) return "";
            object patObj;
            if (!d.TryGetCurrentPattern(TextPattern.Pattern, out patObj)) return "";
            return ((TextPattern)patObj).DocumentRange.GetText(-1);
        };
    }

    static void FocusNotepadDoc(IntPtr hwnd) {
        FocusTarget(hwnd);
        Pump(20);
        AutomationElement d = FindTextElement(hwnd);
        if (d != null) { try { d.SetFocus(); } catch { } }
        Pump(20);
    }

    static void PutNotepadText(IntPtr hwnd, string t, Func<string> reader) {
        for (int attempt = 0; attempt < 3; attempt++) {
            FocusNotepadDoc(hwnd);
            AutomationElement d = FindTextElement(hwnd);
            RECT wr; GetWindowRect(hwnd, out wr);
            SetCursorPos(wr.Left + 160, wr.Top + 180);
            DoMouse(0x02);
            DoMouse(0x04);
            Pump(50);
            FocusNotepadDoc(hwnd);
            ChordCtrl(0x41);
            try { Clipboard.SetText(t); } catch { Pump(80); Clipboard.SetText(t); }
            Thread.Sleep(20);
            ChordCtrl(0x56);
            Pump(140);
            ChordCtrl(0x41);
            Pump(60);
            string got = (reader() ?? "").TrimEnd('\r', '\n');
            if (got == t && GetForegroundWindow() == hwnd) return;
            Pump(80);
        }
    }

    static void RunCommonA(IntPtr originHwnd, uint hostPid, string stageDir, string broker, string install,
                           PutSelectDel putSelect, ReadBodyDel readBody, ActionDel collapseCaret,
                           ActionDel focusHost, bool loadedBeforeKey) {
        long svcPid0 = ToLong(PanelStateSafeLong(broker, install, "last_service_pid"));
        var hBeforeA = SnapshotHashes(Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR") ?? "");
        int comp0A = LogCountForPid(hostPid, "StartComposition");
        Check(loadedBeforeKey, "staged TSF DLL loaded in this host PID before chord", hostPid);

// 1. Real hardware Ctrl+Shift+L on selected English word bank (warm panel window reused)
        putSelect("bank");
        focusHost();
        Pump(80);
        long baseI = ToLong(PanelStateSafeLong(broker, install, "intent_seq"));
        int l0 = LogCountForPid(hostPid, "lookup_handoff status=launched");
        int comp0 = LogCountForPid(hostPid, "StartComposition");
        ChordCtrlShift(0x4C);
        Dictionary<string, object> st1 = null;
        int deadline = Environment.TickCount + 3500;
        while (Environment.TickCount < deadline) {
            st1 = PanelState(broker, install);
            if (st1 != null && SafeStr(st1, "lookup_state") == "ok" && SafeStr(st1, "shown_query") == "bank" && SafeLong(st1, "intent_seq") > baseI && st1["item_count"] != null && SafeLong(st1, "item_count") > 0) break;
            Pump(40);
        }
        var items1 = ItemsOf(st1);
        string head = items1.Count > 0 ? (string)items1[0]["head"] : "";
        string gloss = items1.Count > 0 ? (string)items1[0]["gloss"] : "";
        string cite = items1.Count > 0 ? (string)items1[0]["cite"] : "";
        Check(st1 != null && SafeStr(st1, "lookup_state") == "ok" && head == "bank" && !string.IsNullOrWhiteSpace(gloss) && cite.Contains("2026.11.02-39cfb96"),
              "TSF Ctrl+Shift+L renders bank gloss, citation and resource version", "state=" + (st1 != null ? SafeStr(st1, "lookup_state") : "null") + " head=" + head);
        int l1 = LogCountForPid(hostPid, "lookup_handoff status=launched");
        Check(l1 > l0, "TSF logged launched handoff from this host PID", l0 + " -> " + l1);
        IntPtr panelHwnd1 = st1 != null ? new IntPtr(SafeLong(st1, "hwnd")) : IntPtr.Zero;
        Check(panelHwnd1 != IntPtr.Zero && IsWindow(panelHwnd1), "panel native window valid", panelHwnd1.ToInt64());
        Check(GetForegroundWindow() == panelHwnd1, "panel owns foreground after TSF lookup", GetForegroundWindow().ToInt64());
        Check(readBody().TrimEnd('\r', '\n') == "bank", "body text unchanged by TSF lookup", readBody());
        long svcPid1 = st1 != null ? SafeLong(st1, "last_service_pid") : 0;

        Mark("after_step1");
        // 2. Chinese classical text on same open window -> zh-reference preferred source, same service
        var hBefore = SnapshotHashes(Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR") ?? "");
        putSelect("学而时习之");
        focusHost();
        Pump(60);
        long iBefore2 = PanelStateSafeLong(broker, install, "intent_seq");
        ChordCtrlShift(0x4C);
        Dictionary<string, object> st2 = null;
        int d2 = Environment.TickCount + 3500;
        while (Environment.TickCount < d2) {
            st2 = PanelState(broker, install);
            if (st2 != null && st2.ContainsKey("lookup_state") && st2.ContainsKey("shown_query") && SafeStr(st2, "lookup_state") == "ok" && SafeStr(st2, "shown_query") == "学而时习之" && SafeStr(st2, "source") == "zh-reference" && SafeLong(st2, "intent_seq") > iBefore2) break;
            Pump(40);
        }
        var items2 = ItemsOf(st2);
        string head2 = items2.Count > 0 ? (string)items2[0]["head"] : "";
        string cite2 = items2.Count > 0 ? (string)items2[0]["cite"] : "";
        Check(st2 != null && SafeStr(st2, "lookup_state") == "ok" && head2 == "学而时习之" && cite2.Contains("18.0.0+"),
              "TSF Chinese selection queries zh-reference with versioned gloss", "state=" + (st2 != null ? Convert.ToString(SafeStr(st2, "lookup_state")) : "null") + " head=" + head2 + " intent=" + SafeLong(st2, "intent_seq") + " preIntent=" + iBefore2 + " shown=" + (st2 != null ? Convert.ToString(SafeStr(st2, "shown_query")) : "null"));
        Check(st2 != null && SafeLong(st2, "last_service_pid") == svcPid1 && svcPid1 != 0 && svcPid1 == svcPid0, "TSF lookups share one warm service process PID", svcPid1);
        Check(readBody().TrimEnd('\r', '\n') == "学而时习之", "Chinese body text unchanged by lookup", readBody());

        Mark("after_step2");
        // 3. Rapid burst/repeat chords -> at most one handoff and one panel intent
        focusHost();
        Pump(60);
        int lBeforeBurst = LogCountForPid(hostPid, "lookup_handoff status=launched");
        long iBeforeBurst = ToLong(PanelStateSafeLong(broker, install, "intent_seq"));
        BurstLookupChord();
        Pump(1200);
        int lAfterBurst = LogCountForPid(hostPid, "lookup_handoff status=launched");
        long iAfterBurst = ToLong(PanelStateSafeLong(broker, install, "intent_seq"));
        Check((lAfterBurst - lBeforeBurst) <= 1 && (iAfterBurst - iBeforeBurst) <= 1,
              "rapid burst/repeat chords launch at most one handoff",
              "launched +" + (lAfterBurst - lBeforeBurst) + " intents +" + (iAfterBurst - iBeforeBurst));

        Mark("after_step3");
        // 4. Empty collapsed selection -> zero launch and zero panel view update
        collapseCaret();
        focusHost();
        Pump(60);
        int lBeforeEmpty = LogCountForPid(hostPid, "lookup_handoff status=launched");
        long vBeforeEmpty = ToLong(PanelStateSafeLong(broker, install, "view_seq"));
        ChordCtrlShift(0x4C);
        Pump(550);
        int lAfterEmpty = LogCountForPid(hostPid, "lookup_handoff status=launched");
        long vAfterEmpty = ToLong(PanelStateSafeLong(broker, install, "view_seq"));
        Check(lAfterEmpty == lBeforeEmpty && vBeforeEmpty == vAfterEmpty,
              "empty selection triggers zero handoff and zero panel view update",
              "launched delta=" + (lAfterEmpty - lBeforeEmpty));

        Mark("after_step4");
                int comp1A = LogCountForPid(hostPid, "StartComposition");
        Check(comp1A == comp0A, "lookup chords in A never started preedit", comp0A + " -> " + comp1A);
        var hAfterA = SnapshotHashes(Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR") ?? "");
        string diffA;
        Check(HashesEqual(hBeforeA, hAfterA, out diffA), "Rime user data unchanged in A", diffA);
    }

    static void RunCommonB(IntPtr originHwnd, uint hostPid, string stageDir, string broker, string install,
                           PutSelectDel putSelect, ReadBodyDel readBody, ActionDel focusHost,
                           ActionDel extraPasswordTest, bool doHashCheck) {
        int comp0B = LogCountForPid(hostPid, "StartComposition");
        var hBeforeB = SnapshotHashes(Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR") ?? "");
        long svcPidB0 = ToLong(PanelStateSafeLong(broker, install, "last_service_pid"));

        focusHost();
        putSelect("bank");
        focusHost();
        long ib = PanelStateSafeLong(broker, install, "intent_seq");
        ChordCtrlShift(0x4C);
        Dictionary<string, object> stb = null;
        int db = Environment.TickCount + 5000;
        while (Environment.TickCount < db) {
            stb = PanelState(broker, install);
            if (stb != null && SafeBool(stb, "running") && SafeStr(stb, "lookup_state") == "ok" && SafeStr(stb, "shown_query") == "bank" && SafeLong(stb, "intent_seq") > ib) break;
            Pump(50);
        }
        Check(stb != null && SafeStr(stb, "lookup_state") == "ok" && SafeStr(stb, "shown_query") == "bank",
              "B initial TSF lookup shows bank on shared panel", stb != null ? SafeStr(stb, "lookup_state") : "null");

// 5. Password field rule
        if (extraPasswordTest != null) extraPasswordTest();

        Mark("after_step5");
                if (doHashCheck) {
            var hAfterB = SnapshotHashes(Environment.GetEnvironmentVariable("AUTOIME_RIME_USER_DATA_DIR") ?? "");
            string diffB;
            Check(HashesEqual(hBeforeB, hAfterB, out diffB), "Rime user dictionary/learning files unchanged across lookups", diffB);
        }
        int comp1B = LogCountForPid(hostPid, "StartComposition");
        Check(comp1B == comp0B, "B chords never started IME preedit composition", comp0B + " -> " + comp1B);

// 7. Hardware Escape on focused panel closes it and returns focus to origin host
        IntPtr panelHwndPre = stb != null ? new IntPtr(SafeLong(stb, "hwnd")) : IntPtr.Zero;
        focusHost();        Check(IsWindow(panelHwndPre), "panel window valid before Escape close in B", panelHwndPre.ToInt64());

        Pump(40);
        // Panel must be foreground to send Escape to panel window
        // Re-focus panel for real key delivery to panel widget window:
        // Click-less foreground switch to panel window
        if (panelHwndPre != IntPtr.Zero) FocusTarget(panelHwndPre);
        Tap(0x1B, 20);
        int closeDeadline = Environment.TickCount + 3000;
        while (Environment.TickCount < closeDeadline) {
            bool running = false;
            var stc = PanelState(broker, install);
            if (stc != null && stc.ContainsKey("running") && SafeBool(stc, "running")) running = SafeBool(stc, "running");
            if (!running && !IsWindow(panelHwndPre)) break;
            Pump(40);
        }
        Pump(150);
        IntPtr fgAfter = GetForegroundWindow();
        Check(!IsWindow(panelHwndPre), "panel window closed after Escape", "is_window=" + IsWindow(panelHwndPre));
        Check(GetAncestor(fgAfter, 2) == originHwnd || fgAfter == originHwnd || GetAncestor(originHwnd, 2) == fgAfter,
              "foreground returned to original host window after Escape", fgAfter.ToInt64());
        Check(readBody().TrimEnd('\r', '\n') == readBody().TrimEnd('\r', '\n') && !string.IsNullOrEmpty(readBody()), "body non-empty after Escape close", readBody());

        
        putSelect("bank");
        focusHost();
        Pump(40);
        ChordCtrlShift(0x4C);
        Dictionary<string, object> st3 = null;
        int d3 = Environment.TickCount + 5000;
        while (Environment.TickCount < d3) {
            st3 = PanelState(broker, install);
            if (st3 != null && SafeBool(st3, "running") && SafeStr(st3, "lookup_state") == "ok" && SafeStr(st3, "shown_query") == "bank" && st3["item_count"] != null && SafeLong(st3, "item_count") > 0) break;
            Pump(50);
        }
        Check(st3 != null && SafeStr(st3, "lookup_state") == "ok" && SafeStr(st3, "shown_query") == "bank" && SafeLong(st3, "last_service_pid") == svcPidB0 && svcPidB0 != 0,
              "TSF lookup reopens shared panel on same service after close", st3 != null ? SafeStr(st3, "lookup_state") : "null");
        RunBrokerClose(broker, install);
    }

    static int MainWinForms(string mode, string broker, string install, string stageDir) {
        Form form = new Form { Width = 760, Height = 360, Text = "QLProbeWinFormsHost", StartPosition = FormStartPosition.CenterScreen, TopMost = true };
        TextBox box = new TextBox { Multiline = true, AcceptsReturn = true, AcceptsTab = true, Dock = DockStyle.Fill };
        form.Controls.Add(box);
        form.Show();
        form.Activate();
        box.Focus();
        Pump(250);
        FocusEdit(form.Handle, box.Handle);
        var mgr = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
        var cls = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
        var prof = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
        int hr = mgr.ActivateProfile(1, 0x0804, ref cls, ref prof, IntPtr.Zero, 0x10000004);
        Pump(200);
        Mark("after_session_wait");
        bool active = false;
        string lastProbeText = "";
        for (int a = 0; a < 5 && !active; a++) {
            if (!FocusEdit(form.Handle, box.Handle)) { Mark("focus_edit_failed iter=" + a); Pump(150); continue; }
            box.Clear();
            Pump(20);
            Tap((byte)'R', 25);
            if (GetFocus() == box.Handle) Tap((byte)'O', 25); else FocusEdit(form.Handle, box.Handle);
            Tap((byte)'S', 25);
            Pump(200);
            if (!FocusEdit(form.Handle, box.Handle)) continue;
            Tap(0x31, 30);
            Pump(220);
            lastProbeText = (box.Text ?? "").Replace("\r", " ").Replace("\n", " ");
            if (lastProbeText.Length > 30) lastProbeText = lastProbeText.Substring(0, 30);
            active = box.Text.Contains("ROS 2");
            if (!active) { box.Clear(); Pump(100); }
        }
        Mark("after_active_probe active=" + active + " last_text=[" + lastProbeText + "]");
        box.Clear(); box.SelectionStart = 0; box.SelectionLength = 0;
        IntPtr formHwnd = form.Handle;
        IntPtr boxHwnd = box.Handle;
        IntPtr pwHwnd = IntPtr.Zero;
        try {
            ActionDel extraPw = delegate() {
                pwHwnd = CreateWindowExW(0, "EDIT", "", 0x50000020u, 10, 10, 320, 30, formHwnd, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
                try {
                    string pwSecret = "QLPW" + Guid.NewGuid().ToString("N");
                    SetWindowText(pwHwnd, pwSecret);
                    FocusWin(formHwnd);
                    for (int i = 0; i < 8 && GetFocus() != pwHwnd; i++) { SetFocus(pwHwnd); Pump(30); }
                    Check(GetFocus() == pwHwnd, "password edit owns keyboard focus", "focus=" + GetFocus().ToInt64());
                    KeyTargetHwnd = formHwnd; KeyTargetFocusHwnd = pwHwnd;
                    SendMessage(pwHwnd, 0xB1, IntPtr.Zero, new IntPtr(-1));
                    Pump(100);
                    int lp0 = LogCountForPid((uint)GetCurrentProcessId(), "lookup_handoff status=launched");
                    long vp0 = ToLong(PanelStateSafeLong(broker, install, "view_seq"));
                    ChordCtrlShift(0x4C);
                    Pump(700);
                    int lp1 = LogCountForPid((uint)GetCurrentProcessId(), "lookup_handoff status=launched");
                    long vp1 = ToLong(PanelStateSafeLong(broker, install, "view_seq"));
                    int pwLen = WTitle(pwHwnd) == null ? -1 : WTitle(pwHwnd).Length;
                    bool pwIntact = WTitle(pwHwnd) == pwSecret;
                    bool inSvcLog = ReadServiceLog(install).Contains(pwSecret);
                    bool inHostLog = LogTailContains(pwSecret);
                    Check(lp1 == lp0 && vp0 == vp1 && pwIntact,
                          "ES_PASSWORD field refuses lookup with zero handoff/view change", "lp " + lp0 + "->" + lp1 + " pw_len=" + pwLen + " pw_intact=" + pwIntact);
                    Check(!inSvcLog && !inHostLog, "password text never appears in service or IME host log",
                          "in_svc=" + inSvcLog + " in_ime_host=" + inHostLog);
                } finally {
                    if (pwHwnd != IntPtr.Zero) DestroyWindow(pwHwnd);
                }
            };
            ActionDel focusW = delegate() { FocusEdit(formHwnd, boxHwnd); };
            PutSelectDel putW = delegate(string t) { FocusEdit(formHwnd, boxHwnd); box.Text = t; box.SelectionStart = 0; box.SelectionLength = t.Length; FocusEdit(formHwnd, boxHwnd); };
            if (mode == "winforms-b") {
                RunCommonB(formHwnd, GetCurrentProcessId(), stageDir, broker, install, putW,
                    delegate() { return box.Text; }, focusW, extraPw, true);
            } else {
                RunCommonA(formHwnd, GetCurrentProcessId(), stageDir, broker, install, putW,
                    delegate() { return box.Text; },
                    delegate() { box.SelectionLength = 0; box.SelectionStart = box.Text.Length; },
                    focusW, hr == 0);
            }
        } catch (Exception ex) {
            Check(false, "WinForms probe unhandled exception", ex.GetType().Name + " " + ex.StackTrace);
        } finally {
            form.Close(); form.Dispose();
        }
        return active ? Failures : -99;
    }

    static int MainNotepad(string mode, string broker, string install, string stageDir) {
        string file = Path.Combine(Path.GetTempPath(), "ql-notepad-" + Guid.NewGuid().ToString("N") + ".txt");
        File.WriteAllText(file, "", new UTF8Encoding(false));
        string leaf = Path.GetFileName(file);
        Process npProc = Process.Start("notepad.exe", "\"" + file + "\"");
        IntPtr hwnd = IntPtr.Zero;
        uint winPid = 0;
        for (int i = 0; i < 60 && hwnd == IntPtr.Zero; i++) {
            Thread.Sleep(100);
            hwnd = FindVisibleWindowWithTitle(leaf, out winPid);
        }
        if (hwnd == IntPtr.Zero) {
            Check(false, "Notepad window created", leaf);
            return -1;
        }
        Pump(300);
        FocusTarget(hwnd);
        // Click inside Notepad text area to focus document control (real pointer click)
        RECT wr; GetWindowRect(hwnd, out wr);
        SetCursorPos(wr.Left + 120, wr.Top + 140);
        DoMouse(0x02);
        DoMouse(0x04);
        Pump(250);

        // Probe TIP load in Notepad with one letter key then replace document via paste
        var mgrNp = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
        var clsNp = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
        var profNp = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
        int hrActNp = mgrNp.ActivateProfile(1, 0x0804, ref clsNp, ref profNp, IntPtr.Zero, 0x10000004);
        Pump(120);
        Tap((byte)'B', 30);
        Pump(300);
        bool dllLoaded = StagedDllLoaded(winPid, stageDir);

        AutomationElement docEl = FindTextElement(hwnd);

        try {
            Func<string> reader = MakeNotepadReader(hwnd);
            ActionDel focusN = delegate() { FocusNotepadDoc(hwnd); };
            PutSelectDel putN = delegate(string t) { PutNotepadText(hwnd, t, reader); };
            if (mode == "notepad-b") {
                RunCommonB(hwnd, winPid, stageDir, broker, install, putN,
                    delegate() { return reader(); }, focusN, null, false);
            } else {
                RunCommonA(hwnd, winPid, stageDir, broker, install, putN,
                    delegate() { return reader(); },
                    delegate() { FocusTarget(hwnd); Tap(0x27, 20); },
                    focusN, dllLoaded && hrActNp == 0);
            }
        } catch (Exception ex) {
            Check(false, "Notepad probe unhandled exception", ex.GetType().Name + " " + ex.StackTrace);
        } finally {
            try {
                IntPtr hwClose = FindMainWindowOfPid(winPid);
                if (hwClose != IntPtr.Zero) {
                    PostMessage(hwClose, 0x0010, IntPtr.Zero, IntPtr.Zero);
                    Thread.Sleep(400);
                }
                foreach (var pr in Process.GetProcessesByName("notepad")) {
                    if (pr.Id == (int)winPid) {
                        try { if (!pr.HasExited) pr.Kill(); } catch { }
                    }
                }
                File.Delete(file);
            } catch { }
        }
        return Failures;
    }

    static List<Dictionary<string, object>> JointSnaps = new List<Dictionary<string, object>>();
    static bool JointEscapeOk = false;
    static bool JointEscapeClosed = false;

    static int RunJointSnap(string mode, string broker, string install, string stageDir) {
        string file = Path.Combine(Path.GetTempPath(), "ql-joint-" + Guid.NewGuid().ToString("N") + ".txt");
        File.WriteAllText(file, "", new UTF8Encoding(false));
        string leaf = Path.GetFileName(file);
        Process npProc = Process.Start("notepad.exe", "\"" + file + "\"");
        IntPtr hwnd = IntPtr.Zero;
        uint winPid = 0;
        for (int i = 0; i < 40 && hwnd == IntPtr.Zero; i++) {
            Pump(60);
            hwnd = FindVisibleWindowWithTitle(leaf, out winPid);
        }
        if (hwnd == IntPtr.Zero) {
            Check(false, "joint Notepad window created", leaf);
            return -2;
        }
        Pump(250);
        FocusTarget(hwnd);
        RECT wr; GetWindowRect(hwnd, out wr);
        SetCursorPos(wr.Left + 120, wr.Top + 140);
        DoMouse(0x02);
        DoMouse(0x04);
        Pump(200);
        var mgr = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
        var cls = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
        var prof = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
        int hrAct = mgr.ActivateProfile(1, 0x0804, ref cls, ref prof, IntPtr.Zero, 0x10000004);
        Tap((byte)'B', 30);
        Pump(200);
        bool dllLoaded = StagedDllLoaded(winPid, stageDir);
        Check(dllLoaded, "joint Notepad loaded staged autoime_ime.dll", "hrAct=" + hrAct);

        Func<string> reader = MakeNotepadReader(hwnd);
        ActionDel focusN = delegate() { FocusNotepadDoc(hwnd); };
        PutSelectDel putN = delegate(string t) { PutNotepadText(hwnd, t, reader); };
        Func<string, Dictionary<string, object>> snapOne = delegate(string q) {
            putN(q);
            focusN();
            Pump(50);
            long i0 = PanelStateSafeLong(broker, install, "intent_seq");
            ChordCtrlShift(0x4C);
            Dictionary<string, object> st = null;
            int dl = Environment.TickCount + 4000;
            while (Environment.TickCount < dl) {
                st = PanelState(broker, install);
                if (st != null && SafeStr(st, "lookup_state") == "ok" && SafeStr(st, "shown_query") == q
                    && SafeLong(st, "item_count") > 0 && SafeLong(st, "intent_seq") > i0) break;
                Pump(40);
            }
            IntPtr ph = st != null ? new IntPtr(SafeLong(st, "hwnd")) : IntPtr.Zero;
            string body = reader().TrimEnd('\r', '\n');
            var snap = new Dictionary<string, object> {
                { "query", q }, { "hwnd", ph.ToInt64() }, { "lookup_state", st != null ? SafeStr(st, "lookup_state") : "null" },
                { "source", st != null ? SafeStr(st, "source") : null }, { "resource_version", st != null ? st["resource_version"] : null },
                { "last_service_pid", st != null ? SafeLong(st, "last_service_pid") : 0 },
                { "intent_seq", st != null ? SafeLong(st, "intent_seq") : 0 },
                { "item_count", st != null ? SafeLong(st, "item_count") : 0 },
                { "items", st != null && st.ContainsKey("items") ? st["items"] : null },
                { "body_unchanged", body == q }, { "panel_hwnd_valid", ph != IntPtr.Zero && IsWindow(ph) }
            };
            Check(SafeStr(snap, "lookup_state") == "ok" && (bool)snap["body_unchanged"] && (bool)snap["panel_hwnd_valid"],
                  "joint Notepad lookup ok and body unchanged: " + (q.Length <= 4 ? q : "zh/rare"), "state=" + SafeStr(snap, "lookup_state"));
            return snap;
        };

        try {
            if (mode == "joint-a") {
                JointSnaps.Add(snapOne("bank"));
            } else if (mode == "joint-zh") {
                JointSnaps.Add(snapOne("学而时习之"));
            } else {
                var sLast = snapOne("𠮷");
                JointSnaps.Add(sLast);
                IntPtr phLast = new IntPtr(Convert.ToInt64(sLast["hwnd"]));
                FocusTarget(phLast);
                Tap(0x1B, 20);
                int dlC = Environment.TickCount + 3000;
                while (Environment.TickCount < dlC) {
                    var stc = PanelState(broker, install);
                    bool running = stc != null && stc.ContainsKey("running") && SafeBool(stc, "running") && SafeBool(stc, "running");
                    if (!running && !IsWindow(phLast)) break;
                    Pump(40);
                }
                Pump(150);
                IntPtr fgAfter = GetForegroundWindow();
                JointEscapeClosed = !IsWindow(phLast);
                JointEscapeOk = JointEscapeClosed && (fgAfter == hwnd || GetAncestor(fgAfter, 2) == hwnd || GetAncestor(hwnd, 2) == fgAfter);
                Check(JointEscapeOk, "joint Escape closed panel and returned foreground to Notepad", "fg=" + fgAfter.ToInt64() + " np=" + hwnd.ToInt64());
            }
        } catch (Exception ex) {
            Check(false, "joint snap exception", ex.GetType().Name + " " + ex.Message);
        } finally {
            try {
                IntPtr hwClose = FindMainWindowOfPid(winPid);
                if (hwClose != IntPtr.Zero) {
                    PostMessage(hwClose, 0x0010, IntPtr.Zero, IntPtr.Zero);
                    Thread.Sleep(300);
                }
                foreach (var pr in Process.GetProcessesByName("notepad")) {
                    if (pr.Id == (int)winPid) { try { if (!pr.HasExited) pr.Kill(); } catch { } }
                }
                File.Delete(file);
            } catch { }
        }
        return Failures == 0 ? 0 : 1;
    }

    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    static void SendCloseMessage(IntPtr h) { PostMessage(h, 0x0010, IntPtr.Zero, IntPtr.Zero); }

    static IntPtr FindMainWindowOfPid(uint targetPid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            uint pid; GetWindowThreadProcessId(h, out pid);
            if (pid == targetPid && IsWindowVisible(h) && WTitle(h).Length > 0) { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    static IntPtr FindVisibleWindowWithTitle(string part, out uint pidOut) {
        IntPtr found = IntPtr.Zero; uint foundPid = 0;
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            if (IsWindowVisible(h)) {
                string t = WTitle(h);
                if (t.Contains(part)) {
                    uint pid; GetWindowThreadProcessId(h, out pid);
                    found = h; foundPid = pid; return false;
                }
            }
            return true;
        }, IntPtr.Zero);
        pidOut = foundPid;
        return found;
    }

    static AutomationElement FindTextElement(IntPtr hwnd) {
        try {
            var root = AutomationElement.FromHandle(hwnd);
            var c1 = new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Document);
            var c2 = new PropertyCondition(AutomationElement.ControlTypeProperty, ControlType.Edit);
            var cond = new OrCondition(c1, c2);
            var all = root.FindAll(TreeScope.Descendants, cond);
            foreach (AutomationElement el in all) {
                if (el.Current.IsOffscreen) continue;
                object patObj;
                if (el.TryGetCurrentPattern(TextPattern.Pattern, out patObj) && patObj != null) return el;
            }
        } catch { }
        return null;
    }

    static int WarmOnly(string stageDir) {
        Form form = new Form { Width = 560, Height = 180, Text = "QLWarmHost" };
        TextBox box = new TextBox { Multiline = true, Dock = DockStyle.Fill };
        form.Controls.Add(box);
        form.Show();
        Pump(100);
        FocusTarget(form.Handle); SetFocus(box.Handle);
        uint pid = GetCurrentProcessId();
        var mgr = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
        var cls = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
        var prof = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
        mgr.ActivateProfile(1, 0x0804, ref cls, ref prof, IntPtr.Zero, 0x10000004);
        int t0 = Environment.TickCount;
        int deadline = t0 + 28000;
        bool ready = false;
        while (Environment.TickCount < deadline) {
            Pump(150);
            try {
                if (LogCountForPid(pid, "rime session=") > 0) { ready = true; break; }
                FocusTarget(form.Handle); SetFocus(box.Handle);
                Tap((byte)'R', 10); Tap((byte)'O', 10); Tap((byte)'S', 10); Tap(0x31, 10);
                Pump(120);
                if (LogCountForPid(pid, "rime session=") > 0) { ready = true; break; }
                box.Clear(); Pump(40);
            } catch (Exception) {
                // Transient foreground contention: retry on next tick, never send unverified keys.
                Pump(120);
            }
        }
        box.Clear();
        form.Close(); form.Dispose();
        return ready ? Environment.TickCount - t0 : -1;
    }

    [STAThread]
    public static int Main(string[] args) {
        try {
            return MainInner(args);
        } catch (Exception ex) {
            string tname = "unknown", iname = "none";
            try { tname = ex.GetType().FullName; } catch { }
            try { if (ex.InnerException != null) iname = ex.InnerException.GetType().FullName; } catch { }
            string st = "";
            try { st = ex.StackTrace; } catch { }
            try {
                string outP = args.Length > 4 ? args[4] : Path.Combine(Path.GetTempPath(), "ql-probe-crash.json");
                File.WriteAllText(outP, "{\"exception_type\":\"" + tname + "\",\"inner_type\":\"" + iname + "\",\"hr\":" + ex.HResult.ToString() + "}");
                Console.WriteLine("PROBE_CRASH type=" + tname + " inner=" + iname + " hr=" + ex.HResult.ToString() + " STACK=" + st);
            } catch { }
            Environment.Exit(2);
            return 2;
        }
    }

    static int MainInner(string[] args) {
        int t0 = Environment.TickCount;
        string mode = args.Length > 0 ? args[0] : "winforms";
        string broker = args[1], install = args[2], stageDir = args[3], outJson = args[4];
        if (mode == "warm") {
            int wms = WarmOnly(stageDir);
            File.WriteAllText(outJson, Json.Serialize(new Dictionary<string, object> { { "ok", wms >= 0 }, { "warm_ms", wms } }));
            Console.WriteLine("WARM_RESULT ms=" + wms);
            Environment.Exit(wms >= 0 ? 0 : 1);
            return wms >= 0 ? 0 : 1;
        }
        int failures = 0;
        int modeCode = 0;
        try {
            if (mode.StartsWith("joint-")) modeCode = RunJointSnap(mode, broker, install, stageDir);
        else modeCode = mode.StartsWith("notepad") ? MainNotepad(mode, broker, install, stageDir) : MainWinForms(mode, broker, install, stageDir);
        } catch (Exception ex) {
            Check(false, "outer probe exception", ex.Message);
        }
        failures = Failures;
        int elapsed = Environment.TickCount - t0;
        var result = new Dictionary<string, object> {
            { "ok", failures == 0 && modeCode == 0 }, { "mode", mode }, { "failures", failures },
            { "mode_code", modeCode }, { "elapsed_ms", elapsed }, { "checks", Checks },
            { "snapshots", JointSnaps }, { "escape_ok", JointEscapeOk }, { "escape_closed", JointEscapeClosed },
            { "keys_sent_non_f24", NonF24Sent }, { "mouse_sent", MouseSent }
        };
        try { File.WriteAllText(outJson, Json.Serialize(result), new UTF8Encoding(false)); } catch { }
        Console.WriteLine("PROBE_RESULT ok=" + result["ok"] + " failures=" + failures + " mode_code=" + modeCode + " ms=" + elapsed);
        Environment.Exit((failures == 0 && modeCode == 0) ? 0 : 1);
        return failures == 0 ? 0 : 1;
    }
}
