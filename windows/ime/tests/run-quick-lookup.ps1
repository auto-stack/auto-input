#Requires -Version 7.0
# PLAN-087 T-04 Windows AutoInput staged TSF quick lookup orchestrator.
# Stages prebuilt Debug TSF/engine into an isolated directory and overrides COM
# resolution per-user via HKCU (removed/restored on cleanup), never touches
# %ProgramFiles%\AutoIME or HKLM registration. Builds nothing in host phases.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'WinFormsA', 'WinFormsB', 'NotepadA', 'NotepadB', 'Cleanup')][string]$Phase,
  [string]$Root = 'D:\autostack\plan-artifacts\plan-087\input-host-state',
  [string]$BuildDir = 'D:\autostack\plan-artifacts\plan-087\input-build',
  [string]$RimeDir = '',
  [string]$LookupInstallRoot = 'D:\autostack\plan-artifacts\plan-087\tsf-install',
  [switch]$KeepLookupService
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $RimeDir) { $RimeDir = Join-Path $repo 'windows\installer\stage\rime' }
$Root = [IO.Path]::GetFullPath($Root)
if ($Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) { throw 'Root must be outside the repository checkout' }
$statePath = Join-Path $Root 'state.json'
$clsidKey = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
$hkLookupKey = 'HKCU:\Software\AutoOS\QuickLookup'

function Set-EnvForProfile([string]$profileDir, [string]$stageDir) {
  $env:AUTOIME_RIME_USER_DATA_DIR = $profileDir
  $env:AUTOIME_RESOURCES_DIR = Join-Path $stageDir 'resources'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $profileDir 'settings.ini'
  $env:AUTOIME_ENGINE_EXE = Join-Path $stageDir 'autoime_engine.exe'
  $env:AUTOIME_RIME_DLL = Join-Path $stageDir 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stageDir 'data'
}

function Backup-HkLookup([string]$path) {
  $bak = [ordered]@{}
  if (Test-Path -LiteralPath $hkLookupKey) {
    foreach ($n in @('BrokerPath', 'InstallJson')) {
      try { $v = (Get-ItemProperty -LiteralPath $hkLookupKey -Name $n -ErrorAction Stop).$n; $bak[$n] = [string]$v } catch {}
    }
  }
  $bak | ConvertTo-Json | Set-Content -LiteralPath $path -Encoding utf8
}

function Restore-HkLookup([string]$path) {
  if (-not (Test-Path -LiteralPath $path)) { return }
  $bak = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
  if (Test-Path -LiteralPath $hkLookupKey) {
    Remove-ItemProperty -LiteralPath $hkLookupKey -Name BrokerPath -ErrorAction SilentlyContinue
    Remove-ItemProperty -LiteralPath $hkLookupKey -Name InstallJson -ErrorAction SilentlyContinue
    foreach ($n in @('BrokerPath', 'InstallJson')) {
      $prop = $bak.PSObject.Properties[$n]
      if ($null -ne $prop) { Set-ItemProperty -LiteralPath $hkLookupKey -Name $n -Value ([string]$prop.Value) }
    }
  }
  Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
}

