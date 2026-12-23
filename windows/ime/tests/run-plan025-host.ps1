#Requires -Version 7.0
# PLAN-025 physical-key host smoke on staged Debug DLL via temporary HKCU COM override.
# Never touches Program Files install or default user owner/profile.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'WinForms', 'Notepad', 'Cleanup')][string]$Phase,
  [string]$Root = 'D:\autostack\plan-artifacts\plan-025\host-025',
  [string]$BuildDir = 'D:\autostack\plan-artifacts\plan-025\work\win-ime-build',
  [string]$RimeDir = '',
  [string]$OrtLib = 'D:\autostack\plan-artifacts\plan-025\work\ort\onnxruntime-win-x64-1.22.0\lib\onnxruntime.dll',
  [string]$NeuralModel = 'D:\autostack\plan-artifacts\plan-025\work\models\rerank-8x448.ort',
  [ValidateSet('on', 'off')][string]$Neural = 'on'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot/../../..").Path
if (-not $RimeDir) { $RimeDir = Join-Path $repo 'windows/installer/stage/rime' }
$Root = [IO.Path]::GetFullPath($Root)
if ($Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) { throw 'Root must be outside repo' }
$clsidKey = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
$pfDll = Join-Path $env:ProgramFiles 'AutoIME/autoime_ime.dll'
if (-not (Test-Path -LiteralPath $pfDll)) { $pfDll = 'C:\Program Files\AutoIME\autoime_ime.dll' }

function Stop-OwnedProcesses([string]$RootPath, [string]$ProfilePath) {
  $targets = @(Get-CimInstance Win32_Process | Where-Object {
    ($_.Name -in @('autoime_engine.exe', 'autoime_fixture.exe')) -and $_.ExecutablePath -and
    ($_.ExecutablePath.StartsWith($RootPath, [StringComparison]::OrdinalIgnoreCase) -or
     ($_.CommandLine -and $ProfilePath -and $_.CommandLine.Contains($ProfilePath)))
  })
  foreach ($t in $targets) { Stop-Process -Id $t.ProcessId -Force -ErrorAction SilentlyContinue }
}

