#Requires -Version 7.0
# PLAN-026 F4 assistant staged dual-host orchestrator.
# Preparation (`Prepare`) builds nothing: it requires prebuilt Debug binaries,
# compiles one isolated profile via autoime_deploy, stages runtime files, and
# starts owned Python controlled providers and a real aaid process. Each host
# phase (`WinForms` / `Notepad`) invokes host-acceptance.ps1 -AiAssistant against
# that running owner/aaid and enforces NATIVE_CASE and NATIVE_TOTAL <=10s gates
# (HOST_PHASE outer wrapper wall including child PowerShell startup is also reported). `Cleanup` stops
# only processes and HKCU keys proven to belong to this state directory.
# Recovery after a hard-killed host phase: re-run with `-Phase Cleanup` and the same `-Root`
# (if omitted above, default Root is D:\autostack\plan-artifacts\plan-026\host-state).
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'WinForms', 'Notepad', 'Cleanup')][string]$Phase,
  [string]$Root = 'D:\autostack\plan-artifacts\plan-026\host-state',
  [string]$BuildDir = 'D:\autostack\plan-artifacts\plan-026\build-debug',
  [string]$AaidExe = 'D:\autostack\auto-ai\target\debug\aaid.exe',
  [string]$RimeDir = '',
  [string]$PythonExe = 'python'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $RimeDir) { $RimeDir = Join-Path $repo 'windows\installer\stage\rime' }
$Root = [IO.Path]::GetFullPath($Root)
if ($Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Root must be outside the repository checkout'
}
$statePath = Join-Path $Root 'state.json'
$clsidKey = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'

function Get-FreePort {
  $l = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
  $l.Start()
  try { return $l.LocalEndpoint.Port } finally { $l.Stop() }
}
function Wait-HttpOk([string]$url, [int]$timeoutMs) {
  $deadline = [Environment]::TickCount64 + $timeoutMs
  while ([Environment]::TickCount64 -lt $deadline) {
    try {
      $r = Invoke-WebRequest -Uri $url -TimeoutSec 1 -UseBasicParsing
      if ($r.StatusCode -eq 200) { return $true }
    } catch { }
    Start-Sleep -Milliseconds 40
  }
  return $false
}
function Set-EnvForProfile([string]$profileDir, [string]$stageDir, [string]$daemonUrl) {
  $env:AUTOIME_RIME_USER_DATA_DIR = $profileDir
  $env:AUTOIME_RESOURCES_DIR = Join-Path $stageDir 'resources'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $profileDir 'settings.ini'
  $env:AUTOIME_ENGINE_EXE = Join-Path $stageDir 'autoime_engine.exe'
  $env:AUTOIME_RIME_DLL = Join-Path $stageDir 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stageDir 'data'
  $env:AAID_URL = $daemonUrl
  $env:AUTOIME_AAID_CONFIG = Join-Path $Root 'ai-daemon.at'
}
function Set-AiRemoteFlag([string]$profileDir, [bool]$enabled) {
  $ini = Join-Path $profileDir 'settings.ini'
  $txt = [IO.File]::ReadAllText($ini)
  $val = if ($enabled) { 'ai_remote_enabled=1' } else { 'ai_remote_enabled=0' }
  if ($txt -match '(?m)^ai_remote_enabled=') {
    $txt = $txt -replace '(?m)^ai_remote_enabled=.*$', $val
  } else {
    $txt = $txt.TrimEnd("`r", "`n") + "`n" + $val + "`n"
  }
  [IO.File]::WriteAllText($ini, $txt, [Text.UTF8Encoding]::new($false))
}