if ($Phase -eq 'Prepare') {
  Get-CimInstance Win32_Process | Where-Object {
    ($_.ExecutablePath -and $_.ExecutablePath.StartsWith($Root, [StringComparison]::OrdinalIgnoreCase)) -or
    ($_.Name -eq 'Notepad.exe' -and $_.CommandLine -like '*ql-notepad-*')
  } | ForEach-Object {
    Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue
  }
  Start-Sleep -Milliseconds 300
  if (Test-Path -LiteralPath $Root) { Remove-Item -LiteralPath $Root -Recurse -Force }
  New-Item -ItemType Directory -Force $Root | Out-Null
  $prepWatch = [Diagnostics.Stopwatch]::StartNew()
  foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
    $src = Join-Path $BuildDir $f
    if (-not (Test-Path -LiteralPath $src)) { throw "Prebuilt binary missing (build in explicit build stage first): $src" }
  }
  $installJson = Join-Path $LookupInstallRoot 'install.json'
  $brokerExe = Join-Path $LookupInstallRoot 'bin\ql-broker.exe'
  if (-not (Test-Path -LiteralPath $installJson) -or -not (Test-Path -LiteralPath $brokerExe)) {
    throw "LookupInstallRoot missing install.json or bin\ql-broker.exe (run lookup_install.py first): $LookupInstallRoot"
  }
  $installDoc = Get-Content -LiteralPath $installJson -Raw | ConvertFrom-Json
  $serviceExe = [string]$installDoc.service_exe
  if (-not (Test-Path -LiteralPath $serviceExe)) { throw "Installed lookup service exe missing: $serviceExe" }

  foreach ($binName in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
    if (-not (Test-Path -LiteralPath (Join-Path $BuildDir $binName))) { throw "Prebuilt binary missing: $binName" }
  }
  $dllBt = (Get-Item -LiteralPath (Join-Path $BuildDir 'autoime_ime.dll')).LastWriteTimeUtc
  foreach ($srcRel in @('windows/ime/textservice.cpp', 'windows/ime/ime.h', 'windows/engine/lookup_bridge.cpp', 'windows/engine/lookup_bridge.h', 'windows/ime/CMakeLists.txt')) {
    $stPath = Join-Path $repo $srcRel
    if ((Test-Path -LiteralPath $stPath) -and (Get-Item -LiteralPath $stPath).LastWriteTimeUtc -gt $dllBt) {
      throw "STALE_PREBUILD: autoime_ime.dll older than $srcRel (run explicit build stage before Prepare)"
    }
  }

  $stage = Join-Path $Root 'stage'
  New-Item -ItemType Directory -Force $stage | Out-Null
  foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
    Copy-Item -LiteralPath (Join-Path $BuildDir $f) -Destination (Join-Path $stage $f)
  }
  Copy-Item -LiteralPath (Join-Path $RimeDir 'rime.dll') -Destination (Join-Path $stage 'rime.dll')
  Copy-Item -LiteralPath (Join-Path $RimeDir 'data') -Destination (Join-Path $stage 'data') -Recurse
  Copy-Item -LiteralPath (Join-Path $repo 'shared\resources') -Destination (Join-Path $stage 'resources') -Recurse

  $profileDir = Join-Path $env:TEMP ('autoime-host-user-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Force $profileDir | Out-Null
  $swDeploy = [Diagnostics.Stopwatch]::StartNew()
  $ini = Join-Path $profileDir 'settings.ini'
  $iniText = @"
version=1
traditional=0
full_width=0
ascii_punct=0
programmer_mode=0
generation=0
english_candidates=0
ai_remote_enabled=0
"@
  [IO.File]::WriteAllText($ini, $iniText, [Text.UTF8Encoding]::new($false))
  Set-EnvForProfile $profileDir $stage
  & (Join-Path $stage 'autoime_deploy.exe') *> (Join-Path $Root 'deploy.log')
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath (Join-Path $profileDir 'build\autoime_pinyin.schema.yaml'))) {
    throw "Isolated profile deploy failed; see $Root\deploy.log"
  }

  $swDeploy.Stop()
  $swOwner = [Diagnostics.Stopwatch]::StartNew()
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
  $swOwner.Stop()
  if (-not $ownerReady) { throw 'Isolated Rime owner failed to serve prepared profile' }
  $swAddType = [Diagnostics.Stopwatch]::StartNew()

  $helperDll = Join-Path $Root 'HostAccept.dll'
  $hostScriptPath = Join-Path $PSScriptRoot 'host-acceptance.ps1'
  $rawHostScript = [IO.File]::ReadAllText($hostScriptPath)
  $tok = 'Add-Type @"'
  $sIdx = $rawHostScript.IndexOf($tok, [StringComparison]::Ordinal)
  if ($sIdx -lt 0) { throw 'Cannot find Add-Type block' }
  $cStart = $rawHostScript.IndexOf([char]10, $sIdx) + 1
  $cEnd = $rawHostScript.IndexOf('"@', $cStart, [StringComparison]::Ordinal)
  if ($cEnd -le $cStart) { throw 'Cannot find end of HostAccept C# block' }
  $typeCode = $rawHostScript.Substring($cStart, $cEnd - $cStart)
  Add-Type -TypeDefinition $typeCode -OutputAssembly $helperDll
  if (-not (Test-Path -LiteralPath $helperDll)) { throw 'HostAccept helper prebuild failed' }
  $helperHash = (Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash
  $swAddType.Stop()
  $swCsc = [Diagnostics.Stopwatch]::StartNew()

  # Explicit pre-test compilation of static C# STA probe exe (never in host case).
  $probeExe = Join-Path $Root 'QuickLookupHostProbe.exe'
  $csc = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
  $fwDir = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319'
  $probeSrc = Join-Path $PSScriptRoot 'QuickLookupHostProbe.cs'
  $cscArgs = @(
    '/nologo', '/target:exe', ('/out:' + $probeExe),
    ('/r:' + (Join-Path $fwDir 'System.Web.Extensions.dll')),
    ('/r:' + (Join-Path $fwDir 'WPF\UIAutomationClient.dll')),
    ('/r:' + (Join-Path $fwDir 'WPF\UIAutomationTypes.dll')),
    $probeSrc
  )
  $cscOut = & $csc @cscArgs 2>&1
  $swCsc.Stop()
  $probeHash = (Get-FileHash -LiteralPath $probeExe -Algorithm SHA256).Hash
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $probeExe)) {
    throw ('QuickLookupHostProbe csc build failed: ' + ($cscOut -join "`n"))
  }

  Backup-HkLookup (Join-Path $Root 'hkcu-lookup-backup.json')

  # Non-timed TSF/Rime session warm on the isolated profile (explicit PREPARE stage).
  if (Test-Path -LiteralPath $clsidKey) { throw 'HKCU CLSID key unexpectedly present before Prepare warm' }
  $inproc = Join-Path $clsidKey 'InprocServer32'
  New-Item -Path $inproc -Force | Out-Null
  Set-Item -LiteralPath $inproc -Value (Join-Path $stage 'autoime_ime.dll')
  New-ItemProperty -LiteralPath $inproc -Name 'ThreadingModel' -Value 'Apartment' -PropertyType String -Force | Out-Null
  try {
    $swTsfWarm = [Diagnostics.Stopwatch]::StartNew()
    $warmJson = Join-Path $Root 'warm-result.json'
    $wres = $null
    for ($wa = 0; $wa -lt 2; $wa++) {
      if (Test-Path -LiteralPath $warmJson) { Remove-Item -LiteralPath $warmJson -Force -ErrorAction SilentlyContinue }
      $warmP = Start-Process -FilePath $probeExe -ArgumentList @('warm', $brokerExe, $installJson, $stage, $warmJson) `
        -WorkingDirectory $Root -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $Root 'warm.out.log') -RedirectStandardError (Join-Path $Root 'warm.err.log')
      $warmP.WaitForExit(32000) | Out-Null
      if (-not $warmP.HasExited) { & taskkill.exe /PID $warmP.Id /T /F 2>&1 | Out-Null }
      if (Test-Path -LiteralPath $warmJson) {
        try { $wres = Get-Content -LiteralPath $warmJson -Raw | ConvertFrom-Json } catch { $wres = $null }
      }
      if ($null -ne $wres -and $null -ne $wres.PSObject.Properties['ok'] -and $wres.ok -eq $true) { break }
      Start-Sleep -Milliseconds 300
    }
    if ($null -eq $wres -or $wres.ok -ne $true) { throw "TSF warm session failed to reach rime session ready after retries: $(Get-Content (Join-Path $Root 'warm.out.log') -Raw)" }
    Write-Host ("PREPARE_TSFWARM warm_ms=" + $wres.warm_ms)
  } finally {
    $swTsfWarm.Stop()
    Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
  }
  $swPanelWarm = [Diagnostics.Stopwatch]::StartNew()

  # Warm lookup service and shared panel once so host phases measure hot TSF queries
  # and cross-process open/reopen on warm service.
  & $brokerExe ensure --install $installJson 2>$null | Out-Null
  if ($LASTEXITCODE -ne 0) { throw 'ql-broker ensure failed during Prepare' }
  $warmIn = Join-Path $Root 'warm-input.txt'
  [IO.File]::WriteAllText($warmIn, 'water', [Text.UTF8Encoding]::new($false))
  $openJson = & $brokerExe open --caller auto-input --in $warmIn --install $installJson 2>$null | Out-String
  if (Test-Path -LiteralPath $warmIn) { Write-Host 'NOTE warm input file still exists (broker cleanup check)' }
  $panelReady = $false
  $qlDeadline = [Environment]::TickCount64 + 25000
  while ([Environment]::TickCount64 -lt $qlDeadline -and -not $panelReady) {
    $ps = & $brokerExe panel-state --install $installJson 2>$null | Out-String | ConvertFrom-Json
    if ($ps -and $ps.running -eq $true -and $ps.lookup_state -eq 'ok' -and $ps.shown_query -eq 'water' -and [long]$ps.item_count -gt 0 -and [string]$ps.hwnd -ne '0') { $panelReady = $true }
    Start-Sleep -Milliseconds 100
  }
  $swPanelWarm.Stop()
  if (-not $panelReady) { throw "Shared lookup panel failed to warm in Prepare: $openJson" }
  $svcPid = $ps.last_service_pid

  $state = [ordered]@{
    root = $Root; probe_exe = $probeExe; helper_dll = $helperDll; helper_sha256 = $helperHash
    stage = $stage; profile = $profileDir; owner_pid = $ownerProc.Id
    broker_exe = $brokerExe; install_json = $installJson; service_exe = $serviceExe
    service_port = [int]$installDoc.port; warmed_service_pid = [long]$svcPid
    probe_sha256 = $probeHash
    prep_breakdown_ms = [ordered]@{
      deploy_ms = [math]::Round($swDeploy.Elapsed.TotalMilliseconds, 1)
      owner_ready_ms = [math]::Round($swOwner.Elapsed.TotalMilliseconds, 1)
      addtype_dll_ms = [math]::Round($swAddType.Elapsed.TotalMilliseconds, 1)
      csc_probe_ms = [math]::Round($swCsc.Elapsed.TotalMilliseconds, 1)
      tsf_warm_ms = [math]::Round($swTsfWarm.Elapsed.TotalMilliseconds, 1)
      panel_warm_ms = [math]::Round($swPanelWarm.Elapsed.TotalMilliseconds, 1)
    }
  }
  $state | ConvertTo-Json | Set-Content -LiteralPath $statePath -Encoding utf8
  $prepWatch.Stop()
  Write-Host ('PREPARE_SUMMARY ' + ([ordered]@{ ok = $true; wall_ms = [math]::Round($prepWatch.Elapsed.TotalMilliseconds, 1); service_pid = $svcPid; panel_hwnd = [string]$ps.hwnd; breakdown_ms = $state.prep_breakdown_ms } | ConvertTo-Json -Compress))
  exit 0
}

if ($Phase -in @('WinFormsA', 'WinFormsB', 'NotepadA', 'NotepadB')) {
  $hostKind = $Phase.Substring(0, $Phase.Length - 1)
  $qlCase = $Phase.Substring($Phase.Length - 1, 1)
  $st = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
  if ($st.PSObject.Properties['probe_sha256']) {
    $curProbeHash = (Get-FileHash -LiteralPath $st.probe_exe -Algorithm SHA256).Hash
    if ($curProbeHash -ne $st.probe_sha256) { throw "Prebuilt probe hash changed between PREPARE and $Phase (rebuild in PREPARE stage)" }
  }
  Set-EnvForProfile $st.profile $st.stage
  if (-not (Get-Process -Id $st.owner_pid -ErrorAction SilentlyContinue)) { throw 'Prepared Rime owner not running' }
  if (Test-Path -LiteralPath $clsidKey) { throw 'Pre-existing HKCU CLSID override found before host phase' }

  if ($hostKind -eq 'Notepad') {
    Remove-Item Env:QL_BROKER_EXE -ErrorAction SilentlyContinue
    Remove-Item Env:QL_LOOKUP_INSTALL -ErrorAction SilentlyContinue
    if (-not (Test-Path -LiteralPath $hkLookupKey)) { New-Item -Path $hkLookupKey -Force | Out-Null }
    Set-ItemProperty -LiteralPath $hkLookupKey -Name BrokerPath -Value ([string]$st.broker_exe)
    Set-ItemProperty -LiteralPath $hkLookupKey -Name InstallJson -Value ([string]$st.install_json)
    Write-Host 'Notepad phase uses HKCU discovery for broker/install (no QL_* env override)'
  } else {
    $env:QL_BROKER_EXE = [string]$st.broker_exe
    $env:QL_LOOKUP_INSTALL = [string]$st.install_json
  }

  $hostScript = Join-Path $PSScriptRoot 'host-acceptance.ps1'
  $hostArgs = @(
    '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $hostScript,
    '-QuickLookup', '-QuickLookupCase', $qlCase, '-NativeHost', $hostKind, '-NativeProfile', $st.profile,
    '-BuildDll', (Join-Path $st.stage 'autoime_ime.dll'),
    '-StagedInstallDir', $st.stage,
    '-LookupInstallJson', $st.install_json, '-LookupBroker', $st.broker_exe,
    '-LookupProbeExe', $st.probe_exe,
    '-PrebuiltHostHelperDll', $st.helper_dll
  )
  $logFile = Join-Path $Root ("host-" + $Phase + '.log')
  $sw = [Diagnostics.Stopwatch]::StartNew()
  try {
    & pwsh.exe @hostArgs *> $logFile
    $code = $LASTEXITCODE
  } finally {
    Remove-Item Env:QL_BROKER_EXE -ErrorAction SilentlyContinue
    Remove-Item Env:QL_LOOKUP_INSTALL -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $clsidKey) {
      $v = (Get-ItemProperty -LiteralPath (Join-Path $clsidKey 'InprocServer32') -ErrorAction SilentlyContinue).'(default)'
      if ($v -eq (Join-Path $st.stage 'autoime_ime.dll')) { Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue }
    }
    if ($hostKind -eq 'Notepad') { Restore-HkLookup (Join-Path $Root 'hkcu-lookup-backup.json') }
  }
  $sw.Stop()
  Get-Content $logFile -ErrorAction SilentlyContinue
  if (Test-Path -LiteralPath $clsidKey) { $code = 1; Write-Host 'FAIL HKCU CLSID override still present' }
  Write-Host ("HOST_PHASE {0} exit={1} wall_ms={2:F1}" -f $Phase, $code, $sw.Elapsed.TotalMilliseconds)
  exit $code
}

# Cleanup phase: stop only processes verified to belong to this state/install.
if (Test-Path -LiteralPath $statePath) {
  $st = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
  & $st.broker_exe panel-close --install $st.install_json 2>$null | Out-Null
  Start-Sleep -Milliseconds 400
  if (Test-Path -LiteralPath $clsidKey) {
    $v = (Get-ItemProperty -LiteralPath (Join-Path $clsidKey 'InprocServer32') -ErrorAction SilentlyContinue).'(default)'
    $stagedDll = Join-Path $st.stage 'autoime_ime.dll'
    if ($v -and $v -eq $stagedDll) { Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue }
  }
  Restore-HkLookup (Join-Path $Root 'hkcu-lookup-backup.json')
  Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'Notepad.exe' -and $_.CommandLine -like '*autoime-ql-scratch-*' } | ForEach-Object {
    Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue
  }
  $owner = Get-CimInstance Win32_Process -Filter "ProcessId = $($st.owner_pid)" -ErrorAction SilentlyContinue
  if ($owner -and $owner.CommandLine -like "*$($st.profile)*") {
    Stop-Process -Id $st.owner_pid -Force -ErrorAction SilentlyContinue
  }
  if (-not $KeepLookupService) {
    $lp = Get-NetTCPConnection -LocalPort $st.service_port -State Listen -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty OwningProcess
    if ($lp) {
      $proc = Get-CimInstance Win32_Process -Filter "ProcessId = $lp" -ErrorAction SilentlyContinue
      if ($proc -and ($proc.ExecutablePath -eq $st.service_exe)) {
        Stop-Process -Id $lp -Force -ErrorAction SilentlyContinue
      }
    }
  }
  if ($st.profile -and (Test-Path -LiteralPath $st.profile) -and ([IO.Path]::GetFileName($st.profile) -like 'autoime-host-user-*')) {
    Remove-Item -LiteralPath $st.profile -Recurse -Force -ErrorAction SilentlyContinue
  }
  Write-Host 'CLEANUP done'
} else {
  Write-Host 'CLEANUP already clean'
}
exit 0
