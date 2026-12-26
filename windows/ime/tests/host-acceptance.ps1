# AutoIME host acceptance probe (PLAN-073 T-04, V-06).
#
# Verifies the INSTALLED build through real desktop hosts (no fake target):
#   1. a WinForms text box (ordinary TSF client window),
#   2. Windows Notepad driven with hardware-level key events.
# It also checks that Shift+symbol input does not toggle Chinese/English mode
# (the Test-only host bug fixed in f379f58) via %TEMP%\autoime.log.
#
# Quality runs on an isolated EMPTY user data dir (AUTOIME_RIME_USER_DATA_DIR)
# so the acceptance matches the frozen empty-profile baseline instead of the
# user's learned dictionary.
#
# Preconditions (explicit preparation, this script never builds):
#   - the same build is registered: %ProgramFiles%\AutoIME\autoime_ime.dll must
#     match -BuildDll (default: the repo's ime\build\autoime_ime.dll);
#   - %ProgramFiles%\AutoIME\resources contains autoime_words.dict.yaml (0.2.0);
#   - run from an interactive desktop session (windows must be foregroundable).
#   - close existing Notepad windows so the test's new process inherits the
#     isolated profile. Use -SkipNotepad to run only WinForms independently.
#
# Usage:
#   pwsh -NoProfile -File ime\tests\host-acceptance.ps1 [-BuildDll PATH]
#        [-SkipNotepad] [-KeepUserDir] [-NativeIndicator]
# -NativeIndicator -NativeHost WinForms|Notepad -NativeProfile PATH runs one
# complete host case against a prepared profile with an active owner. Enable
# a second keyboard for the Windows brand item.
# The Notepad check may reuse a running instance, using only its scratch tab.
# -ProgrammerCase Menu|Dash|Hint|ContextOn|ContextOff uses the same prepared
# profile and host arguments. Menu requires WinForms and fresh settings.
# Programmer cases require a Notepad process started after the verified build.
# -EnglishCase -NativeHost WinForms|Notepad -NativeProfile PATH runs one
# prepared host with English suggestions enabled and two lmk records.
# -EnglishCoverage EnabledKeys checks host-owned keys and mode changes.
# Disabled and Legacy read prepared profiles with the toggle off or absent.
# A reused Notepad process requires -InstallVerifiedAt from the package setup
# or subsequent installed-binary verification, before that process started.
# -SavedTermProfile PATH checks recall in a fresh WinForms host against an
# isolated directory kept by -NativeIndicator -KeepUserDir.
# -QuickAddRecovery -QuickAddProfile PATH exercises the installed WinForms
# save-and-continue flow against a prepared empty profile with its owner running.
# Exit: 0 all checks passed, 1 a check failed, 2 preparation failed.
param(
  [string]$BuildDll = '',
  [switch]$SkipNotepad,
  [switch]$KeepUserDir,
  [switch]$NativeIndicator,
  [switch]$EnglishCase,
  [switch]$EmojiCase,
  [string]$EmojiEvidence,
  [byte]$EmojiTrigger = 0x71,
  [ValidateSet("Core","Protection","Saved")][string]$EmojiCoverage = "Core",
  [ValidateSet('Selection','EnabledKeys','Disabled','Legacy','ProgrammingVocabulary')][string]$EnglishCoverage = 'Selection',
  [ValidateSet('WinFormsLearn','NotepadSelectLearn','WinFormsSelect','WinFormsStale')][string]$VocabularyStage = 'WinFormsLearn',
  [datetime]$InstallVerifiedAt = [datetime]::MinValue,
  [ValidateSet('WinForms', 'Notepad')][string]$NativeHost,
  [string]$NativeProfile = '',
  [ValidateSet('Menu','Dash','Hint','ContextOn','ContextOff','StrokeKeys','StrokeMouse','StrokeCancel','StrokeReadOnly')][string]$ProgrammerCase,
  [switch]$QuickAddRecovery,
  [string]$QuickAddProfile = '',
  [string]$IndicatorEvidence = '',
  [string]$SavedTermProfile = '',
  [switch]$AiAssistant,
  [string]$StagedInstallDir = '',
  [string]$LocalProviderStats = '',
  [string]$RemoteProviderStats = '',
  [string]$PrebuiltHostHelperDll = '',
  [switch]$QuickLookup,
  [string]$QuickLookupCase = 'A',
  [string]$LookupInstallJson = '',
  [string]$LookupBroker = '',
  [string]$LookupProbeExe = '',
  [switch]$VoiceCleanup,
  [string]$VoiceSampleWav = '',
  [string]$VoiceExpectedText = '',
  [string]$VoiceTidiedText = '明天上午九点在会议室准时讨论进度'
)

$suiteWatch = [Diagnostics.Stopwatch]::StartNew()
# F-01: Notepad snapshots its environment at Start-Process. Set sim WAV env in
# the top-level script scope BEFORE launching Notepad so Notepad's worker also
# replays the authorized WAV and never opens a real microphone.
$priorSimWavEnv = $env:AUTOIME_VOICE_SIM_WAV
$priorSimStepEnv = $env:AUTOIME_VOICE_SIM_STEP_MS
if ($VoiceCleanup) {
  if (-not $VoiceSampleWav -or -not (Test-Path -LiteralPath $VoiceSampleWav)) {
    throw 'VoiceCleanup requires an existing -VoiceSampleWav before host process launch'
  }
  $env:AUTOIME_VOICE_SIM_WAV = $VoiceSampleWav
  $env:AUTOIME_VOICE_SIM_STEP_MS = '8'
}

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
if ($ProgrammerCase -like 'Stroke*' -and !$PrebuiltHostHelperDll) {
  throw 'Run prepare-host-helper.ps1 first and pass -PrebuiltHostHelperDll'
}
if ($PrebuiltHostHelperDll) {
  if (-not (Test-Path -LiteralPath $PrebuiltHostHelperDll)) {
    throw "Prebuilt HostAccept helper DLL missing (run Prepare first): $PrebuiltHostHelperDll"
  }
  Add-Type -LiteralPath $PrebuiltHostHelperDll
} else {
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
using System.Collections.Generic;
public static class HostAccept {
  [ComImport, Guid("71C6E74C-0F28-11D8-A82A-00065B84435C"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface ProfileManager {
    [PreserveSig] int ActivateProfile(uint type, ushort language, ref Guid cls, ref Guid profile, IntPtr layout, uint flags);
  }
  public static int ActivateAutoInput() {
    var manager = (ProfileManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
    try {
      var cls = new Guid("02E1E367-4389-429E-B13C-483EB5555D37");
      var profile = new Guid("E8713320-7AE4-40D8-9850-AF2EA17AFD00");
      return manager.ActivateProfile(1, 0x0804, ref cls, ref profile, IntPtr.Zero, 0x10000004);
    } finally { Marshal.ReleaseComObject(manager); }
  }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
  [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr hwnd);
  [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr hwnd, uint flags);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr CreateWindowExW(uint exStyle, string cls, string text, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern bool SetWindowText(IntPtr hwnd, string text);
  [DllImport("user32.dll")] public static extern bool DestroyWindow(IntPtr hwnd);
  public static IntPtr CreatePasswordEdit(IntPtr parent) {
    return CreateWindowExW(0, "EDIT", "", 0x50000020u, 10, 10, 320, 30, parent, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
  }
  public static string TextOf(IntPtr hwnd) {
    var sb = new StringBuilder(512);
    int n = GetWindowTextLengthRaw(hwnd);
    GetWindowText(hwnd, sb, Math.Max(sb.Capacity, n + 8));
    return sb.ToString();
  }
  [DllImport("user32.dll", EntryPoint="GetWindowTextLengthW")] static extern int GetWindowTextLengthRaw(IntPtr hwnd);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  // Diagnostic only, separate from the real host oracles. No cross-process
  // hooks. A private WM_APP ping checks the queue without synthesizing text.
  [StructLayout(LayoutKind.Sequential)]
  struct DeliveryKey { public ushort vk, scan; public uint flags, time; public UIntPtr extra; }
  [StructLayout(LayoutKind.Explicit, Size=40)]
  struct DeliveryInput {
    [FieldOffset(0)] public uint type;
    [FieldOffset(8)] public DeliveryKey key;
  }
  [StructLayout(LayoutKind.Sequential)]
  struct DeliveryMessage {
    public IntPtr window;
    public uint message;
    public UIntPtr wParam;
    public IntPtr lParam;
    public uint time;
    public int x, y;
    public uint reserved;
  }
  [DllImport("user32.dll", SetLastError=true)]
  static extern uint SendInput(uint count, DeliveryInput[] events, int size);
  [DllImport("imm32.dll")] static extern bool ImmDisableIME(uint threadId);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
  static extern IntPtr GetModuleHandleW(string moduleName);
  public static bool AutoInputLoaded() { return GetModuleHandleW("autoime_ime.dll") != IntPtr.Zero; }
  // Call only from the standalone diagnostic, before WinForms creates any
  // windows. ImeMode.Disable alone can still activate the installed TIP.
  public static bool IsolateDeliveryThread() {
    return !AutoInputLoaded() && ImmDisableIME(GetCurrentThreadId());
  }
  public static bool HasHostDesktop() {
    if (!Environment.UserInteractive) return false;
    uint pid;
    if (GetWindowThreadProcessId(GetForegroundWindow(), out pid) == 0 || pid == 0) return false;
    try {
      using (var foreground = System.Diagnostics.Process.GetProcessById((int)pid)) {
        string name = foreground.ProcessName;
        return name.Length > 0 && !name.Equals("LockApp", StringComparison.OrdinalIgnoreCase)
            && !name.Equals("LogonUI", StringComparison.OrdinalIgnoreCase);
      }
    } catch (ArgumentException) { return false; }
      catch (InvalidOperationException) { return false; }
      catch (System.ComponentModel.Win32Exception) { return false; }
  }
  [DllImport("user32.dll")] static extern IntPtr GetActiveWindow();
  [DllImport("user32.dll")] static extern short GetAsyncKeyState(int vk);
  [DllImport("user32.dll")] static extern uint GetQueueStatus(uint mask);
  [DllImport("user32.dll")] static extern bool GetLastInputInfo([In, Out] int[] info);
  [DllImport("user32.dll", EntryPoint="PeekMessageW")]
  static extern bool PeekDelivery(out DeliveryMessage msg, IntPtr window, uint first, uint last, uint mode);
  public static bool QueueControl(IntPtr form) {
    const uint ping = 0x8000 + 29;
    DeliveryMessage msg;
    return PostMessage(form, ping, IntPtr.Zero, IntPtr.Zero) &&
           PeekDelivery(out msg, form, ping, ping, 1) && msg.window == form && msg.message == ping;
  }
  public static bool PendingKeys() { return (GetQueueStatus(1) & 0x10000) != 0; }
  public static int InputTick() {
    int[] data = {8, 0};
    return GetLastInputInfo(data) ? data[1] : -1;
  }
  public static bool ProbeFocused(IntPtr form, IntPtr edit) {
    if (form == IntPtr.Zero || edit == IntPtr.Zero || GetForegroundWindow() != form ||
        GetActiveWindow() != form || GetFocus() != edit) return false;
    foreach (int vk in new int[]{16,17,18,91,92}) if (GetAsyncKeyState(vk) < 0) return false;
    return true;
  }
  public static int ProbePair(IntPtr form, IntPtr edit, bool legacy) {
    if (IntPtr.Size != 8) throw new PlatformNotSupportedException("x64 required");
    var events = new DeliveryInput[2];
    events[0].type = 1;
    events[0].key.vk = 0x42;
    events[1] = events[0];
    events[1].key.flags = 2;
    if (!ProbeFocused(form, edit) || AutoInputLoaded() || PendingKeys()) return -1;
    if (legacy) {
      keybd_event(0x42, 0, 0, UIntPtr.Zero);
      keybd_event(0x42, 0, 2, UIntPtr.Zero);
      return -2; // keybd_event does not report an insertion count
    }
    return (int)SendInput(2, events, Marshal.SizeOf(typeof(DeliveryInput)));
  }
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int max);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool attach);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr GetFocus();
  [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr context);
  [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr window, int id);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr wParam, IntPtr lParam, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll", CharSet=CharSet.Unicode, EntryPoint="SendMessageTimeoutW")] static extern IntPtr SendText(IntPtr window, uint message, IntPtr wParam, string text, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll", CharSet=CharSet.Unicode, EntryPoint="SendMessageTimeoutW")] static extern IntPtr ReadText(IntPtr window, uint message, IntPtr wParam, StringBuilder text, uint flags, uint timeout, out IntPtr result);
  public static string QuickAddStatus(IntPtr dialog) {
    IntPtr status = GetDlgItem(dialog, 104), result;
    var text = new StringBuilder(300);
    return status != IntPtr.Zero && ReadText(status, 0x000D, (IntPtr)text.Capacity, text, 2, 500, out result) != IntPtr.Zero
      ? text.ToString() : String.Empty;
  }
  public static bool SubmitQuickAdd(IntPtr dialog, string term) {
    IntPtr edit = GetDlgItem(dialog, 101), save = GetDlgItem(dialog, 110), result;
    return dialog == GetForegroundWindow() && edit != IntPtr.Zero && save != IntPtr.Zero &&
      SendText(edit, 0x000C, IntPtr.Zero, term, 2, 500, out result) != IntPtr.Zero &&
      result != IntPtr.Zero && PostMessage(save, 0x00F5, IntPtr.Zero, IntPtr.Zero);
  }
  public static int ReadCheck(IntPtr window, int id) {
    IntPtr control = GetDlgItem(window, id), result;
    if (control == IntPtr.Zero || SendMessageTimeout(control, 0x00F0, IntPtr.Zero, IntPtr.Zero, 2, 500, out result) == IntPtr.Zero)
      return -1;
    return result.ToInt32();
  }
  [DllImport("user32.dll")] static extern int GetMenuItemCount(IntPtr menu);
  [DllImport("user32.dll")] static extern uint GetMenuState(IntPtr menu, uint index, uint flags);
  public static bool PopupChecked(IntPtr popup, uint index) {
    IntPtr menu = PopupMenu(popup);
    uint state = menu == IntPtr.Zero ? uint.MaxValue : GetMenuState(menu, index, 0x400);
    return state != uint.MaxValue && (state & 8) != 0;
  }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetMenuString(IntPtr menu, uint index, StringBuilder text, int size, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct Rect { public int left, top, right, bottom; }
  [DllImport("user32.dll")] static extern bool GetMenuItemRect(IntPtr window, IntPtr menu, uint index, out Rect rect);
  static IntPtr PopupMenu(IntPtr popup) {
    IntPtr menu;
    return SendMessageTimeout(popup, 0x01E1, IntPtr.Zero, IntPtr.Zero, 2, 500, out menu) == IntPtr.Zero
      ? IntPtr.Zero : menu;
  }
  public static string[] PopupLabels(IntPtr popup) {
    IntPtr menu = PopupMenu(popup);
    if (menu == IntPtr.Zero) return new string[0];
    var labels = new List<string>();
    for (uint index = 0; index < GetMenuItemCount(menu); index++) {
      var text = new StringBuilder(180);
      if (GetMenuString(menu, index, text, text.Capacity, 0x400) > 0) labels.Add(text.ToString());
    }
    return labels.ToArray();
  }
  public static bool ClickPopupItem(IntPtr popup, uint index) {
    IntPtr menu = PopupMenu(popup);
    Rect rect;
    if (menu == IntPtr.Zero || !GetMenuItemRect(IntPtr.Zero, menu, index, out rect) ||
        rect.right <= rect.left || rect.bottom <= rect.top ||
        !SetCursorPos((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2)) return false;
    mouse_event(0x02, 0, 0, 0, UIntPtr.Zero);
    mouse_event(0x04, 0, 0, 0, UIntPtr.Zero);
    return true;
  }
  [StructLayout(LayoutKind.Sequential)] public struct GuiState {
    public uint size, flags;
    public IntPtr active, focus, capture, menuOwner, moveSize, caret;
    public int left, top, right, bottom;
  }
  [DllImport("user32.dll")] static extern bool GetGUIThreadInfo(uint thread, ref GuiState state);
  public static GuiState Gui(IntPtr h) {
    uint pid;
    var s = new GuiState { size = (uint)Marshal.SizeOf(typeof(GuiState)) };
    GetGUIThreadInfo(GetWindowThreadProcessId(h, out pid), ref s);
    return s;
  }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder name, int max);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr h, string name);
  [StructLayout(LayoutKind.Sequential)] public struct StrokePoint { public int x, y; }
  [DllImport("user32.dll", EntryPoint="WindowFromPoint")] public static extern IntPtr StrokeWindowFromPoint(StrokePoint p);
  public static IntPtr FindAiPanel(uint processId) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, _) => {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (pid != processId || !IsWindowVisible(h)) return true;
      var name = new StringBuilder(80);
      GetClassName(h, name, name.Capacity);
      if (name.ToString() != "AutoIMECandidateWindow" || GetProp(h, "AutoInputAiExpanded") == IntPtr.Zero) return true;
      found = h; return false;
    }, IntPtr.Zero);
    return found;
  }
  public static int AiState(uint processId) {
    var h = FindAiPanel(processId);
    if (h == IntPtr.Zero) return -1;
    return (int)GetProp(h, "AutoInputAiState").ToInt64();
  }
  public static IntPtr FindVoicePanel(uint processId) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, _) => {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (pid != processId || !IsWindowVisible(h)) return true;
      var name = new StringBuilder(80);
      GetClassName(h, name, name.Capacity);
      if (name.ToString() != "AutoIMECandidateWindow" || GetProp(h, "AutoInputVoiceState") == IntPtr.Zero) return true;
      found = h; return false;
    }, IntPtr.Zero);
    return found;
  }
  public static int VoiceState(uint processId) {
    var h = FindVoicePanel(processId);
    if (h == IntPtr.Zero) return -1;
    return (int)GetProp(h, "AutoInputVoiceState").ToInt64();
  }
  public static IntPtr VisibleCandidate(uint processId, bool expanded) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, _) => {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (pid != processId || !IsWindowVisible(h)) return true;
      var name = new StringBuilder(80);
      GetClassName(h, name, name.Capacity);
      if (name.ToString() != "AutoIMECandidateWindow" ||
          (GetProp(h, "AutoInputEmojiExpanded") != IntPtr.Zero) != expanded) return true;
      found = h;
      return false;
    }, IntPtr.Zero);
    return found;
  }
  public static IntPtr VisibleCandidate(uint processId) {
    return VisibleCandidate(processId, false);
  }
  public static bool HasVisibleCandidate(uint processId) {
    return VisibleCandidate(processId) != IntPtr.Zero;
  }
  [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr window);
  [DllImport("user32.dll", EntryPoint="GetClientRect")] static extern bool ClientBounds(IntPtr h, out Rect region);
  [DllImport("user32.dll", EntryPoint="GetWindowRect")] public static extern bool ScreenBounds(IntPtr h, out Rect region);
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
  public static bool PopupMouse(IntPtr window, bool down, uint dipX, uint dipY) {
    if (window == IntPtr.Zero) return false;
    uint dpi = GetDpiForWindow(window);
    var coords = (IntPtr)((dipX * dpi / 96) | ((dipY * dpi / 96) << 16));
    IntPtr result;
    return SendMessageTimeout(window, down ? 0x201u : 0x202u, IntPtr.Zero,
        coords, 2, 500, out result) != IntPtr.Zero;
  }
  public static bool ClickToolEmoji(IntPtr window) {
    if (window == IntPtr.Zero) return false;
    Rect bounds;
    if (!ClientBounds(window, out bounds)) return false;
    uint dpi = GetDpiForWindow(window);
    uint x = (uint)bounds.right - 24 * dpi / 96, y = 14 * dpi / 96;
    IntPtr result;
    var coords = (IntPtr)(x | (y << 16));
    return SendMessageTimeout(window, 0x201u, IntPtr.Zero, coords, 2, 500, out result) != IntPtr.Zero &&
      SendMessageTimeout(window, 0x202u, IntPtr.Zero, coords, 2, 500, out result) != IntPtr.Zero;
  }
  public static bool CandidateMouse(IntPtr window, bool down) {
    if (window == IntPtr.Zero) return false;
    uint dpi = GetDpiForWindow(window);
    uint x = 35 * dpi / 96, y = 74 * dpi / 96;
    IntPtr result;
    return SendMessageTimeout(window, down ? 0x201u : 0x202u, IntPtr.Zero,
      (IntPtr)(x | (y << 16)), 2, 500, out result) != IntPtr.Zero;
  }
  public static bool HasModeHint(uint processId, string title) {
    bool found = false;
    EnumWindows((h, _) => {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (pid != processId || !IsWindowVisible(h)) return true;
      var name = new StringBuilder(80);
      GetClassName(h, name, name.Capacity);
      if (name.ToString() != "AutoInputModeHint") return true;
      GetWindowText(h, name, name.Capacity);
      found = String.IsNullOrEmpty(title) || name.ToString() == title;
      return !found;
    }, IntPtr.Zero);
    return found;
  }
  public static List<string> VisibleWindows() {
    var r = new List<string>();
    EnumWindows((h, l) => {
      if (IsWindowVisible(h)) {
        var sb = new StringBuilder(300);
        GetWindowText(h, sb, 300);
        uint pid; GetWindowThreadProcessId(h, out pid);
        if (sb.Length > 0) r.Add(pid + "|" + h.ToInt64() + "|" + sb.ToString());
      }
      return true;
    }, IntPtr.Zero);
    return r;
  }
}
"@
}


