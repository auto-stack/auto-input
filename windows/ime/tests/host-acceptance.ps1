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
# -LookupCase selects one timed PLAN-019 replay, using the same prepared host
# arguments. Notepad also requires -InstallVerifiedAt; Focus is WinForms-only.
# Use programmer_mode=0 for SlashOff, 1 for other lookup cases, with simplified,
# half-width Chinese punctuation. The script does not change owner settings.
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
  [ValidateSet('Selection','EnabledKeys','Disabled','Legacy')][string]$EnglishCoverage = 'Selection',
  [datetime]$InstallVerifiedAt = [datetime]::MinValue,
  [ValidateSet('WinForms', 'Notepad')][string]$NativeHost,
  [string]$NativeProfile = '',
  [ValidateSet('Menu','Dash','Hint','ContextOn','ContextOff')][string]$ProgrammerCase,
  [ValidateSet('Menu','Dunhao','Jifen','EditClick','InvalidCode','Cancel','Caret','Focus','Page','Pinyin','Sentence','SlashOff','SlashOn')][string]$LookupCase,
  [switch]$QuickAddRecovery,
  [string]$QuickAddProfile = '',
  [string]$IndicatorEvidence = '',
  [string]$SavedTermProfile = '',
  [string]$PrepareLookupHostHelper,
  [string]$LookupHostHelper
)

$suiteWatch = [Diagnostics.Stopwatch]::StartNew()
$preparedNative = $NativeIndicator -or $ProgrammerCase -or $EnglishCase -or $EmojiCase -or $LookupCase