function Remove-HkcuOverrideIfOwned([string]$ExpectedDll) {
  if (Test-Path -LiteralPath $clsidKey) {
    $v = (Get-ItemProperty -LiteralPath (Join-Path $clsidKey 'InprocServer32') -ErrorAction SilentlyContinue).'(default)'
    if ($ExpectedDll -and $v -and ([string]$v -eq $ExpectedDll)) {
      Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
}

if ($Phase -eq 'Cleanup') {
  $stPath = Join-Path $Root 'state.json'
  $expDll = Join-Path $Root 'stage/autoime_ime.dll'
  $prof = ''
  if (Test-Path -LiteralPath $stPath) {
    $st = Get-Content -Raw -LiteralPath $stPath | ConvertFrom-Json
    $prof = [string]$st.profile
    $expDll = [string]$st.stage + '\autoime_ime.dll'
  }
  Stop-OwnedProcesses $Root $prof
  Remove-HkcuOverrideIfOwned $expDll
  Start-Sleep -Milliseconds 200
  Write-Output ('CLEANUP removed_hkcu=' + (-not (Test-Path -LiteralPath $clsidKey)) + ' pf_hash=' + (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash)
  exit 0
}

$pfHashBefore = (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash
$defaultOwnersBefore = @(Get-CimInstance Win32_Process -Filter "Name='autoime_engine.exe'" | Where-Object { $_.ExecutablePath -like 'C:\Program Files\*' } | ForEach-Object { [int]$_.ProcessId })

if ($Phase -eq 'Prepare') {
  if (Test-Path -LiteralPath $clsidKey) { throw "Pre-existing HKCU CLSID override found: $clsidKey" }
  foreach ($f in 'autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe') {
    if (-not (Test-Path -LiteralPath (Join-Path $BuildDir $f))) { throw "Prebuilt Debug missing: $BuildDir\$f" }
  }
  Stop-OwnedProcesses $Root (Join-Path $Root 'profile')
  Remove-HkcuOverrideIfOwned (Join-Path $Root 'stage/autoime_ime.dll')
  if (Test-Path -LiteralPath $Root) { Remove-Item -LiteralPath $Root -Recurse -Force }
  $stage = Join-Path $Root 'stage'
  New-Item -ItemType Directory -Force -Path $stage | Out-Null
  foreach ($f in 'autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe') {
    Copy-Item -LiteralPath (Join-Path $BuildDir $f) -Destination (Join-Path $stage $f)
  }
  Copy-Item -LiteralPath (Join-Path $RimeDir 'rime.dll') -Destination (Join-Path $stage 'rime.dll')
  Copy-Item -LiteralPath (Join-Path $RimeDir 'data') -Destination (Join-Path $stage 'data') -Recurse
  Copy-Item -LiteralPath (Join-Path $repo 'shared/resources') -Destination (Join-Path $stage 'resources') -Recurse

  $prof = Join-Path $env:TEMP ('autoime-host-user-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Force -Path $prof | Out-Null
  $extra = '长句保护短语' + "`t" + 'zcbh' + "`t" + '100'
  $body = [IO.File]::ReadAllText((Join-Path $stage 'resources/custom_phrase.txt'))
  if (-not $body.Contains($extra)) { $body = $body.TrimEnd("`r", "`n") + "`n" + $extra + "`n" }
  [IO.File]::WriteAllText((Join-Path $prof 'custom_phrase.txt'), $body, [Text.UTF8Encoding]::new($false))

  $env:AUTOIME_RIME_USER_DATA_DIR = $prof
  $env:AUTOIME_SETTINGS_FILE = Join-Path $prof 'settings.ini'
  $env:AUTOIME_RESOURCES_DIR = Join-Path $stage 'resources'
  $env:AUTOIME_RIME_DLL = Join-Path $stage 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stage 'data'
  $env:AUTOIME_ENGINE_EXE = Join-Path $stage 'autoime_engine.exe'
  $env:AUTOIME_GRAMMAR_ENABLE = '0'
  Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue

  $sw = [Diagnostics.Stopwatch]::StartNew()
  & (Join-Path $stage 'autoime_deploy.exe') --resources-dir (Join-Path $stage 'resources') --user-data-dir $prof *> (Join-Path $Root 'deploy.log')
  $depRc = $LASTEXITCODE
  $sw.Stop()
  if ($depRc -ne 0 -or -not (Test-Path -LiteralPath (Join-Path $prof 'build/autoime_pinyin.schema.yaml'))) {
    throw "Host profile deploy failed rc=$depRc; see $Root\deploy.log"
  }
  $deployMs = [math]::Round($sw.Elapsed.TotalMilliseconds, 1)

  $ownerProc = Start-Process -FilePath (Join-Path $stage 'autoime_engine.exe') `
    -ArgumentList @('--serve', '--user-data-dir', $prof, '--resources-dir', (Join-Path $stage 'resources'), '--idle-exit-ms', '600000') `
    -WorkingDirectory $stage -PassThru -WindowStyle Hidden `
    -RedirectStandardOutput (Join-Path $Root 'owner.out.log') -RedirectStandardError (Join-Path $Root 'owner.err.log')

  $helperDll = Join-Path $Root 'HostAccept.dll'
  $rawHost = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'host-acceptance.ps1'))
  $m = [regex]::Match($rawHost, '(?s)Add-Type @"\r?\n(.*?)\r?\n"@')
  if (-not $m.Success) { throw 'HostAccept source extraction failed' }
  Add-Type -TypeDefinition $m.Groups[1].Value -OutputAssembly $helperDll
  if (-not (Test-Path -LiteralPath $helperDll)) { throw 'Prebuild HostAccept.dll failed' }

  $state = [ordered]@{
    root = $Root; stage = $stage; profile = $prof; owner_pid = $ownerProc.Id
    helper_dll = $helperDll; helper_sha256 = (Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash
    staged_dll_sha256 = (Get-FileHash -LiteralPath (Join-Path $stage 'autoime_ime.dll') -Algorithm SHA256).Hash
    pf_dll_sha256 = $pfHashBefore; pf_default_owner_pids = $defaultOwnersBefore
    ort_lib = $OrtLib; neural_model = $NeuralModel
    neural_manifest = Join-Path $stage 'resources/neural-model.json'
    deploy_wall_ms = $deployMs
  }
  $state | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $Root 'state.json') -Encoding utf8
  Write-Output ('HOST_PREPARE_OK profile=' + $prof + ' deploy_ms=' + $deployMs + ' owner_pid=' + $ownerProc.Id)
  exit 0
}

# Host phases WinForms / Notepad
$st = Get-Content -Raw -LiteralPath (Join-Path $Root 'state.json') | ConvertFrom-Json
$stage = [string]$st.stage
$prof = [string]$st.profile
if ((Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash -ne [string]$st.pf_dll_sha256) { throw 'Program Files autoime_ime.dll hash changed unexpectedly' }
if (-not (Get-Process -Id ([int]$st.owner_pid) -ErrorAction SilentlyContinue)) { throw 'Prepared isolated owner not running; re-run Prepare' }
if (Test-Path -LiteralPath $clsidKey) { throw 'HKCU CLSID override already exists before host run' }

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type -LiteralPath ([string]$st.helper_dll)
[void][HostAccept]::SetProcessDpiAwarenessContext([IntPtr](-4))

$env:AUTOIME_RIME_USER_DATA_DIR = $prof
$env:AUTOIME_SETTINGS_FILE = Join-Path $prof 'settings.ini'
$env:AUTOIME_RESOURCES_DIR = Join-Path $stage 'resources'
$env:AUTOIME_RIME_DLL = Join-Path $stage 'rime.dll'
$env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stage 'data'
$env:AUTOIME_ENGINE_EXE = Join-Path $stage 'autoime_engine.exe'
$env:AUTOIME_GRAMMAR_ENABLE = '0'
Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue
if ($Neural -eq 'on') {
  $env:AUTOIME_NEURAL_ENABLE = '1'
  $env:AUTOIME_NEURAL_MODEL = [string]$st.neural_model
  $env:AUTOIME_NEURAL_ORT_LIB = [string]$st.ort_lib
  $env:AUTOIME_NEURAL_MANIFEST = [string]$st.neural_manifest
  $env:AUTOIME_NEURAL_TIMEOUT_MS = '50'
} else {
  $env:AUTOIME_NEURAL_ENABLE = '0'
  Remove-Item Env:AUTOIME_NEURAL_MODEL -ErrorAction SilentlyContinue
}

$KEYUP = 0x0002
$script:checks = 0
$script:failures = 0
function Check([bool]$cond, [string]$name) {
  $script:checks++
  if ($cond) { Write-Host "PASS $name" } else { $script:failures++; Write-Host "FAIL $name" }
}
function Pump([int]$ms) {
  $until = [Environment]::TickCount64 + $ms
  do {
    [System.Windows.Forms.Application]::DoEvents()
    Start-Sleep -Milliseconds 20
  } while ([Environment]::TickCount64 -lt $until)
}
function Tap([byte]$vk, [int]$delayMs = 35) {
  [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds $delayMs
}
function Get-TestVk([char]$ch) {
  $up = [char]::ToUpperInvariant($ch)
  if ($up -ge 'A' -and $up -le 'Z') { return [byte][char]$up }
  throw "unmapped char"
}
function Type-L([string]$s) { foreach ($c in $s.ToCharArray()) { Tap (Get-TestVk $c) -delayMs 18 } }
function Force-Fg([IntPtr]$h) {
  if ($h -eq [IntPtr]::Zero) { return $false }
  $myThread = [HostAccept]::GetCurrentThreadId()
  for ($a = 0; $a -lt 5; $a++) {
    if ([HostAccept]::GetForegroundWindow() -eq $h) { return $true }
    $pHolder = 0
    $fgT = [HostAccept]::GetWindowThreadProcessId([HostAccept]::GetForegroundWindow(), [ref]$pHolder)
    $att = ($fgT -ne 0 -and $fgT -ne $myThread) -and [HostAccept]::AttachThreadInput($myThread, $fgT, $true)
    try {
      if ([HostAccept]::IsIconic($h)) { [void][HostAccept]::ShowWindow($h, 9) }
      [void][HostAccept]::BringWindowToTop($h)
      [void][HostAccept]::SetForegroundWindow($h)
    } finally {
      if ($att) { [void][HostAccept]::AttachThreadInput($myThread, $fgT, $false) }
    }
    Start-Sleep -Milliseconds 80
  }
  return ([HostAccept]::GetForegroundWindow() -eq $h)
}
function Toggle-Ime {
  [HostAccept]::keybd_event(0x5B, 0, 0, [UIntPtr]::Zero)
  Tap 0x20 -delayMs 30
  [HostAccept]::keybd_event(0x5B, 0, $KEYUP, [UIntPtr]::Zero)
  Pump 150
}

# Refuse to type when lock screen / secure desktop owns foreground.
$fgProcPid = 0
[void][HostAccept]::GetWindowThreadProcessId([HostAccept]::GetForegroundWindow(), [ref]$fgProcPid)
$fgProc = Get-Process -Id $fgProcPid -ErrorAction SilentlyContinue
if ($fgProc -and $fgProc.ProcessName -eq 'LockApp') {
  Write-Output 'HOST_SKIPPED_LOCKED_DESKTOP (foreground is LockApp; no keys sent)'
  exit 3
}

$suiteWatch = [Diagnostics.Stopwatch]::StartNew()
$hkcuCreated = $false
$notepadPid = 0
$formRef = $null
$tempFile = Join-Path $env:TEMP ('autoime-025-np-' + [guid]::NewGuid().ToString('N') + '.txt')

try {
  $inproc = Join-Path $clsidKey 'InprocServer32'
  New-Item -Path $inproc -Force | Out-Null
  Set-Item -LiteralPath $inproc -Value (Join-Path $stage 'autoime_ime.dll')
  New-ItemProperty -LiteralPath $inproc -Name 'ThreadingModel' -Value 'Apartment' -PropertyType String -Force | Out-Null
  $hkcuCreated = $true

  if ($Phase -eq 'WinForms') {
    $caseWatch = [Diagnostics.Stopwatch]::StartNew()
    $form = New-Object System.Windows.Forms.Form
    $form.Text = 'AutoIME PLAN-025 neural host'
    $form.Width = 760; $form.Height = 240; $form.TopMost = $true
    $box = New-Object System.Windows.Forms.TextBox
    $box.Multiline = $true; $box.Dock = 'Fill'; $box.AcceptsReturn = $true
    $form.Controls.Add($box)
    $form.Add_Shown({ $form.Activate(); $box.Focus() })
    [void]$form.Show(); $form.Activate(); $box.Focus()
    $formRef = $form
    Pump 120
    $script:checks++
    Check ([HostAccept]::ActivateAutoInput() -eq 0) 'WinForms AutoInput TSF profile activated'
    Pump 150
    $hwnd = $form.Handle
    $hostPid = [uint32]$PID
    $inBox = { ([HostAccept]::GetForegroundWindow() -eq $hwnd) -and [HostAccept]::HasVisibleCandidate($hostPid) }

    $runSteps = {
      if (-not (Force-Fg $hwnd)) { Check $false 'WinForms foreground acquired'; return }
      $box.Focus()
      [void](& $inBox)
      $active = $false
      for ($t = 0; $t -lt 3 -and -not $active; $t++) {
        [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}')
        Pump 40
        Type-L 'nihao'; Pump 50
        Tap 0x20 -delayMs 20; Pump 30
        $active = ($box.Text -ceq '你好')
        if (-not $active) { Toggle-Ime }
      }
      Check ($active -and $box.Text -ceq '你好') "[$Neural] WinForms nihao space commits 你好 once"

      [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 30
      Type-L 'zcbh'; Pump 50
      Tap 0x31 -delayMs 20; Pump 30
      Check ($box.Text -ceq '长句保护短语') "[$Neural] WinForms protected zcbh digit 1 commits custom phrase unchanged"

      [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 30
      Type-L 'mianji'; Pump 40
      Tap 0x20 -delayMs 15; Pump 25
      $areaOk = ($box.Text -ceq '面积')
      Check $areaOk "[$Neural] WinForms context seed mianji commits 面积"

      Type-L 'gongshi'; Pump 120
      $candVis = [HostAccept]::HasVisibleCandidate($hostPid)
      Pump 100
      $beforeLen = $box.Text.Length
      $baseText = $box.Text
      Tap 0x33 -delayMs 25; Pump 40
      $delta = if ($box.Text.Length -ge $baseText.Length) { $box.Text.Substring($baseText.Length) } else { '' }
      Check ($candVis -and $delta -match '^[\u4e00-\u9fff]{2,12}$' -and -not $box.Text.Contains('gongshi')) `
        "[$Neural] WinForms gongshi digit 3 commits one Chinese candidate once (delta_len=$($delta.Length))"

      [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 30
      Type-L 'gongshi'; Pump 100
      $candHwnd = [HostAccept]::VisibleCandidate($hostPid)
      $preMouse = $box.Text
      if ($candHwnd -ne [IntPtr]::Zero) {
        [void][HostAccept]::CandidateMouse($candHwnd, $true)
        [void][HostAccept]::CandidateMouse($candHwnd, $false)
      }
      Pump 40
      $mDelta = if ($box.Text.Length -ge $preMouse.Length) { $box.Text.Substring($preMouse.Length) } else { '' }
      Check ($candHwnd -ne [IntPtr]::Zero -and $mDelta -match '^[\u4e00-\u9fff]{1,16}$' -and -not $box.Text.Contains('gongshi')) `
        "[$Neural] WinForms gongshi mouse click commits cleanly once (delta_len=$($mDelta.Length))"

      [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 30
      Type-L 'gongshi'; Pump 60
      $preEsc = $box.Text
      Tap 0x1B -delayMs 20; Pump 40
      Check ($box.Text -ceq $preEsc -and -not [HostAccept]::HasVisibleCandidate($hostPid)) "[$Neural] WinForms Esc cancels without residual commit"
    }
    & $runSteps
    $caseWatch.Stop()
    Write-Output ('NATIVE_CASE WinForms-{0} ms={1:F3}' -f $Neural, $caseWatch.Elapsed.TotalMilliseconds)
    Check ($caseWatch.ElapsedMilliseconds -le 10000) "WinForms-$Neural native case within 10 seconds"
  } else {
    # Notepad
    $caseWatch = [Diagnostics.Stopwatch]::StartNew()
    [IO.File]::WriteAllText($tempFile, '', [Text.UTF8Encoding]::new($false))
    Start-Process notepad.exe -ArgumentList ('"' + $tempFile + '"') | Out-Null
    $leaf = Split-Path $tempFile -Leaf
    $win = $null; $hwnd = [IntPtr]::Zero; $winPid = 0
    for ($i = 0; $i -lt 40 -and -not $win; $i++) {
      Start-Sleep -Milliseconds 60
      $win = [HostAccept]::VisibleWindows() | Where-Object { $_ -match [regex]::Escape($leaf) } | Select-Object -First 1
    }
    if ($win) {
      $parts = $win -split '\|'
      $winPid = [int]$parts[0]; $notepadPid = $winPid
      $hwnd = [IntPtr][long]$parts[1]
    }
    Check ($null -ne $win -and $hwnd -ne [IntPtr]::Zero) 'Notepad scratch window found'
    if ($win) {
      $getTp = {
        $w = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
        foreach ($kind in @([System.Windows.Automation.ControlType]::Document, [System.Windows.Automation.ControlType]::Edit)) {
          $cond = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ControlTypeProperty, $kind)
          foreach ($el in $w.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond)) {
            $pat = $null
            if ($el.TryGetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern, [ref]$pat) -and $null -ne $pat.DocumentRange) { return $pat }
          }
        }
        return $null
      }
      $readT = { $p = & $getTp; if ($null -eq $p) { return '' }; return $p.DocumentRange.GetText(-1) }
      $clean = {
        $v = ([string](& $readT)) -replace "`r`n", "`n" -replace "`r", "`n"
        return $v.TrimEnd([char]10, [char]13)
      }
      $okFg = Force-Fg $hwnd
      Pump 150
      $active = $false
      $res = ''
      for ($t = 0; $t -lt 3 -and -not $active; $t++) {
        if (-not (Force-Fg $hwnd)) { break }
        [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 30
        Type-L 'nihao'; Pump 45
        Tap 0x20 -delayMs 15; Pump 25
        $res = & $clean
        $active = ($res -ceq '你好')
        if (-not $active) { Toggle-Ime; Pump 80 }
      }
      Check ($active -and $res -ceq '你好') "[$Neural] Notepad nihao space commits 你好 once"

      if ($active) {
        [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 25
        Type-L 'zcbh'; Pump 40
        Tap 0x31 -delayMs 15; Pump 25
        Check ((& $clean) -ceq '长句保护短语') "[$Neural] Notepad protected zcbh digit 1 commits custom phrase unchanged"

        [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 25
        Type-L 'mianji'; Pump 35
        Tap 0x20 -delayMs 15; Pump 20
        $seedTxt = & $clean
        Type-L 'gongshi'; Pump 110
        $candVis = [HostAccept]::HasVisibleCandidate([uint32]$winPid)
        Pump 90
        Tap 0x31 -delayMs 20; Pump 30
        $after1 = & $clean
        $d1 = if ($after1.StartsWith($seedTxt)) { $after1.Substring($seedTxt.Length) } else { '' }
        Check ($candVis -and $d1 -match '^[\u4e00-\u9fff]{2,12}$') "[$Neural] Notepad gongshi digit 1 commits one Chinese candidate once (delta_len=$($d1.Length))"

        [System.Windows.Forms.SendKeys]::SendWait('^a{DEL}'); Pump 25
        Type-L 'gongshi'; Pump 50
        $preEsc = & $clean
        Tap 0x1B -delayMs 15; Pump 30
        Check ((& $clean) -ceq $preEsc -and -not [HostAccept]::HasVisibleCandidate([uint32]$winPid)) "[$Neural] Notepad Esc cancels without residual commit"
      }
    }
    $caseWatch.Stop()
    Write-Output ('NATIVE_CASE Notepad-{0} ms={1:F3}' -f $Neural, $caseWatch.Elapsed.TotalMilliseconds)
    Check ($caseWatch.ElapsedMilliseconds -le 10000) "Notepad-$Neural native case within 10 seconds"
  }
} finally {
  if ($formRef) { try { $formRef.Close(); $formRef.Dispose() } catch {} }
  if ($notepadPid) {
    Stop-Process -Id $notepadPid -Force -ErrorAction SilentlyContinue
  }
  Remove-Item -LiteralPath $tempFile -Force -ErrorAction SilentlyContinue
  if ($hkcuCreated -and (Test-Path -LiteralPath $clsidKey)) {
    Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
  }
  $clsidParent = Split-Path -Parent $clsidKey
  if ($hkcuCreated -and (Test-Path -LiteralPath $clsidParent) -and -not @(Get-ChildItem -LiteralPath $clsidParent -Force).Count) {
    Remove-Item -LiteralPath $clsidParent -Force -ErrorAction SilentlyContinue
  }
  Start-Sleep -Milliseconds 120
  $hkcuGone = -not (Test-Path -LiteralPath $clsidKey)
  $pfHashAfter = (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash
  Write-Output ('HOST_STATE {"hkcu_removed":' + ($hkcuGone ? 'true' : 'false') + ',"pf_hash_unchanged":' + ($pfHashAfter -eq [string]$st.pf_dll_sha256 ? 'true' : 'false') + '}')
}

$suiteWatch.Stop()
Write-Output ('NATIVE_TOTAL ms={0:F3}' -f $suiteWatch.Elapsed.TotalMilliseconds)
Write-Output ('SUMMARY {"host":"' + $Phase + '","neural":"' + $Neural + '","checks":' + $script:checks + ',"failures":' + $script:failures + '}')
if (-not (Test-Path -LiteralPath $clsidKey)) { } else { exit 1 }
if ($suiteWatch.ElapsedMilliseconds -gt 10000) { exit 1 }
if ($script:failures -gt 0) { exit 1 }
exit 0