if ($NativeIndicator -or $QuickAddRecovery -or $ProgrammerCase -or $AiAssistant -or $VoiceCleanup) {
  [void][HostAccept]::SetProcessDpiAwarenessContext([IntPtr](-4))
}

$KEYUP = 0x0002
$script:checks = 0
$script:failures = 0
function Check([bool]$condition, [string]$name) {
  $script:checks++
  if ($condition) { Write-Host "PASS $name" }
  else { $script:failures++; Write-Host "FAIL $name" }
}
function Tap([byte]$vk, [bool]$shift = $false, [int]$delayMs = 60) {
  if ($shift) { [HostAccept]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero) }
  [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
  if ($shift) { [HostAccept]::keybd_event(0x10, 0, $KEYUP, [UIntPtr]::Zero) }
  if ($delayMs -gt 0) { Start-Sleep -Milliseconds $delayMs }
}
function Tap-CtrlShift([byte]$vk, [int]$delayMs = 40) {
  [HostAccept]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x10, 0, $KEYUP, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x11, 0, $KEYUP, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds $delayMs
}
function Tap-Ctrl([byte]$vk, [int]$delayMs = 40) {
  [HostAccept]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x11, 0, $KEYUP, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds $delayMs
}
function Type-Letters([string]$text) {
  foreach ($ch in $text.ToCharArray()) {
    $up = [char]::ToUpperInvariant($ch)
    if ($up -ge 'A' -and $up -le 'Z') { Tap ([byte][char]$up) }
    else { throw "unmapped char: $ch" }
  }
}
function Get-TestVk([char]$ch) {
  switch ([string]$ch) {
    '-' { return [byte]0xBD }
    '.' { return [byte]0xBE }
    '/' { return [byte]0xBF }
  }
  $up = [char]::ToUpperInvariant($ch)
  if (($up -ge 'A' -and $up -le 'Z') -or ($up -ge '0' -and $up -le '9')) {
    return [byte]$up
  }
  throw "unmapped char: $ch"
}
# Case-preserving variant: uppercase characters are sent with Shift, exactly
# like a user typing an explicit English trigger code (PLAN-078 T-05).
function Type-Code([string]$text) {
  foreach ($ch in $text.ToCharArray()) {
    $up = [char]::ToUpperInvariant($ch)
    if ($up -ge 'A' -and $up -le 'Z') {
      Tap ([byte][char]$up) -Shift:([char]::IsUpper($ch))
    } else { throw "unmapped char: $ch" }
  }
}
function ToggleIme {
  [HostAccept]::keybd_event(0x5B, 0, 0, [UIntPtr]::Zero)               # LWin
  Tap 0x20                                                             # Space
  [HostAccept]::keybd_event(0x5B, 0, $KEYUP, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 400
}
# PLAN-078 T-07 safety: Windows refuses SetForegroundWindow from a background
# process. Attach to the current foreground thread, bring the target up and
# re-check; the caller MUST verify the foreground window before typing so keys
# can never leak into an unrelated application.
function Force-Foreground([IntPtr]$h) {
  if ($h -eq [IntPtr]::Zero) { return $false }
  $myThread = [HostAccept]::GetCurrentThreadId()
  # Windows' foreground lock makes a single attempt unreliable; retry briefly
  # with a fresh attach each time and re-check the actual foreground window.
  for ($attempt = 0; $attempt -lt 6; $attempt++) {
    if ([HostAccept]::GetForegroundWindow() -eq $h) { return $true }
    $pidHolder = 0
    $fgThread = [HostAccept]::GetWindowThreadProcessId([HostAccept]::GetForegroundWindow(), [ref]$pidHolder)
    $attach = $false
    if ($fgThread -ne 0 -and $fgThread -ne $myThread) {
      $attach = [HostAccept]::AttachThreadInput($myThread, $fgThread, $true)
    }
    try {
      if ([HostAccept]::IsIconic($h)) { [void][HostAccept]::ShowWindow($h, 9) }  # SW_RESTORE
      [void][HostAccept]::BringWindowToTop($h)
      [void][HostAccept]::SetForegroundWindow($h)
    } finally {
      if ($attach) { [void][HostAccept]::AttachThreadInput($myThread, $fgThread, $false) }
    }
    Start-Sleep -Milliseconds 150
  }
  return ([HostAccept]::GetForegroundWindow() -eq $h)
}
function Assert-Foreground([IntPtr]$h, [string]$what) {
  if (Force-Foreground $h) { return $true }
  Write-Host "[host] SAFETY: $what is not the foreground window; refusing to type"
  Check $false "$what holds the foreground before typing"
  return $false
}
function LogCount([string]$token) {
  $path = Join-Path $env:TEMP 'autoime.log'
  if (-not (Test-Path $path)) { return 0 }
  return @(Select-String -Path $path -Pattern $token -SimpleMatch).Count
}
function Pump([int]$ms) {
  if ($EnglishCoverage -eq 'ProgrammingVocabulary') {
    # Do not turn a 3 ms readback poll into a 35 ms stall. Pump the final
    # messages too. Keep the full requested dwell and wall-clock budget.
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
      [System.Windows.Forms.Application]::DoEvents()
      $left = $ms - $timer.ElapsedMilliseconds
      if ($left -gt 0) { [Threading.Thread]::Sleep([int][Math]::Min(8L, $left)) }
    } while ($left -gt 0)
    return
  }
  $until = [Environment]::TickCount64 + $ms
  do {
    [System.Windows.Forms.Application]::DoEvents()
    Start-Sleep -Milliseconds 35
  } while ([Environment]::TickCount64 -lt $until)
}
function Get-InputIndicators {
  $bar = [HostAccept]::FindWindow('Shell_TrayWnd', $null)
  if ($bar -eq [IntPtr]::Zero) { return }
  $root = [Windows.Automation.AutomationElement]::FromHandle($bar)
  $condition = [Windows.Automation.PropertyCondition]::new(
    [Windows.Automation.AutomationElement]::AutomationIdProperty, 'SystemTrayIcon')
  foreach ($element in $root.FindAll([Windows.Automation.TreeScope]::Descendants, $condition)) {
    $current = $element.Current
    if ($current.Name -match 'AutoInput|输入指示|输入法已禁用|Input Indicator|IME (is )?disabled') {
      [pscustomobject]@{ Name = $current.Name; Bounds = $current.BoundingRectangle }
    }
  }
}
function Wait-NativeMode([string]$mode) {
  $deadline = [Environment]::TickCount64 + 700
  do {
    Pump 45
    if (@(Get-InputIndicators | Where-Object Name -Match "AutoInput.*$mode$").Count -eq 1) { return $true }
  } while ([Environment]::TickCount64 -lt $deadline)
  return $false
}
function Click-Mode([string]$mode, [bool]$right = $false) {
  $matches = @(Get-InputIndicators | Where-Object Name -Match "AutoInput.*$mode$")
  if ($matches.Count -ne 1 -or $matches[0].Bounds.IsEmpty) { return $false }
  $rect = $matches[0].Bounds
  if (-not [HostAccept]::SetCursorPos([int]($rect.X + $rect.Width / 2), [int]($rect.Y + $rect.Height / 2))) {
    return $false
  }
  $down = if ($right) { 0x08 } else { 0x02 }
  [HostAccept]::mouse_event($down, 0, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::mouse_event($down * 2, 0, 0, 0, [UIntPtr]::Zero)
  return $true
}
function Save-IndicatorImage([string]$name, $items) {
  $rects = @($items | Where-Object Name -Match 'AutoInput' | ForEach-Object Bounds)
  if (-not $IndicatorEvidence -or $rects.Count -ne 2) { return }
  $left = [int]($rects.X | Measure-Object -Minimum).Minimum
  $top = [int]($rects.Y | Measure-Object -Minimum).Minimum
  $right = [int]($rects.Right | Measure-Object -Maximum).Maximum
  $bottom = [int]($rects.Bottom | Measure-Object -Maximum).Maximum
  $bitmap = [Drawing.Bitmap]::new($right - $left, $bottom - $top)
  $drawing = [Drawing.Graphics]::FromImage($bitmap)
  try {
    $drawing.CopyFromScreen($left, $top, 0, 0, $bitmap.Size)
    $bitmap.Save((Join-Path $IndicatorEvidence "$name.png"), [Drawing.Imaging.ImageFormat]::Png)
  } finally {
    $drawing.Dispose()
    $bitmap.Dispose()
  }
}
function Use-NativeMenu([IntPtr]$hostWindow, [IntPtr]$initial, [int]$choice = 0, [int]$settleMs = 700) {
  $ready = [Threading.ManualResetEventSlim]::new($false)
  $menuJob = Start-ThreadJob -ArgumentList $hostWindow,$initial,$ready,${function:Get-InputIndicators}.ToString(),$choice -ScriptBlock {
    param($window,$focus,$ready,$indicatorFunction,$choice)
    Set-Item Function:Get-InputIndicators ([scriptblock]::Create($indicatorFunction))
    $settings = $false; $quick = $false; $foreground = $false; $keptFocus = $false
    $activeIcon = $false; $disabled = $false; $programmerChecked = $false; $clicked = $false
    $ready.Set()
    $deadline = [Environment]::TickCount64 + 3500
    do {
      Start-Sleep -Milliseconds 60
      $popup = [HostAccept]::FindWindow('#32768', $null)
      if ($popup -eq [IntPtr]::Zero -or -not [HostAccept]::IsWindowVisible($popup)) { continue }
      $targetPid = 0; $popupPid = 0
      [void][HostAccept]::GetWindowThreadProcessId($window, [ref]$targetPid)
      [void][HostAccept]::GetWindowThreadProcessId($popup, [ref]$popupPid)
      if ($popupPid -ne $targetPid) { continue }
      $labels = @([HostAccept]::PopupLabels($popup))
      $settings = @($labels -like '*输入设置*').Count -eq 1
      $quick = @($labels -like '*添加到个人词库*').Count -eq 1
      if (-not ($settings -and $quick)) { continue }
      $foreground = [HostAccept]::GetForegroundWindow() -eq $window
      if ($labels.Count -ge 3 -and $labels[2] -eq '程序员模式') {
        $programmerChecked = [HostAccept]::PopupChecked($popup, 2)
      }
      $keptFocus = [HostAccept]::Gui($window).focus -eq $focus
      if (-not $foreground) { break }
      try {
        $items = @(Get-InputIndicators)
        $activeIcon = @($items | Where-Object Name -Match 'AutoInput.*中文$').Count -eq 1
        $disabled = @($items | Where-Object Name -Match '输入法.*禁用|IME (is )?disabled').Count -gt 0
      } finally {
        if ([HostAccept]::GetForegroundWindow() -eq $window) {
          $clicked = $choice -ne 0 -and [HostAccept]::ClickPopupItem($popup, $choice - 1)
          if (!$clicked) {
            [HostAccept]::keybd_event(0x1B, 0, 0, [UIntPtr]::Zero)
            [HostAccept]::keybd_event(0x1B, 0, 2, [UIntPtr]::Zero)
          }
        }
      }
      break
    } while ([Environment]::TickCount64 -lt $deadline)
    [pscustomobject]@{ clicked=$clicked; labels=$labels; settings=$settings; quick=$quick; foreground=$foreground; focus=$keptFocus; activeIcon=$activeIcon; disabled=$disabled; programmerChecked=$programmerChecked }
  }
  try {
    if (-not $ready.Wait(2500) -or [HostAccept]::GetForegroundWindow() -ne $hostWindow) { return }
    if (-not (Click-Mode '中文' $true)) { return }
    Pump $settleMs
    # WinForms runs its own popup message loop inside Pump.
    Receive-Job $menuJob -Wait
  } finally {
    Remove-Job $menuJob -Force
    $ready.Dispose()
  }
}

function Test-ProgrammerCase([IntPtr]$window, [scriptblock]$readText, [scriptblock]$clearText) {
  if (-not (Assert-Foreground $window 'programmer test')) { return }
  $focus = [HostAccept]::Gui($window).focus
  $hostPid = 0
  [void][HostAccept]::GetWindowThreadProcessId($window, [ref]$hostPid)
  function Send-ProgrammerKey([byte]$key, [bool]$shift = $false) {
    if ([HostAccept]::GetForegroundWindow() -ne $window -or [HostAccept]::Gui($window).focus -ne $focus) {
      throw 'Programmer test lost the original text box; no key sent'
    }
    Tap $key -Shift:$shift -DelayMs 24
    Pump 45
  }
  & $clearText
  if ($ProgrammerCase -like 'Stroke*') {
    . (Join-Path $PSScriptRoot 'stroke-host.ps1')
    Test-StrokeHost $window $focus $hostPid $readText
    return
  }
  switch ($ProgrammerCase) {
    'Menu' {
      $engine = Join-Path $env:ProgramFiles 'AutoIME/autoime_engine.exe'
      $initial = & $engine --settings-get | ConvertFrom-Json
      $menu = Use-NativeMenu $window $focus 3 250
      Check ($menu.programmerChecked -and $menu.foreground -and $menu.focus) 'fresh native menu shows Programmer Mode checked and preserves focus'
      Pump 100
      $off = & $engine --settings-get | ConvertFrom-Json
      Check ($off.via -eq 'owner' -and $off.programmer_mode -eq 0 -and $off.generation -eq ($initial.generation + 1)) 'menu toggle writes only one saved off transition'
      Send-ProgrammerKey 0xBF
      Send-ProgrammerKey 0x31
      Check ((& $readText) -ceq '、1' -or (& $readText) -ceq '、') 'disabled programmer mode keeps Chinese slash punctuation'
      & $clearText
      $menu = Use-NativeMenu $window $focus 3 250
      Check ($menu.labels -contains '程序员模式' -and -not $menu.programmerChecked) 'reopened native menu reads the saved off state'
      Pump 100
      $on = & $engine --settings-get | ConvertFrom-Json
      Check ($on.programmer_mode -eq 1 -and $on.generation -eq ($off.generation + 1) -and
          $on.traditional -eq $initial.traditional -and $on.full_width -eq $initial.full_width -and
          $on.ascii_punct -eq $initial.ascii_punct) 'menu re-enables Programmer Mode and preserves other settings'
      Send-ProgrammerKey 0xBF
      Send-ProgrammerKey 0xBD $true
      Check ((& $readText) -ceq '/_') 'enabled programmer mode commits literal slash and underscore'
    }
    'Dash' {
      Send-ProgrammerKey 0xBD
      Check ((& $readText) -ceq '-') 'single dash is immediately visible'
      Send-ProgrammerKey 0xBD
      Check ((& $readText) -ceq '--' -and [HostAccept]::HasVisibleCandidate($hostPid)) 'second dash stays literal and opens the alternate candidate'
      Send-ProgrammerKey 0x32
      Check ((& $readText) -ceq '——') "selecting candidate 2 replaces the pair exactly once (actual [$(& $readText)])"
      & $clearText
      foreach ($ch in '--help'.ToCharArray()) { Send-ProgrammerKey (Get-TestVk $ch) }
      Check ((& $readText) -ceq '--help') 'command-line flag is immediately literal in Chinese mode'
      & $clearText
      Send-ProgrammerKey 0xBD
      Send-ProgrammerKey 0xBD
      Send-ProgrammerKey 0x1B
      Send-ProgrammerKey 0x32
      Check ((& $readText) -ceq '--2' -and -not [HostAccept]::HasVisibleCandidate($hostPid)) 'Esc invalidates the candidate and keeps the literal text'
      & $clearText
      $menu = Use-NativeMenu $window $focus 4 250
      Check ($menu.labels -contains '插入符号…' -and [HostAccept]::HasVisibleCandidate($hostPid)) 'native symbol entry is available separately from slash'
      Send-ProgrammerKey 0x33
      Check ((& $readText) -ceq '√') 'explicit symbol entry commits the selected symbol'
    }
    'Hint' {
      Send-ProgrammerKey 0xA0
      Check ((Wait-NativeMode '英文') -and [HostAccept]::HasModeHint($hostPid, '英文')) 'bare Shift shows the confirmed English state'
      Check ([HostAccept]::GetForegroundWindow() -eq $window -and [HostAccept]::Gui($window).focus -eq $focus) 'mode hint does not take focus'
      Pump 920
      Check (-not [HostAccept]::HasModeHint($hostPid, $null)) 'English mode hint dismisses itself'
      Send-ProgrammerKey 0xA0
      Check ((Wait-NativeMode '中文') -and [HostAccept]::HasModeHint($hostPid, '中文')) 'second bare Shift shows the confirmed Chinese state'
      Pump 920
      Send-ProgrammerKey 0x31 $true
      Check (-not [HostAccept]::HasModeHint($hostPid, $null) -and (Wait-NativeMode '中文')) 'Shift combination has no hint or mode change'
    }
    { $_ -in 'ContextOn','ContextOff' } {
      $engine = Join-Path $env:ProgramFiles 'AutoIME/autoime_engine.exe'
      $mode = if ($ProgrammerCase -eq 'ContextOn') { 1 } else { 0 }
      $saved = & $engine --settings-get | ConvertFrom-Json
      Check ($saved.programmer_mode -eq $mode) "isolated owner uses programmer_mode=$mode"
      foreach ($code in 'auto-shell','auto/shell','auto.at','5.4','12.34') {
        & $clearText
        $prefix = ''
        foreach ($ch in $code.ToCharArray()) {
          Send-ProgrammerKey (Get-TestVk $ch)
          $prefix += $ch
          if ($ch -eq '.' -and $code[0] -ne 'a') {
            Check ((& $readText) -ceq $prefix) "ASCII decimal is visible immediately at $prefix"
          }
        }
        if ($code[0] -eq 'a') { Send-ProgrammerKey 0x0D }
        Check ((& $readText) -ceq $code) "Chinese mode commits $code exactly"
      }
      & $clearText
      foreach ($ch in 'nihao'.ToCharArray()) { Send-ProgrammerKey (Get-TestVk $ch) }
      Send-ProgrammerKey 0x31
      Send-ProgrammerKey 0xBE
      Check ((& $readText) -ceq '你好。') 'Chinese candidate selection and sentence punctuation still work'
    }
  }
}
function Test-QuickAddRecovery($form, $box) {
  $term = '奥司他韦'
  $prefix = '基线 '
  $window = $form.Handle
  $focus = $box.Handle
  $box.Text = $prefix
  $box.SelectionStart = $prefix.Length
  if (-not (Assert-Foreground $window 'WinForms before quick add')) { return }
  [void]$box.Focus()
  if ([HostAccept]::GetFocus() -ne $focus -or
      [HostAccept]::FindWindow('AutoInputQuickAddWindow', '添加到个人词库') -ne [IntPtr]::Zero) {
    Check $false 'scoped quick-add target'
    return
  }
  $menu = Use-NativeMenu $window $focus 2 230
  $open = [Diagnostics.Stopwatch]::StartNew()
  do {
    $dialog = [HostAccept]::FindWindow('AutoInputQuickAddWindow', '添加到个人词库')
    if ($dialog -ne [IntPtr]::Zero -and [HostAccept]::GetForegroundWindow() -eq $dialog) { break }
    Pump 40
  } while ($open.ElapsedMilliseconds -lt 800)
  if (-not $menu.quick -or $dialog -eq [IntPtr]::Zero -or [HostAccept]::GetForegroundWindow() -ne $dialog) {
    Check $false 'WinForms opens its quick-add dialog from the native menu'
    return
  }
  $saved = $false
  try {
    Check ([HostAccept]::SubmitQuickAdd($dialog, $term)) 'WinForms submits one quick-add term'
    $terms = Join-Path $script:USER_DIR 'autoime_personal.dict.yaml'
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
      Pump 40
      $status = [HostAccept]::QuickAddStatus($dialog)
    } while ($watch.ElapsedMilliseconds -lt 4500 -and $status -notlike '已加入个人词库并核验召回*')
    Write-Host "[quick-add] save_ms=$($watch.ElapsedMilliseconds) status=[$status]"
    $saved = $status -like '已加入个人词库并核验召回*' -and (Test-Path -LiteralPath $terms) -and
        @(Select-String -LiteralPath $terms -Pattern "^$term\s").Count -eq 1
    Check $saved 'WinForms save completes and stores exactly one entry'
  } finally {
    [void][HostAccept]::PostMessage($dialog, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    Pump 120
  }
  if (-not $saved -or -not (Assert-Foreground $window 'same WinForms after quick add')) { return }
  $same = [HostAccept]::GetFocus() -eq $focus -and $box.Text -ceq $prefix -and
      $box.SelectionStart -eq $prefix.Length -and $box.SelectionLength -eq 0
  Check $same "WinForms keeps the original text box, text and caret (HWND $focus)"
  if (-not $same) { return }

  foreach ($code in @('aositawei','astw','asitw')) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    for ($index = 0; $index -lt $code.Length; $index++) {
      if ([HostAccept]::GetForegroundWindow() -ne $window -or [HostAccept]::GetFocus() -ne $focus) {
        Check $false "WinForms keeps the text box before typing $code"
        return
      }
      Tap (Get-TestVk $code[$index]) -DelayMs 24
      [System.Windows.Forms.Application]::DoEvents()
      if ($code -eq 'aositawei' -and $index -eq 0) {
        Pump 45
        Check ([HostAccept]::HasVisibleCandidate($PID)) 'first key immediately starts Chinese composition in the same box'
      }
    }
    Pump 60
    $preedit = $box.Text
    if ([HostAccept]::GetForegroundWindow() -ne $window -or [HostAccept]::GetFocus() -ne $focus) {
      Check $false "WinForms keeps the edit target before selecting $code"
      return
    }
    Tap 0x31 -DelayMs 24
    Pump 110
    $expected = $prefix + $term
    Check ($box.Text -ceq $expected) "WinForms same box $code -> [$($box.Text)] after preedit [$preedit] ($($watch.ElapsedMilliseconds) ms)"
    $prefix = $expected
  }
}
function Test-NativeIndicator([string]$name, [IntPtr]$hostWindow, [scriptblock]$readText,
                              [scriptblock]$clearText) {
  $initial = [HostAccept]::Gui($hostWindow).focus
  if ([HostAccept]::GetForegroundWindow() -ne $hostWindow -or $initial -eq [IntPtr]::Zero) {
    Check $false "$name guarded native indicator target"
    return
  }
  $initialItems = @(Get-InputIndicators)
  Save-IndicatorImage $name $initialItems
  Write-Host "[indicator] $name items=[$($initialItems.Name -join ' | ')] focus=$initial"
  Check (@($initialItems | Where-Object Name -Match 'AutoInput.*中文$').Count -eq 1) "$name native Chinese mode icon"
  Check (@($initialItems | Where-Object Name -Match 'AutoInput' | Where-Object Name -NotMatch 'AutoInput.*(中文|英文)$').Count -eq 1) "$name separate native AutoInput brand icon"
  & $clearText
  foreach ($target in @('英文', '中文')) {
    if ([HostAccept]::GetForegroundWindow() -ne $hostWindow -or [HostAccept]::Gui($hostWindow).focus -ne $initial) {
      Check $false "$name retains edit focus for Shift"
      return
    }
    Tap 0xA0 -DelayMs 24
    Check (Wait-NativeMode $target) "$name Shift refreshes $target icon"
  }
  foreach ($startMode in @('中文', '英文')) {
    $target = if ($startMode -eq '中文') { '英文' } else { '中文' }
    $clicked = Click-Mode $startMode
    Check $clicked "$name clicks native $startMode icon"
    if (-not $clicked) { return }
    Check (Wait-NativeMode $target) "$name click refreshes $target icon"
    $focused = [HostAccept]::GetForegroundWindow() -eq $hostWindow -and [HostAccept]::Gui($hostWindow).focus -eq $initial
    Check $focused "$name left click retains edit focus"
    if (-not $focused) { return }
    if ($target -eq '英文') {
      Tap 0x41 -DelayMs 24
      Pump 80
      Check ((& $readText) -ceq 'a') "$name English mode inserts Latin immediately"
      & $clearText
    }
  }
  foreach ($ch in 'nihao'.ToCharArray()) {
    if ([HostAccept]::GetForegroundWindow() -ne $hostWindow) { return }
    Tap (Get-TestVk $ch) -DelayMs 24
    [System.Windows.Forms.Application]::DoEvents()
  }
  $beforeText = & $readText
  $result = Use-NativeMenu $hostWindow $initial 0 230
  Write-Host "[indicator] $name menu=[$($result | ConvertTo-Json -Compress)]"
  Check ($result.settings -and $result.quick) "$name menu shows input settings and quick add"
  Check ($result.foreground -and $result.focus) "$name foreground and input focus are retained while menu is visible"
  Check ($result.activeIcon -and -not $result.disabled) "$name mode icon stays enabled during menu"
  Pump 65
  $focused = [HostAccept]::GetForegroundWindow() -eq $hostWindow -and [HostAccept]::Gui($hostWindow).focus -eq $initial
  Check $focused "$name edit focus persists after dismissal"
  if (-not $focused) { return }
  Check ((& $readText) -ceq $beforeText) "$name menu leaves the composition text intact"
  Tap 0x31 -DelayMs 24
  Pump 95
  Check ((& $readText) -ceq '你好') "$name composition commits after menu dismissal"
  if ($name -ne 'WinForms') { return }

  # Saving and recalling a term through this command is covered by the
  # installed PLAN-008 walkthrough. This case verifies both dialog entries.
  foreach ($dialog in @(@{ Index=1; Class='AutoInputSettingsWindow'; Title='输入设置' },
                       @{ Index=2; Class='AutoInputQuickAddWindow'; Title='添加到个人词库' })) {
    if ([HostAccept]::FindWindow($dialog.Class, $dialog.Title) -ne [IntPtr]::Zero -or
        -not (Assert-Foreground $hostWindow 'WinForms before opening dialog')) {
      Check $false "WinForms scoped dialog preparation for $($dialog.Title)"
      return
    }
    [void][HostAccept]::SetFocus($initial)
    if (-not (Wait-NativeMode '中文')) {
      Check $false "WinForms mode is available for $($dialog.Title)"
      return
    }
    $result = Use-NativeMenu $hostWindow $initial $dialog.Index 460
    Check ($result.settings -and $result.quick -and $result.focus) "WinForms menu was visible before selecting $($dialog.Title)"
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 12 -and $h -eq [IntPtr]::Zero; $i++) {
      Pump 45
      $h = [HostAccept]::FindWindow($dialog.Class, $dialog.Title)
    }
    Check ($h -ne [IntPtr]::Zero -and [HostAccept]::GetForegroundWindow() -eq $h) "WinForms selected command opens and activates $($dialog.Title)"
    if ($h -eq [IntPtr]::Zero) { continue }
    try {
      if ($dialog.Index -eq 1) {
        $path = Join-Path $script:USER_DIR 'settings.ini'
        Check (-not (Test-Path -LiteralPath $path)) 'WinForms isolated settings remains unsaved'
        $states = (200..206 | ForEach-Object { [HostAccept]::ReadCheck($h, $_) }) -join ','
        Check ($states -eq '1,0,1,0,1,0,1') "WinForms fresh settings show simplified, half-width, Chinese punctuation and programmer mode ($states)"
      }
    } finally {
      [void][HostAccept]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
      Pump 240
    }
  }
}
$script:aiHttpClient = $null
function Get-AiHttpClient {
  if (-not $script:aiHttpClient) {
    Add-Type -AssemblyName System.Net.Http -ErrorAction SilentlyContinue
    $script:aiHttpClient = [System.Net.Http.HttpClient]::new()
    $script:aiHttpClient.Timeout = [TimeSpan]::FromSeconds(2)
  }
  return $script:aiHttpClient
}
function Get-ProviderChatCount([string]$url) {
  $c = Get-AiHttpClient
  $raw = $c.GetStringAsync($url + '/__stats').GetAwaiter().GetResult()
  return [int](($raw | ConvertFrom-Json).count)
}
function Set-ProviderBehavior([string]$url, [hashtable]$body) {
  $c = Get-AiHttpClient
  $json = $body | ConvertTo-Json -Compress
  $content = [System.Net.Http.StringContent]::new($json, [Text.Encoding]::UTF8, 'application/json')
  try {
    $resp = $c.PostAsync($url + '/__config', $content).GetAwaiter().GetResult()
    [void]$resp.EnsureSuccessStatusCode()
    [void]$resp.Content.ReadAsStringAsync().GetAwaiter().GetResult()
  } finally {
    $content.Dispose()
  }
}
function Get-LastProviderRequest([string]$url) {
  $c = Get-AiHttpClient
  $raw = $c.GetStringAsync($url + '/__stats').GetAwaiter().GetResult()
  $s = $raw | ConvertFrom-Json
  if ($s.bodies -and $s.bodies.Count -gt 0) { return [string]$s.bodies[$s.bodies.Count - 1] }
  return ''
}