function Invoke-OwnedRootCleanup {
  param([string]$CleanupRoot, [string]$CleanupProfile)
  $procNames = @('autoime_engine.exe', 'python.exe', 'aaid.exe')
  $targets = @(Get-CimInstance Win32_Process | Where-Object {
    ($procNames -contains $_.Name) -and $_.CommandLine -and
    ($_.CommandLine.Contains($CleanupRoot) -or
     ($CleanupProfile -and $_.CommandLine.Contains('--user-data-dir') -and $_.CommandLine.Contains($CleanupProfile)))
  })
  foreach ($t in $targets) {
    if ($t.ProcessId -ne $PID) { Stop-Process -Id $t.ProcessId -Force -ErrorAction SilentlyContinue }
  }
  $clsidK = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
  if (Test-Path -LiteralPath $clsidK) {
    $v = (Get-ItemProperty -LiteralPath (Join-Path $clsidK 'InprocServer32') -ErrorAction SilentlyContinue).'(default)'
    if ($v -and $CleanupRoot -and [string]$v -eq (Join-Path $CleanupRoot 'stage\autoime_ime.dll')) {
      Remove-Item -LiteralPath $clsidK -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
  if ($CleanupProfile -and (Test-Path -LiteralPath $CleanupProfile)) {
    Remove-Item -LiteralPath $CleanupProfile -Recurse -Force -ErrorAction SilentlyContinue
  }
}

if ($Phase -eq 'Prepare') {
  $profileDir = ''
  try {
  $prepWatch = [Diagnostics.Stopwatch]::StartNew()
  if (Test-Path -LiteralPath $clsidKey) { throw "Pre-existing HKCU CLSID key found: $clsidKey" }
  foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
    if (-not (Test-Path -LiteralPath (Join-Path $BuildDir $f))) {
      throw "Prebuilt Debug binary missing (run explicit build first): $BuildDir\$f"
    }
  }
  if (-not (Test-Path -LiteralPath $AaidExe)) { throw "aaid.exe missing: $AaidExe" }
  if (-not (Test-Path -LiteralPath (Join-Path $RimeDir 'rime.dll'))) { throw "rime.dll missing in $RimeDir" }
  if (Test-Path -LiteralPath $Root) { Remove-Item -LiteralPath $Root -Recurse -Force }
  New-Item -ItemType Directory -Force $Root | Out-Null

  $stage = Join-Path $Root 'stage'
  New-Item -ItemType Directory -Force $stage | Out-Null
  foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
    Copy-Item -LiteralPath (Join-Path $BuildDir $f) -Destination (Join-Path $stage $f)
  }
  Copy-Item -LiteralPath (Join-Path $RimeDir 'rime.dll') -Destination (Join-Path $stage 'rime.dll')
  Copy-Item -LiteralPath (Join-Path $RimeDir 'data') -Destination (Join-Path $stage 'data') -Recurse
  Copy-Item -LiteralPath (Join-Path $repo 'shared\resources') -Destination (Join-Path $stage 'resources') -Recurse

  $localPort = Get-FreePort
  $remotePort = Get-FreePort
  $aaidPort = Get-FreePort
  $readyL = Join-Path $Root 'ready-local.json'
  $readyR = Join-Path $Root 'ready-remote.json'
  $pyScript = Join-Path $PSScriptRoot 'ai_controlled_provider.py'
  $pyL = Start-Process -FilePath $PythonExe -ArgumentList @($pyScript, '--port', "$localPort", '--ready-file', $readyL) -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $Root 'py-local.out') -RedirectStandardError (Join-Path $Root 'py-local.err')
  $pyR = Start-Process -FilePath $PythonExe -ArgumentList @($pyScript, '--port', "$remotePort", '--ready-file', $readyR) -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $Root 'py-remote.out') -RedirectStandardError (Join-Path $Root 'py-remote.err')
  if (-not (Wait-HttpOk "http://127.0.0.1:$localPort/__stats" 5000) -or
      -not (Wait-HttpOk "http://127.0.0.1:$remotePort/__stats" 5000)) {
    throw 'Controlled Python providers failed to become ready'
  }

  $listen = "127.0.0.1:$aaidPort"
  $daemonUrl = "http://$listen"
  $at = @"