$ErrorActionPreference = 'Stop'
$hostHelperSource = @"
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
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int max);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool attach);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern IntPtr GetFocus();
  [DllImport("user32.dll")] public static extern short GetKeyState(int vk);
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
  [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr window);
  public static bool ClickPopupItem(IntPtr popup, uint index, IntPtr host, IntPtr focus) {
    IntPtr menu = PopupMenu(popup);
    Rect rect;
    if (menu == IntPtr.Zero || !GetMenuItemRect(IntPtr.Zero, menu, index, out rect) ||
        rect.right <= rect.left || rect.bottom <= rect.top) return false;
    var point = new Point { x = (rect.left + rect.right) / 2, y = (rect.top + rect.bottom) / 2 };
    return ClickAtVerifiedHit(point, popup, host, focus, false);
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
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr GetProp(IntPtr h, string name);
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
  [StructLayout(LayoutKind.Sequential)] struct Point { public int x, y; }
  [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
  [DllImport("user32.dll")] static extern bool GetCursorPos(out Point point);
  [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr window, uint flags);
  static bool ClickAtVerifiedHit(Point point, IntPtr target, IntPtr host, IntPtr focus, bool right, bool root = false) {
    bool Hit() {
      IntPtr h = WindowFromPoint(point);
      return h != IntPtr.Zero && (root ? GetAncestor(h, 2) : h) == target;
    }
    Point actual;
    if (target == IntPtr.Zero || focus == IntPtr.Zero || !Hit() || !SetCursorPos(point.x, point.y) ||
        GetForegroundWindow() != host || Gui(host).focus != focus || !Hit() ||
        !GetCursorPos(out actual) || actual.x != point.x || actual.y != point.y) return false;
    uint down = right ? 8u : 2u;
    var batch = new[] {
      new ReplayInput { data = new ReplayInputData { mouse = new ReplayMouse { flags = down } } },
      new ReplayInput { data = new ReplayInputData { mouse = new ReplayMouse { flags = down * 2 } } }
    };
    return SendInput(2, batch, Marshal.SizeOf(typeof(ReplayInput))) == 2;
  }
  public static bool ClickTrayIcon(IntPtr tray, IntPtr host, IntPtr focus, int x, int y, bool right) {
    return ClickAtVerifiedHit(new Point { x = x, y = y }, tray, host, focus, right, true);
  }
  public static bool ClickFocusedEditor(IntPtr host, IntPtr focus, int x, int y) {
    return ClickAtVerifiedHit(new Point { x = x, y = y }, focus, host, focus, false);
  }
  [StructLayout(LayoutKind.Sequential)] struct ReplayKey {
    public ushort vk, scan;
    public uint flags, time;
    public UIntPtr extra;
  }
  [StructLayout(LayoutKind.Sequential)] struct ReplayMouse {
    public int x, y;
    public uint data, flags, time;
    public UIntPtr extra;
  }
  [StructLayout(LayoutKind.Explicit)] struct ReplayInputData {
    [FieldOffset(0)] public ReplayKey key;
    [FieldOffset(0)] public ReplayMouse mouse;
  }
  [StructLayout(LayoutKind.Sequential)] struct ReplayInput {
    public uint type;
    public ReplayInputData data;
  }
  [DllImport("user32.dll", SetLastError=true)] static extern uint SendInput(uint count, ReplayInput[] inputs, int size);
  [DllImport("user32.dll")] static extern uint MapVirtualKey(uint key, uint kind);
  static ReplayInput KeyInput(ushort vk, bool up) {
    uint scan = MapVirtualKey(vk, 4);
    return new ReplayInput { type = 1, data = new ReplayInputData { key = new ReplayKey {
      vk = vk, scan = (ushort)(scan & 0xff), flags = (up ? 2u : 0u) | ((scan & 0xff00) == 0xe000 ? 1u : 0u)
    } } };
  }
  public static void ReplayTap(ushort vk, bool shift) {
    var batch = shift ? new[] {KeyInput(0xa0, false), KeyInput(vk, false), KeyInput(vk, true), KeyInput(0xa0, true)}
                      : new[] {KeyInput(vk, false), KeyInput(vk, true)};
    uint sent = SendInput((uint)batch.Length, batch, Marshal.SizeOf(typeof(ReplayInput)));
    if (sent != batch.Length) throw new System.InvalidOperationException("SendInput accepted " + sent + "/" + batch.Length + " (Win32 " + Marshal.GetLastWin32Error() + ")");
  }
  public static bool ActivateScratchEdit(IntPtr host, IntPtr edit) {
    uint hostPid, editPid;
    GetWindowThreadProcessId(host, out hostPid);
    GetWindowThreadProcessId(edit, out editPid);
    if (hostPid != (uint)System.Diagnostics.Process.GetCurrentProcess().Id || editPid != hostPid ||
        !IsWindowVisible(host) || !IsWindowVisible(edit)) return false;
    Rect rect;
    if (!ScreenBounds(edit, out rect) || rect.right <= rect.left || rect.bottom <= rect.top) return false;
    var point = new Point { x = rect.left + (rect.right - rect.left) / 2,
                            y = rect.top + (rect.bottom - rect.top) / 2 };
    if (WindowFromPoint(point) != edit || !SetCursorPos(point.x, point.y) ||
        WindowFromPoint(point) != edit) return false;
    mouse_event(0x02, 0, 0, 0, UIntPtr.Zero);
    mouse_event(0x04, 0, 0, 0, UIntPtr.Zero);
    return true;
  }
  public static bool ClickMenuItemAt(IntPtr popup, IntPtr host, IntPtr focus, int x, int y) {
    if (popup == IntPtr.Zero || !IsWindowVisible(popup)) return false;
    uint popupPid, hostPid;
    GetWindowThreadProcessId(popup, out popupPid);
    GetWindowThreadProcessId(host, out hostPid);
    Rect frame;
    if (popupPid != hostPid || !ScreenBounds(popup, out frame) || x < 0 || y < 0 ||
        x >= frame.right - frame.left || y >= frame.bottom - frame.top) return false;
    var point = new Point { x = frame.left + x, y = frame.top + y };
    if (GetForegroundWindow() != host || Gui(host).focus != focus || WindowFromPoint(point) != popup ||
        !SetCursorPos(point.x, point.y) || WindowFromPoint(point) != popup) return false;
    if (GetForegroundWindow() != host || Gui(host).focus != focus) return false;
    mouse_event(0x02, 0, 0, 0, UIntPtr.Zero);
    mouse_event(0x04, 0, 0, 0, UIntPtr.Zero);
    return true;
  }
  public static bool ClickSingleLookupCandidate(IntPtr popup, IntPtr host, IntPtr focus) {
    Rect rect;
    if (popup == IntPtr.Zero || !IsWindowVisible(popup) || !ScreenBounds(popup, out rect)) return false;
    int dpi = (int)GetDpiForWindow(popup);
    if (dpi == 0) return false;
    // A single-row lookup: first item starts at 11 DIP; its center is 23 DIP
    // above the bottom (8 DIP frame/padding + half of the 30 DIP row).
    var point = new Point { x = rect.left + (24 * dpi + 48) / 96,
                            y = rect.bottom - (23 * dpi + 48) / 96 };
    if (GetForegroundWindow() != host || Gui(host).focus != focus || WindowFromPoint(point) != popup ||
        !SetCursorPos(point.x, point.y)) return false;
    mouse_event(0x02, 0, 0, 0, UIntPtr.Zero);
    mouse_event(0x04, 0, 0, 0, UIntPtr.Zero);
    return true;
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

if ($PrepareLookupHostHelper -or $LookupCase) {
  $hasher = [Security.Cryptography.SHA256]::Create()
  try {
    $sourceHash = [BitConverter]::ToString($hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($hostHelperSource))).Replace('-', '')
  } finally {
    $hasher.Dispose()
  }
}
if ($PrepareLookupHostHelper) {
  if ($preparedNative -or $LookupHostHelper) { throw 'PrepareLookupHostHelper is a standalone build step.' }
  $helper = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PrepareLookupHostHelper)
  if (Test-Path -LiteralPath $helper) { throw "Use a new helper output path: $helper" }
  $bindingSource = "public static class LookupHostHelperIdentity { public const string SourceSha256 = `"$sourceHash`"; }"
  Add-Type -TypeDefinition "$hostHelperSource`n$bindingSource" -OutputAssembly $helper
  Write-Host "LOOKUP_HOST_HELPER source_sha256=$sourceHash assembly_sha256=$((Get-FileHash -LiteralPath $helper).Hash)"
  exit 0
}
if ($LookupCase) {
  if (-not $LookupHostHelper -or -not (Test-Path -LiteralPath $LookupHostHelper -PathType Leaf)) {
    throw 'Lookup preparation missing: first run -PrepareLookupHostHelper in a separate process.'
  }
  Add-Type -LiteralPath $LookupHostHelper
  if ([LookupHostHelperIdentity]::SourceSha256 -cne $sourceHash) {
    throw 'Lookup preparation stale: rebuild the helper before the timed run.'
  }
} else {
  Add-Type -TypeDefinition $hostHelperSource
}
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes

if ($NativeIndicator -or $QuickAddRecovery -or $ProgrammerCase -or $LookupCase) {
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
  if ($LookupCase) {
    [HostAccept]::ReplayTap($vk, $shift)
    Start-Sleep -Milliseconds $delayMs
    return
  }
  if ($shift) { [HostAccept]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero) }
  [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
  if ($shift) { [HostAccept]::keybd_event(0x10, 0, $KEYUP, [UIntPtr]::Zero) }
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
function Click-Mode([string]$mode, [bool]$right = $false, [IntPtr]$hostWindow, [IntPtr]$focus) {
  $matches = @(Get-InputIndicators | Where-Object Name -Match "AutoInput.*$mode$")
  if ($matches.Count -ne 1 -or $matches[0].Bounds.IsEmpty) { return $false }
  $rect = $matches[0].Bounds
  $x = [int]($rect.X + $rect.Width / 2)
  $y = [int]($rect.Y + $rect.Height / 2)
  if ($hostWindow -ne [IntPtr]::Zero) {
    $hit = [Windows.Automation.AutomationElement]::FromPoint([Windows.Point]::new($x, $y))
    $hitState = $hit.Current
    if ($hitState.AutomationId -cne 'SystemTrayIcon' -or $hitState.Name -cne $matches[0].Name) { return $false }
    $tray = [HostAccept]::FindWindow('Shell_TrayWnd', $null)
    return [HostAccept]::ClickTrayIcon($tray, $hostWindow, $focus, $x, $y, $right)
  }
  if (-not [HostAccept]::SetCursorPos($x, $y)) {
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
function Use-NativeMenu([IntPtr]$hostWindow, [IntPtr]$initial, [int]$choice = 0, [int]$settleMs = 700,
                        [string]$choiceLabel = '') {
  $ready = [Threading.ManualResetEventSlim]::new($false)
  $menuJob = Start-ThreadJob -ArgumentList $hostWindow,$initial,$ready,${function:Get-InputIndicators}.ToString(),$choice,$choiceLabel -ScriptBlock {
    param($window,$focus,$ready,$indicatorFunction,$choice,$choiceLabel)
    Set-Item Function:Get-InputIndicators ([scriptblock]::Create($indicatorFunction))
    $settings = $false; $quick = $false; $foreground = $false; $keptFocus = $false
    $activeIcon = $false; $disabled = $false; $programmerChecked = $false; $selected = $false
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
        if ($choiceLabel) {
          $choice = 0
          if ($keptFocus -and @($labels -ceq $choiceLabel).Count -eq 1) {
            $choice = [Array]::IndexOf($labels, $choiceLabel) + 1
          }
        } else {
          $items = @(Get-InputIndicators)
          $activeIcon = @($items | Where-Object Name -Match 'AutoInput.*中文$').Count -eq 1
          $disabled = @($items | Where-Object Name -Match '输入法.*禁用|IME (is )?disabled').Count -gt 0
        }
      } finally {
        if ([HostAccept]::GetForegroundWindow() -eq $window) {
          $selected = $choice -gt 0 -and [HostAccept]::ClickPopupItem($popup, $choice - 1, $window, $focus)
          if (-not $choiceLabel -and -not $selected -and [HostAccept]::Gui($window).focus -eq $focus) {
            [HostAccept]::keybd_event(0x1B, 0, 0, [UIntPtr]::Zero)
            [HostAccept]::keybd_event(0x1B, 0, 2, [UIntPtr]::Zero)
          }
        }
      }
      break
    } while ([Environment]::TickCount64 -lt $deadline)
    [pscustomobject]@{ labels=$labels; settings=$settings; quick=$quick; foreground=$foreground; focus=$keptFocus; activeIcon=$activeIcon; disabled=$disabled; programmerChecked=$programmerChecked; selected=$selected }
  }
  try {
    if (-not $ready.Wait(2500) -or [HostAccept]::GetForegroundWindow() -ne $hostWindow -or
        ($choiceLabel -and [HostAccept]::Gui($hostWindow).focus -ne $initial)) { return }
    if ($choiceLabel) {
      if (-not (Click-Mode '中文' $true $hostWindow $initial)) { return }
    } elseif (-not (Click-Mode '中文' $true)) { return }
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
# Use byte checkpoints for fresh hosts and for per-action diagnostic evidence.
function Get-LogOffset([string]$path) {
  if (Test-Path -LiteralPath $path) { return (Get-Item -LiteralPath $path).Length }
  return 0L
}
function Read-LogSince([string]$path, [long]$offset) {
  if (-not (Test-Path -LiteralPath $path)) {
    if ($offset -gt 0) { throw "Native log disappeared: $path" }
    return ''
  }
  $stream = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
  try {
    if ($stream.Length -lt $offset) { throw "Native log was truncated: $path" }
    [void]$stream.Seek($offset, 'Begin')
    $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::UTF8)
    try { return $reader.ReadToEnd() } finally { $reader.Dispose() }
  } finally { $stream.Dispose() }
}

function Test-LookupHostIdentity([uint32]$hostPid) {
  $process = Get-Process -Id $hostPid
  $modules = @($process.Modules | Where-Object ModuleName -IEQ 'autoime_ime.dll')
  $mapped = $modules.Count -eq 1 -and $modules[0].FileName -ieq $installed
  Check $mapped "$NativeHost pid=$hostPid maps installed DLL SHA256=$installedHash"
  if (-not $mapped) { return $false }

  # Only a fresh, PID-scoped HELLO in this run proves the owner's actual profile.
  $log = Read-LogSince $lookupHostLog $lookupHostLogStart
  $pattern = "(?m)^(?<at>\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) pid=$hostPid shared engine ready: owner=(?<owner>.+?) resources=(?<resources>.+?) user=(?<user>[^\r\n]+)"
  $connections = [regex]::Matches($log, $pattern)
  $reported = $null
  foreach ($connection in $connections) {
    $at = [datetime]::ParseExact($connection.Groups['at'].Value, 'yyyy-MM-dd HH:mm:ss',
                                  [Globalization.CultureInfo]::InvariantCulture)
    if ($at -lt $process.StartTime.AddTicks(-($process.StartTime.Ticks % [TimeSpan]::TicksPerSecond))) { continue }
    $reported = $connection
  }
  $sameProfile = $null -ne $reported -and
    [IO.Path]::GetFullPath($reported.Groups['user'].Value).TrimEnd('\','/') -ieq $SCRIPT:USER_DIR.TrimEnd('\','/')
  Check $sameProfile "$NativeHost pid=$hostPid is served by the prepared isolated owner"
  if ($sameProfile) { Write-Host "[lookup] $($reported.Value)" }
  return $sameProfile
}

function Connect-LookupHost([IntPtr]$window, [IntPtr]$focus, [uint32]$hostPid, [scriptblock]$isTarget,
                            [scriptblock]$readText, [AllowEmptyString()][string]$initialText) {
  # Activation starts the Owner connection asynchronously. Require fresh HELLO
  # and a non-writing symbol menu round trip before allowing document edits.
  if ($focus -eq [IntPtr]::Zero -or -not (& $isTarget) -or [HostAccept]::HasVisibleCandidate($hostPid)) {
    throw "$NativeHost cannot establish a connection from a verified idle editor"
  }
  $until = [Environment]::TickCount64 + 600
  $ready = "(?m)^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} pid=$hostPid shared engine ready: owner="
  while ((Read-LogSince $lookupHostLog $lookupHostLogStart) -notmatch $ready -and
         [Environment]::TickCount64 -lt $until) {
    if (-not (& $isTarget)) { throw "$NativeHost lost the original editor during activation" }
    Pump 25
  }
  if (-not (& $isTarget) -or [HostAccept]::HasVisibleCandidate($hostPid) -or
      -not (Test-LookupHostIdentity $hostPid) -or (& $readText) -cne $initialText -or -not (& $isTarget)) {
    throw "$NativeHost did not verify its isolated idle editor before opening the symbol menu"
  }
  $from = Get-LogOffset $lookupHostLog
  $menu = Use-NativeMenu $window $focus -SettleMs 150 -ChoiceLabel '插入符号…'
  if (-not ($menu.selected -and $menu.foreground -and $menu.focus) -or -not (& $isTarget) -or
      -not [HostAccept]::HasVisibleCandidate($hostPid) -or
      (Read-LogSince $lookupHostLog $from) -notmatch " pid=$hostPid symbol menu items=6 lookup_center=" -or
      (& $readText) -cne $initialText -or -not (& $isTarget)) {
    throw "$NativeHost could not verify the six-item symbol menu and unchanged editor; no editor keys sent"
  }
  Tap 0x1B -DelayMs 20
  Pump 45
  if (-not (& $isTarget) -or [HostAccept]::HasVisibleCandidate($hostPid) -or
      (& $readText) -cne $initialText -or -not (& $isTarget)) {
    throw "$NativeHost did not close the symbol menu on the unchanged editor"
  }
  Check $true "$NativeHost isolated connection probe did not edit its scratch document"
}

function Test-LookupCase([IntPtr]$window, [uint32]$hostPid, [scriptblock]$readText,
                         [scriptblock]$clearText, [scriptblock]$isTarget,
                         [scriptblock]$switchScratchField, [scriptblock]$moveCaret) {
  $lookupId = "$NativeHost/$LookupCase"
  $focus = [HostAccept]::Gui($window).focus
  $commitLog = Join-Path $env:TEMP 'autoime.log'
  $activationPattern = "(?m) pid=$hostPid stage=service code=activate\r?$"
  if ((Read-LogSince $commitLog $lookupDiagStart) -notmatch $activationPattern) {
    throw "$lookupId has no fresh, PID-scoped diagnostic baseline"
  }
  $commitOffset = Get-LogOffset $commitLog
  $expectedLookupCommits = 0
  function Is-LookupTarget {
    return $focus -ne [IntPtr]::Zero -and [HostAccept]::GetForegroundWindow() -eq $window -and
      [HostAccept]::Gui($window).focus -eq $focus -and (& $isTarget)
  }
  function Send-LookupKey([byte]$key, [switch]$Shift) {
    if (-not (Is-LookupTarget)) { throw "$lookupId lost the original edit target; no key sent" }
    Tap $key -Shift:$Shift -DelayMs 20
    Pump 24
  }
  function Send-LookupCode([string]$code) {
    foreach ($ch in $code.ToCharArray()) { Send-LookupKey (Get-TestVk $ch) }
  }
  function Assert-LookupText([string]$wanted, [string]$message) {
    if (-not (Is-LookupTarget)) { throw "$lookupId lost edit focus during $message" }
    $got = & $readText
    Check ($got -ceq $wanted) "$lookupId $message (actual [$got]; expected [$wanted])"
  }
  function Assert-LookupView([string]$message) {
    $retained = Is-LookupTarget
    Check ($retained -and [HostAccept]::HasVisibleCandidate($hostPid)) "$lookupId $message retains foreground and edit focus"
    if (-not $retained) { throw "$lookupId lost the original edit target" }
  }
  function Open-LookupMenu {
    if (-not (Is-LookupTarget) -or [HostAccept]::HasVisibleCandidate($hostPid)) {
      throw "$lookupId requires the original idle editor to open lookup"
    }
    $from = Get-LogOffset $lookupHostLog
    $menu = Use-NativeMenu $window $focus -SettleMs 150 -ChoiceLabel '插入符号…'
    if (-not ($menu.selected -and $menu.foreground -and $menu.focus) -or
        -not (Is-LookupTarget) -or -not [HostAccept]::HasVisibleCandidate($hostPid)) {
      throw "$lookupId 插入符号… did not open on the original edit target"
    }
    $lines = Read-LogSince $lookupHostLog $from
    $layout = [regex]::Matches($lines, " pid=$hostPid symbol menu items=6 lookup_center=\((\d+),(\d+)\)") |
      Select-Object -Last 1
    if ($null -eq $layout) { throw "$lookupId could not verify the visible six-item menu" }
    Check $true "$lookupId has six visible menu items without taking focus"
    return $layout
  }
  function Open-Lookup([switch]$Click) {
    $layout = Open-LookupMenu
    $from = Get-LogOffset $lookupHostLog
    if ($Click) {
      $popup = [HostAccept]::VisibleCandidate($hostPid)
      if (-not (Is-LookupTarget) -or -not [HostAccept]::ClickMenuItemAt($popup, $window, $focus,
          [int]$layout.Groups[1].Value, [int]$layout.Groups[2].Value)) {
        throw "$lookupId sixth menu item was not safe to click"
      }
      Pump 80
    } else {
      Send-LookupKey 0x36
    }
    $lines = Read-LogSince $lookupHostLog $from
    if ($lines -notmatch " pid=$hostPid symbol lookup show stage=2 status=0 items=0 page=0\b" -or
        $lines -match " pid=$hostPid symbol lookup close stage=2\b") {
      throw "$lookupId did not retain the empty symbol lookup after selecting item six (click=$Click)"
    }
    Assert-LookupView "item six enters symbol lookup (click=$Click)"
  }
  function Assert-LookupPage([long]$from, [int]$items, [int]$page) {
    $lines = Read-LogSince $lookupHostLog $from
    $last = [regex]::Matches($lines, " pid=$hostPid symbol lookup show stage=2 status=\d+ items=(\d+) page=(\d+)\b") |
      Select-Object -Last 1
    Check ($null -ne $last -and [int]$last.Groups[1].Value -eq $items -and [int]$last.Groups[2].Value -eq $page) `
      "$lookupId rendered items=$items page=$page (actual [$($last.Value)])"
  }
  if (-not (Is-LookupTarget)) { throw "$lookupId does not own the edit target" }
  try {
    & $clearText
    Assert-LookupText '' 'starts with an empty document'
    switch ($LookupCase) {
      'Menu' {
        $null = Open-LookupMenu
        $from = Get-LogOffset $lookupHostLog
        Send-LookupKey 0x37
        $lines = Read-LogSince $lookupHostLog $from
        Check ($lines -notmatch " pid=$hostPid symbol lookup show stage=") "$lookupId 7 does not enter lookup"
        Check (-not [HostAccept]::HasVisibleCandidate($hostPid)) "$lookupId 7 leaves the six-item menu"
        $beforeText = & $readText # The unclaimed 7 can have reached the original host.
        Open-Lookup -Click
        Assert-LookupText $beforeText 'click enters lookup without editing'
        Send-LookupKey 0x1B
        Assert-LookupText $beforeText 'click opens symbol lookup without editing; Esc cancels'
      }
      { $_ -in 'Dunhao','Jifen' } {
        Send-LookupCode 'nihao'
        Send-LookupKey 0x31
        Assert-LookupText '你好' 'seeds the original target with a prefix and suffix'
        Send-LookupKey 0x25 # Left places the caret between 你 and 好.
        Open-Lookup
        $code, $wanted = if ($_ -eq 'Dunhao') { 'dunhao', '、' } else { 'jifen', '∫' }
        Send-LookupCode $code
        Assert-LookupView "exact $code query"
        Assert-LookupText '你好' 'does not insert before confirmation'
        Send-LookupKey 0x0D
        Assert-LookupText "你${wanted}好" "Enter confirms $code exactly once at the original caret"
        $expectedLookupCommits = 1
      }
      'EditClick' {
        Open-Lookup
        Send-LookupCode 'dunhao'
        Send-LookupKey 0x2E # Delete clears the entire query, not just the last character.
        Send-LookupCode 'jifenz'
        Send-LookupKey 0x0D # Nonmatching exact query must not commit the jifen prefix.
        Assert-LookupView 'exact miss after Delete'
        Assert-LookupText '' 'miss cannot confirm a stale result'
        $from = Get-LogOffset $lookupHostLog
        Send-LookupKey 0x08 # Backspace restores jifen.
        Assert-LookupPage $from 1 0
        $popup = [HostAccept]::VisibleCandidate($hostPid)
        if (-not (Is-LookupTarget) -or -not [HostAccept]::ClickSingleLookupCandidate($popup, $window, $focus)) {
          throw "$lookupId candidate was not safe to click"
        }
        Pump 80
        Assert-LookupText '∫' 'click confirms the edited query exactly once without activation'
        $expectedLookupCommits = 1
      }
      'InvalidCode' {
        Open-Lookup
        Send-LookupCode 'jifen'
        $from = Get-LogOffset $lookupHostLog
        Send-LookupKey 0x32 -Shift # @ is not a lookup code character.
        Assert-LookupPage $from 0 0
        Send-LookupKey 0x0D
        Assert-LookupView 'invalid exact code'
        Assert-LookupText '' 'cannot confirm the previous valid query'
        $from = Get-LogOffset $lookupHostLog
        Send-LookupKey 0x08
        Assert-LookupPage $from 1 0
        if (([HostAccept]::GetKeyState(0x90) -band 1) -ne 0) {
          $from = Get-LogOffset $lookupHostLog
          Send-LookupKey 0x61 # Num Lock digit is part of the query, not a document edit.
          Assert-LookupPage $from 0 0
          Assert-LookupView 'keypad digit restrains lookup to the original editor'
          Assert-LookupText '' 'keypad digit neither selects nor inserts'
          $from = Get-LogOffset $lookupHostLog
          Send-LookupKey 0x08
          Assert-LookupPage $from 1 0
        }
        Send-LookupKey 0x1B
        Assert-LookupText '' 'Esc cancels after Backspace restores a valid query'
      }
      'Focus' {
        Open-Lookup
        Send-LookupCode 'dunhao'
        Assert-LookupView 'before moving focus to the second scratch field'
        Assert-LookupText '' 'original field is unchanged before leaving it'
        & $switchScratchField
      }
      'Cancel' {
        Open-Lookup
        Send-LookupCode 'dunhao'
        Send-LookupKey 0x1B
        Check (-not [HostAccept]::HasVisibleCandidate($hostPid)) "$lookupId Esc closes lookup"
        Assert-LookupText '' 'Esc makes no edit'
        Send-LookupKey 0x31
        Assert-LookupText '1' 'the old result cannot capture the next key'
      }
      'Caret' {
        Send-LookupCode 'nihao'
        Send-LookupKey 0x31
        Assert-LookupText '你好' 'seeds the original caret at document end'
        Open-Lookup
        Send-LookupCode 'dunhao'
        Assert-LookupView 'before moving the host caret with the pointer'
        if (-not (Is-LookupTarget) -or -not $moveCaret -or -not (& $moveCaret)) {
          throw "$lookupId could not click inside the original focused editor"
        }
        Pump 100
        Check (-not [HostAccept]::HasVisibleCandidate($hostPid)) "$lookupId pointer caret move closes lookup before another key"
        Assert-LookupText '你好' 'moving the caret makes no edit'
        Send-LookupKey 0x31
        Assert-LookupText '你1好' 'the host caret moved; the old result cannot capture the key'
      }
      'Page' {
        Open-Lookup
        Send-LookupCode 'sx'
        $from = Get-LogOffset $lookupHostLog
        Send-LookupKey 0x22 # PageDown
        Assert-LookupPage $from 5 1
        $from = Get-LogOffset $lookupHostLog
        Send-LookupKey 0x21 # PageUp
        Assert-LookupPage $from 5 0
        Send-LookupKey 0x28
        Send-LookupKey 0x26
        Assert-LookupView 'paging and highlight movement'
        Assert-LookupText '' 'paging and highlight movement do not insert'
        Send-LookupKey 0x0D
        Assert-LookupText '±' 'Down then Up selects the first result on the restored page'
        $expectedLookupCommits = 1
      }
      'Pinyin' {
        Send-LookupCode 'nihao'
        Send-LookupKey 0x31
        Send-LookupKey 0xBE
        Assert-LookupText '你好。' 'ordinary pinyin and sentence punctuation remain unchanged'
      }
      'Sentence' {
        # PLAN-018 zh-container (one full-code confirmation) + mixed-ros (three segments).
        $fixturePath = Join-Path $PSScriptRoot '../../../shared/tests/word-sentence-quality.json'
        $fixture = Get-Content -LiteralPath $fixturePath -Raw | ConvertFrom-Json
        $container = $fixture.cases | Where-Object id -EQ 'zh-container'
        $mixed = $fixture.cases | Where-Object id -EQ 'mixed-ros'
        if (-not $container.keys -or @($mixed.steps).Count -ne 3) { throw 'Missing frozen PLAN-018 replay keys' }
        $expected = ''
        foreach ($step in (@($container) + @($mixed.steps))) {
          Send-LookupCode $step.keys
          Send-LookupKey 0x31
          $expected += $step.target
          Assert-LookupText $expected "PLAN-018 $($step.keys) confirms once"
        }
        Assert-LookupText '配置容器镜像测试ROS 2接口' 'PLAN-018 installed short sentence'
      }
      'SlashOff' {
        foreach ($sample in @(@{keys='/'; text='、'}, @{keys='/bd'; text='、'}, @{keys='/sx'; text='±'})) {
          & $clearText
          Send-LookupCode $sample.keys
          Assert-LookupView "programmer Off Rime $($sample.keys)"
          Send-LookupKey 0x31
          Assert-LookupText $sample.text "programmer Off $($sample.keys) selects baseline candidate 1"
          if ([HostAccept]::HasVisibleCandidate($hostPid)) { throw "$lookupId slash candidate did not close after selection" }
        }
      }
      'SlashOn' {
        foreach ($code in '/','/bd','/sx','auto/shell') {
          & $clearText
          if ($code.StartsWith('/')) {
            Send-LookupKey 0xBF
            Assert-LookupText '/' "programmer On slash is immediate for $code"
            Check (-not [HostAccept]::HasVisibleCandidate($hostPid)) "$lookupId idle slash does not open a panel"
            if ($code.Length -eq 1) { continue }
            Send-LookupCode $code.Substring(1)
          } else {
            Send-LookupCode $code
          }
          # The suffix may be in normal pinyin composition: Enter commits its
          # raw keys. Do not send Enter into an already completed document.
          if ((& $readText) -cne $code -or [HostAccept]::HasVisibleCandidate($hostPid)) {
            Send-LookupKey 0x0D
          }
          Assert-LookupText $code "programmer On keeps $code literal"
        }
      }
    }
    Check (-not [HostAccept]::HasVisibleCandidate($hostPid)) "$lookupId ends with no candidate popup"
    $timeline = Read-LogSince $commitLog $lookupDiagStart
    # The payload-free diagnostic stream is ASCII. A byte offset into this
    # run therefore also indexes its decoded text.
    $caseStart = $commitOffset - $lookupDiagStart
    if ($timeline.Length -lt $caseStart -or $timeline.Substring(0, $caseStart) -notmatch $activationPattern) {
      throw "$lookupId lost its PID-scoped diagnostic baseline"
    }
    $commits = [regex]::Matches($timeline.Substring($caseStart),
      "(?m) pid=$hostPid stage=offline_lookup code=confirmed\r?$").Count
    Check ($commits -eq $expectedLookupCommits) "$lookupId lookup confirmation count=$commits expected=$expectedLookupCommits"
  } finally {
    if ((Is-LookupTarget) -and [HostAccept]::HasVisibleCandidate($hostPid)) { Send-LookupKey 0x1B }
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
$ZH_NIHAO = [string][char]0x4F60 + [char]0x597D
$ZH_ROS = 'ROS 2'
$ZH_SHI = [string][char]0x662F
$SCRIPT:USER_DIR = Join-Path $env:TEMP ('autoime-host-user-' + [guid]::NewGuid().ToString('N'))
if (($LookupCase -and ($EmojiCase -or $EnglishCase -or $NativeIndicator -or $ProgrammerCase)) -or
    ($EmojiCase -and ($EnglishCase -or $NativeIndicator -or $ProgrammerCase)) -or ($EnglishCase -and ($NativeIndicator -or $ProgrammerCase)) -or
    ($PSBoundParameters.ContainsKey('EnglishCoverage') -and -not $EnglishCase)) {
  throw 'Select an independent native host coverage mode'
}
if ($preparedNative) {
  if (-not $NativeHost -or -not $NativeProfile -or $SavedTermProfile -or $QuickAddRecovery -or ($NativeIndicator -and $ProgrammerCase)) {
    throw 'Native checks require NativeHost and a prepared isolated NativeProfile'
  }
  if ($ProgrammerCase -eq 'Menu' -and $NativeHost -ne 'WinForms') { throw 'Menu settings must use the isolated WinForms host' }
  if ($LookupCase -eq 'Focus' -and $NativeHost -ne 'WinForms') { throw 'Lookup Focus requires two owned WinForms scratch fields; use Caret or Cancel for Notepad' }
  $profile = (Resolve-Path -LiteralPath $NativeProfile).Path
  if (-not $profile.StartsWith((Join-Path $env:TEMP 'autoime-host-user-'), [StringComparison]::OrdinalIgnoreCase) -or
      -not (Test-Path -LiteralPath (Join-Path $profile 'build/autoime_pinyin.schema.yaml')) -or
      (($NativeIndicator -or $ProgrammerCase) -and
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
$installed = Join-Path $env:ProgramFiles 'AutoIME\autoime_ime.dll'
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
$resources = Join-Path $env:ProgramFiles 'AutoIME\resources'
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
if (-not ($SavedTermProfile -or $QuickAddRecovery -or $preparedNative)) {
  Set-Content -Path (Join-Path $SCRIPT:USER_DIR 'autoime_user_terms.dict.yaml') -Value $termsSeed -Encoding UTF8 -NoNewline
}
$env:AUTOIME_RIME_USER_DATA_DIR = $SCRIPT:USER_DIR
$env:AUTOIME_RESOURCES_DIR = $resources
$env:AUTOIME_SETTINGS_FILE = Join-Path $SCRIPT:USER_DIR 'settings.ini'
Write-Host "[host] isolated user data dir: $SCRIPT:USER_DIR"
if ($QuickAddRecovery -or $preparedNative) {
  $owner = & (Join-Path $env:ProgramFiles 'AutoIME/autoime_engine.exe') --settings-get | ConvertFrom-Json
  if (-not $owner.ok -or $owner.via -ne 'owner') { throw 'Prepared owner is not serving the isolated profile' }
}
if ($LookupCase) {
  if ($NativeHost -eq 'Notepad' -and $InstallVerifiedAt -eq [datetime]::MinValue) {
    throw 'Notepad lookup needs InstallVerifiedAt from the verified installation, not the DLL build timestamp'
  }
  $expectedProgrammer = [int]($LookupCase -ne 'SlashOff')
  if ($owner.programmer_mode -ne $expectedProgrammer -or $owner.full_width -ne 0 -or
      $owner.ascii_punct -ne 0 -or $owner.traditional -ne 0) {
    throw "Lookup case $LookupCase requires programmer_mode=$expectedProgrammer and simplified, half-width Chinese punctuation"
  }
  $lookupFiles = 'data/stroke.dict.yaml', 'data/stroke.schema.yaml', 'data/symbols.yaml'
  $manifestPath = Join-Path $PSScriptRoot '../../installer/bundle-manifest.json'
  $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
  foreach ($name in $lookupFiles) {
    $entry = $manifest.files | Where-Object dest -CEQ $name
    $onDisk = Join-Path (Split-Path -Parent $installed) $name
    $sameResource = $null -ne $entry -and (Test-Path -LiteralPath $onDisk) -and
      (Get-FileHash -LiteralPath $onDisk -Algorithm SHA256).Hash -eq $entry.sha256
    Check $sameResource "installed lookup resource $name matches manifest SHA256=$($entry.sha256)"
    if (-not $sameResource) { throw "Installed lookup resource does not match the bundle: $name" }
  }
  $lookupHostLog = Join-Path $env:TEMP 'autoime-host.log'
  $lookupHostLogStart = Get-LogOffset $lookupHostLog
  $lookupDiagStart = Get-LogOffset (Join-Path $env:TEMP 'autoime.log')
}

# ------------------------------------------- 1. WinForms TSF client (real TSF)
function Send-EnglishText([string]$sample, [scriptblock]$isTarget) {
  foreach ($ch in $sample.ToCharArray()) {
    if (-not (& $isTarget)) { Check $false 'English input retains its target'; return $false }
    $shift = [char]::IsUpper($ch) -or $ch -in @(':', '_')
    $vk = switch ([string]$ch) {
      ' ' { 0x20 }
      '\' { 0xDC }
      ':' { 0xBA }
      '_' { 0xBD }
      default { Get-TestVk $ch }
    }
    Tap $vk -Shift:$shift -DelayMs 0
  }
  Pump 68
  if (-not (& $isTarget)) { Check $false 'editor focus remains after English input'; return $false }
  return $true
}

function Enter-EnglishSelection([scriptblock]$isTarget) {
  if (-not (& $isTarget)) { Check $false 'English selection retains its target'; return $false }
  [HostAccept]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x10, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x2D, 0x52, 1, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x2D, 0x52, ($KEYUP -bor 1), [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x10, 0, $KEYUP, [UIntPtr]::Zero)
  [HostAccept]::keybd_event(0x11, 0, $KEYUP, [UIntPtr]::Zero)
  Pump 44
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

function Wait-EnglishCandidate([uint32]$hostPid, [scriptblock]$isTarget) {
  $timer = [Diagnostics.Stopwatch]::StartNew()
  while ($timer.ElapsedMilliseconds -lt 450) {
    if (-not (& $isTarget)) { throw 'The scratch editor lost focus while waiting for candidates' }
    $candidate = [HostAccept]::VisibleCandidate($hostPid)
    if ($candidate -ne [IntPtr]::Zero) { return $candidate }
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
  if ($EnglishCase -or $EmojiCase) { $box.AcceptsTab = $true; $box.AcceptsReturn = $true }
  $box.Dock = 'Fill'
  $form.Controls.Add($box)
  $form.Add_Shown({ $form.Activate(); $box.Focus() })
  [void]$form.Show()
  $form.Activate(); $box.Focus()
  if ($QuickAddRecovery -or $SavedTermProfile -or $preparedNative) {
    Pump 160
  } else {
    for ($i = 0; $i -lt 10; $i++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 80 }
  }
  if ($SavedTermProfile -or $QuickAddRecovery -or $preparedNative) {
    Write-Host ('[host] WinForms TSF profile activation=0x{0:X8}' -f [HostAccept]::ActivateAutoInput())
    Pump 200
  }

  $formHwnd = $form.Handle
  if ($LookupCase -and [HostAccept]::GetForegroundWindow() -ne $formHwnd -and
      [HostAccept]::ActivateScratchEdit($formHwnd, $box.Handle)) {
    Pump 125
  }
  if ($LookupCase) {
    $boxHwnd = $box.Handle
    try {
      Connect-LookupHost $formHwnd $boxHwnd $PID {
        [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $boxHwnd
      } { [string]$box.Text } ''
    } catch {
      $form.Close(); $form.Dispose(); throw
    }
  }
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
    function Test-ScratchInputDestination {
      if (-not (Force-Foreground $formHwnd)) { return $false }
      if ([HostAccept]::GetFocus() -ne $boxHwnd) { [void][HostAccept]::SetFocus($boxHwnd) }
      return [HostAccept]::GetForegroundWindow() -eq $formHwnd -and
        [HostAccept]::Gui($formHwnd).focus -eq $boxHwnd
    }
    foreach ($ch in $code.ToCharArray()) {
      if (-not (Test-ScratchInputDestination)) { return $null }
      Tap (Get-TestVk $ch) -Shift:($casePreserving -and [char]::IsUpper($ch))
      [System.Windows.Forms.Application]::DoEvents()
    }
    if ($QuickAddRecovery -or $SavedTermProfile -or $preparedNative) { Pump 90 } else { Start-Sleep -Milliseconds 420 }
    if ($label -ne 0) {
      if (-not (Test-ScratchInputDestination)) { return $null }
      Tap $label
    }
    if ($QuickAddRecovery -or $SavedTermProfile -or $preparedNative) {
      Pump 120
    } else {
      for ($k = 0; $k -lt 14; $k++) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 50 }
    }
    return [string]$box.Text
  }

  if (-not $LookupCase) {
    # The legacy paths use a pinyin probe. Lookup already proved its identity
    # without edits, and its Pinyin case is recorded separately.
    $active = $false
    $safe = $true
    $attempts = if ($preparedNative) { 3 } else { 30 }
    for ($t = 0; $t -lt $attempts -and -not $active -and $safe; $t++) {
      $got = Type-IntoForm 'ros' 0x31
      if ($null -eq $got) { $safe = $false; break }
      if ($got -eq $ZH_ROS) { $active = $true }
      else {
        $box.Clear(); Start-Sleep -Milliseconds 200
        if (-not ($NativeIndicator -or $SavedTermProfile -or $QuickAddRecovery) -and ($t % 5) -eq 4) { ToggleIme; Start-Sleep -Milliseconds 200 }
      }
    }
    Check $active 'self-host AutoIME active (probe ros -> ROS 2)'
    if (-not $active -or -not $safe) { $form.Close(); $form.Dispose(); return }
  }

  if ($LookupCase) {
    try {
      if (-not (Test-LookupHostIdentity $PID)) { return }
      $boxHwnd = $box.Handle
      Test-LookupCase $formHwnd $PID { [string]$box.Text } { $box.Clear(); Pump 20 } {
        [HostAccept]::GetFocus() -eq $boxHwnd
      } {
        $other = [System.Windows.Forms.TextBox]::new()
        $other.Dock = 'Top'
        $other.Text = 'other-editor'
        $form.Controls.Add($other)
        $other.BringToFront()
        [void]$other.Focus()
        $other.SelectionStart = $other.Text.Length
        Pump 55
        $ownsOther = [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $other.Handle
        if (-not $ownsOther) { throw 'WinForms never focused its second scratch field' }
        Check (-not [HostAccept]::HasVisibleCandidate($PID)) 'WinForms lookup closes when the original field loses focus'
        Check ($box.Text -ceq '' -and $other.Text -ceq 'other-editor') 'focus switch edits neither scratch field'
        Tap 0x31 -DelayMs 20
        Pump 55
        $ownsOther = [HostAccept]::GetForegroundWindow() -eq $formHwnd -and [HostAccept]::GetFocus() -eq $other.Handle
        Check ($ownsOther -and $box.Text -ceq '' -and $other.Text -ceq 'other-editor1') `
          'stale lookup leaves the original field empty and cannot capture input to the second field'
      } {
        $at = $box.GetPositionFromCharIndex(1)
        $point = $box.PointToScreen([Drawing.Point]::new($at.X, $at.Y + [int]($box.Font.Height / 2)))
        return [HostAccept]::ClickFocusedEditor($formHwnd, $boxHwnd, $point.X, $point.Y)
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
  if ($EmojiCase -or $LookupCase) {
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
      if (($EmojiCase -or $LookupCase) -and $element.Current.IsOffscreen) { continue }
      if ($LookupCase -and -not $element.Current.HasKeyboardFocus -and
          ([IntPtr]$element.Current.NativeWindowHandle -eq [IntPtr]::Zero -or
           [IntPtr]$element.Current.NativeWindowHandle -ne [HostAccept]::Gui($hwnd).focus)) { continue }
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
  if (($EnglishCase -or $EmojiCase -or $LookupCase) -and -not (Test-NotepadTarget $hwnd $leaf -WithoutActivating)) {
    throw 'The Notepad scratch document lost focus before text readback'
  }
  $range = $textPattern.DocumentRange
  if (-not $LookupCase -and $null -eq $range -and (Test-NotepadTarget $hwnd $leaf -WithoutActivating)) {
    $pattern = Get-NotepadTextPattern $hwnd
    if ($null -ne $pattern) { $range = $pattern.DocumentRange }
  }
  if ($null -eq $range) { throw 'The active Notepad scratch document has no text range' }
  $raw = $range.GetText(-1)
  if (($EmojiCase -or $LookupCase) -and $editorPrefix -and $raw.StartsWith($editorPrefix, [StringComparison]::Ordinal)) {
    $raw = $raw.Substring($editorPrefix.Length)
  }
  if ($terminator -and $raw.EndsWith($terminator, [StringComparison]::Ordinal)) {
    return $raw.Substring(0, $raw.Length - $terminator.Length)
  }
  return $raw
}
function Get-FocusedNotepadEditor([IntPtr]$window, [uint32]$hostPid) {
  $focused = [Windows.Automation.AutomationElement]::FocusedElement
  if (-not $focused -or -not $focused.Current.HasKeyboardFocus) { return }
  $walker = [Windows.Automation.TreeWalker]::RawViewWalker
  $editor = $null
  $pattern = $null
  for ($node = $focused; $null -ne $node; $node = $walker.GetParent($node)) {
    $state = $node.Current
    if ($state.ProcessId -ne $hostPid) { return }
    if ([IntPtr]$state.NativeWindowHandle -eq $window) {
      if ($editor) {
        $id = $editor.GetRuntimeId() -join '.'
        if ($id) { return @{ Id = $id; Pattern = $pattern } }
      }
      return
    }
    if (-not $editor -and -not $state.IsOffscreen -and
        $state.ControlType -in @([Windows.Automation.ControlType]::Document, [Windows.Automation.ControlType]::Edit) -and
        $node.TryGetCurrentPattern([Windows.Automation.TextPattern]::Pattern, [ref]$pattern)) {
      $editor = $node
    }
  }
}

function Test-NotepadLookupFocus {
  if ($hostProcess.HasExited -or [HostAccept]::GetForegroundWindow() -ne $hwnd) { return $false }
  [uint32]$actualPid = 0
  $thread = [HostAccept]::GetWindowThreadProcessId($hwnd, [ref]$actualPid)
  return $thread -ne 0 -and $actualPid -eq $hostProcess.Id -and
    (Test-NotepadTarget $hwnd $leaf -WithoutActivating) -and
    ($editorFocus -eq [IntPtr]::Zero -or [HostAccept]::Gui($hwnd).focus -eq $editorFocus)
}

function Get-VerifiedNotepadLookupEditor {
  if (-not (Test-NotepadLookupFocus)) { return }
  $editor = Get-FocusedNotepadEditor $hwnd $hostProcess.Id
  if ($editor -and $editor.Id -ceq $editorId -and (Test-NotepadLookupFocus)) { return $editor }
}

function Test-LookupScratch { return $null -ne (Get-VerifiedNotepadLookupEditor) }

function Run-NotepadLookup {
  $session = [Diagnostics.Process]::GetCurrentProcess().SessionId
  $package = @(Get-AppxPackage -Name Microsoft.WindowsNotepad | Where-Object InstallLocation)
  if ($package.Count -ne 1) { throw 'Expected exactly one modern Microsoft.WindowsNotepad package' }
  $image = Join-Path $package[0].InstallLocation 'Notepad/Notepad.exe'
  if (@(Get-Process -Name Notepad -ErrorAction SilentlyContinue | Where-Object SessionId -EQ $session).Count) {
    throw 'Existing Notepad was left alone. Lookup requires a fresh isolated Notepad process.'
  }
  $nonce = [guid]::NewGuid().ToString('N')
  $leaf = "autoime-host-$nonce.txt"
  $file = Join-Path $env:TEMP $leaf
  $sentinel = "scratch:$nonce"
  $editorFocus = [IntPtr]::Zero
  $owned = $false
  [IO.File]::WriteAllText($file, $sentinel, [Text.UTF8Encoding]::new($true))
  Write-Host "[lookup] dedicated Notepad scratch: $file"
  $launch = [Diagnostics.ProcessStartInfo]::new($image, ('"{0}" --multiInst' -f $file))
  $launch.UseShellExecute = $false
  $hostProcess = [Diagnostics.Process]::Start($launch)
  try {
    [void]$hostProcess.Handle
    if ($hostProcess.Path -ine $image -or $hostProcess.SessionId -ne $session -or
        $hostProcess.StartTime -lt $InstallVerifiedAt -or $InstallVerifiedAt -gt [datetime]::Now) {
      throw 'Refused a brokered, stale or foreign Notepad process'
    }
    $readyUntil = [Environment]::TickCount64 + 3500
    do {
      if ($hostProcess.HasExited) { throw 'Direct Notepad exited before the scratch editor was bound' }
      $hwnd = [HostAccept]::GetForegroundWindow()
      if (Test-NotepadLookupFocus) {
        $editor = Get-FocusedNotepadEditor $hwnd $hostProcess.Id
        if ($editor) { break }
      }
      $editor = $null
      Pump 35
    } while ([Environment]::TickCount64 -lt $readyUntil)
    if (-not $editor) { throw 'No foreground scratch editor. No keys sent.' }
    $editorFocus = [HostAccept]::Gui($hwnd).focus
    $editorId = $editor.Id
    if ($editorFocus -eq [IntPtr]::Zero -or -not (Test-LookupScratch)) {
      throw 'Notepad identity was not verified before editing'
    }
    $initial = $editor.Pattern.DocumentRange.GetText(-1)
    if ($initial -cnotmatch ('\A' + [regex]::Escape($sentinel) + '(?<end>\r\n|\r|\n)?\z') -or
        -not (Test-LookupScratch)) { throw 'The exact scratch sentinel was not proven. No keys sent.' }
    $terminator = [string]$Matches.end
    function Read-LookupNotepadText {
      $same = Get-VerifiedNotepadLookupEditor
      if (-not $same -or -not $same.Pattern.DocumentRange) { throw 'The original scratch text range was lost' }
      $raw = $same.Pattern.DocumentRange.GetText(-1)
      if (-not (Test-NotepadLookupFocus)) { throw 'Notepad lost focus during readback' }
      if ($terminator) {
        if (-not $raw.EndsWith($terminator, [StringComparison]::Ordinal)) { throw 'Notepad changed its text terminator' }
        $raw = $raw.Substring(0, $raw.Length - $terminator.Length)
      }
      return $raw
    }
    Connect-LookupHost $hwnd $editorFocus $hostProcess.Id { Test-LookupScratch } { Read-LookupNotepadText } $sentinel
    $owned = $true
    Write-Host "[lookup] pid=$($hostProcess.Id) hwnd=$hwnd focus=$editorFocus editor=$editorId sentinel=verified"
    Test-LookupCase $hwnd $hostProcess.Id { Read-LookupNotepadText } { Clear-Notepad } { Test-LookupScratch } -moveCaret {
      $same = Get-VerifiedNotepadLookupEditor
      if (-not $same) { return $false }
      $range = $same.Pattern.DocumentRange.Clone()
      $start = [Windows.Automation.Text.TextPatternRangeEndpoint]::Start
      $end = [Windows.Automation.Text.TextPatternRangeEndpoint]::End
      $range.MoveEndpointByRange($end, $range, $start)
      if ($range.MoveEndpointByUnit($end, [Windows.Automation.Text.TextUnit]::Character, 1) -ne 1 -or
          $range.GetText(-1) -cne '你') { return $false }
      $bounds = @($range.GetBoundingRectangles())
      if ($bounds.Count -ne 1 -or $bounds[0].IsEmpty -or -not (Test-LookupScratch)) { return $false }
      $rect = $bounds[0]
      return [HostAccept]::ClickFocusedEditor($hwnd, $editorFocus,
        [int]($rect.X + $rect.Width * 0.8), [int]($rect.Y + $rect.Height * 0.5))
    }
  } finally {
    try {
      if ($owned -and (Test-LookupScratch) -and -not [HostAccept]::HasVisibleCandidate($hostProcess.Id)) {
        $saved = Read-LookupNotepadText
        if (-not (Test-LookupScratch)) { throw 'Notepad scratch lost focus before saving' }
        [System.Windows.Forms.SendKeys]::SendWait('^s')
        Pump 120
        if ((Read-LookupNotepadText) -cne $saved -or [IO.File]::ReadAllText($file) -cne $saved -or
            -not (Test-LookupScratch)) { throw 'Scratch save or target could not be proven; no close sent' }
        [System.Windows.Forms.SendKeys]::SendWait('^w')
        $closeUntil = [Environment]::TickCount64 + 650
        do {
          if ($hostProcess.HasExited) { break }
          Pump 35
        } while ([Environment]::TickCount64 -lt $closeUntil)
        Check $hostProcess.HasExited 'dedicated scratch Notepad process closed; the evidence file is retained'
      } elseif ($owned) {
        Check $false 'Notepad no longer owns the focused scratch editor; no cleanup keys sent'
      }
    } finally {
      if (-not $hostProcess.HasExited) {
        Write-Warning "Cleanup did not close Notepad. If the exact dedicated scratch '$file' is still open, close only that scratch before retrying."
      }
      $hostProcess.Dispose()
    }
  }
}
function Clear-Notepad {
  if ($LookupCase -and -not (Test-LookupScratch)) { throw 'Notepad scratch is not safe to clear' }
  if ($preparedNative) {
    [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}')
    Pump 50
    return
  }
  [System.Windows.Forms.SendKeys]::SendWait('^a')
  Start-Sleep -Milliseconds 100
  [System.Windows.Forms.SendKeys]::SendWait('{DEL}')
  Start-Sleep -Milliseconds 150
}

function Run-NotepadChecks {
  if ($LookupCase) { Run-NotepadLookup; return }
  $file = Join-Path $env:TEMP ('autoime-host-' + [guid]::NewGuid().ToString('N') + '.txt')
  $existingNotepad = @(Get-Process -Name Notepad -ErrorAction SilentlyContinue |
                       Select-Object -ExpandProperty Id)
  if ($existingNotepad.Count -gt 0 -and -not $preparedNative) {
    Check $false 'notepad preparation: save and close existing Notepad windows for isolated input'
    return
  }
  $sentinel = if ($EmojiCase) { 'autoime-test-' + [guid]::NewGuid().ToString('N') } else { '' }
  Set-Content -Path $file -Value $sentinel -Encoding UTF8 -NoNewline
  $notepadArgs = '"' + $file + '"'
  if ($EmojiCase) { $notepadArgs = $notepadArgs + ' --multiInst' }
  Start-Process notepad.exe -ArgumentList $notepadArgs
  $win = $null
  $leaf = Split-Path $file -Leaf
  $openAttempts = 60
  for ($i = 0; $i -lt $openAttempts; $i++) {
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
  $processStart = (Get-Process -Id $winPid).StartTime
  $freshImage = $processStart -ge (Get-Item $installed).LastWriteTime
  if (($EnglishCase -or $EmojiCase) -and $existingNotepad -contains $winPid) {
    # Setup can preserve the DLL's build timestamp. A process started during
    # packaging may still map the previous DLL at the same on-disk path.
    $freshImage = $freshImage -and $InstallVerifiedAt -ne [datetime]::MinValue -and
                  $processStart -ge $InstallVerifiedAt
  }
  if (($ProgrammerCase -or $EnglishCase -or $EmojiCase) -and [HostAccept]::GetForegroundWindow() -ne $hwnd) {
    $shell = New-Object -ComObject WScript.Shell
    [void]$shell.AppActivate($winPid)
  }
  $okFocus = Test-NotepadTarget $hwnd $leaf
  Check $okFocus 'notepad is the foreground window'
  if (-not $okFocus) {
    return
  }

  $editorFocus = [IntPtr]::Zero
  try {
    if ($ProgrammerCase -or $EnglishCase -or $EmojiCase) {
      $rule = if ($EnglishCase) { 'verified package installation' } else { 'installed TSF DLL build' }
      Check $freshImage "notepad was launched after the $rule"
      if (-not $freshImage) { return }
    }
    $textPattern = Get-NotepadTextPattern $hwnd $sentinel
    if ($EmojiCase -and $null -eq $textPattern) {
      Pump 220
      $textPattern = Get-NotepadTextPattern $hwnd $sentinel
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
      if ($start -lt 0) { Check $false 'notepad scratch sentinel disappeared'; return }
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
  $attempts = if ($preparedNative) { 3 } else { 40 }
  for ($t = 0; $t -lt $attempts -and -not $active -and $safe; $t++) {
    if (-not (Test-NotepadTarget $hwnd $leaf)) { $safe = $false; break }
    Clear-Notepad
    if ($preparedNative) {
      foreach ($ch in 'ros'.ToCharArray()) {
        Tap (Get-TestVk $ch) -DelayMs 24
      }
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
    if (Test-NotepadTarget $hwnd $leaf) {
      [System.Windows.Forms.SendKeys]::SendWait('^s')
      Start-Sleep -Milliseconds $(if ($NativeIndicator) { 100 } else { 220 })
      if (Test-NotepadTarget $hwnd $leaf) {
        [System.Windows.Forms.SendKeys]::SendWait('^w')
        Start-Sleep -Milliseconds $(if ($NativeIndicator) { 80 } else { 180 })
        Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
      }
    }
  }
}

function Invoke-HostCase([string]$name, [scriptblock]$action) {
  $watch = [Diagnostics.Stopwatch]::StartNew()
  try { & $action }
  catch {
    if (-not $LookupCase) { throw }
    Check $false "$name/$LookupCase aborted: $_"
  } finally {
    $watch.Stop()
    if ($preparedNative) {
      Write-Host ('NATIVE_CASE {0} ms={1:F3}' -f $name, $watch.Elapsed.TotalMilliseconds)
      Check ($watch.Elapsed -le [TimeSpan]::FromSeconds(10)) "$name native case within 10 seconds"
    }
  }
}

if (-not $preparedNative -or $NativeHost -eq 'WinForms') {
  Invoke-HostCase 'WinForms' { Run-SelfHostedChecks }
}
if (($preparedNative -and $NativeHost -eq 'Notepad') -or (-not $preparedNative -and -not $SkipNotepad)) {
  Invoke-HostCase 'Notepad' { Run-NotepadChecks }
}

Write-Host ('SUMMARY {"suite": "host-acceptance", "checks": ' + $script:checks + ', "failures": ' + $script:failures + ', "user_data_dir": "' + ($SCRIPT:USER_DIR -replace '\\', '\\\\') + '"}')
if ($KeepUserDir -or $LookupCase) {
  Write-Host "[host] kept user data dir: $SCRIPT:USER_DIR"
} else {
  Remove-Item Env:AUTOIME_RIME_USER_DATA_DIR -ErrorAction SilentlyContinue
  Remove-Item Env:AUTOIME_RESOURCES_DIR -ErrorAction SilentlyContinue
  Remove-Item Env:AUTOIME_SETTINGS_FILE -ErrorAction SilentlyContinue
  Remove-Item -Recurse -Force $SCRIPT:USER_DIR -ErrorAction SilentlyContinue
}
if ($preparedNative) {
  Write-Host ('NATIVE_TOTAL ms={0:F3}' -f $suiteWatch.Elapsed.TotalMilliseconds)
  if ($suiteWatch.Elapsed -gt [TimeSpan]::FromSeconds(10)) { exit 1 }
}
if ($script:failures -gt 0) { exit 1 }
exit 0