function Test-VoiceCleanupHost([IntPtr]$window, [uint32]$ownerPid, [scriptblock]$readText,
                               [scriptblock]$clearText, [scriptblock]$inTarget) {
  $clean = { ([string](& $readText)) -replace '\s+$', '' }
  $hasAi = { [HostAccept]::FindAiPanel($ownerPid) -ne [IntPtr]::Zero }
  $aiState = { [HostAccept]::AiState($ownerPid) }
  $vState = { [HostAccept]::VoiceState($ownerPid) }
  $waitVoice = {
    param([int]$want, [int]$timeoutMs)
    $deadline = [Environment]::TickCount64 + $timeoutMs
    while ([Environment]::TickCount64 -lt $deadline) {
      $cur = (& $vState)
      if ($cur -eq $want) { return $true }
      if ($cur -eq 5 -and $want -ne 5) { return $false }  # Error state
      Pump 25
    }
    return ((& $vState) -eq $want)
  }
  $waitAi = {
    param([int]$want, [int]$timeoutMs)
    $deadline = [Environment]::TickCount64 + $timeoutMs
    while ([Environment]::TickCount64 -lt $deadline) {
      if ((& $aiState) -eq $want) { return $true }
      Pump 25
    }
    return ((& $aiState) -eq $want)
  }
  $setIniFlag = {
    param([string]$key, [string]$val)
    $ini = Join-Path $SCRIPT:USER_DIR 'settings.ini'
    $txt = [IO.File]::ReadAllText($ini)
    if ($txt -match ('(?m)^' + [regex]::Escape($key) + '=')) {
      $txt = $txt -replace ('(?m)^' + [regex]::Escape($key) + '=.*$'), ($key + '=' + $val)
    } else {
      $txt = $txt.TrimEnd("`r", "`n") + "`n" + $key + "=" + $val + "`n"
    }
    [IO.File]::WriteAllText($ini, $txt, [Text.UTF8Encoding]::new($false))
  }

  Check (Test-Path -LiteralPath $VoiceSampleWav) 'authorized voice host sample wav present'
  if (-not (Test-Path -LiteralPath $VoiceSampleWav)) { return }
  $env:AUTOIME_VOICE_SIM_WAV = $VoiceSampleWav
  $env:AUTOIME_VOICE_SIM_STEP_MS = '8'
  & $setIniFlag 'voice_stream_preview' '1'
  & $setIniFlag 'voice_preheat' '1'
  & $setIniFlag 'voice_enhanced_offline' '0'
  & $setIniFlag 'voice_hotwords_enabled' '1'
  & $setIniFlag 'voice_hotword_terms' 'ZXHOSTHOT99'
  & $setIniFlag 'emoji_shortcut' 'ctrl_shift_f3'
  Pump 60

  $hasAi = { [HostAccept]::FindAiPanel($ownerPid) -ne [IntPtr]::Zero }
  $cBeforeAll = Get-ProviderChatCount $LocalProviderStats

  # 1. Idle bare F1 belongs to host (never starts voice or writes text).
  if (-not (Assert-Foreground $window 'voice bare F1')) { return }
  & $clearText; Pump 15
  Tap 0x70 -DelayMs 15
  Pump 25
  Check ((& $vState) -eq -1 -and ((& $clean) -ceq '')) 'idle bare F1 passes to host without opening voice'

  # 2. Selection replacement dictation -> stream/final preview -> F4 -> 7 cleanup ->
  #    Enter back to voice -> F2 original -> Enter commits once to selected range.
  if (-not (Assert-Foreground $window 'voice seed input')) { return }
  foreach ($ch in 'nihao'.ToCharArray()) { Tap (Get-TestVk $ch) -DelayMs 10 }
  Pump 40
  Tap 0x20 -DelayMs 12
  Pump 40
  $beforeSel = & $clean
  Check ($beforeSel.Length -gt 0 -and [HostAccept]::GetForegroundWindow() -eq $window) 'seed selection text committed before voice'
  if (-not (Assert-Foreground $window 'voice select all')) { return }
  [System.Windows.Forms.SendKeys]::SendWait('^a')
  Pump 30
  if ([HostAccept]::GetForegroundWindow() -ne $window) { Check $false 'foreground retained before voice shortcut'; return }
  Tap-CtrlShift 0x70 30
  $rec1 = & $waitVoice 2 2500
  if (-not $rec1) {
    Write-Host ("[voice-host] diag after Ctrl+Shift+F1: vstate={0} aistate={1} fg={2} focus={3} expected_hwnd={4} text=[{5}]" -f `
      (& $vState), (& $aiState), [HostAccept]::GetForegroundWindow(), [HostAccept]::GetFocus(), $window, (& $clean))
  }
  Check $rec1 'Ctrl+Shift+F1 opens voice recording on selection'
  if (-not $rec1) { return }
  Check ((& $clean) -ceq $beforeSel) 'selection text untouched during recording'
  $prev1 = & $waitVoice 4 6000
  if (-not $prev1) {
    Write-Host ("[voice-host] diag prev1 timeout: vstate={0} fg={1} text=[{2}] sim_env=[{3}]" -f (& $vState), [HostAccept]::GetForegroundWindow(), (& $clean), $env:AUTOIME_VOICE_SIM_WAV)
  }
  Check ($prev1 -and ((& $clean) -ceq $beforeSel)) 'simulated audio finishes to full-sentence Preview without auto-typing'
  if (-not $prev1) { Tap 0x1B -DelayMs 10; return }

  $cBeforeF4 = Get-ProviderChatCount $LocalProviderStats
  Tap 0x73 -DelayMs 15
  $aiOpen = & $waitAi 1 1500
  Check ($aiOpen -and ((& $vState) -eq -1) -and ((& $clean) -ceq $beforeSel) -and
      (Get-ProviderChatCount $LocalProviderStats) -eq $cBeforeF4) 'voice preview F4 opens AI cleanup source with zero requests'
  if (-not $aiOpen) { Tap 0x1B -DelayMs 10; return }

  Set-ProviderBehavior $LocalProviderStats @{ status = 200; content = $VoiceTidiedText; delay_ms = 0 }
  Tap 0x37 -DelayMs 15
  $tidyPrev = & $waitAi 3 2500
  $lastBody = Get-LastProviderRequest $LocalProviderStats
  Check ($tidyPrev -and (Get-ProviderChatCount $LocalProviderStats) -eq ($cBeforeF4 + 1) -and
      ((& $clean) -ceq $beforeSel) -and (-not $lastBody.Contains('audio')) -and
      (-not $lastBody.Contains('ZXHOSTHOT99')) -and $lastBody.Contains($VoiceExpectedText)) 'key 7 sends only final transcript (no audio/hotwords) once without editor write'
  Tap 0x0D -DelayMs 15
  Pump 35
  Check (((& $vState) -eq 4) -and (-not (& $hasAi)) -and ((& $clean) -ceq $beforeSel)) 'AI Enter returns tidied text to voice preview without editor write'
  Tap 0x0D -DelayMs 15
  Pump 50
  Check ((& $vState) -eq -1 -and ((& $clean) -ceq $VoiceTidiedText)) 'returned tidied text commits once on voice Enter to replace selection'
  $afterOne = & $clean
  Tap 0x0D -DelayMs 10
  Pump 20
  Check ((& $clean) -ceq $afterOne -and (& $inTarget)) 'extra Enter after commit does not duplicate or lose target focus'

  # 3. Second dictation -> F4 -> 503 failure -> Enter back to offline preview -> Enter commits offline once.
  if (-not (Assert-Foreground $window 'voice round 2')) { return }
  & $clearText; Pump 20
  Tap-CtrlShift 0x70 30
  $prev2 = & $waitVoice 4 4500
  Check $prev2 'second simulated dictation reaches Preview'
  if (-not $prev2) { Tap 0x1B -DelayMs 10; return }
  Tap 0x73 -DelayMs 15
  $aiOpen2 = & $waitAi 1 1500
  if (-not $aiOpen2) { Tap 0x1B -DelayMs 10; Check $false 'second voice F4 opens AI'; return }
  Set-ProviderBehavior $LocalProviderStats @{ status = 503; content = 'cleanup-unavailable'; delay_ms = 0 }
  Tap 0x37 -DelayMs 15
  $aiErr = & $waitAi 4 2500
  Check ($aiErr -and ((& $clean) -ceq '')) 'cleanup 503 failure shows AI error without writing editor'
  Set-ProviderBehavior $LocalProviderStats @{ status = 200; content = '恢复本地结果'; delay_ms = 0 }
  Tap 0x0D -DelayMs 15
  Pump 35
  Check ((& $vState) -eq 4 -and (-not (& $hasAi))) 'Enter after cleanup failure returns to offline voice preview'
  Tap 0x71 -DelayMs 15
  Pump 25
  Tap 0x0D -DelayMs 15
  Pump 50
  Check ((& $vState) -eq -1 -and ((& $clean) -ceq $VoiceExpectedText)) 'F2 recovers original and offline transcript commits once after cleanup failure'

  # 4. Focus switch away during voice session closes panel and never writes text.
  if (-not (Assert-Foreground $window 'voice round 4')) { return }
  & $clearText; Pump 20
  Tap-CtrlShift 0x70 30
  $rec4 = & $waitVoice 2 2000
  if ($rec4) {
    $other = [System.Windows.Forms.Form]::new()
    $other.Text = 'AutoInput voice focus-loss probe'
    $other.Width = 240; $other.Height = 120
    $other.TopMost = $false
    $other.Show()
    $switched = Force-Foreground $other.Handle
    Pump 180
    $closedByBlur = ((& $vState) -eq -1)
    $other.Close()
    $other.Dispose()
    [void](Force-Foreground $window)
    Pump 60
    Check ($switched -and $closedByBlur -and ((& $clean) -ceq '')) 'switching foreground away closes voice session with zero editor writes'
    Check (Assert-Foreground $window 'voice host end' ) 'voice host regains verified foreground after focus test'
  } else {
    Tap 0x1B -DelayMs 10
    Check $false 'third voice session enters Recording before focus switch'
  }
  Check (((Get-ProviderChatCount $LocalProviderStats) -gt $cBeforeAll)) 'cleanup host exercised real local provider path'
}

function Test-AiAssistantHost([IntPtr]$window, [uint32]$ownerPid, [scriptblock]$readText,
                              [scriptblock]$clearText, [scriptblock]$inTarget) {
  $clean = { ([string](& $readText)) -replace '\s+$', '' }
  $hasAi = { [HostAccept]::FindAiPanel($ownerPid) -ne [IntPtr]::Zero }
  $aiState = { [HostAccept]::AiState($ownerPid) }
  $waitAi = {
    param([int]$want, [int]$timeoutMs)
    $deadline = [Environment]::TickCount64 + $timeoutMs
    while ([Environment]::TickCount64 -lt $deadline) {
      if ((& $aiState) -eq $want) { return $true }
      if (-not (Force-Foreground $window)) { return $false }
      Pump 35
    }
    return ((& $aiState) -eq $want)
  }
  $selectAll = {
    if (-not (Assert-Foreground $window 'AI select all')) { return }
    [System.Windows.Forms.SendKeys]::SendWait('^a')
    Pump 35
  }
  $typeNihaoCommitOnce = {
    & $clearText
    Pump 30
    foreach ($ch in 'nihao'.ToCharArray()) { Tap (Get-TestVk $ch) -DelayMs 12 }
    $candDeadline = [Environment]::TickCount64 + 600
    while (-not [HostAccept]::HasVisibleCandidate($ownerPid) -and [Environment]::TickCount64 -lt $candDeadline) {
      Pump 20
    }
    Pump 40
    Tap 0x20 -DelayMs 15
    Pump 35
  }
  $typeNihaoCommit = {
    for ($attempt = 0; $attempt -lt 3 -and ((& $clean) -cne '你好'); $attempt++) {
      & $typeNihaoCommitOnce
    }
  }

  $swStep = [Diagnostics.Stopwatch]::StartNew()
  $markStep = { param($n) $swStep.Stop(); Write-Host ('AI_STEP ' + $n + ' ms=' + [math]::Round($swStep.Elapsed.TotalMilliseconds,1)); $swStep.Restart() }
  Check (Assert-Foreground $window 'AI host start') 'AI host starts in verified foreground'
  & $markStep 0
  # 1. Idle bare F4 belongs to host, never opens AI or sends requests.
  & $clearText; Pump 20
  $l0 = Get-ProviderChatCount $LocalProviderStats
  Tap 0x73 -DelayMs 25
  Pump 60
  Check ((-not (& $hasAi)) -and ((& $clean) -eq '') -and
      (Get-ProviderChatCount $LocalProviderStats) -eq $l0) "$ownerPid idle bare F4 passes through with zero requests"

  & $markStep 1
  # 2. Complete candidate -> F4 opens without sending -> action 1 -> Enter applies once.
  Set-ProviderBehavior $LocalProviderStats @{ status = 200; content = '候选改写定稿'; delay_ms = 0 }
  & $clearText; Pump 20
  foreach ($ch in 'nihao'.ToCharArray()) { Tap (Get-TestVk $ch) -DelayMs 12 }
  Pump 80
  if (-not [HostAccept]::HasVisibleCandidate($ownerPid)) { Write-Host ("[ai-np] after nihao text=[{0}] fg={1} focus={2}" -f (& $clean), [HostAccept]::GetForegroundWindow(), [HostAccept]::GetFocus()) }
  Check ([HostAccept]::HasVisibleCandidate($ownerPid)) 'candidate page visible before candidate F4'
  $beforeCandOpen = Get-ProviderChatCount $LocalProviderStats
  Tap 0x73 -DelayMs 25
  $openedCand = & $waitAi 1 1500
  Check ($openedCand -and ((& $aiState) -eq 1) -and (& $inTarget) -and
      (Get-ProviderChatCount $LocalProviderStats) -eq $beforeCandOpen) 'candidate F4 opens non-activating preview panel with zero requests'
  Tap 0x31 -DelayMs 20
  $previewCand = & $waitAi 3 2500
  Check ($previewCand -and (Get-ProviderChatCount $LocalProviderStats) -eq ($beforeCandOpen + 1)) 'action 1 returns preview with one local request'
  Tap 0x0D -DelayMs 15
  Pump 45
  Check ((-not (& $hasAi)) -and ((& $clean) -ceq '候选改写定稿')) 'Enter applies candidate rewrite exactly once'
  $callsAfterAccept = Get-ProviderChatCount $LocalProviderStats
  Tap 0x0D -DelayMs 15
  Pump 25
  Check ((Get-ProviderChatCount $LocalProviderStats) -eq $callsAfterAccept -and
      ((& $clean) -ceq '候选改写定稿')) 'follow-up Enter does not re-apply or re-request'

  & $markStep 2
  # 3. Selection via Ctrl+Shift+F4 opens with zero requests; Esc keeps original.
  & $typeNihaoCommit
  & $selectAll
  $selTextBefore = & $clean
  $callsBeforeSelOpen = Get-ProviderChatCount $LocalProviderStats
  Tap-CtrlShift 0x73
  $selOpen = & $waitAi 1 1500
  Check ($selOpen -and (Get-ProviderChatCount $LocalProviderStats) -eq $callsBeforeSelOpen) 'Ctrl+Shift+F4 on selection opens without sending'
  Tap 0x1B -DelayMs 15
  Pump 35
  Check ((-not (& $hasAi)) -and ((& $clean) -ceq $selTextBefore) -and
      (Get-ProviderChatCount $LocalProviderStats) -eq $callsBeforeSelOpen) 'Esc on selection preview keeps original text and zero calls'

  & $markStep 3
  # 4. Local outage with remote configured in aaid: remote count stays zero, original kept.
  Set-ProviderBehavior $LocalProviderStats @{ status = 503; content = 'simulated-local-outage'; delay_ms = 0 }
  & $selectAll
  $lBeforeErr = Get-ProviderChatCount $LocalProviderStats
  $rBefore = Get-ProviderChatCount $RemoteProviderStats
  Tap-CtrlShift 0x73
  $errOpen = & $waitAi 1 1500
  if (-not $errOpen) {
    Tap 0x1B -DelayMs 10
    & $clearText
    Check $false 'local outage step opens AI panel before acting'
    Set-ProviderBehavior $LocalProviderStats @{ status = 200; content = '本地恢复结果'; delay_ms = 0 }
    return
  }
  Tap 0x31 -DelayMs 20
  $errSeen = & $waitAi 4 2500
  $rAfter = Get-ProviderChatCount $RemoteProviderStats
  $lAfter = Get-ProviderChatCount $LocalProviderStats
  Check ($errSeen -and ($lAfter -eq ($lBeforeErr + 1)) -and $rAfter -eq $rBefore -and ((& $clean) -ceq $selTextBefore)) 'local service failure never falls back to remote or edits text'
  Tap 0x1B -DelayMs 15
  Pump 20
  Set-ProviderBehavior $LocalProviderStats @{ status = 200; content = '本地恢复结果'; delay_ms = 0 }

  & $markStep 4
  # 5. Blank Ctrl+Shift+F4 question: Chinese pinyin stays in panel, Ask Enter copies only.
  & $clearText; Pump 25
  Tap-CtrlShift 0x73
  [void](& $waitAi 1 1500)
  foreach ($ch in 'nihao'.ToCharArray()) { Tap (Get-TestVk $ch) -DelayMs 12 }
  Pump 40
  Tap 0x20 -DelayMs 15
  Pump 40
  Check ((& $clean) -eq '' -and (& $hasAi)) 'question Chinese pinyin never writes preedit into editor'
  Set-ProviderBehavior $LocalProviderStats @{ status = 200; content = '这是只读答案'; delay_ms = 0 }
  Tap 0x0D -DelayMs 20
  $askReady = & $waitAi 3 2500
  Tap 0x0D -DelayMs 15
  Pump 50
  $clip = (Get-Clipboard) -join ''
  Check ($askReady -and (-not (& $hasAi)) -and ((& $clean) -eq '') -and ($clip -ceq '这是只读答案')) 'Ask answer defaults to clipboard copy with zero editor writes'

  & $markStep 5
  # 6. Remote permission gate and explicit Ctrl+L location choice.
  $ini = Join-Path $SCRIPT:USER_DIR 'settings.ini'
  $txt = [IO.File]::ReadAllText($ini)
  if ($txt -notmatch '(?m)^ai_remote_enabled=') { $txt += "`n" }
  $txtOff = $txt -replace '(?m)^ai_remote_enabled=.*$', 'ai_remote_enabled=0'
  [IO.File]::WriteAllText($ini, $txtOff, [Text.UTF8Encoding]::new($false))
  & $typeNihaoCommit
  & $selectAll
  Tap-CtrlShift 0x73
  $offOpen = & $waitAi 1 1500
  if (-not $offOpen) { Tap 0x1B -DelayMs 10; & $clearText; Check $false 'remote-off precondition AI open'; return }
  $lBeforeOff = Get-ProviderChatCount $LocalProviderStats
  $rBeforeOff = Get-ProviderChatCount $RemoteProviderStats
  Tap-Ctrl 0x4C
  Tap 0x31 -DelayMs 20
  [void](& $waitAi 3 2500)
  Tap 0x1B -DelayMs 15
  Pump 25
  Check ((Get-ProviderChatCount $LocalProviderStats) -eq ($lBeforeOff + 1) -and
      (Get-ProviderChatCount $RemoteProviderStats) -eq $rBeforeOff) 'remote disabled: Ctrl+L cannot switch off local route'

  $txtOn = $txtOff -replace '(?m)^ai_remote_enabled=.*$', 'ai_remote_enabled=1'
  [IO.File]::WriteAllText($ini, $txtOn, [Text.UTF8Encoding]::new($false))
  Set-ProviderBehavior $RemoteProviderStats @{ status = 200; content = '远程显式结果'; delay_ms = 0 }
  & $typeNihaoCommit
  & $selectAll
  Tap-CtrlShift 0x73
  $remOpen = & $waitAi 1 1500
  if (-not $remOpen) { Tap 0x1B -DelayMs 10; & $clearText; [IO.File]::WriteAllText($ini, $txtOff, [Text.UTF8Encoding]::new($false)); Check $false 'remote-on precondition AI open'; return }
  Tap-Ctrl 0x4C
  Pump 20
  $lBeforeRem = Get-ProviderChatCount $LocalProviderStats
  Tap 0x31 -DelayMs 20
  $remPreview = & $waitAi 3 2500
  Tap 0x0D -DelayMs 15
  Pump 40
  $remBody = Get-LastProviderRequest $RemoteProviderStats
  Check ($remPreview -and (Get-ProviderChatCount $RemoteProviderStats) -eq ($rBeforeOff + 1) -and
      (Get-ProviderChatCount $LocalProviderStats) -eq $lBeforeRem -and
      ((& $clean) -ceq '远程显式结果')) 'explicit remote after permission + Ctrl+L sends once and applies once'
  Check ($remBody.Contains('"content":"你好"')) 'remote request carries selected text only'
  [IO.File]::WriteAllText($ini, $txtOff, [Text.UTF8Encoding]::new($false))
  Check (& $inTarget) 'host editor regains/keeps target focus at end of AI checks'
  & $markStep 6
}

$ZH_NIHAO = [string][char]0x4F60 + [char]0x597D
$ZH_ROS = 'ROS 2'
$ZH_SHI = [string][char]0x662F
$SCRIPT:USER_DIR = Join-Path $env:TEMP ('autoime-host-user-' + [guid]::NewGuid().ToString('N'))
if (($EmojiCase -and ($EnglishCase -or $NativeIndicator -or $ProgrammerCase)) -or ($EnglishCase -and ($NativeIndicator -or $ProgrammerCase)) -or
    ($PSBoundParameters.ContainsKey('EnglishCoverage') -and -not $EnglishCase) -or
    ($AiAssistant -and ($EnglishCase -or $EmojiCase -or $NativeIndicator -or $ProgrammerCase -or $QuickAddRecovery -or $SavedTermProfile)) -or
    ($VoiceCleanup -and ($EnglishCase -or $EmojiCase -or $AiAssistant -or $NativeIndicator -or $ProgrammerCase -or $QuickAddRecovery -or $SavedTermProfile))) {
  throw 'Select an independent native host coverage mode'
}
if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup -or $QuickLookup) {
  if (-not $NativeHost -or -not $NativeProfile -or $SavedTermProfile -or $QuickAddRecovery -or ($NativeIndicator -and $ProgrammerCase)) {
    throw 'Native checks require NativeHost and a prepared isolated NativeProfile'
  }
  if ($ProgrammerCase -eq 'Menu' -and $NativeHost -ne 'WinForms') { throw 'Menu settings must use the isolated WinForms host' }
  $profile = (Resolve-Path -LiteralPath $NativeProfile).Path
  if (-not $profile.StartsWith((Join-Path $env:TEMP 'autoime-host-user-'), [StringComparison]::OrdinalIgnoreCase) -or
      -not (Test-Path -LiteralPath (Join-Path $profile 'build/autoime_pinyin.schema.yaml')) -or
      (($NativeIndicator -or ($ProgrammerCase -and $ProgrammerCase -notlike 'Stroke*')) -and
       (Test-Path -LiteralPath (Join-Path $profile 'settings.ini')))) {
    throw 'NativeProfile must be an isolated compiled profile; native menu checks require fresh settings'
  }
  if ($EnglishCase) {
    $settingsPath = Join-Path $profile 'settings.ini'
    [string]$settingsContent = if (Test-Path -LiteralPath $settingsPath) {
      Get-Content -LiteralPath $settingsPath -Raw
    }
    $validSettings = switch ($EnglishCoverage) {
      'Disabled' { $settingsContent -match '(?m)^english_candidates=0\r?$' }
      'Legacy' { $settingsContent -notmatch '(?m)^english_candidates=' }
      'ProgrammingVocabulary' {
        $settingsContent -match '(?m)^english_candidates=1\r?$' -and
        $settingsContent -match '(?m)^programming_vocabulary_learning=1\r?$'
      }
      default { $settingsContent -match '(?m)^english_candidates=1\r?$' }
    }
    if (-not $validSettings) { throw "The prepared profile has the wrong toggle for $EnglishCoverage" }
    if ($EnglishCoverage -in @('Selection','EnabledKeys')) {
      $phrases = Get-Content -LiteralPath (Join-Path $profile 'autoime_english_phrases.tsv') -Raw
      $validRows = if ($EnglishCoverage -eq 'Selection') {
        $phrases -match '(?m)^lmk\tlet me know$' -and
        $phrases -match '(?m)^lmk\tleave me keys$'
      } else {
        $phrases -match '(?m)^nh\tnever hesitate$'
      }
      if (-not $validRows -or $phrases.Contains([char]13)) {
        throw "$EnglishCoverage needs the prepared English phrase rows with LF line endings"
      }
    }
  }
  $SCRIPT:USER_DIR = $profile
  $KeepUserDir = $true
}
if ($QuickAddRecovery) {
  if (-not $QuickAddProfile -or $SavedTermProfile) { throw 'Quick-add recovery requires a prepared isolated QuickAddProfile' }
  $profile = (Resolve-Path -LiteralPath $QuickAddProfile).Path
  $testPrefix = Join-Path $env:TEMP 'autoime-host-user-'
  $terms = Join-Path $profile 'autoime_personal.dict.yaml'
  if (-not $profile.StartsWith($testPrefix, [StringComparison]::OrdinalIgnoreCase) -or
      -not (Test-Path -LiteralPath (Join-Path $profile 'build/autoime_pinyin.schema.yaml')) -or
      -not (Test-Path -LiteralPath $terms) -or
      (Select-String -LiteralPath $terms -Pattern '^奥司他韦\s')) {
    throw 'QuickAddProfile must be a compiled isolated acceptance profile without the test term'
  }
  $SCRIPT:USER_DIR = $profile
  $SkipNotepad = $true
  $KeepUserDir = $true
}
if ($SavedTermProfile) {
  $profile = (Resolve-Path -LiteralPath $SavedTermProfile).Path
  $testPrefix = Join-Path $env:TEMP 'autoime-host-user-'
  if (-not $profile.StartsWith($testPrefix, [StringComparison]::OrdinalIgnoreCase) -or
      -not (Test-Path (Join-Path $profile 'autoime_personal.dict.yaml'))) {
    throw 'SavedTermProfile must point to a retained isolated acceptance profile'
  }
  $SCRIPT:USER_DIR = $profile
  $KeepUserDir = $true
  $SkipNotepad = $true
}

# ---------------------------------------------------------------- preparation
$stagedMode = -not [string]::IsNullOrWhiteSpace($StagedInstallDir)
$installed = if ($stagedMode) { Join-Path $StagedInstallDir 'autoime_ime.dll' } else { Join-Path $env:ProgramFiles 'AutoIME\autoime_ime.dll' }
if (-not (Test-Path $installed)) {
  Write-Host "[host] preparation failed: $installed missing (install the build first)"
  exit 2
}
if (-not $BuildDll) { $BuildDll = Join-Path $PSScriptRoot '..\build\autoime_ime.dll' }
if (-not (Test-Path $BuildDll)) {
  Write-Host "[host] preparation failed: build dll missing (build ime first): $BuildDll"
  exit 2
}
$installedHash = (Get-FileHash $installed -Algorithm SHA256).Hash
$buildHash = (Get-FileHash $BuildDll -Algorithm SHA256).Hash
Write-Host "[host] installed=$installedHash"
Write-Host "[host] build    =$buildHash"
if ($installedHash -ne $buildHash) {
  Write-Host '[host] preparation failed: installed build differs from the verified build (same-build gate)'
  exit 2
}
$resources = if ($stagedMode) { Join-Path $StagedInstallDir 'resources' } else { Join-Path $env:ProgramFiles 'AutoIME\resources' }
Check (Test-Path (Join-Path $resources 'autoime_words.dict.yaml')) 'prep installed resources contain autoime_words.dict.yaml'
$repoResources = Join-Path (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))) 'shared\resources'
$installedSchema = Join-Path $resources 'autoime_pinyin.schema.yaml'
$repoSchema = Join-Path $repoResources 'autoime_pinyin.schema.yaml'
Check ((Get-FileHash $installedSchema -Algorithm SHA256).Hash -eq (Get-FileHash $repoSchema -Algorithm SHA256).Hash) 'prep installed schema equals the repository schema'
Check (Test-Path (Join-Path $resources 'autoime_user_terms.dict.yaml')) 'prep installed resources contain the personal-term template'
Check (Test-Path (Join-Path $resources 'autoime_user_terms.schema.yaml')) 'prep installed resources contain the personal-term dependency schema'