daemon {
    listen_addr : "$listen"
    default_provider : "rem"
    default_model : "m-remote"
    tier_routing {
        min : [{ model : "m-remote", provider : "rem" }]
    }
    loc {
        kind : "openai"
        base_url : "http://127.0.0.1:$localPort/v1"
        auth_required : false
        models : [{ id : "m-local", tier : "min" }]
    }
    rem {
        kind : "openai"
        base_url : "http://127.0.0.1:$remotePort/v1"
        api_key : "controlled-remote-key"
        models : [{ id : "m-remote", tier : "min" }]
    }
}
"@
  $cfgPath = Join-Path $Root 'ai-daemon.at'
  [IO.File]::WriteAllText($cfgPath, $at, [Text.UTF8Encoding]::new($false))
  $aaidLog = Join-Path $Root 'aaid.log'
  $aaidProc = Start-Process -FilePath $AaidExe -ArgumentList @('--config', $cfgPath, '--listen', $listen) -PassThru -WindowStyle Hidden -RedirectStandardOutput $aaidLog -RedirectStandardError (Join-Path $Root 'aaid.err.log')
  $aaidReady = Wait-HttpOk "$daemonUrl/v1/status" 5000
  if (-not $aaidReady) { throw 'Real aaid failed to become ready during Prepare' }

  $profileDir = Join-Path $env:TEMP ('autoime-host-user-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Force $profileDir | Out-Null
  $ini = Join-Path $profileDir 'settings.ini'
  $iniText = @"
version=1
traditional=0
full_width=0
ascii_punct=0
programmer_mode=1
generation=0
english_candidates=0
ai_remote_enabled=0
ai_local_provider=loc
ai_local_model=m-local
ai_remote_provider=rem
ai_remote_model=m-remote
ai_daemon_url=$daemonUrl
"@
  [IO.File]::WriteAllText($ini, $iniText, [Text.UTF8Encoding]::new($false))
  Set-EnvForProfile $profileDir $stage $daemonUrl
  $deploySw = [Diagnostics.Stopwatch]::StartNew()
  & (Join-Path $stage 'autoime_deploy.exe') *> (Join-Path $Root 'deploy.log')
  $deployCode = $LASTEXITCODE
  $deploySw.Stop()
  if ($deployCode -ne 0 -or -not (Test-Path -LiteralPath (Join-Path $profileDir 'build\autoime_pinyin.schema.yaml'))) {
    throw "Isolated profile deploy failed (code=$deployCode); see $Root\deploy.log"
  }

  $ownerProc = Start-Process -FilePath (Join-Path $stage 'autoime_engine.exe') `
    -ArgumentList @('--serve', '--user-data-dir', $profileDir, '--resources-dir', (Join-Path $stage 'resources'), '--idle-exit-ms', '600000') `
    -WorkingDirectory $stage -PassThru -WindowStyle Hidden `
    -RedirectStandardOutput (Join-Path $Root 'owner.out.log') -RedirectStandardError (Join-Path $Root 'owner.err.log')
  $ownerReady = $false
  $deadline = [Environment]::TickCount64 + 10000
  while ([Environment]::TickCount64 -lt $deadline -and -not $ownerReady) {
    $out = & (Join-Path $stage 'autoime_engine.exe') --settings-get 2>$null | ConvertFrom-Json -ErrorAction SilentlyContinue
    if ($out -and $out.ok -and $out.via -eq 'owner') { $ownerReady = $true; break }
    Start-Sleep -Milliseconds 100
  }
  if (-not $ownerReady) { throw 'Isolated owner failed to serve prepared profile via owner pipe' }

  # Explicit pre-test compilation of the static HostAccept C# helper once per state
  # directory; host phases load the prebuilt DLL and never compile C# in-test.
  $helperDll = Join-Path $Root 'HostAccept.dll'
  $hostScriptPath = Join-Path $PSScriptRoot 'host-acceptance.ps1'
  $rawHostScript = [IO.File]::ReadAllText($hostScriptPath)
  $mHelper = [regex]::Match($rawHostScript, '(?s)Add-Type @"\r?\n(.*?)\r?\n"@')
  if (-not $mHelper.Success) { throw 'Cannot extract HostAccept C# helper from host-acceptance.ps1' }
  Add-Type -TypeDefinition $mHelper.Groups[1].Value -OutputAssembly $helperDll
  if (-not (Test-Path -LiteralPath $helperDll)) { throw 'HostAccept helper DLL prebuild failed' }
  $helperHash = (Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash

  $state = [ordered]@{
    root = $Root
    helper_dll = $helperDll
    helper_sha256 = $helperHash
    stage = $stage
    profile = $profileDir
    daemon_url = $daemonUrl
    local_stats = "http://127.0.0.1:$localPort"
    remote_stats = "http://127.0.0.1:$remotePort"
    local_port = $localPort
    remote_port = $remotePort
    aaid_port = $aaidPort
    py_local_pid = $pyL.Id
    py_remote_pid = $pyR.Id
    aaid_pid = $aaidProc.Id
    owner_pid = $ownerProc.Id
  }
  $state | ConvertTo-Json | Set-Content -LiteralPath $statePath -Encoding utf8
  $prepWatch.Stop()
  Write-Host ('PREPARE_SUMMARY ' + ([ordered]@{
    ok = $true; total_ms = [math]::Round($prepWatch.Elapsed.TotalMilliseconds, 1)
    deploy_ms = [math]::Round($deploySw.Elapsed.TotalMilliseconds, 1)
    profile = $profileDir; root = $Root
  } | ConvertTo-Json -Compress))
  exit 0
  } catch {
    Invoke-OwnedRootCleanup -CleanupRoot $Root -CleanupProfile $profileDir
    Write-Host 'PREPARE failed; rolled back owned processes and staged override'
    throw
  }
}

if (-not (Test-Path -LiteralPath $statePath)) {
  if ($Phase -eq 'Cleanup') {
    Write-Host 'CLEANUP already clean (no state.json)'
    exit 0
  }
  throw "state.json missing: $statePath (run Prepare first)"
}
$st = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json

if ($Phase -in @('WinForms', 'Notepad')) {
  Set-EnvForProfile $st.profile $st.stage $st.daemon_url
  Set-AiRemoteFlag $st.profile $false
  foreach ($pidToCheck in @($st.py_local_pid, $st.py_remote_pid, $st.aaid_pid, $st.owner_pid)) {
    if (-not (Get-Process -Id $pidToCheck -ErrorAction SilentlyContinue)) {
      throw "Prepared background process pid=$pidToCheck is no longer running (run Prepare again)"
    }
  }
  if (-not (Test-Path -LiteralPath $clsidKey)) { Write-Host 'HKCU CLSID pre-check clean' } else { throw 'HKCU CLSID key already exists before host phase' }

  $hostScript = Join-Path $PSScriptRoot 'host-acceptance.ps1'
  $helperDll = [string]$st.helper_dll
  if (-not (Test-Path -LiteralPath $helperDll) -or
      (Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash -ne $st.helper_sha256) {
    throw "Prebuilt HostAccept helper missing or hash mismatch (re-run Prepare): $helperDll"
  }
  $hostArgs = @(
    '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $hostScript,
    '-AiAssistant', '-NativeHost', $Phase, '-NativeProfile', $st.profile,
    '-BuildDll', (Join-Path $st.stage 'autoime_ime.dll'),
    '-StagedInstallDir', $st.stage,
    '-LocalProviderStats', $st.local_stats,
    '-RemoteProviderStats', $st.remote_stats,
    '-PrebuiltHostHelperDll', $helperDll
  )
  $logFile = Join-Path $Root ("host-" + $Phase + '.log')
  $sw = [Diagnostics.Stopwatch]::StartNew()
  & pwsh.exe @hostArgs *> $logFile
  $code = $LASTEXITCODE
  if (Test-Path -LiteralPath $clsidKey) {
    $code = 1
    Write-Host 'FAIL HKCU CLSID override still present after host phase'
  }
  $sw.Stop()
  Get-Content $logFile -ErrorAction SilentlyContinue
  # NATIVE_CASE and NATIVE_TOTAL are enforced <=10s inside host-acceptance.ps1 (NATIVE_TOTAL
  # covers test entry, Add-Type/setup, assertions and finally HKCU cleanup). HOST_PHASE wall
  # is additionally reported for transparency and includes child pwsh cold start before line 67.
  Write-Host ("HOST_PHASE {0} exit={1} wall_ms={2:F1}" -f $Phase, $code, $sw.Elapsed.TotalMilliseconds)
  if ($code -ne 0) { exit $code }
  exit 0
}

# Cleanup phase: stop only test binaries referencing our Root/profile, never caller shells.
Invoke-OwnedRootCleanup -CleanupRoot $Root -CleanupProfile $st.profile
Start-Sleep -Milliseconds 300
Write-Host ('CLEANUP done remaining_profile=' + (Test-Path -LiteralPath $st.profile) + ' remaining_hkcu_override=' + (Test-Path -LiteralPath $clsidKey))
exit 0
