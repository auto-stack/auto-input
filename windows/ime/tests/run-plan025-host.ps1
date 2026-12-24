#Requires -Version 7.0
# PLAN-025 host smoke on staged Debug DLL via temporary HKCU COM override.
# Never touches Program Files install or default user owner/profile. Only sends
# keys while the owned window is verified foreground (never on lock screen).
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

function Remove-OwnedTempProfile([string]$ProfilePath) {
  if (-not $ProfilePath) { return }
  $tempPrefix = [IO.Path]::GetFullPath($env:TEMP).TrimEnd('\') + '\autoime-host-user-'
  $full = [IO.Path]::GetFullPath($ProfilePath)
  if ($full.StartsWith($tempPrefix, [StringComparison]::OrdinalIgnoreCase) -and
      ([IO.Path]::GetFileName($full) -match '^autoime-host-user-[0-9a-f]{32}$') -and
      (Test-Path -LiteralPath $full)) {
    Remove-Item -LiteralPath $full -Recurse -Force -ErrorAction SilentlyContinue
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
  Start-Sleep -Milliseconds 250
  Stop-OwnedProcesses $Root $prof
  Remove-OwnedTempProfile $prof
  Write-Output ('CLEANUP removed_hkcu=' + (-not (Test-Path -LiteralPath $clsidKey)) +
    ' removed_profile=' + (-not (Test-Path -LiteralPath $prof)) +
    ' pf_hash=' + (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash)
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
  if (Test-Path -LiteralPath $Root) {
    $prevStatePath = Join-Path $Root 'state.json'
    if (Test-Path -LiteralPath $prevStatePath) {
      try { Remove-OwnedTempProfile ([string](Get-Content -Raw $prevStatePath | ConvertFrom-Json).profile) } catch {}
    }
    Remove-Item -LiteralPath $Root -Recurse -Force
  }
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

  $helperDll = Join-Path $Root 'HostAccept.dll'
  $rawHost = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'host-acceptance.ps1'))
  $m = [regex]::Match($rawHost, '(?s)Add-Type @"\r?\n(.*?)\r?\n"@')
  if (-not $m.Success) { throw 'HostAccept source extraction failed' }
  Add-Type -TypeDefinition $m.Groups[1].Value -OutputAssembly $helperDll
  if (-not (Test-Path -LiteralPath $helperDll)) { throw 'Prebuild HostAccept.dll failed' }

  $state = [ordered]@{
    root = $Root; stage = $stage; profile = $prof
    helper_dll = $helperDll; helper_sha256 = (Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash
    staged_dll_sha256 = (Get-FileHash -LiteralPath (Join-Path $stage 'autoime_ime.dll') -Algorithm SHA256).Hash
    pf_dll_sha256 = $pfHashBefore; pf_default_owner_pids = $defaultOwnersBefore
    ort_lib = $OrtLib; neural_model = $NeuralModel
    neural_manifest = Join-Path $stage 'resources/neural-model.json'
    deploy_wall_ms = $deployMs
  }
  $state | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $Root 'state.json') -Encoding utf8
  Write-Output ('HOST_PREPARE_OK profile=' + $prof + ' deploy_ms=' + $deployMs)
  exit 0
}

# Host phases WinForms / Notepad
$st = Get-Content -Raw -LiteralPath (Join-Path $Root 'state.json') | ConvertFrom-Json
$stage = [string]$st.stage
$prof = [string]$st.profile
if ((Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash -ne [string]$st.pf_dll_sha256) { throw 'Program Files autoime_ime.dll hash changed unexpectedly' }
if (Test-Path -LiteralPath $clsidKey) { throw 'HKCU CLSID override already exists before host run' }
if ($Neural -eq 'on' -and (-not (Test-Path -LiteralPath ([string]$st.neural_model)) -or -not (Test-Path -LiteralPath ([string]$st.ort_lib)))) {
  throw 'Neural model or ORT library missing for neural=on host phase'
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$helperPath = [string]$st.helper_dll
if ((Get-FileHash -LiteralPath $helperPath -Algorithm SHA256).Hash -ne [string]$st.helper_sha256) { throw 'Prebuilt HostAccept.dll hash mismatch' }
Add-Type -LiteralPath $helperPath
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
  $env:AUTOIME_NEURAL_MODEL = [string]$st.neural_model
  $env:AUTOIME_NEURAL_ORT_LIB = [string]$st.ort_lib
  $env:AUTOIME_NEURAL_MANIFEST = [string]$st.neural_manifest
  $env:AUTOIME_NEURAL_TIMEOUT_MS = '50'
}

$KEYUP = 0x0002
$script:checks = 0
$script:failures = 0
$script:unsafeAbort = $false
function Check([bool]$cond, [string]$name) {
  $script:checks++
  if ($cond) { Write-Host "PASS $name" } else { $script:failures++; Write-Host "FAIL $name" }
}
function Pump([int]$ms) {
  $until = [Environment]::TickCount64 + $ms
  do {
    [System.Windows.Forms.Application]::DoEvents()
    Start-Sleep -Milliseconds 15
  } while ([Environment]::TickCount64 -lt $until)
}
function Get-FgProcessName {
  $fg = [HostAccept]::GetForegroundWindow()
  if ($fg -eq [IntPtr]::Zero) { return '' }
  $fpid = [uint32]0
  [void][HostAccept]::GetWindowThreadProcessId($fg, [ref]$fpid)
  $p = Get-Process -Id $fpid -ErrorAction SilentlyContinue
  if ($p) { return $p.ProcessName }
  return ''
}
function Test-FgSafe([IntPtr]$h) {
  $fg = [HostAccept]::GetForegroundWindow()
  if ($h -eq [IntPtr]::Zero -or $fg -ne $h) { return $false }
  $n = Get-FgProcessName
  return ($n -ne 'LockApp' -and $n -ne 'LogonUI' -and $n -ne '')
}
function Force-Fg([IntPtr]$h) {
  if ($h -eq [IntPtr]::Zero) { return $false }
  $fgName0 = Get-FgProcessName
  if ($fgName0 -eq 'LockApp' -or $fgName0 -eq 'LogonUI') { return $false }
  $myThread = [HostAccept]::GetCurrentThreadId()
  for ($a = 0; $a -lt 4; $a++) {
    if (Test-FgSafe $h) { return $true }
    $pHolder = [uint32]0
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
  return (Test-FgSafe $h)
}
function Ensure-Target([IntPtr]$h, [IntPtr]$focusHwnd) {
  if (-not (Force-Fg $h)) { return $false }
  if ($focusHwnd -ne [IntPtr]::Zero -and [HostAccept]::GetFocus() -ne $focusHwnd) {
    [void][HostAccept]::SetFocus($focusHwnd)
    [System.Windows.Forms.Application]::DoEvents()
  }
  if (-not (Test-FgSafe $h)) { return $false }
  if ($focusHwnd -ne [IntPtr]::Zero -and [HostAccept]::GetFocus() -ne $focusHwnd) { return $false }
  return $true
}
function Safe-Tap([byte]$vk, [IntPtr]$h, [IntPtr]$focusHwnd, [int]$delayMs = 24) {
  if (-not (Ensure-Target $h $focusHwnd)) { $script:unsafeAbort = $true; return $false }
  [HostAccept]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
  [HostAccept]::keybd_event($vk, 0, $KEYUP, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds $delayMs
  return $true
}
function Get-TestVk([char]$ch) {
  $up = [char]::ToUpperInvariant($ch)
  if ($up -ge 'A' -and $up -le 'Z') { return [byte][char]$up }
  throw "unmapped char"
}
function Type-SafeL([string]$s, [IntPtr]$h, [IntPtr]$focusHwnd) {
  foreach ($c in $s.ToCharArray()) {
    if (-not (Safe-Tap (Get-TestVk $c) $h $focusHwnd 18)) { return $false }
  }
  return $true
}
function Wait-Candidate([uint32]$wpid, [int]$timeoutMs) {
  $deadline = [Environment]::TickCount64 + $timeoutMs
  while ([Environment]::TickCount64 -lt $deadline) {
    if ([HostAccept]::HasVisibleCandidate($wpid)) { return $true }
    Pump 25
  }
  return [HostAccept]::HasVisibleCandidate($wpid)
}
function Test-OwnerOrtLoaded([int]$ownerPid) {
  $mods = @()
  try { $mods = @((Get-Process -Id $ownerPid -ErrorAction Stop).Modules | ForEach-Object { $_.ModuleName }) } catch { return $false }
  return [bool]($mods | Where-Object { $_ -ieq 'onnxruntime.dll' })
}
function Test-DesktopLockedNow {
  $fg = [HostAccept]::GetForegroundWindow()
  if ($fg -eq [IntPtr]::Zero) { return $true }
  $fn = Get-FgProcessName
  return ($fn -eq 'LockApp' -or $fn -eq 'LogonUI')
}

if (Test-DesktopLockedNow) {
  Write-Output 'HOST_SKIPPED_LOCKED_DESKTOP (foreground is LockApp/empty; no keys sent)'
  exit 3
}

$suiteWatch = [Diagnostics.Stopwatch]::StartNew()
$hkcuCreated = $false
$ownerProc = $null
$notepadProc = $null
$formRef = $null
$tempFile = Join-Path $env:TEMP ('autoime-025-np-' + [guid]::NewGuid().ToString('N') + '.txt')
$leaf = ''

try {
  # Per-phase isolated owner so owner's AUTOIME_NEURAL_ENABLE matches this phase.
  Stop-OwnedProcesses $Root $prof
  Start-Sleep -Milliseconds 150
  $ownerProc = Start-Process -FilePath (Join-Path $stage 'autoime_engine.exe') `
    -ArgumentList @('--serve', '--user-data-dir', $prof, '--resources-dir', (Join-Path $stage 'resources'), '--idle-exit-ms', '600000') `
    -WorkingDirectory $stage -PassThru -WindowStyle Hidden `
    -RedirectStandardOutput (Join-Path $Root "owner-$Phase-$Neural.out.log") `
    -RedirectStandardError (Join-Path $Root "owner-$Phase-$Neural.err.log")
  Start-Sleep -Milliseconds 250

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
    Pump 350
    Check ([HostAccept]::ActivateAutoInput() -eq 0) 'WinForms AutoInput TSF profile activated'
    Pump 150
    $hwnd = $form.Handle
    $boxHwnd = $box.Handle
    $hostPid = [uint32]$PID
    $setFocusBox = {
      if (Force-Fg $hwnd) { [void][HostAccept]::SetFocus($boxHwnd); [System.Windows.Forms.Application]::DoEvents() }
      return (Ensure-Target $hwnd $boxHwnd)
    }
    $clearBox = {
      if (-not (& $setFocusBox)) { return $false }
      $box.Clear(); [System.Windows.Forms.Application]::DoEvents()
      Pump 30
      return $true
    }
    $okFgFocus = [bool](& $setFocusBox)
    Check $okFgFocus 'WinForms foreground and textbox keyboard focus acquired'

    $active = $false
    for ($t = 0; $t -lt 3 -and -not $active -and -not $script:unsafeAbort; $t++) {
      if (-not (& $clearBox)) { break }
      if (-not (Type-SafeL 'ros' $hwnd $boxHwnd)) { break }
      Pump 80
      if (-not (Safe-Tap 0x31 $hwnd $boxHwnd 24)) { break }
      Pump 90
      $active = ($box.Text -ceq 'ROS 2')
      if (-not $active) { [void][HostAccept]::ActivateAutoInput(); Pump 120 }
    }
    Check $active "[$Neural] WinForms AutoInput identity probe ros->ROS 2"

    $nihaoOk = $false
    for ($t = 0; $t -lt 3 -and -not $nihaoOk -and -not $script:unsafeAbort; $t++) {
      if (-not (& $clearBox)) { break }
      if (-not (Type-SafeL 'nihao' $hwnd $boxHwnd)) { break }
      [void](Wait-Candidate $hostPid 600)
      Pump 40
      if (-not (Safe-Tap 0x20 $hwnd $boxHwnd 20)) { break }
      Pump 40
      $nihaoOk = ($box.Text -ceq '你好')
    }
    Check $nihaoOk "[$Neural] WinForms nihao space commits 你好 once"

    if (-not $script:unsafeAbort) {
      $zOk = $false
      for ($t = 0; $t -lt 2 -and -not $zOk -and -not $script:unsafeAbort; $t++) {
        if (-not (& $clearBox)) { break }
        if (-not (Type-SafeL 'zcbh' $hwnd $boxHwnd)) { break }
        [void](Wait-Candidate $hostPid 500)
        if (-not (Safe-Tap 0x31 $hwnd $boxHwnd 20)) { break }
        Pump 40
        $zOk = ($box.Text -ceq '长句保护短语')
      }
      Check $zOk "[$Neural] WinForms protected zcbh digit 1 commits custom phrase unchanged"

      $seedOk = $false
      $seedTxt = ''
      if (-not $script:unsafeAbort -and (& $clearBox)) {
        if (Type-SafeL 'mianji' $hwnd $boxHwnd) {
          [void](Wait-Candidate $hostPid 500)
          if (Safe-Tap 0x20 $hwnd $boxHwnd 20) {
            Pump 30
            $seedTxt = [string]$box.Text
            $seedOk = ($seedTxt.Length -ge 2 -and $seedTxt -match '^[\u4e00-\u9fff]+$')
          }
        }
      }
      Check $seedOk "[$Neural] WinForms context seed commits Chinese (len=$($seedTxt.Length))"

      $gNumOk = $false
      if ($seedOk -and -not $script:unsafeAbort -and (Ensure-Target $hwnd $boxHwnd)) {
        if (Type-SafeL 'gongshi' $hwnd $boxHwnd) {
          $candVis = Wait-Candidate $hostPid 600
          Pump 750
          $beforeLen = $box.Text.Length
          if (Safe-Tap 0x33 $hwnd $boxHwnd 25) {
            Pump 40
            $delta = if ($box.Text.Length -ge $beforeLen) { $box.Text.Substring($beforeLen) } else { '' }
            $gNumOk = ($candVis -and $delta -match '^[\u4e00-\u9fff]{2,12}$' -and -not $box.Text.Contains('gongshi'))
          }
        }
      }
      Check $gNumOk "[$Neural] WinForms gongshi digit 3 commits one Chinese candidate once"

      $gMouseOk = $false
      if (-not $script:unsafeAbort -and (& $clearBox)) {
        if (Type-SafeL 'gongshi' $hwnd $boxHwnd) {
          [void](Wait-Candidate $hostPid 500)
          Pump 750
          $candHwnd = [HostAccept]::VisibleCandidate($hostPid)
          $preMouse = $box.Text
          $mSent = $false
          if ($candHwnd -ne [IntPtr]::Zero) {
            $dDown = [HostAccept]::CandidateMouse($candHwnd, $true)
            $dUp = [HostAccept]::CandidateMouse($candHwnd, $false)
            $mSent = ($dDown -and $dUp)
          }
          Pump 50
          $mDelta = if ($box.Text.Length -ge $preMouse.Length) { $box.Text.Substring($preMouse.Length) } else { '' }
          $gMouseOk = ($candHwnd -ne [IntPtr]::Zero -and $mSent -and $mDelta -match '^[\u4e00-\u9fff]{1,16}$' -and -not $box.Text.Contains('gongshi'))
        }
      }
      Check $gMouseOk "[$Neural] WinForms gongshi mouse click commits cleanly once"

      $gEscOk = $false
      if (-not $script:unsafeAbort -and (& $clearBox)) {
        $preEsc = $box.Text
        if (Type-SafeL 'gongshi' $hwnd $boxHwnd) {
          [void](Wait-Candidate $hostPid 500)
          Pump 750
          if (Safe-Tap 0x1B $hwnd $boxHwnd 20) {
            Pump 40
            $gEscOk = ($box.Text -ceq $preEsc -and -not [HostAccept]::HasVisibleCandidate($hostPid))
          }
        }
      }
      Check $gEscOk "[$Neural] WinForms Esc cancels without residual commit"
    }

    $caseWatch.Stop()
    $ortLoaded = Test-OwnerOrtLoaded $ownerProc.Id
    Check ($Neural -eq 'on' -eq $ortLoaded) "[$Neural] staged owner onnxruntime.dll loaded state matches neural=$Neural (loaded=$ortLoaded)"
    Check ($caseWatch.ElapsedMilliseconds -le 10000) "WinForms-$Neural native case within 10 seconds"
    Write-Output ('NATIVE_CASE WinForms-{0} ms={1:F3}' -f $Neural, $caseWatch.Elapsed.TotalMilliseconds)
  } else {
    # Notepad: --multiInst + unique file so only our own process is ever focused/closed.
    $caseWatch = [Diagnostics.Stopwatch]::StartNew()
    [IO.File]::WriteAllText($tempFile, '', [Text.UTF8Encoding]::new($false))
    $leaf = Split-Path $tempFile -Leaf
    $notepadProc = Start-Process notepad.exe -ArgumentList ('"' + $tempFile + '" --multiInst') -PassThru
    $winPid = 0
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 50 -and $hwnd -eq [IntPtr]::Zero; $i++) {
      Start-Sleep -Milliseconds 60
      foreach ($entry in [HostAccept]::VisibleWindows()) {
        $parts = $entry -split '\|', 3
        if ($parts.Count -eq 3 -and [int]$parts[0] -eq $notepadProc.Id -and $parts[2].Contains($leaf, [StringComparison]::OrdinalIgnoreCase)) {
          $winPid = [int]$parts[0]; $hwnd = [IntPtr][long]$parts[1]; break
        }
      }
    }
    Check ($hwnd -ne [IntPtr]::Zero -and $winPid -eq $notepadProc.Id) 'Notepad --multiInst owned scratch window found'
    if ($hwnd -ne [IntPtr]::Zero) {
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
      $readClean = {
        $p = & $getTp
        $t = ''
        if ($null -ne $p -and $null -ne $p.DocumentRange) { $t = $p.DocumentRange.GetText(-1) }
        return (($t -replace "`r`n", "`n" -replace "`r", "`n").TrimEnd([char]10, [char]13))
      }
      $focusNp = {
        if (-not (Force-Fg $hwnd)) { return $false }
        try {
          $w = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
          $cond = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Document)
          $els = $w.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond)
          if ($els.Count -gt 0) { $els[0].SetFocus() }
        } catch {}
        Pump 40
        return (Ensure-Target $hwnd ([IntPtr]::Zero))
      }
      $clearNp = {
        try {
          $w = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
          $found = $false
          foreach ($kind in @([System.Windows.Automation.ControlType]::Document, [System.Windows.Automation.ControlType]::Edit)) {
            $cond = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ControlTypeProperty, $kind)
            foreach ($el in $w.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond)) {
              $vp = $null
              if ($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$vp)) {
                $vp.SetValue(''); $found = $true; break
              }
            }
            if ($found) { break }
          }
          if (-not $found) { return $false }
          Pump 30
          return ((& $readClean) -ceq '')
        } catch { return $false }
      }
      Pump 150
      $active = $false
      for ($t = 0; $t -lt 3 -and -not $active -and -not $script:unsafeAbort; $t++) {
        if (-not (& $clearNp)) { break }
        if (-not (Type-SafeL 'ros' $hwnd ([IntPtr]::Zero))) { break }
        Pump 80
        if (-not (Safe-Tap 0x31 $hwnd ([IntPtr]::Zero) 24)) { break }
        Pump 100
        $active = ((& $readClean) -ceq 'ROS 2')
        if (-not $active) { [void][HostAccept]::ActivateAutoInput(); Pump 120 }
      }
      Check $active "[$Neural] Notepad AutoInput identity probe ros->ROS 2"

      $nihaoOk = $false
      if ($active -and -not $script:unsafeAbort) {
        for ($t = 0; $t -lt 3 -and -not $nihaoOk -and -not $script:unsafeAbort; $t++) {
          if (-not (& $clearNp)) { break }
          if (-not (Type-SafeL 'nihao' $hwnd ([IntPtr]::Zero))) { break }
          [void](Wait-Candidate ([uint32]$winPid) 600)
          Pump 40
          if (-not (Safe-Tap 0x20 $hwnd ([IntPtr]::Zero) 20)) { break }
          Pump 40
          $nihaoOk = ((& $readClean) -ceq '你好')
        }
      }
      Check $nihaoOk "[$Neural] Notepad nihao space commits 你好 once"

      if ($active -and -not $script:unsafeAbort) {
        $zOk = $false
        for ($t = 0; $t -lt 2 -and -not $zOk -and -not $script:unsafeAbort; $t++) {
          if (-not (& $clearNp)) { break }
          if (-not (Type-SafeL 'zcbh' $hwnd ([IntPtr]::Zero))) { break }
          [void](Wait-Candidate ([uint32]$winPid) 500)
          if (-not (Safe-Tap 0x31 $hwnd ([IntPtr]::Zero) 20)) { break }
          Pump 40
          $zOk = ((& $readClean) -ceq '长句保护短语')
        }
        Check $zOk "[$Neural] Notepad protected zcbh digit 1 commits custom phrase unchanged"

        $gOk = $false
        $seedLen = 0
        if (-not $script:unsafeAbort -and (& $clearNp)) {
          if (Type-SafeL 'mianji' $hwnd ([IntPtr]::Zero)) {
            [void](Wait-Candidate ([uint32]$winPid) 500)
            if (Safe-Tap 0x20 $hwnd ([IntPtr]::Zero) 15) {
              Pump 30
              $seedLen = ((& $readClean).Length)
            }
          }
        }
        if ($seedLen -gt 0 -and -not $script:unsafeAbort) {
          if (Type-SafeL 'gongshi' $hwnd ([IntPtr]::Zero)) {
            $candVis = Wait-Candidate ([uint32]$winPid) 600
            Pump 750
            if (Safe-Tap 0x31 $hwnd ([IntPtr]::Zero) 20) {
              Pump 40
              $after1 = & $readClean
              $d1 = if ($after1.Length -ge $seedLen) { $after1.Substring($seedLen) } else { '' }
              $gOk = ($candVis -and $d1 -match '^[\u4e00-\u9fff]{2,12}$' -and -not $after1.Contains('gongshi'))
            }
          }
        }
        Check $gOk "[$Neural] Notepad context seed then gongshi digit 1 commits one Chinese candidate once"

        $escOk = $false
        if (-not $script:unsafeAbort -and (& $clearNp)) {
          $preEsc = & $readClean
          if (Type-SafeL 'gongshi' $hwnd ([IntPtr]::Zero)) {
            [void](Wait-Candidate ([uint32]$winPid) 500)
            Pump 750
            if (Safe-Tap 0x1B $hwnd ([IntPtr]::Zero) 15) {
              Pump 40
              $escOk = ((& $readClean) -ceq $preEsc -and -not [HostAccept]::HasVisibleCandidate([uint32]$winPid))
            }
          }
        }
        Check $escOk "[$Neural] Notepad Esc cancels without residual commit"
      }

      $caseWatch.Stop()
      $ortLoaded = Test-OwnerOrtLoaded $ownerProc.Id
      Check ($Neural -eq 'on' -eq $ortLoaded) "[$Neural] staged owner onnxruntime.dll loaded state matches neural=$Neural (loaded=$ortLoaded)"
      Check ($caseWatch.ElapsedMilliseconds -le 10000) "Notepad-$Neural native case within 10 seconds"
      Write-Output ('NATIVE_CASE Notepad-{0} ms={1:F3}' -f $Neural, $caseWatch.Elapsed.TotalMilliseconds)
    } else {
      $caseWatch.Stop()
      Check ($caseWatch.ElapsedMilliseconds -le 10000) "Notepad-$Neural native case within 10 seconds"
      Write-Output ('NATIVE_CASE Notepad-{0} ms={1:F3}' -f $Neural, $caseWatch.Elapsed.TotalMilliseconds)
    }
  }
} finally {
  if ($formRef) { try { $formRef.Close(); $formRef.Dispose() } catch {} }
  if ($notepadProc) {
    try {
      # Only close if process is still the exact owned PID we launched and title holds our unique leaf.
      $cur = Get-Process -Id $notepadProc.Id -ErrorAction SilentlyContinue
      if ($leaf -and $cur -and $cur.MainWindowTitle.Contains($leaf, [StringComparison]::OrdinalIgnoreCase)) {
        [void]$cur.CloseMainWindow()
        Start-Sleep -Milliseconds 120
      }
    } catch {}
    Stop-Process -Id $notepadProc.Id -Force -ErrorAction SilentlyContinue
  }
  Remove-Item -LiteralPath $tempFile -Force -ErrorAction SilentlyContinue
  if ($hkcuCreated -and (Test-Path -LiteralPath $clsidKey)) {
    Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
  }
  if ($ownerProc) { Stop-Process -Id $ownerProc.Id -Force -ErrorAction SilentlyContinue }
  Stop-OwnedProcesses $Root $prof
  Start-Sleep -Milliseconds 120
  $hkcuGone = -not (Test-Path -LiteralPath $clsidKey)
  $pfHashAfter = (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash
  Write-Output ('HOST_STATE {"hkcu_removed":' + ($hkcuGone ? 'true' : 'false') + ',"pf_hash_unchanged":' + ($pfHashAfter -eq [string]$st.pf_dll_sha256 ? 'true' : 'false') + ',"owner_stopped":true}')
}

$suiteWatch.Stop()
Write-Output ('NATIVE_TOTAL ms={0:F3}' -f $suiteWatch.Elapsed.TotalMilliseconds)
Write-Output ('SUMMARY {"host":"' + $Phase + '","neural":"' + $Neural + '","checks":' + $script:checks + ',"failures":' + $script:failures + ',"unsafe_abort":' + ($script:unsafeAbort ? 'true' : 'false') + '}')
if (Test-Path -LiteralPath $clsidKey) { exit 1 }
if ($suiteWatch.ElapsedMilliseconds -gt 10000) { exit 1 }
if ($script:failures -gt 0 -or $script:unsafeAbort) { exit 1 }
exit 0