New-Item -ItemType Directory -Force $SCRIPT:USER_DIR | Out-Null
# PLAN-078 T-05: pre-seed one personal term so the real TSF path exercises the
# user overlay (deployment preserves an existing file and compiles it).
$termsSeed = @(
  '---',
  'name: autoime_user_terms',
  'version: "0.1.0"',
  'sort: by_weight',
  'columns:',
  '  - text',
  '  - code',
  '  - weight',
  '...',
  '',
  "AutoScape`tAS`t1500",
  ''
) -join "`n"
if (-not ($SavedTermProfile -or $QuickAddRecovery -or $NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup -or $QuickLookup)) {
  Set-Content -Path (Join-Path $SCRIPT:USER_DIR 'autoime_user_terms.dict.yaml') -Value $termsSeed -Encoding UTF8 -NoNewline
}
$env:AUTOIME_RIME_USER_DATA_DIR = $SCRIPT:USER_DIR
$env:AUTOIME_RESOURCES_DIR = $resources
$env:AUTOIME_SETTINGS_FILE = Join-Path $SCRIPT:USER_DIR 'settings.ini'
if ($stagedMode) {
  $env:AUTOIME_ENGINE_EXE = Join-Path $StagedInstallDir 'autoime_engine.exe'
  $env:AUTOIME_RIME_DLL = Join-Path $StagedInstallDir 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $StagedInstallDir 'data'
  if (-not (Test-Path -LiteralPath $env:AUTOIME_ENGINE_EXE) -or -not (Test-Path -LiteralPath $env:AUTOIME_RIME_DLL)) {
    throw 'StagedInstallDir must contain autoime_engine.exe and rime.dll'
  }
}
Write-Host "[host] isolated user data dir: $SCRIPT:USER_DIR"
if ($QuickAddRecovery -or $NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
  $ownerBin = if ($stagedMode) { Join-Path $StagedInstallDir 'autoime_engine.exe' } else { Join-Path $env:ProgramFiles 'AutoIME/autoime_engine.exe' }
  $owner = & $ownerBin --settings-get | ConvertFrom-Json
  if (-not $owner.ok -or $owner.via -ne 'owner') { throw 'Prepared owner is not serving the isolated profile' }
}

# ------------------------------------------- 1. WinForms TSF client (real TSF)
function Send-EnglishText([string]$sample, [scriptblock]$isTarget, [int]$PumpMs = 68) {
  foreach ($ch in $sample.ToCharArray()) {
    if (-not (& $isTarget)) { Check $false 'English input retains its target'; return $false }
    $shift = [char]::IsUpper($ch) -or $ch -in @(':', '_', '@', '+')
    $vk = switch ([string]$ch) {
      ' ' { 0x20 }
      '\' { 0xDC }
      ':' { 0xBA }
      '_' { 0xBD }
      '@' { 0x32 }
      '=' { 0xBB }
      '+' { 0xBB }
      default { Get-TestVk $ch }
    }
    Tap $vk -Shift:$shift -DelayMs 0
  }
  Pump $PumpMs
  if (-not (& $isTarget)) { Check $false 'editor focus remains after English input'; return $false }
  return $true
}

function Measure-EnglishText([string]$sample, [scriptblock]$isTarget,
                              [scriptblock]$read, [int]$timeoutMs = 400) {
  $samples = [Collections.Generic.List[double]]::new()
  foreach ($ch in $sample.ToCharArray()) {
    if (-not (& $isTarget)) { Check $false 'timed English input retains its target'; return @() }
    $before = (& $read).Length
    $shift = [char]::IsUpper($ch) -or $ch -in @(':', '_', '@', '+')
    $vk = switch ([string]$ch) {
      ' ' { 0x20 }
      '\' { 0xDC }
      ':' { 0xBA }
      '_' { 0xBD }
      '@' { 0x32 }
      '=' { 0xBB }
      '+' { 0xBB }
      default { Get-TestVk $ch }
    }
    $watch = [Diagnostics.Stopwatch]::StartNew()
    if ($shift) { [HostAccept]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero) }
    [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
    [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
    if ($shift) { [HostAccept]::keybd_event(0x10, 0, $KEYUP, [UIntPtr]::Zero) }
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    while ($deadline.ElapsedMilliseconds -lt $timeoutMs -and
           (& $read).Length -le $before) {
      [System.Windows.Forms.Application]::DoEvents()
      Start-Sleep -Milliseconds 1
    }
    $watch.Stop()
    if ((& $read).Length -le $before) {
      Check $false ('timed key produced a host edit: ' + [char]$vk)
      return @()
    }
    $samples.Add($watch.Elapsed.TotalMilliseconds)
  }
  return $samples.ToArray()
}

function Get-TimingPercentile([double[]]$samples, [double]$percentile) {
  if (-not $samples -or $samples.Count -eq 0) { return 0.0 }
  $sorted = @($samples | Sort-Object)
  $index = [Math]::Ceiling($percentile * $sorted.Count / 100.0) - 1
  if ($index -lt 0) { $index = 0 }
  if ($index -ge $sorted.Count) { $index = $sorted.Count - 1 }
  return [double]$sorted[$index]
}

function Report-VocabularyTiming([string]$label, [double[]]$samples) {
  $p50 = Get-TimingPercentile $samples 50
  $p95 = Get-TimingPercentile $samples 95
  Write-Host ('VOCAB_TIMING label=' + $label + ' n=' + $samples.Count +
              (' p50_ms={0:F3} p95_ms={1:F3}' -f $p50, $p95))
  Check ($samples.Count -gt 0 -and $p95 -le 250.0) ($label + ' p95 is within 250 ms')
}

function Wait-ReadEquals([scriptblock]$read, [string]$expected,
                          [int]$timeoutMs = 500) {
  $watch = [Diagnostics.Stopwatch]::StartNew()
  while ($watch.ElapsedMilliseconds -lt $timeoutMs) {
    if ((& $read) -ceq $expected) { return $watch.Elapsed.TotalMilliseconds }
    Pump 3
  }
  return -1.0
}

function Enter-EnglishSelection([scriptblock]$isTarget) {
  if (-not (& $isTarget)) { Check $false 'English selection retains its target'; return $false }
  [HostAccept]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x2D, 0x52, 1, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x2D, 0x52, ($KEYUP -bor 1), [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x10, 0, $KEYUP, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x11, 0, $KEYUP, [UIntPtr]::Zero)
  Pump 20
  if (-not (& $isTarget)) {
    if ($NativeHost -eq 'Notepad') {
      $element = [System.Windows.Automation.AutomationElement]::FocusedElement.Current
      Write-Host "[host] focus after chord: class=$($element.ClassName) type=$($element.ControlType.ProgrammaticName)"
    }
    Check $false 'editor focus remains after the selection chord'
    return $false
  }
  return $true
}

function Wait-EnglishCandidate([uint32]$hostPid, [scriptblock]$isTarget, [long]$AfterVersion = 0) {
  $timer = [Diagnostics.Stopwatch]::StartNew()
  while ($timer.ElapsedMilliseconds -lt 450) {
    if (-not (& $isTarget)) { throw 'The scratch editor lost focus while waiting for candidates' }
    $candidate = [HostAccept]::VisibleCandidate($hostPid)
    if ($candidate -ne [IntPtr]::Zero -and
        (!$AfterVersion -or [HostAccept]::GetProp($candidate, 'AutoInputPageVersion').ToInt64() -gt $AfterVersion)) {
      return $candidate
    }
    Pump 18
  }
  return [IntPtr]::Zero
}

function Test-EnglishLiteralKeys([uint32]$hostPid, [scriptblock]$read, [scriptblock]$clear,
                                 [scriptblock]$isTarget) {
  $enabled = $EnglishCoverage -eq 'EnabledKeys'
  & $clear
  if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
  $candidate = Wait-EnglishCandidate $hostPid $isTarget
  Check (($candidate -ne [IntPtr]::Zero) -eq $enabled) "the prefix respects the $EnglishCoverage setting"
  if (-not (& $isTarget)) { Check $false 'literal key test retains its target'; return }
  Tap 0x09 -DelayMs 10
  Pump 18
  if (-not (& $isTarget)) { Check $false 'Tab retains editing focus'; return }
  Tap 0x0D -DelayMs 10
  if (-not (Send-EnglishText '2' $isTarget)) { return }
  $actual = (& $read) -replace '\r\n?', [string][char]10
  $expected = 'enviro' + [char]9 + [char]10 + '2'
  Check ($actual -ceq $expected) ('Tab, Enter and digit reach the host (actual ' + (ConvertTo-Json -Compress $actual) + ')')

  foreach ($literal in @('git status','--help','C:\src\main.cpp','auto/shell','x_2','qzxvjk')) {
    if (-not (& $isTarget)) { Check $false 'literal test retains its target'; return }
    & $clear
    if (-not (Send-EnglishText $literal $isTarget)) { return }
    Check ((& $read) -ceq $literal) "literal input remains $literal"
  }
  Check ((Wait-EnglishCandidate $hostPid $isTarget) -eq [IntPtr]::Zero) 'unmatched prefix has no candidate'

  if ($enabled) {
    if (-not (& $isTarget)) { Check $false 'English initials test retains its target'; return }
    & $clear
    if (-not (Send-EnglishText 'nh' $isTarget)) { return }
    $candidate = Wait-EnglishCandidate $hostPid $isTarget
    Check ([HostAccept]::CandidateMouse($candidate, $true) -and
           [HostAccept]::CandidateMouse($candidate, $false)) 'English initials open a personal candidate'
    Pump 50
    Check ((& $read) -ceq 'never hesitate' -and (& $isTarget)) 'English nh selects the stored English phrase'

    foreach ($mutation in @('selection','prefix')) {
      if (-not (& $isTarget)) { Check $false 'stale page test retains its target'; return }
      & $clear
      if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
      $candidate = Wait-EnglishCandidate $hostPid $isTarget
      Check ([HostAccept]::CandidateMouse($candidate, $true)) "mouse press captured before $mutation changes"
      $expected = 'enviro'
      if ($mutation -eq 'selection') {
        [System.Windows.Forms.SendKeys]::SendWait('^a')
      } else {
        Tap 0x08 -DelayMs 10
        if (-not (Send-EnglishText 'x' $isTarget)) { return }
        $expected = 'envirx'
      }
      Pump 37
      [void][HostAccept]::CandidateMouse($candidate, $false)
      Pump 37
      Check ((& $read) -ceq $expected -and (& $isTarget)) "$mutation changes invalidate the old press"
    }
  }

  if (-not (& $isTarget)) { Check $false 'Chinese mode test retains its target'; return }
  & $clear
  if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
  $candidate = if ($enabled) { Wait-EnglishCandidate $hostPid $isTarget } else { [IntPtr]::Zero }
  if ($enabled) {
    Check ([HostAccept]::CandidateMouse($candidate, $true)) 'mouse press captured before mode switch'
  }
  Tap 0x10 -DelayMs 26
  Pump 58
  if ($enabled) {
    [void][HostAccept]::CandidateMouse($candidate, $false)
    Pump 37
    Check ((& $read) -ceq 'enviro' -and (& $isTarget)) 'mode switch invalidates the old press'
  }
  if (-not (& $isTarget)) { Check $false 'Chinese input retains its target'; return }
  foreach ($sample in @(@{ keys = 's'; digit = 0x31; text = $ZH_SHI },
                         @{ keys = 'nh'; digit = 0x32; text = $ZH_NIHAO })) {
    & $clear
    if (-not (Send-EnglishText $sample.keys $isTarget)) { return }
    Tap $sample.digit -DelayMs 15
    Pump 50
    $actual = & $read
    Check ($actual -ceq $sample.text -and (& $isTarget)) ("Chinese input " + $sample.keys + " selects " + (ConvertTo-Json -Compress $actual))
  }
}

function Test-EnglishHost([uint32]$hostPid, [scriptblock]$read, [scriptblock]$clear,
                          [scriptblock]$isTarget) {
  if (-not (& $isTarget)) { Check $false 'English test host is focused'; return }
  $module = @(Get-Process -Id $hostPid -Module -ErrorAction SilentlyContinue |
      Where-Object { $_.FileName -eq $installed })
  $sameModule = $module.Count -eq 1 -and
      (Get-FileHash -LiteralPath $module[0].FileName -Algorithm SHA256).Hash -eq $buildHash
  Check $sameModule 'the actual editing process loaded the package-bound TSF DLL'
  if (-not $sameModule) { return }
  & $clear
  Tap 0x10 -DelayMs 26
  Pump 58
  if ($EnglishCoverage -ne 'Selection') {
    Test-EnglishLiteralKeys $hostPid $read $clear $isTarget
    return
  }
  if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
  Check ((& $read) -ceq 'enviro') 'the host writes the literal prefix before selection'
  Check ((Wait-EnglishCandidate $hostPid $isTarget) -ne [IntPtr]::Zero) 'the prefix opens English candidates'
  if (-not (Enter-EnglishSelection $isTarget)) { return }
  Tap 0x0D -DelayMs 17
  Pump 67
  $actual = & $read
  Check ($actual -ceq 'environment') ('explicit keyboard selection replaces the prefix (actual ' + (ConvertTo-Json -Compress $actual) + ')')

  if (-not (& $isTarget)) { Check $false 'selection kept editing focus'; return }
  & $clear
  if (-not (Send-EnglishText '3  7' $isTarget)) { return }
  Tap 0x24 -DelayMs 0
  Tap 0x27 -DelayMs 0
  Tap 0x27 -DelayMs 0
  if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
  Check ((& $read) -ceq '3 enviro 7') 'the editor keeps text on both sides of the active prefix'
  $candidate = Wait-EnglishCandidate $hostPid $isTarget
  Check ([HostAccept]::CandidateMouse($candidate, $true) -and
         [HostAccept]::CandidateMouse($candidate, $false)) 'mouse events reach the popup'
  Pump 50
  $actual = & $read
  Check ($actual -ceq '3 environment 7' -and (& $isTarget)) ('mouse selection replaces only the prefix and keeps focus (actual ' + (ConvertTo-Json -Compress $actual) + ')')

  foreach ($sample in @(@{ digit = 0x31; text = 'let me know' },
                         @{ digit = 0x32; text = 'leave me keys' })) {
    if (-not (& $isTarget)) { Check $false 'phrase test retains its target'; return }
    & $clear
    if (-not (Send-EnglishText 'lmk' $isTarget)) { return }
    Check ((Wait-EnglishCandidate $hostPid $isTarget) -ne [IntPtr]::Zero) 'personal initials opens candidates'
    if (-not (Enter-EnglishSelection $isTarget)) { return }
    Tap $sample.digit -DelayMs 18
    Pump 62
    $actual = & $read
    Check ($actual -ceq $sample.text -and (& $isTarget)) ("personal phrase " + $sample.text + " is selectable (actual " + (ConvertTo-Json -Compress $actual) + ')')
  }

  if (-not (& $isTarget)) { return }
  & $clear
  if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
  $candidate = Wait-EnglishCandidate $hostPid $isTarget
  Check ([HostAccept]::CandidateMouse($candidate, $true)) 'mouse press captured on the old page'
  Tap 0x24 -DelayMs 20
  Pump 37
  [void][HostAccept]::CandidateMouse($candidate, $false)
  Pump 37
  Check ((& $read) -ceq 'enviro' -and (& $isTarget)) 'caret motion invalidates the old press'

  if (-not (& $isTarget)) { return }
  & $clear
  if (-not (Send-EnglishText 'enviro' $isTarget)) { return }
  Check ((Wait-EnglishCandidate $hostPid $isTarget) -ne [IntPtr]::Zero) 'prefix candidates are available before cancellation'
  if (-not (Enter-EnglishSelection $isTarget)) { return }
  Tap 0x1B -DelayMs 18
  Pump 50
  Check ((& $read) -ceq 'enviro' -and -not [HostAccept]::HasVisibleCandidate($hostPid)) 'Escape closes selection with the original text intact'
  if (-not (Send-EnglishText ' 2' $isTarget)) { return }
  Check ((& $read) -ceq 'enviro 2') 'ordinary space and digit stay literal after cancellation'
}

function Get-VocabularyRow([string]$word) {
  $path = Join-Path $SCRIPT:USER_DIR 'autoime_programming_vocabulary.tsv'
  if (-not (Test-Path -LiteralPath $path)) { return $null }
  foreach ($line in (Get-Content -LiteralPath $path -ErrorAction SilentlyContinue)) {
    $parts = $line -split "`t"
    if ($parts.Length -eq 3 -and $parts[0] -ceq $word) {
      return [pscustomobject]@{ typed = [int]$parts[1]; selected = [int]$parts[2] }
    }
  }
  return $null
}

function Wait-VocabularyRow([string]$word, [int]$typed, [int]$selected, [int]$timeoutMs = 1500) {
  $timer = [Diagnostics.Stopwatch]::StartNew()
  while ($timer.ElapsedMilliseconds -lt $timeoutMs) {
    $row = Get-VocabularyRow $word
    if ($null -ne $row -and $row.typed -eq $typed -and $row.selected -eq $selected) {
      return $true
    }
    Pump 20
  }
  return $false
}

function Test-ProgrammingVocabularyHost([uint32]$hostPid, [scriptblock]$read,
                                         [scriptblock]$clear, [scriptblock]$isTarget) {
  if (-not (& $isTarget)) { Check $false 'vocabulary test host is focused'; return }
  $module = @(Get-Process -Id $hostPid -Module -ErrorAction SilentlyContinue |
      Where-Object { $_.FileName -eq $installed })
  $sameModule = $module.Count -eq 1 -and
      (Get-FileHash -LiteralPath $module[0].FileName -Algorithm SHA256).Hash -eq $buildHash
  Check $sameModule 'the actual editing process loaded the package-bound TSF DLL'
  if (-not $sameModule) { return }
  & $clear
  Pump 35
  Tap 0x10 -DelayMs 26
  Pump 58
  if (-not (& $isTarget)) { Check $false 'vocabulary test stays in the editing box'; return }

  if ($VocabularyStage -eq 'WinFormsLearn') {
    if ($NativeHost -ne 'WinForms') { Check $false 'WinFormsLearn requires WinForms'; return }
    $emptyKeys = Measure-EnglishText 'auto-lang ' $isTarget $read
    if (-not $emptyKeys -or $emptyKeys.Count -ne 10) { return }
    Report-VocabularyTiming 'empty_key_to_edit' $emptyKeys
    Pump 50
    Check ((& $read) -ceq 'auto-lang ') 'first handwritten auto-lang stays literal'
    Check ($null -eq (Get-VocabularyRow 'auto-lang')) 'first handwritten auto-lang is pending only, not persisted'
    & $clear
    Pump 35
    $pendingKeys = Measure-EnglishText 'auto-lang ' $isTarget $read
    if (-not $pendingKeys -or $pendingKeys.Count -ne 10) { return }
    Report-VocabularyTiming 'learning_pending_key_to_edit' $pendingKeys
    Check (Wait-VocabularyRow 'auto-lang' 2 0) 'second independent handwritten auto-lang persists typed=2'
    & $clear
    Pump 35
    $learnedKeys = Measure-EnglishText 'auto-lang ' $isTarget $read
    if (-not $learnedKeys -or $learnedKeys.Count -ne 10) { return }
    Report-VocabularyTiming 'learned_key_to_edit' $learnedKeys
    Check (Wait-VocabularyRow 'auto-lang' 3 0) 'a measured third handwritten hit increments typed to 3'

    & $clear
    Pump 35
    if (-not (Send-EnglishText 'a' $isTarget)) { return }
    Pump 50
    $box.Text = 'a   a'
    $box.SelectionStart = 5
    $box.SelectionLength = 0
    Pump 35
    if (-not (Send-EnglishText 'uto-lang ' $isTarget)) { return }
    Pump 90
    Check ((& $read) -ceq 'a   auto-lang ' -and (Get-VocabularyRow 'auto-lang').typed -eq 3) 'moved caret to another same-token suffix cannot complete an observation'

    & $clear
    Pump 35
    if (-not (Send-EnglishText 'auto-os ' $isTarget)) { return }
    Pump 50
    Check ($null -eq (Get-VocabularyRow 'auto-os')) 'first handwritten auto-os remains memory-only'
    & $clear
    Pump 35
    if (-not (Send-EnglishText 'auto-os ' $isTarget)) { return }
    Check (Wait-VocabularyRow 'auto-os' 2 0) 'second independent handwritten auto-os persists typed=2'

    & $clear
    Pump 35
    Send-EnglishText 'password ' $isTarget | Out-Null
    & $clear
    Send-EnglishText 'password ' $isTarget | Out-Null
    Pump 100
    Check ($null -eq (Get-VocabularyRow 'password')) 'sensitive-shaped handwritten word is never persisted'

    $vocabPath = Join-Path $SCRIPT:USER_DIR 'autoime_programming_vocabulary.tsv'
    $baseline = [IO.File]::ReadAllText($vocabPath, [Text.Encoding]::UTF8)
    foreach ($sample in @(
      'C:\src\auto-lang ',
      'https://example.test/auto-lang ',
      'auto-lang@example.test ',
      '--auto-lang ',
      'key=auto-lang ',
      'a8Fk2Lm9Qr4Tz7Wx3Vb6Nc1Yh5Jd '
    )) {
      & $clear
      Pump 25
      if (-not (Send-EnglishText $sample $isTarget)) { return }
      Pump 45
      Check ((& $read) -ceq $sample -and [IO.File]::ReadAllText($vocabPath, [Text.Encoding]::UTF8) -ceq $baseline) ('forbidden handwritten shape is not learned: ' + $sample.Trim())
    }

    $settingsPath = Join-Path $SCRIPT:USER_DIR 'settings.ini'
    $savedSettings = [IO.File]::ReadAllText($settingsPath, [Text.Encoding]::ASCII)
    $disabledSettings = $savedSettings -replace '(?m)^programming_vocabulary_learning=1\r?$', 'programming_vocabulary_learning=0'
    [IO.File]::WriteAllText($settingsPath, $disabledSettings, [Text.ASCIIEncoding]::new())
    Start-Sleep -Milliseconds 60
    & $clear
    Pump 25
    $disabledKeys = Measure-EnglishText 'auto-lang ' $isTarget $read
    if (-not $disabledKeys -or $disabledKeys.Count -ne 10) { return }
    Report-VocabularyTiming 'learning_disabled_key_to_edit' $disabledKeys
    Check ((& $read) -ceq 'auto-lang ' -and [IO.File]::ReadAllText($vocabPath, [Text.Encoding]::UTF8) -ceq $baseline) 'disabled learning keeps literal input and no new observation'
    [IO.File]::WriteAllText($settingsPath, $savedSettings, [Text.ASCIIEncoding]::new())
    Start-Sleep -Milliseconds 60
    return
  }

  if ($VocabularyStage -eq 'NotepadSelectLearn') {
    if ($NativeHost -ne 'Notepad') { Check $false 'NotepadSelectLearn requires Notepad'; return }
    $refreshSamples = @()
    $selectSamples = @()
    # Learn with learning ON and the English candidate window OFF (a supported
    # independent setting). This proves Notepad's TSF host feeds the vocabulary
    # store even when no English page is displayed, then the page is enabled for
    # the cross-app selection checks below.
    $settingsPath = Join-Path $SCRIPT:USER_DIR 'settings.ini'
    $savedSettings = [IO.File]::ReadAllText($settingsPath, [Text.Encoding]::ASCII)
    $vocabOnlySettings = $savedSettings -replace '(?m)^english_candidates=1\r?$', 'english_candidates=0'
    [IO.File]::WriteAllText($settingsPath, $vocabOnlySettings, [Text.ASCIIEncoding]::new())
    if (-not (Send-EnglishText 'parse_expr ' $isTarget -PumpMs 30)) { return }
    Pump 20
    Check ((& $read) -ceq 'parse_expr ' -and $null -eq (Get-VocabularyRow 'parse_expr')) 'Notepad first handwritten underscore word is pending only'
    if (-not (Send-EnglishText 'parse_expr ' $isTarget -PumpMs 30)) { return }
    Check (Wait-VocabularyRow 'parse_expr' 2 0) 'Notepad persists parse_expr after its second handwritten occurrence'
    [IO.File]::WriteAllText($settingsPath, $savedSettings, [Text.ASCIIEncoding]::new())
    $prefix = 'parse_expr parse_expr '
    $refreshWatch = [Diagnostics.Stopwatch]::StartNew()
    if (-not (Send-EnglishText 'auto' $isTarget -PumpMs 30)) { return }
    $firstCandidate = Wait-EnglishCandidate $hostPid $isTarget
    $refreshSamples += $refreshWatch.Elapsed.TotalMilliseconds
    Check ($firstCandidate -ne [IntPtr]::Zero) 'cross-app auto prefix opens the learned vocabulary candidates'
    if (-not (Enter-EnglishSelection $isTarget)) { return }
    $selectWatch = [Diagnostics.Stopwatch]::StartNew()
    Tap 0x31 -DelayMs 8
    $commitMs = Wait-ReadEquals $read ($prefix + 'auto-lang')
    $selectSamples += $selectWatch.Elapsed.TotalMilliseconds
    Check ($commitMs -ge 0.0 -and (& $read) -ceq ($prefix + 'auto-lang')) 'keyboard selection commits the cross-app auto-lang spelling'
    Check (Wait-VocabularyRow 'auto-lang' 3 1) 'keyboard selection increments auto-lang selected count exactly once'
    if (-not (Send-EnglishText ' ' $isTarget -PumpMs 30)) { return }
    Pump 20
    $prefix += 'auto-lang '
    Check ((& $read) -ceq $prefix -and (Get-VocabularyRow 'auto-lang').typed -eq 3 -and (Get-VocabularyRow 'auto-lang').selected -eq 1) 'the space after a chosen candidate does not learn or confirm again'

    $refreshWatch.Restart()
    if (-not (Send-EnglishText 'auto-o' $isTarget -PumpMs 30)) { return }
    $secondCandidate = Wait-EnglishCandidate $hostPid $isTarget
    $refreshSamples += $refreshWatch.Elapsed.TotalMilliseconds
    Check ($secondCandidate -ne [IntPtr]::Zero) 'second learned word is also visible as a candidate'
    if (-not (Enter-EnglishSelection $isTarget)) { return }
    $selectWatch = [Diagnostics.Stopwatch]::StartNew()
    Tap 0x31 -DelayMs 8
    $commitMs = Wait-ReadEquals $read ($prefix + 'auto-os')
    $selectSamples += $selectWatch.Elapsed.TotalMilliseconds
    Check ($commitMs -ge 0.0 -and (& $read) -ceq ($prefix + 'auto-os')) 'keyboard selection commits auto-os'
    Check (Wait-VocabularyRow 'auto-os' 2 1) 'auto-os selection increments only its own selected count'
    Report-VocabularyTiming 'english_refresh_notepad' $refreshSamples
    Report-VocabularyTiming 'english_selection_notepad' $selectSamples
    return
  }

  if ($VocabularyStage -eq 'WinFormsStale') {
    if ($NativeHost -ne 'WinForms') { Check $false 'WinFormsStale requires WinForms'; return }
    # Reuse both live words from the successful cross-host stages. A stale
    # mouse-up must never select either the old or the newly displayed item.
    foreach ($mutation in 'selection','readonly','page','focus') {
      & $clear
      if (!(Send-EnglishText 'auto-l' $isTarget)) { return }
      $candidate = Wait-EnglishCandidate $hostPid $isTarget
      $oldVersion = [HostAccept]::GetProp($candidate, 'AutoInputPageVersion').ToInt64()
      if (!$oldVersion -or (& $read) -cne 'auto-l' -or ![HostAccept]::CandidateMouse($candidate, $true) -or
          [HostAccept]::GetProp($candidate, 'AutoInputFirstPress') -eq [IntPtr]::Zero) {
        Check $false "learned page and mouse-down exist before $mutation"
        return
      }
      $expected = 'auto-l'
      $second = $null
      try {
        switch ($mutation) {
          'selection' { $box.Select(1, 3); Check ($box.SelectionLength -eq 3) 'a nonempty selection replaces the caret' }
          'readonly' { $box.ReadOnly = $true; Check $box.ReadOnly 'the same target is no longer writable' }
          'page' {
            if (!(& $isTarget)) { throw 'Page change lost focus' }
            Tap 0x08 -DelayMs 0
            Pump 68
            # Do not mistake the intermediate auto- page for the auto-o page.
            $middle = [HostAccept]::GetProp($candidate, 'AutoInputPageVersion').ToInt64()
            if (!(Send-EnglishText 'o' $isTarget)) { return }
            $expected = 'auto-o'
            $updated = Wait-EnglishCandidate $hostPid $isTarget -AfterVersion ([Math]::Max($oldVersion, $middle))
            Check ($updated -ne [IntPtr]::Zero -and (& $read) -ceq $expected) 'auto-o has a newer candidate page before release'
          }
          'focus' {
            $second = [System.Windows.Forms.TextBox]::new()
            $second.Text = $expected
            $second.Dock = 'Top'
            $form.Controls.Add($second)
            $second.BringToFront()
            $second.Select($expected.Length, 0)
            [void]$second.Focus()
            Pump 40
            Check ([HostAccept]::GetFocus() -eq $second.Handle) 'new editor has focus and the same prefix'
          }
        }
        Pump 50
        if ([HostAccept]::IsWindow($candidate)) {
          $targetPid = 0
          [void][HostAccept]::GetWindowThreadProcessId($candidate, [ref]$targetPid)
          if ($targetPid -ne $hostPid -or ![HostAccept]::CandidateMouse($candidate, $false)) {
            Check $false "old candidate belongs to this host and receives mouse-up after $mutation"
            return
          }
        }
        Pump 120
        if ($mutation -eq 'selection') {
          Check ($box.SelectionStart -eq 1 -and $box.SelectionLength -eq 3) 'release preserves the new selection'
        } elseif ($mutation -eq 'focus') {
          Check ([HostAccept]::GetFocus() -eq $second.Handle) 'release leaves focus in the new editor'
        }
        $other = Get-VocabularyRow 'parse_expr'
        $lang = Get-VocabularyRow 'auto-lang'
        $os = Get-VocabularyRow 'auto-os'
        Check ((& $read) -ceq $expected -and (!$second -or $second.Text -ceq $expected) -and
               $lang.typed -eq 3 -and $lang.selected -eq 1 -and $os.typed -eq 2 -and
               $os.selected -eq 1 -and $other.typed -eq 2 -and $other.selected -eq 1) "$mutation invalidates a personal press without editing or counting"
      } finally {
        $box.ReadOnly = $false
        if ($second) { $second.Dispose() }
        if ([HostAccept]::GetForegroundWindow() -eq $formHwnd) { [void]$box.Focus() }
        Pump 35
      }
    }
    return
  }

  if ($VocabularyStage -eq 'WinFormsSelect') {
    if ($NativeHost -ne 'WinForms') { Check $false 'WinFormsSelect requires WinForms'; return }
    $refreshSamples = @()
    $selectSamples = @()
    & $clear
    Pump 35
    $refreshWatch = [Diagnostics.Stopwatch]::StartNew()
    if (-not (Send-EnglishText 'parse' $isTarget)) { return }
    $candidate = Wait-EnglishCandidate $hostPid $isTarget
    $refreshSamples += $refreshWatch.Elapsed.TotalMilliseconds
    $clickWatch = [Diagnostics.Stopwatch]::StartNew()
    $clicked = [HostAccept]::CandidateMouse($candidate, $true) -and [HostAccept]::CandidateMouse($candidate, $false)
    Check $clicked 'mouse click selects a word learned from the other host'
    $commitMs = Wait-ReadEquals $read 'parse_expr'
    $clickWatch.Stop()
    $selectSamples += $clickWatch.Elapsed.TotalMilliseconds
    Check ($commitMs -ge 0.0 -and (& $read) -ceq 'parse_expr' -and (& $isTarget)) 'WinForms commits parse_expr learned in Notepad and keeps focus'
    Check (Wait-VocabularyRow 'parse_expr' 2 1) 'mouse selection increments parse_expr selected count exactly once'
    Report-VocabularyTiming 'english_refresh_winforms' $refreshSamples
    Report-VocabularyTiming 'english_selection_winforms' $selectSamples
    return
  }
}

function Open-TestEmoji([int]$hostPid, [scriptblock]$isTarget, [byte]$trigger = $EmojiTrigger) {
  if (-not (& $isTarget)) { return [IntPtr]::Zero }
  [HostAccept]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
  try { Tap $trigger -Shift:$true -DelayMs 0 }
  finally { [HostAccept]::keybd_event(0x11, 0, $KEYUP, [UIntPtr]::Zero) }
  Pump 105
  return [HostAccept]::VisibleCandidate($hostPid, $true)
}

function Save-TestEmojiImage([IntPtr]$popup, [string]$fileName) {
  if (-not $EmojiEvidence -or $popup -eq [IntPtr]::Zero) { return }
  $priorDpi = [HostAccept]::SetThreadDpiAwarenessContext([IntPtr](-4))
  try {
  $rect = [HostAccept+Rect]::new()
  if (-not [HostAccept]::ScreenBounds($popup, [ref]$rect)) { return }
  $width = $rect.right - $rect.left
  $height = $rect.bottom - $rect.top
  $image = [System.Drawing.Bitmap]::new($width, $height)
  $graphics = [System.Drawing.Graphics]::FromImage($image)
  try {
    $graphics.CopyFromScreen($rect.left, $rect.top, 0, 0, $image.Size)
    $image.Save((Join-Path $EmojiEvidence $fileName))
  } finally { $graphics.Dispose(); $image.Dispose() }
  } finally {
    if ($priorDpi -ne [IntPtr]::Zero) { [void][HostAccept]::SetThreadDpiAwarenessContext($priorDpi) }
  }
}

function Test-EmojiHost([int]$hostPid, [scriptblock]$read, [scriptblock]$clear,
                        [scriptblock]$isTarget) {
  & $clear
  $popup = Open-TestEmoji $hostPid $isTarget
  Check ($popup -ne [IntPtr]::Zero -and (& $isTarget) -and (& $read) -ceq '') 'hotkey opens empty favorites and preserves focus and text'
  if ($popup -eq [IntPtr]::Zero) {
    if (-not (Send-EnglishText 'jietu' $isTarget)) { return }
    $probe = [HostAccept]::VisibleCandidate($hostPid)
    Check ($probe -ne [IntPtr]::Zero) 'diagnostic candidate remains reachable'
    [void][HostAccept]::ClickToolEmoji($probe)
    Pump 80
    $clicked = [HostAccept]::VisibleCandidate($hostPid, $true)
    Check ($clicked -ne [IntPtr]::Zero) 'diagnostic toolbar can open the picker'
    Save-TestEmojiImage $clicked "$NativeHost-diagnostic.png"
    return
  }
  if (-not (Send-EnglishText 'xiaoku' $isTarget)) { return }
  Tap 0x09 -Shift:$true -DelayMs 15
  Tap 0x0D -DelayMs 20
  Pump 45
  Check ((& $read) -ceq '' -and (& $isTarget)) 'keyboard favorite adds no host text'
  Tap 0x1B -DelayMs 30
  Pump 45
  $settingsPath = Join-Path $SCRIPT:USER_DIR 'settings.ini'
  $persisted = (Test-Path -LiteralPath $settingsPath) -and
      ((Get-Content -LiteralPath $settingsPath -Raw) -match '(?m)^emoji_favorites=.*d83dde02')
  Check $persisted 'favorite saved in the isolated profile by the owner'
  $popup = Open-TestEmoji $hostPid $isTarget
  if ($popup -eq [IntPtr]::Zero) { Check $false 'favorites reopen'; return }
  Save-TestEmojiImage $popup "$NativeHost-favorites.png"
  Tap 0x0D -DelayMs 20
  Pump 70
  Check ((& $read) -ceq '😂' -and (& $isTarget)) 'reopened favorite inserts exactly one emoji'

  foreach ($sample in @(@{ query = 'thumbs up'; expected = '👍🏽'; right = 3 },
                        @{ query = 'china'; expected = '🇨🇳' },
                        @{ query = 'woman technologist'; expected = '👩‍💻' },
                        @{ query = 'daxiao'; expected = '(＾▽＾)'; kaomoji = $true })) {
    if (-not (& $isTarget)) { Check $false 'Unicode test retains original editor'; return }
    & $clear
    $popup = Open-TestEmoji $hostPid $isTarget
    if ($popup -eq [IntPtr]::Zero) { Check $false 'Unicode case opens picker'; return }
    if ($sample.kaomoji) {
      Tap 0x09 -DelayMs 10
      Tap 0x25 -DelayMs 10
    }
    if (-not (Send-EnglishText $sample.query $isTarget)) { return }
    if ($sample.right) {
      Tap 0x28 -DelayMs 10
      for ($move = 0; $move -lt $sample.right; $move++) { Tap 0x27 -DelayMs 10 }
    }
    Tap 0x0D -DelayMs 15
    Pump 55
    Check ((& $read) -ceq $sample.expected -and (& $isTarget)) "exact host UTF-16 for $($sample.query)"
  }

  & $clear
  if (-not (Send-EnglishText 'jietu' $isTarget)) { return }
  $candidate = [HostAccept]::VisibleCandidate($hostPid)
  Check ($candidate -ne [IntPtr]::Zero) 'Chinese composing input exposes the top toolbar'
  if ($candidate -eq [IntPtr]::Zero) { return }
  Save-TestEmojiImage $candidate "$NativeHost-candidate-toolbar.png"
  [void][HostAccept]::ClickToolEmoji($candidate)
  Pump 70
  $popup = [HostAccept]::VisibleCandidate($hostPid, $true)
  Check ($popup -eq $candidate -and (& $isTarget)) 'smile toolbar action expands the same HWND'
  if ($popup -eq [IntPtr]::Zero) { return }
  Tap 0x1B -DelayMs 20
  Pump 50
  Check ([HostAccept]::VisibleCandidate($hostPid) -eq $candidate -and (& $isTarget)) 'Escape returns to the same composition'
  Tap 0x71 -DelayMs 20
  Pump 40
  Check ([HostAccept]::VisibleCandidate($hostPid, $true) -eq $candidate -and (& $isTarget)) 'bare F2 expands the same HWND'
  Tap 0x71 -DelayMs 20
  Pump 40
  Check ([HostAccept]::VisibleCandidate($hostPid) -eq $candidate -and (& $isTarget)) 'bare F2 restores the same candidate view'
  $popup = Open-TestEmoji $hostPid $isTarget
  if ($popup -eq [IntPtr]::Zero) { Check $false 'Chinese combined confirmation opens picker'; return }
  Tap 0x0D -DelayMs 20
  Pump 90
  Check ((& $read) -ceq '截图😂' -and (& $isTarget)) 'Chinese complete candidate and emoji are committed together'
  & $clear
  Tap 0x10 -DelayMs 25
  Pump 70
  $popup = Open-TestEmoji $hostPid $isTarget
  if ($popup -eq [IntPtr]::Zero) { Check $false 'English mode opens the picker'; return }
  Tap 0x0D -DelayMs 20
  Pump 70
  Check ((& $read) -ceq '😂' -and (& $isTarget)) 'English mode inserts without switching input focus'
}

function Test-EmojiProtection([System.Windows.Forms.Form]$form,
                              [System.Windows.Forms.TextBox]$box) {
  $inBox = { [HostAccept]::GetForegroundWindow() -eq $form.Handle -and
             [HostAccept]::GetFocus() -eq $box.Handle }
  $box.Text = 'unchanged'
  $box.SelectionStart = $box.TextLength
  $picker = Open-TestEmoji $PID $inBox
  if ($picker -eq [IntPtr]::Zero) { Check $false 'editable target opens before stale click'; return }
  if (-not (Send-EnglishText 'xiaoku' $inBox)) { return }
  Check ([HostAccept]::PopupMouse($picker, $true, 32, 78)) 'press old search item before selection changes'
  $box.SelectionStart = 0
  Pump 40
  [void][HostAccept]::PopupMouse($picker, $false, 32, 78)
  Pump 45
  Check ($box.Text -ceq 'unchanged') 'stale mouse release leaves the new selection and document intact'
  if ([HostAccept]::VisibleCandidate($PID, $true) -ne [IntPtr]::Zero) { Tap 0x1B -DelayMs 10 }
  $box.ReadOnly = $true
  Check ((Open-TestEmoji $PID $inBox) -eq [IntPtr]::Zero -and $box.Text -ceq 'unchanged') 'read-only target refuses picker'
  $box.ReadOnly = $false

  $password = [System.Windows.Forms.TextBox]::new()
  try {
    $password.UseSystemPasswordChar = $true
    $password.Dock = 'Top'
    $form.Controls.Add($password)
    $password.BringToFront()
    [void]$password.Focus()
    Pump 45
    $inPassword = { [HostAccept]::GetForegroundWindow() -eq $form.Handle -and
                    [HostAccept]::GetFocus() -eq $password.Handle }
    Check ((& $inPassword) -and (Open-TestEmoji $PID $inPassword) -eq [IntPtr]::Zero) 'password target refuses picker'
  } finally { $password.Dispose() }
  [void]$box.Focus()
  $box.Clear()
  Pump 40
  if (-not (Send-EnglishText 'nihao' $inBox)) { return }
  Tap 0x09 -DelayMs 24
  Pump 30
  $picker = Open-TestEmoji $PID $inBox
  if ($picker -eq [IntPtr]::Zero) { Check $false 'partial composition opens picker'; return }
  $prior = $box.Text
  if (-not (Send-EnglishText 'xiaoku' $inBox)) { return }
  Tap 0x0D -DelayMs 24
  Pump 50
  Check ($box.Text -ceq $prior -and [HostAccept]::HasVisibleCandidate($PID) -and
         [HostAccept]::HasModeHint($PID, '请先完成选字')) 'partial composition rejects emoji and restores original candidates'
  Tap 0x1B -DelayMs 20
  Pump 35
}

function Test-ReopenedEmoji([System.Windows.Forms.Form]$form,
                            [System.Windows.Forms.TextBox]$box) {
  $inBox = { [HostAccept]::GetForegroundWindow() -eq $form.Handle -and
             [HostAccept]::GetFocus() -eq $box.Handle }
  $box.Clear()
  Check ((Open-TestEmoji $PID $inBox 0x71) -eq [IntPtr]::Zero) 'remapped profile no longer opens from F2'
  $picker = Open-TestEmoji $PID $inBox 0x70
  Check ($picker -ne [IntPtr]::Zero) 'remapped Ctrl+Shift+F1 opens picker'
  if ($picker -eq [IntPtr]::Zero) { return }
  Tap 0x0D -DelayMs 20
  Pump 75
  Check ($box.Text -ceq '😂') 'favorite persists across host and owner processes'
  $box.Clear()
  $picker = Open-TestEmoji $PID $inBox 0x70
  if ($picker -eq [IntPtr]::Zero) { Check $false 'favorite opens before removing'; return }
  Tap 0x09 -Shift:$true -DelayMs 15
  Tap 0x0D -DelayMs 20
  Pump 50
  $settings = Get-Content -LiteralPath (Join-Path $SCRIPT:USER_DIR 'settings.ini') -Raw
  Check ($settings -match '(?m)^emoji_favorites=\r?$' -and $box.Text -ceq '') 'unfavorite persists and does not write editor text'
  Tap 0x1B -DelayMs 20
  Pump 35
}

function Run-SelfHostedChecks {
  $form = New-Object System.Windows.Forms.Form
  $form.Text = 'AutoIME host acceptance'
  $form.Width = 720; $form.Height = 200
  $form.StartPosition = 'CenterScreen'
  $form.TopMost = $true
  $box = New-Object System.Windows.Forms.TextBox
  $box.Multiline = $true
  if ($EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) { $box.AcceptsTab = $true; $box.AcceptsReturn = $true }
  $box.Dock = 'Fill'
  $form.Controls.Add($box)
  $form.Add_Shown({ $form.Activate(); $box.Focus() })
  [void]$form.Show()
  $form.Activate(); $box.Focus()
  if ($QuickAddRecovery -or $SavedTermProfile -or $NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
    Pump 160
  } else {
    for ($i = 0; $i -lt 10; $i++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 80 }
  }
  if ($NativeIndicator -or $SavedTermProfile -or $QuickAddRecovery -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
    Write-Host ('[host] WinForms TSF profile activation=0x{0:X8}' -f [HostAccept]::ActivateAutoInput())
    Pump 200
  }

  $formHwnd = $form.Handle
  # Every typing batch runs only while this form is the VERIFIED foreground
  # window; otherwise keys could reach an unrelated application.
  function Type-IntoForm([string]$code, [byte]$label, [bool]$casePreserving = $false) {
    if (-not (Assert-Foreground $formHwnd 'self-host form')) { return $null }
    # Foreground is not enough: the window may not own the keyboard focus, in
    # which case keybd_event would reach whatever window does. Claim focus on
    # our own text box (allowed inside this thread) and verify it.
    $boxHwnd = $box.Handle
    [void][HostAccept]::SetFocus($boxHwnd)
    [System.Windows.Forms.Application]::DoEvents()
    if ([HostAccept]::GetFocus() -ne $boxHwnd) {
      Write-Host '[host] SAFETY: the test text box does not own keyboard focus; refusing to type'
      Check $false 'self-host text box owns keyboard focus'
      return $null
    }
    [void]$box.Clear()
    [void]$box.Focus()
    [System.Windows.Forms.Application]::DoEvents()
    # Re-assert foreground before EVERY key: other applications on this machine
    # can steal the foreground mid-batch, and a leaked key would type into them.
    foreach ($ch in $code.ToCharArray()) {
      if (-not (Force-Foreground $formHwnd)) { return $null }
      if ([HostAccept]::GetFocus() -ne $boxHwnd) { [void][HostAccept]::SetFocus($boxHwnd) }
      Tap (Get-TestVk $ch) -Shift:($casePreserving -and [char]::IsUpper($ch))
      [System.Windows.Forms.Application]::DoEvents()
    }
    if ($QuickAddRecovery -or $SavedTermProfile -or $NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) { Pump 90 } else { Start-Sleep -Milliseconds 420 }
    if (-not (Force-Foreground $formHwnd)) { return $null }
    if ($label -ne 0) { Tap $label }
    if ($QuickAddRecovery -or $SavedTermProfile -or $NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
      Pump 120
    } else {
      for ($k = 0; $k -lt 14; $k++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 50 }
    }
    return [string]$box.Text
  }

  # Readiness + identity probe: only AutoIME commits "ros" as "ROS 2".
  $active = $false
  $safe = $true
  $attempts = if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) { 3 } else { 30 }
  $readiness = @{ down = 0; press = 0; up = 0 }
  $onDown = [System.Windows.Forms.KeyEventHandler]{ $readiness.down++ }
  $onPress = [System.Windows.Forms.KeyPressEventHandler]{ $readiness.press++ }
  $onUp = [System.Windows.Forms.KeyEventHandler]{ $readiness.up++ }
  $box.add_KeyDown($onDown)
  $box.add_KeyPress($onPress)
  $box.add_KeyUp($onUp)
  for ($t = 0; $t -lt $attempts -and -not $active -and $safe; $t++) {
    $got = Type-IntoForm 'ros' 0x31
    if ($null -eq $got) { $safe = $false; break }
    if ($got -eq $ZH_ROS) { $active = $true }
    else {
      $box.Clear(); Start-Sleep -Milliseconds 200
      if (-not ($NativeIndicator -or $SavedTermProfile -or $QuickAddRecovery) -and ($t % 5) -eq 4) { ToggleIme; Start-Sleep -Milliseconds 200 }
    }
  }
  $box.remove_KeyDown($onDown)
  $box.remove_KeyPress($onPress)
  $box.remove_KeyUp($onUp)
  if (!$active) {
    Write-Host ("[host] readiness attempts={0} safe={1} down={2} press={3} up={4}" -f
        $t,$safe,$readiness.down,$readiness.press,$readiness.up)
  }
  Check $active 'self-host AutoIME active (probe ros -> ROS 2)'
  if (-not $active -or -not $safe) { $form.Close(); $form.Dispose(); return }

  if ($AiAssistant) {
    try {
      $boxHwnd = $box.Handle
      Test-AiAssistantHost $formHwnd $PID { [string]$box.Text } {
        $box.Clear(); $box.SelectionStart = 0; $box.SelectionLength = 0; Pump 30
      } {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $boxHwnd
      }
    } finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($VoiceCleanup) {
    try {
      Test-VoiceCleanupHost $formHwnd $PID { [string]$box.Text } {
        $box.Clear(); $box.SelectionStart = 0; $box.SelectionLength = 0; Pump 20
      } {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $box.Handle
      }
    } finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($EmojiCase) {
    try {
      if ($EmojiCoverage -eq 'Protection') { Test-EmojiProtection $form $box; return }
      if ($EmojiCoverage -eq 'Saved') { Test-ReopenedEmoji $form $box; return }
      $boxHwnd = $box.Handle
      Test-EmojiHost $PID { [string]$box.Text } { $box.Clear(); Pump 32 } {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $boxHwnd
      }
    } finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($EnglishCase) {
    try {
      $boxHwnd = $box.Handle
      if ($EnglishCoverage -eq 'ProgrammingVocabulary') {
        $inBox = {
          [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $boxHwnd
        }
        $clearWinFormsVocabulary = {
          if (-not (& $inBox)) { throw 'WinForms lost focus before field reset' }
          $box.Clear()
          Pump 20
        }
        Test-ProgrammingVocabularyHost $PID { [string]$box.Text } $clearWinFormsVocabulary $inBox
        if ($VocabularyStage -eq 'WinFormsLearn' -and (& $inBox)) {
          $progWord = 'auto-lang'
          foreach ($method in @('paste', 'autofill', 'voice', 'f4')) {
            $box.Clear()
            if ($method -eq 'paste') { $box.Paste($progWord) }
            elseif ($method -eq 'autofill') { $box.SelectedText = $progWord }
            else { $box.Text = $progWord }
            $box.SelectionStart = $box.Text.Length
            Pump 35
            if (-not (Send-EnglishText ' ' $inBox)) { return }
            Pump 45
            Check ($box.Text -ceq ($progWord + ' ') -and (Get-VocabularyRow $progWord).typed -eq 3) "$method programmatic writeback does not increment a known word"
          }
        }
        if ($VocabularyStage -eq 'WinFormsSelect' -and (& $inBox)) {
          $box.Clear()
          Pump 35
          $password = [System.Windows.Forms.TextBox]::new()
          $password.UseSystemPasswordChar = $true
          $password.Dock = 'Top'
          $form.Controls.Add($password)
          $password.BringToFront()
          $password.Focus()
          Pump 55
          $inPassword = {
            [HostAccept]::GetForegroundWindow() -eq $formHwnd -and
              [HostAccept]::GetFocus() -eq $password.Handle
          }
          Send-EnglishText 'protect-word ' $inPassword | Out-Null
          Send-EnglishText 'protect-word ' $inPassword | Out-Null
          Pump 250
          Check ($null -eq (Get-VocabularyRow 'protect-word')) 'protected ordinary typing is not observed or persisted'
          $password.Dispose()
          $box.Clear()
          Pump 35
          $box.ReadOnly = $true
          $null = $box.Focus()
          Pump 35
          Send-EnglishText 'readonly-word ' $inBox | Out-Null
          Send-EnglishText 'readonly-word ' $inBox | Out-Null
          Pump 220
          Check ($box.Text -ceq '' -and $null -eq (Get-VocabularyRow 'readonly-word')) 'read-only field receives no text and produces no observation'
          $box.ReadOnly = $false
        }
        return
      }
      Test-EnglishHost $PID { [string]$box.Text } { $box.Clear(); Pump 35 } {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $boxHwnd
      }
      if ($EnglishCoverage -ne 'Selection') { return }
      $inBox = {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $boxHwnd
      }
      if (-not (& $inBox)) { Check $false 'isolation test starts in the editing box'; return }
      $box.Clear()
      Pump 35
      if (-not (Send-EnglishText 'enviro' $inBox)) { return }
      $candidate = Wait-EnglishCandidate $PID $inBox
      Check ([HostAccept]::CandidateMouse($candidate, $true)) 'mouse press captured before changing fields'
      $password = [System.Windows.Forms.TextBox]::new()
      $password.UseSystemPasswordChar = $true
      $password.Dock = 'Top'
      $form.Controls.Add($password)
      $password.BringToFront()
      $password.Focus()
      Pump 55
      [void][HostAccept]::CandidateMouse($candidate, $false)
      Pump 37
      Check ($box.Text -ceq 'enviro' -and $password.Text -ceq '' -and
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and
        [HostAccept]::GetFocus() -eq $password.Handle) 'changing fields drops the old candidate without writing either field'
      if (Send-EnglishText 'enviro' {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and
          [HostAccept]::GetFocus() -eq $password.Handle
      }) {
        Check ($password.Text -ceq 'enviro' -and -not [HostAccept]::HasVisibleCandidate($PID)) 'password literal without candidates'
      }
      $password.Dispose()
      $box.ReadOnly = $true
      $null = $box.Focus()
      Pump 35
      if (Send-EnglishText 'x' $inBox) {
        Check ($box.Text -ceq 'enviro' -and -not [HostAccept]::HasVisibleCandidate($PID)) 'read-only field keeps its text without candidates'
      }
    } finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($ProgrammerCase) {
    try { Test-ProgrammerCase $formHwnd { [string]$box.Text } { $box.Clear(); Pump 45 } }
    finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($QuickAddRecovery) {
    try { Test-QuickAddRecovery $form $box }
    finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($SavedTermProfile) {
    try {
      foreach ($code in @('astw','asitw','aositawei')) {
        $got = Type-IntoForm $code 0x31
        Check ($got -ceq '奥司他韦') "WinForms reopened host recalls $code (actual [$got])"
      }
    } finally { $form.Close(); $form.Dispose() }
    return
  }
  if ($NativeIndicator) {
    try {
      if (-not (Assert-Foreground $formHwnd 'WinForms native indicator test')) { return }
      [void]$box.Focus()
      Pump 100
      Test-NativeIndicator 'WinForms' $formHwnd { [string]$box.Text } { $box.Clear(); Pump 100 }
      if (-not (Assert-Foreground $formHwnd 'WinForms password test')) { return }
      $password = [System.Windows.Forms.TextBox]::new()
      $password.UseSystemPasswordChar = $true
      $password.Dock = 'Top'
      $form.Controls.Add($password)
      $password.BringToFront()
      $password.Focus()
      Pump 100
      $validFocus = [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $password.Handle
      Check $validFocus 'WinForms password control owns keyboard focus'
      if (-not $validFocus) { return }
      foreach ($ch in 'ni1'.ToCharArray()) {
        if ([HostAccept]::GetForegroundWindow() -ne $formHwnd -or [HostAccept]::GetFocus() -ne $password.Handle) { return }
        Tap (Get-TestVk $ch)
        Pump 55
      }
      Check ($password.Text -ceq 'ni1') 'WinForms password field receives literal keys, with no Chinese candidate commit'
      $password.Dispose()
      $box.Focus()
      Pump 110
      Check (@(Get-InputIndicators | Where-Object Name -Match 'AutoInput.*中文$').Count -eq 1) 'WinForms normal text field restores enabled Chinese mode icon'
    }
    finally { $form.Close(); $form.Dispose() }
    return
  }

  $cases = @(
    @{ code = 'nihao'; label = 0x31; expect = '你好'; name = 'self-host nihao -> 你好' },
    @{ code = 'zlby'; label = 0x31; expect = '增量编译'; name = 'self-host zlby -> 增量编译' },
    @{ code = 'lxpy'; label = 0x31; expect = '离线拼音'; name = 'self-host lxpy -> 离线拼音' },
    @{ code = 'hxck'; label = 0x31; expect = '候选窗口'; name = 'self-host hxck -> 候选窗口' },
    @{ code = 'shide'; label = 0x31; expect = '是的'; name = 'self-host shide -> 是的' },
    @{ code = 'sd'; label = 0x31; expect = '是的'; name = 'self-host sd -> 是的' }
  )
  foreach ($c in $cases) {
    $got = Type-IntoForm $c.code ([byte]$c.label)
    if ($null -eq $got) { $safe = $false; break }
    Write-Host "[host] $($c.code) -> [$got] expected [$($c.expect)]"
    Check ($got -eq $c.expect) $c.name
  }

  foreach ($code in @('auto-shell', 'auto/shell', 'auto.at', '5.', '5.4', '12.34')) {
    if (-not $safe) { break }
    $label = if ($code[0] -ge '0' -and $code[0] -le '9') { 0 } else { 0x0D }
    $got = Type-IntoForm $code $label
    if ($null -eq $got) { $safe = $false; break }
    Check ($got -ceq $code) "self-host Chinese mode preserves $code (actual [$got])"
  }

  # PLAN-078 T-01/T-05 through the real TSF path: single-letter `s` stays
  # Chinese, `SQ` is the explicit case-sensitive trigger, `AS` is the personal
  # term seeded into this isolated profile.
  if ($safe) {
    $got = Type-IntoForm 's' 0x31
    if ($null -eq $got) { $safe = $false } else {
      Check ($got -eq $ZH_SHI) 'self-host s -> 是 (single letter stays Chinese)'
    }
  }
  if ($safe) {
    $got = Type-IntoForm 'SQ' 0x31 $true
    if ($null -eq $got) { $safe = $false } else {
      Write-Host "[host] SQ -> [$got] expected [SQLite]"
      Check ($got -eq 'SQLite') 'self-host SQ -> SQLite (explicit trigger)'
    }
  }
  if ($safe) {
    $got = Type-IntoForm 'AS' 0x31 $true
    if ($null -eq $got) { $safe = $false } else {
      Write-Host "[host] AS -> [$got] expected [AutoScape]"
      Check ($got -eq 'AutoScape') 'self-host AS -> AutoScape (personal term)'
    }
  }

  $before = LogCount 'shift_click_toggle'
  $symbols = @(
    @{ vk = 0xBA; shift = $false; expect = '；'; name = 'self-host ; -> ；' },
    @{ vk = 0xBA; expect = '：'; name = 'self-host Shift+; -> ：' },
    @{ vk = 0xBB; expect = '+'; name = 'self-host Shift+= -> +' },
    @{ vk = 0xBF; expect = '?'; name = 'self-host Shift+/ -> ? with default programmer mode' },
    @{ vk = 0x31; expect = '！'; name = 'self-host Shift+1 -> ！' }
  )
  foreach ($s in $symbols) {
    if (-not $safe -or -not (Assert-Foreground $formHwnd 'self-host symbols')) { break }
    $box.Clear(); $box.Focus(); [System.Windows.Forms.Application]::DoEvents()
    Tap ([byte]$s.vk) -Shift:($s.shift -ne $false)
    for ($k = 0; $k -lt 14; $k++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 50 }
    Write-Host "[host] symbol got [$($box.Text)] expected [$($s.expect)]"
    Check ($box.Text -eq $s.expect) $s.name
  }
  $after = LogCount 'shift_click_toggle'
  Check ($after -eq $before) 'no shift_click_toggle recorded for Shift+symbols'
  $form.Close(); $form.Dispose()
}

# ------------------------------------------------------ 2. Notepad (real host)
function Test-NotepadTarget([IntPtr]$hwnd, [string]$leaf, [switch]$WithoutActivating) {
  if ($WithoutActivating) {
    if ([HostAccept]::GetForegroundWindow() -ne $hwnd) { return $false }
  } elseif (-not (Force-Foreground $hwnd)) {
    return $false
  }
  $title = [System.Text.StringBuilder]::new(512)
  [void][HostAccept]::GetWindowText($hwnd, $title, $title.Capacity)
  return $title.ToString().Contains($leaf, [StringComparison]::OrdinalIgnoreCase)
}
function Get-NotepadTextPattern([IntPtr]$hwnd, [string]$expected = '') {
  $window = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
  if ($EmojiCase) {
    $focused = [System.Windows.Automation.AutomationElement]::FocusedElement
    $pattern = $null
    if ($focused -and $focused.Current.ProcessId -eq $window.Current.ProcessId -and
        $focused.TryGetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern, [ref]$pattern) -and
        $null -ne $pattern.DocumentRange -and
        (-not $expected -or $pattern.DocumentRange.GetText(-1).Trim([char]32,[char]13,[char]10) -ceq $expected)) {
      return $pattern
    }
  }
  foreach ($kind in @([System.Windows.Automation.ControlType]::Document, [System.Windows.Automation.ControlType]::Edit)) {
    $condition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty, $kind)
    foreach ($element in $window.FindAll([System.Windows.Automation.TreeScope]::Descendants, $condition)) {
      if ($EmojiCase -and $element.Current.IsOffscreen) { continue }
      $pattern = $null
      if ($element.TryGetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern, [ref]$pattern) -and
          $null -ne $pattern.DocumentRange -and
          (-not $expected -or $pattern.DocumentRange.GetText(-1).Trim([char]32,[char]13,[char]10) -ceq $expected)) {
        return $pattern
      }
    }
  }
  return $null
}
function Read-NotepadText {
  if (($EnglishCase -or $EmojiCase) -and -not (Test-NotepadTarget $hwnd $leaf -WithoutActivating)) {
    throw 'The Notepad scratch document lost focus before text readback'
  }
  $range = $textPattern.DocumentRange
  if ($null -eq $range -and (Test-NotepadTarget $hwnd $leaf -WithoutActivating)) {
    $pattern = Get-NotepadTextPattern $hwnd
    if ($null -ne $pattern) { $range = $pattern.DocumentRange }
  }
  if ($null -eq $range) { throw 'The active Notepad scratch document has no text range' }
  $raw = $range.GetText(-1)
  if ($EmojiCase -and $editorPrefix -and $raw.StartsWith($editorPrefix, [StringComparison]::Ordinal)) {
    $raw = $raw.Substring($editorPrefix.Length)
  }
  if ($terminator -and $raw.EndsWith($terminator, [StringComparison]::Ordinal)) {
    return $raw.Substring(0, $raw.Length - $terminator.Length)
  }
  return $raw
}
function Clear-Notepad {
  if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
    [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}{RIGHT}')
    Pump 50
    return
  }
  [System.Windows.Forms.SendKeys]::SendWait('^a')
  Start-Sleep -Milliseconds 100
  [System.Windows.Forms.SendKeys]::SendWait('{DEL}')
  Start-Sleep -Milliseconds 150
}

function Run-NotepadChecks {
  $file = Join-Path $env:TEMP ('autoime-host-' + [guid]::NewGuid().ToString('N') + '.txt')
  $existingNotepad = @(Get-Process -Name Notepad -ErrorAction SilentlyContinue |
                       Select-Object -ExpandProperty Id)
  if ($existingNotepad.Count -gt 0 -and -not ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup)) {
    Check $false 'notepad preparation: save and close existing Notepad windows for isolated input'
    return
  }
  $sentinel = if ($EmojiCase) { 'autoime-test-' + [guid]::NewGuid().ToString('N') } else { '' }
  [IO.File]::WriteAllText($file, [string]$sentinel, [Text.UTF8Encoding]::new($false))
  $notepadArgs = '"' + $file + '"'
  if ($ProgrammerCase -like 'Stroke*' -or $EmojiCase -or $AiAssistant -or $VoiceCleanup -or $EnglishCoverage -eq 'ProgrammingVocabulary') {
    $notepadArgs = $notepadArgs + ' --multiInst'
  }
  $launch = Get-Date
  Start-Process notepad.exe -ArgumentList $notepadArgs
  $win = $null
  $leaf = Split-Path $file -Leaf
  for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Milliseconds 120
    $win = [HostAccept]::VisibleWindows() | Where-Object { $_ -match [regex]::Escape($leaf) } | Select-Object -First 1
    if ($win) { break }
  }
  if (-not $win) {
    Check $false 'notepad window found'
    Remove-Item $file -ErrorAction SilentlyContinue
    return
  }
  $parts = $win -split '\|'
  $winPid = [int]$parts[0]
  $hwnd = [IntPtr][long]$parts[1]
  Write-Host "[host] notepad window pid=$winPid title=$($parts[2])"
  if ($ProgrammerCase -like 'Stroke*' -and $existingNotepad -contains $winPid) {
    throw 'Stroke acceptance requires a fresh isolated Notepad process'
  }
  $processStart = (Get-Process -Id $winPid).StartTime
  if ($ProgrammerCase -like 'Stroke*' -and $processStart -lt $launch) {
    throw 'Refusing to send any input to a previous Notepad instance'
  }
  $freshImage = $processStart -ge (Get-Item $installed).LastWriteTime
  if (($EnglishCase -or $EmojiCase) -and $existingNotepad -contains $winPid) {
    # Setup can preserve the DLL's build timestamp. A process started during
    # packaging may still map the previous DLL at the same on-disk path.
    $freshImage = $freshImage -and $InstallVerifiedAt -ne [datetime]::MinValue -and
                  $processStart -ge $InstallVerifiedAt
  }
  if (($ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) -and [HostAccept]::GetForegroundWindow() -ne $hwnd) {
    $shell = New-Object -ComObject WScript.Shell
    [void]$shell.AppActivate($winPid)
  }
  $okFocus = Test-NotepadTarget $hwnd $leaf
  Check $okFocus 'notepad is the foreground window'
  if (-not $okFocus) {
    if ($VoiceCleanup) {
      $npEarly = Get-Process -Id $winPid -ErrorAction SilentlyContinue
      if ($npEarly) { [void]$npEarly.CloseMainWindow() }
      Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
    }
    return
  }
  try {
    if ($ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
      $rule = if ($EnglishCase) { 'verified package installation' } else { 'installed TSF DLL build' }
      Check $freshImage "notepad was launched after the $rule"
      if (-not $freshImage) {
        if ($VoiceCleanup) {
          $npFresh = Get-Process -Id $winPid -ErrorAction SilentlyContinue
          if ($npFresh) { [void]$npFresh.CloseMainWindow() }
          Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
        }
        return
      }
    }
    if ($ProgrammerCase -like 'Stroke*') {
      $limit = [Environment]::TickCount64 + 1400
      do {
        Pump 55
        $mapped = @(Get-Process -Id $winPid -Module -ErrorAction SilentlyContinue |
            Where-Object FileName -EQ $installed)
      } while (!$mapped.Count -and [Environment]::TickCount64 -lt $limit)
      if ($mapped.Count -ne 1 -or (Get-FileHash -LiteralPath $mapped[0].FileName).Hash -ne $buildHash -or
          !(Test-NotepadTarget $hwnd $leaf -WithoutActivating)) {
        throw 'Notepad does not have the isolated TSF image and scratch target'
      }
      $strokeImageVerified = $true
    }
    $textPattern = Get-NotepadTextPattern $hwnd $sentinel
    if ($AiAssistant -or $VoiceCleanup) {
      $npDeadline = [Environment]::TickCount64 + 3000
      while ($null -eq $textPattern -and [Environment]::TickCount64 -lt $npDeadline) {
        Pump 120
        $textPattern = Get-NotepadTextPattern $hwnd
      }
    }
    Check ($null -ne $textPattern) 'notepad editing surface exposes the owned scratch document'
    if ($null -eq $textPattern) { return }
    $terminator = $textPattern.DocumentRange.GetText(-1)
    if ($sentinel) {
      if (-not (Test-NotepadTarget $hwnd $leaf -WithoutActivating)) {
        Check $false 'notepad scratch sentinel retains focus'
        return
      }
      $start = $terminator.IndexOf($sentinel, [StringComparison]::Ordinal)
      $editorPrefix = $terminator.Substring(0, $start)
      $terminator = $terminator.Substring($start + $sentinel.Length)
      Clear-Notepad
      Check ((Read-NotepadText) -ceq '') 'notepad scratch was cleared after validating the sentinel'
      if ((Read-NotepadText) -cne '') { return }
    } elseif ($terminator -match '[^\r\n]') {
      Check $false 'notepad scratch document starts empty'
      return
    }

  # Readiness + identity probe (fresh user dir: first activation deploys).
  $active = $false
  $safe = $true
  $attempts = if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) { 3 } else { 40 }
  for ($t = 0; $t -lt $attempts -and -not $active -and $safe; $t++) {
    if (-not (Test-NotepadTarget $hwnd $leaf)) { $safe = $false; break }
    Clear-Notepad
    if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) {
      foreach ($ch in 'ros'.ToCharArray()) { Tap (Get-TestVk $ch) -DelayMs 24 }
      Pump 90
      Tap 0x31 -DelayMs 24
      Pump 120
    } else {
      Type-Letters 'ros'
      Start-Sleep -Milliseconds 350
      Tap 0x31
      Start-Sleep -Milliseconds 350
    }
    if ((Read-NotepadText) -eq $ZH_ROS) { $active = $true }
    if (((($t % 8) -eq 7) -or (($NativeIndicator -or $EnglishCase -or $EmojiCase) -and $t -eq 0)) -and -not $active) {
      ToggleIme
      Start-Sleep -Milliseconds 300
      if (-not (Test-NotepadTarget $hwnd $leaf)) { $safe = $false }
    }
  }
  Check $active 'notepad AutoIME active (probe ros -> ROS 2)'
  if (-not $active) { return }

  if ($AiAssistant) {
    $editorFocus = [HostAccept]::Gui($hwnd).focus
    Test-AiAssistantHost $hwnd $winPid { Read-NotepadText } { Clear-Notepad } {
      (Test-NotepadTarget $hwnd $leaf -WithoutActivating) -and
        [HostAccept]::GetForegroundWindow() -eq $hwnd
    }
    return
  }
  if ($VoiceCleanup) {
    Test-VoiceCleanupHost $hwnd $winPid { Read-NotepadText } { Clear-Notepad } {
      (Test-NotepadTarget $hwnd $leaf -WithoutActivating) -and
        [HostAccept]::GetForegroundWindow() -eq $hwnd
    }
    return
  }
  if ($EmojiCase) {
    $editorFocus = [HostAccept]::Gui($hwnd).focus
    Test-EmojiHost $winPid { Read-NotepadText } { Clear-Notepad } {
      (Test-NotepadTarget $hwnd $leaf -WithoutActivating) -and
        [HostAccept]::Gui($hwnd).focus -eq $editorFocus
    }
    return
  }
  if ($EnglishCase) {
    $editorFocus = [HostAccept]::Gui($hwnd).focus
    Check ($editorFocus -ne [IntPtr]::Zero) 'notepad scratch editor owns keyboard focus'
    if ($editorFocus -eq [IntPtr]::Zero) { return }
    if ($EnglishCoverage -eq 'ProgrammingVocabulary') {
      Test-ProgrammingVocabularyHost $winPid { Read-NotepadText } { Clear-Notepad } {
        (Test-NotepadTarget $hwnd $leaf -WithoutActivating) -and
          [HostAccept]::Gui($hwnd).focus -eq $editorFocus
      }
      return
    }
    Test-EnglishHost $winPid { Read-NotepadText } { Clear-Notepad } {
      (Test-NotepadTarget $hwnd $leaf -WithoutActivating) -and
        [HostAccept]::Gui($hwnd).focus -eq $editorFocus
    }
    return
  }
  if ($ProgrammerCase) {
    Test-ProgrammerCase $hwnd { Read-NotepadText } { Clear-Notepad }
    return
  }
  if ($NativeIndicator) {
    Test-NativeIndicator 'Notepad' $hwnd { Read-NotepadText } { Clear-Notepad }
    return
  }

  foreach ($code in @('auto-shell', 'auto/shell', 'auto.at', '5.4', '12.34')) {
    if (-not (Test-NotepadTarget $hwnd $leaf)) {
      Check $false 'notepad scratch tab retains focus'
      return
    }
    Clear-Notepad
    foreach ($ch in $code.ToCharArray()) {
      if (-not (Test-NotepadTarget $hwnd $leaf)) {
        Check $false 'notepad scratch tab retains focus during input'
        return
      }
      Tap (Get-TestVk $ch)
      if ($code -eq '5.4' -and $ch -eq '.') {
        Check ((Read-NotepadText) -ceq '5.') 'notepad shows ASCII decimal immediately at 5.'
      }
    }
    if ($code[0] -eq 'a') {
      if (-not (Test-NotepadTarget $hwnd $leaf)) {
        Check $false 'notepad scratch tab retains focus before Enter'
        return
      }
      Tap 0x0D
    }
    $got = Read-NotepadText
    Check ($got -ceq $code) "notepad Chinese mode preserves $code (actual [$got])"
  }

  $before = LogCount 'shift_click_toggle'
  if (-not (Test-NotepadTarget $hwnd $leaf)) {
    Check $false 'notepad scratch tab retains focus for Chinese regressions'
    return
  }
  Clear-Notepad
  $seq = @(
    @{ code = 'nihao'; label = 0x31; expect = '你好' },
    @{ code = 'zlby'; label = 0x31; expect = '增量编译' },
    @{ code = 'lxpy'; label = 0x31; expect = '离线拼音' },
    @{ code = 'hxck'; label = 0x31; expect = '候选窗口' },
    @{ code = 'shide'; label = 0x31; expect = '是的' },
    @{ code = 'sd'; label = 0x31; expect = '是的' }
  )
  $expected = ''
  foreach ($c in $seq) {
    if (-not (Test-NotepadTarget $hwnd $leaf)) { $safe = $false; break }
    Type-Letters $c.code
    Start-Sleep -Milliseconds 450
    Tap ([byte]$c.label)
    Start-Sleep -Milliseconds 700
    $expected += $c.expect
  }
  if ($safe -and (Test-NotepadTarget $hwnd $leaf)) {
    Tap 0xBA                # ; -> ；
    Tap 0xBA -Shift:$true   # Shift+; -> ：
    Start-Sleep -Milliseconds 800
    $expected += '；：'
  } else {
    $safe = $false
  }
  $got1 = Read-NotepadText
  Check ($got1 -eq $expected) 'notepad Shift+; commits ：'
  if ($safe -and (Test-NotepadTarget $hwnd $leaf)) {
    Tap 0xBB -Shift:$true   # Shift+= -> +
    Start-Sleep -Milliseconds 800
    $expected += '+'
  } else {
    $safe = $false
  }
  $got2 = Read-NotepadText
  Check ($got2 -eq $expected) 'notepad Shift+= commits +'
  $got = Read-NotepadText
  if ($got -ne $expected) {
    Start-Sleep -Milliseconds 700
    $got = Read-NotepadText
  }
  Write-Host "[host] notepad text=[$got]"
  Write-Host "[host] expected     =[$expected]"
  Check ($got -eq $expected) 'notepad typed sequence matches (terms, 是的, ：, +)'
  $after = LogCount 'shift_click_toggle'
  Check ($after -eq $before) 'notepad Shift+symbols did not toggle the mode'
  } finally {
    # Close only the scratch tab. Other tabs may share the same process and window.
    if ($ProgrammerCase -like 'Stroke*' -and (!$strokeImageVerified -or !$active)) {
      # No test text has been committed when readiness fails. Keyboard events
      # can also be unavailable for Ctrl+W. Close only the new, named window.
      $scratch = Get-Process -Id $winPid -ErrorAction SilentlyContinue
      if ($scratch -and $scratch.StartTime -eq $processStart -and
          $scratch.MainWindowHandle -eq $hwnd -and $existingNotepad -notcontains $winPid -and
          $scratch.MainWindowTitle.StartsWith($leaf, [StringComparison]::OrdinalIgnoreCase)) {
        [void]$scratch.CloseMainWindow()
        if ($scratch.WaitForExit(1000)) { Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue }
      }
    } elseif (Test-NotepadTarget $hwnd $leaf) {
      [System.Windows.Forms.SendKeys]::SendWait('^s')
      Start-Sleep -Milliseconds $(if ($NativeIndicator) { 100 } else { 220 })
      if (Test-NotepadTarget $hwnd $leaf) {
        [System.Windows.Forms.SendKeys]::SendWait('^w')
        Start-Sleep -Milliseconds $(if ($NativeIndicator) { 80 } else { 180 })
        Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
      }
    }
    if ($AiAssistant -or $VoiceCleanup) {
      $np = Get-Process -Id $winPid -ErrorAction SilentlyContinue
      if ($np) { [void]$np.CloseMainWindow() }
      Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
    }
  }
}

function Invoke-HostCase([string]$name, [scriptblock]$action) {
  $watch = [Diagnostics.Stopwatch]::StartNew()
  try { & $action }
  finally {
    $watch.Stop()
    if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup -or $QuickLookup) {
      Write-Host ('NATIVE_CASE {0} ms={1:F3}' -f $name, $watch.Elapsed.TotalMilliseconds)
      Check ($watch.ElapsedMilliseconds -le 10000) "$name native case within 10 seconds"
    }
  }
}


function Run-QuickLookupExternalProbe([string]$Mode) {
  if (-not $LookupProbeExe -or -not (Test-Path -LiteralPath $LookupProbeExe)) {
    throw "Prebuilt LookupProbeExe missing (pre-test build stage required): $LookupProbeExe"
  }
  $outJson = Join-Path $StagedInstallDir ('..\ql-probe-' + $Mode + '-result.json')
  $outJson = [IO.Path]::GetFullPath($outJson)
  if (Test-Path -LiteralPath $outJson) { Remove-Item -LiteralPath $outJson -Force -ErrorAction SilentlyContinue }
  try {
    & $LookupProbeExe $Mode $LookupBroker $LookupInstallJson $StagedInstallDir $outJson
    $probeRc = $LASTEXITCODE
    if (Test-Path -LiteralPath $outJson) {
      $res = Get-Content -LiteralPath $outJson -Raw | ConvertFrom-Json
      foreach ($c in $res.checks) { Check ([bool]$c.ok) ("ql[" + $Mode + "] " + $c.name + " :: " + $c.detail) }
      Check ($res.ok -eq $true -and $res.elapsed_ms -le 10000) ("QuickLookup " + $Mode + " probe all assertions passed within 10s (" + $res.elapsed_ms + " ms)")
    } else {
      Check $false "QuickLookup probe wrote result json (rc=$probeRc)"
    }
  } finally {
    Write-Host ("QL_PROBE_JSON=" + $outJson)
  }
}

$hkcuClsid = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
$createdHkcuOverride = $false
try {
  if ($stagedMode) {
    $preInproc = Get-Item -LiteralPath (Join-Path $hkcuClsid 'InprocServer32') -ErrorAction SilentlyContinue
    if ($null -ne $preInproc -and -not [string]::IsNullOrEmpty([string]$preInproc.GetValue(''))) {
      throw "Refusing to overwrite existing per-user CLSID key $hkcuClsid"
    }
    if (Test-Path -LiteralPath $hkcuClsid) {
      $rkEmpty = Get-Item -LiteralPath $hkcuClsid -ErrorAction SilentlyContinue
      if ($null -ne $rkEmpty -and $rkEmpty.SubKeyCount -eq 0 -and $rkEmpty.ValueCount -eq 0) {
        Remove-Item -LiteralPath $hkcuClsid -Force -ErrorAction SilentlyContinue
      }
    }
    $inproc = Join-Path $hkcuClsid 'InprocServer32'
    New-Item -Path $inproc -Force | Out-Null
    Set-Item -LiteralPath $inproc -Value $installed
    New-ItemProperty -LiteralPath $inproc -Name 'ThreadingModel' -Value 'Apartment' -PropertyType String -Force | Out-Null
    $createdHkcuOverride = $true
    $regQuery = (& reg.exe query "HKCU\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}\InprocServer32" /ve) -join ' '
    Check ($regQuery -like "*$installed*") 'per-user HKCU COM override resolves staged DLL path'
  }
  if ($QuickLookup) {
    if (-not $LookupInstallJson -or -not $LookupBroker -or -not $LookupProbeExe) { throw 'QuickLookup requires LookupInstallJson, LookupBroker and LookupProbeExe' }
    $actHr = [HostAccept]::ActivateAutoInput()
    Write-Host ('[host] QuickLookup TSF ActivateAutoInput=0x{0:X8}' -f $actHr)
    $qlCase = $QuickLookupCase.ToUpperInvariant()
    if ($qlCase -notin @('A', 'B')) { throw "Invalid QuickLookupCase: $QuickLookupCase" }
    $qlMode = $NativeHost.ToLowerInvariant() + '-' + $qlCase.ToLowerInvariant()
    $qlCaseName = 'QuickLookup' + $NativeHost + $qlCase
    Invoke-HostCase $qlCaseName { Run-QuickLookupExternalProbe $qlMode }
  } else {
  if (-not ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) -or $NativeHost -eq 'WinForms') {
    Invoke-HostCase 'WinForms' { Run-SelfHostedChecks }
  }
  if ((($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) -and $NativeHost -eq 'Notepad') -or (-not ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup) -and -not $SkipNotepad)) {
    Invoke-HostCase 'Notepad' { Run-NotepadChecks }
  }
  }
} finally {
  if ($null -ne $priorSimWavEnv) { $env:AUTOIME_VOICE_SIM_WAV = $priorSimWavEnv } else { Remove-Item Env:AUTOIME_VOICE_SIM_WAV -ErrorAction SilentlyContinue }
  if ($null -ne $priorSimStepEnv) { $env:AUTOIME_VOICE_SIM_STEP_MS = $priorSimStepEnv } else { Remove-Item Env:AUTOIME_VOICE_SIM_STEP_MS -ErrorAction SilentlyContinue }
  if ($createdHkcuOverride -and (Test-Path -LiteralPath $hkcuClsid)) {
    Remove-Item -LiteralPath $hkcuClsid -Recurse -Force -ErrorAction SilentlyContinue
  }
  $clsidParent = Split-Path -Parent $hkcuClsid
  if ($createdHkcuOverride -and (Test-Path -LiteralPath $clsidParent) -and
      -not @(Get-ChildItem -LiteralPath $clsidParent -Force).Count) {
    Remove-Item -LiteralPath $clsidParent -Force -ErrorAction SilentlyContinue
  }
  if ($stagedMode) {
    $hkcuGone = -not (Test-Path -LiteralPath $hkcuClsid)
    Write-Host ('[host] staged HKCU override removed: ' + $hkcuGone)
    if (-not $hkcuGone) {
      $script:failures += 1
      Write-Host 'FAIL staged HKCU override still present after cleanup'
    }
  }
}

Write-Host ('SUMMARY {"suite": "host-acceptance", "checks": ' + $script:checks + ', "failures": ' + $script:failures + ', "user_data_dir": "' + ($SCRIPT:USER_DIR -replace '\\', '\\\\') + '"}')
if ($KeepUserDir) {
  Write-Host "[host] kept user data dir: $SCRIPT:USER_DIR"
} else {
  Remove-Item Env:AUTOIME_RIME_USER_DATA_DIR -ErrorAction SilentlyContinue
  Remove-Item Env:AUTOIME_RESOURCES_DIR -ErrorAction SilentlyContinue
  Remove-Item Env:AUTOIME_SETTINGS_FILE -ErrorAction SilentlyContinue
  Remove-Item -Recurse -Force $SCRIPT:USER_DIR -ErrorAction SilentlyContinue
}
if ($NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $AiAssistant -or $VoiceCleanup -or $QuickLookup) {
  Write-Host ('NATIVE_TOTAL ms={0:F3}' -f $suiteWatch.Elapsed.TotalMilliseconds)
  if ($suiteWatch.ElapsedMilliseconds -gt 10000) { exit 1 }
}
if ($script:failures -gt 0) { exit 1 }
exit 0
