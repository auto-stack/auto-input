#Requires -Version 7.0
# PLAN-087 T-04 Windows AutoInput staged TSF quick lookup orchestrator.
# Prepare performs ALL native (cl.exe) and C# (csc.exe) compilation, profile deploy,
# shared panel warm (with MCP port for real Escape), and dedicated Notepad host
# warm start. Each WinFormsA/WinFormsB/NotepadA/NotepadB phase executes prebuilt
# probe only, with zero compilation, and asserts case <=10s including setup/cleanup.
# Stages prebuilt Debug TSF/engine into an isolated directory and overrides COM
# resolution per-user via HKCU (restored in Cleanup), never touches %ProgramFiles%.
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

function Test-ClsActiveOverride {
  $inproc = Join-Path $clsidKey 'InprocServer32'
  $rk = Get-Item -LiteralPath $inproc -ErrorAction SilentlyContinue
  if ($null -eq $rk) { return $false }
  $dv = $rk.GetValue('')
  return (-not [string]::IsNullOrEmpty([string]$dv))
}
function Clear-EmptyClsShell {
  if (Test-Path -LiteralPath $clsidKey) {
    $rk0 = Get-Item -LiteralPath $clsidKey -ErrorAction SilentlyContinue
    if ($null -ne $rk0 -and $rk0.SubKeyCount -eq 0 -and $rk0.ValueCount -eq 0) {
      Remove-Item -LiteralPath $clsidKey -Force -ErrorAction SilentlyContinue
    }
  }
}

function Set-EnvForProfile([string]$profileDir, [string]$stageDir) {
  $env:AUTOIME_RIME_USER_DATA_DIR = $profileDir
  $env:AUTOIME_RESOURCES_DIR = Join-Path $stageDir 'resources'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $profileDir 'settings.ini'
  $env:AUTOIME_ENGINE_EXE = Join-Path $stageDir 'autoime_engine.exe'
  $env:AUTOIME_RIME_DLL = Join-Path $stageDir 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stageDir 'data'
}

function Backup-HkLookup([string]$path) {
  $bak = [ordered]@{ key_existed = (Test-Path -LiteralPath $hkLookupKey) }
  foreach ($n in @('BrokerPath', 'InstallJson')) {
    $v = $null
    try { $v = (Get-ItemProperty -LiteralPath $hkLookupKey -Name $n -ErrorAction Stop).$n } catch {}
    $bak[$n] = $(if ($null -ne $v) { [string]$v } else { $null })
    $bak["has_$n"] = ($null -ne $v)
  }
  $bak | ConvertTo-Json | Set-Content -LiteralPath $path -Encoding utf8
}

function Restore-HkLookup([string]$path) {
  if (-not (Test-Path -LiteralPath $path)) { return }
  $bak = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
  if (-not $bak.key_existed) {
    if (Test-Path -LiteralPath $hkLookupKey) {
      $curB = $null; $curI = $null
      try { $curB = (Get-ItemProperty -LiteralPath $hkLookupKey -Name BrokerPath -ErrorAction Stop).BrokerPath } catch {}
      try { $curI = (Get-ItemProperty -LiteralPath $hkLookupKey -Name InstallJson -ErrorAction Stop).InstallJson } catch {}
      # Only remove values we set or leave user changes intact
      Remove-ItemProperty -LiteralPath $hkLookupKey -Name BrokerPath -ErrorAction SilentlyContinue
      Remove-ItemProperty -LiteralPath $hkLookupKey -Name InstallJson -ErrorAction SilentlyContinue
      $rk = Get-Item -LiteralPath $hkLookupKey -ErrorAction SilentlyContinue
      if ($null -ne $rk -and $rk.SubKeyCount -eq 0 -and $rk.ValueCount -eq 0) {
        Remove-Item -LiteralPath $hkLookupKey -Force -ErrorAction SilentlyContinue
      }
    }
    return
  }
  if (-not (Test-Path -LiteralPath $hkLookupKey)) { New-Item -Path $hkLookupKey -Force | Out-Null }
  foreach ($n in @('BrokerPath', 'InstallJson')) {
    Remove-ItemProperty -LiteralPath $hkLookupKey -Name $n -ErrorAction SilentlyContinue
    if ($bak.("has_" + $n)) { Set-ItemProperty -LiteralPath $hkLookupKey -Name $n -Value ([string]$bak.$n) }
  }
}

function Get-AddonDll([string]$dllPath, [string]$ExpectedDll) {
  $rk = Get-Item -LiteralPath (Join-Path $clsidKey 'InprocServer32') -ErrorAction SilentlyContinue
  if ($null -eq $rk) { return $false }
  $dv = [string]$rk.GetValue('')
  return ($dv -eq $ExpectedDll)
}

function Remove-ManagedClsidOverride([string]$ExpectedDll) {
  if (Get-AddonDll $clsidKey $ExpectedDll) {
    Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
  }
  Clear-EmptyClsShell
}

function Set-ManagedClsidOverride([string]$dllPath) {
  $inproc = Join-Path $clsidKey 'InprocServer32'
  New-Item -Path $inproc -Force | Out-Null
  Set-Item -LiteralPath $inproc -Value $dllPath
  New-ItemProperty -LiteralPath $inproc -Name 'ThreadingModel' -Value 'Apartment' -PropertyType String -Force | Out-Null
}

function Get-FreeTcpPort {
  $l = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, 0)
  $l.Start()
  $p = ([System.Net.IPEndPoint]$l.LocalEndpoint).Port
  $l.Stop()
  return $p
}

function Read-LogTailText([int]$maxBytes) {
  $lp = Join-Path $env:TEMP 'autoime-host.log'
  if (-not (Test-Path -LiteralPath $lp)) { return '' }
  $fs = [IO.File]::Open($lp, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
  try {
    $len = $fs.Length
    $start = [Math]::Max(0L, $len - $maxBytes)
    $fs.Seek($start, [IO.SeekOrigin]::Begin) | Out-Null
    $n = [int]($len - $start)
    $buf = New-Object byte[] $n
    $off = 0
    while ($off -lt $n) { $r = $fs.Read($buf, $off, $n - $off); if ($r -le 0) { break }; $off += $r }
    return [Text.Encoding]::UTF8.GetString($buf, 0, $off)
  } finally { $fs.Dispose() }
}

if ($Phase -eq 'Prepare') {
  $oldState = $null
  if (Test-Path -LiteralPath $statePath) { $oldState = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json -ErrorAction SilentlyContinue }
  if ($null -ne $oldState) {
    if ($oldState.PSObject.Properties['owner_pid'] -and $oldState.owner_pid) {
      $op = Get-CimInstance Win32_Process -Filter "ProcessId = $([int]$oldState.owner_pid)" -ErrorAction SilentlyContinue
      if ($op -and $op.CommandLine -and $op.CommandLine.Contains([string]$oldState.profile)) { Stop-Process -Id $op.ProcessId -Force -ErrorAction SilentlyContinue }
    }
    if ($oldState.PSObject.Properties['stage'] -and $oldState.stage) {
      Remove-Item -LiteralPath ([string]$oldState.stage) -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
  Get-CimInstance Win32_Process | Where-Object {
    ($_.ExecutablePath -and $_.ExecutablePath.StartsWith($Root, [StringComparison]::OrdinalIgnoreCase)) -or
    ($_.Name -eq 'Notepad.exe' -and ($_.CommandLine -like '*ql-notepad-*' -or $_.CommandLine -like '*autoime-ql-scratch-*'))
  } | ForEach-Object {
    Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue
  }
  Start-Sleep -Milliseconds 500
  if (Test-ClsActiveOverride) {
    $inprocNow = Get-Item -LiteralPath (Join-Path $clsidKey 'InprocServer32') -ErrorAction SilentlyContinue
    $dvNow = [string]$inprocNow.GetValue('')
    if ($dvNow -like '*\input-host-state\stage*\autoime_ime.dll') {
      Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
      Clear-EmptyClsShell
    } else {
      throw 'HKCU CLSID override unexpectedly present before Prepare'
    }
  }
  New-Item -ItemType Directory -Force $Root | Out-Null
  $prepWatch = [Diagnostics.Stopwatch]::StartNew()
  foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
    $src = Join-Path $BuildDir $f
    if (-not (Test-Path -LiteralPath $src)) { throw "Prebuilt binary missing (build in explicit build stage first): $src" }
  }
  $srcInstallJson = Join-Path $LookupInstallRoot 'install.json'
  $srcBrokerExe = Join-Path $LookupInstallRoot 'bin\ql-broker.exe'
  if (-not (Test-Path -LiteralPath $srcInstallJson) -or -not (Test-Path -LiteralPath $srcBrokerExe)) {
    throw "LookupInstallRoot missing install.json or bin\ql-broker.exe: $LookupInstallRoot"
  }
  $installDoc = Get-Content -LiteralPath $srcInstallJson -Raw | ConvertFrom-Json
  $serviceExe = [string]$installDoc.service_exe
  if (-not (Test-Path -LiteralPath $serviceExe)) { throw "Installed lookup service exe missing: $serviceExe" }

  $dllBt = (Get-Item -LiteralPath (Join-Path $BuildDir 'autoime_ime.dll')).LastWriteTimeUtc
  foreach ($srcRel in @('windows/ime/textservice.cpp', 'windows/ime/ime.h', 'windows/engine/lookup_bridge.cpp', 'windows/engine/lookup_bridge.h', 'windows/ime/CMakeLists.txt')) {
    $stPath = Join-Path $repo $srcRel
    if ((Test-Path -LiteralPath $stPath) -and (Get-Item -LiteralPath $stPath).LastWriteTimeUtc -gt $dllBt) {
      throw "STALE_PREBUILD: autoime_ime.dll older than $srcRel (run explicit build stage before Prepare)"
    }
  }

  $stage = Join-Path $Root ('stage-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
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

  # Explicit pre-test compilation of C++ thread-bound TSF bridge DLL via MSVC.
  $swCl = [Diagnostics.Stopwatch]::StartNew()
  $hookSrc = Join-Path $PSScriptRoot 'ql_tsftest_hook.cpp'
  $hookDll = Join-Path $Root 'ql_tsftest_hook.dll'
  $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  $vcvars = ''
  if (Test-Path -LiteralPath $vswhere) {
    $vsRoot = (& $vswhere -latest -products * -property installationPath) | Select-Object -First 1
    if ($vsRoot) { $cand = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'; if (Test-Path -LiteralPath $cand) { $vcvars = $cand } }
  }
  if (-not $vcvars) {
    $cand = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path -LiteralPath $cand) { $vcvars = $cand }
  }
  if (-not $vcvars) { throw 'vcvars64.bat not found for pre-test hook build' }
  $batPath = Join-Path $Root 'build-hook.bat'
  $batText = "@echo off`r`ncall `"$vcvars`" >nul`r`ncd /d `"$Root`"`r`ncl /nologo /LD /O2 /EHsc `"$hookSrc`" /Fo:`"$Root\ql_tsftest_hook.obj`" /link /OUT:`"$hookDll`" /IMPLIB:`"$Root\ql_tsftest_hook.lib`" ole32.lib user32.lib uuid.lib`r`n"
  [IO.File]::WriteAllText($batPath, $batText, [Text.Encoding]::ASCII)
  $clOut = & cmd.exe /c $batPath 2>&1
  $swCl.Stop()
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $hookDll)) {
    throw ('ql_tsftest_hook cl build failed: ' + ($clOut -join "`n"))
  }
  $hookHash = (Get-FileHash -LiteralPath $hookDll -Algorithm SHA256).Hash

  # Explicit pre-test compilation of static C# STA probe exe.
  $swCsc = [Diagnostics.Stopwatch]::StartNew()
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
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $probeExe)) {
    throw ('QuickLookupHostProbe csc build failed: ' + ($cscOut -join "`n"))
  }
  $probeHash = (Get-FileHash -LiteralPath $probeExe -Algorithm SHA256).Hash

  # Dedicated install descriptor copy with MCP port and isolated panel state dir.
  $panelStateDir = Join-Path $Root 'panel-state'
  New-Item -ItemType Directory -Force $panelStateDir | Out-Null
  $installJson = Join-Path $Root 'ql-install.json'
  $brokerExe = $srcBrokerExe
  $installDoc.panel_mcp_port = Get-FreeTcpPort
  $installDoc.state_dir = $panelStateDir
  $installDoc | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $installJson -Encoding utf8

  Backup-HkLookup (Join-Path $Root 'hkcu-lookup-backup.json')
  New-Item -Path $hkLookupKey -Force | Out-Null
  Set-ItemProperty -LiteralPath $hkLookupKey -Name BrokerPath -Value $brokerExe
  Set-ItemProperty -LiteralPath $hkLookupKey -Name InstallJson -Value $installJson
  $stagedDll = Join-Path $stage 'autoime_ime.dll'
  Set-ManagedClsidOverride $stagedDll

  try {
    $swPanelWarm = [Diagnostics.Stopwatch]::StartNew()
    & $brokerExe ensure --install $installJson 2>$null | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'ql-broker ensure failed during Prepare' }
    $warmIn = Join-Path $Root 'warm-input.txt'
    [IO.File]::WriteAllText($warmIn, 'water', [Text.UTF8Encoding]::new($false))
    $openJson = & $brokerExe open --caller auto-input --in $warmIn --install $installJson 2>$null | Out-String
    $panelReady = $false
    $qlDeadline = [Environment]::TickCount64 + 25000
    while ([Environment]::TickCount64 -lt $qlDeadline -and -not $panelReady) {
      $psRaw = & $brokerExe panel-state --install $installJson 2>$null | Out-String
      $ps = $psRaw | ConvertFrom-Json -ErrorAction SilentlyContinue
      if ($ps -and $ps.PSObject.Properties['running'] -and $ps.running -eq $true -and $ps.PSObject.Properties['lookup_state'] -and $ps.lookup_state -eq 'ok' -and $ps.shown_query -eq 'water' -and [long]$ps.item_count -gt 0 -and [string]$ps.hwnd -ne '0') { $panelReady = $true }
      Start-Sleep -Milliseconds 100
    }
    $swPanelWarm.Stop()
    if (-not $panelReady) { throw "Shared lookup panel failed to warm in Prepare: $openJson" }
    $mcpPort = [int]$installDoc.panel_mcp_port
    $tcpClient = [System.Net.Sockets.TcpClient]::new()
    $tcpClient.Connect('127.0.0.1', $mcpPort)
    $tcpClient.Close()
    $svcPid = $ps.last_service_pid

    # Notepad instances are spawned and cleaned inside each Notepad probe case so
    # each case's setup and cleanup are included in its own <=10s budget.
    $state = [ordered]@{
      root = $Root; probe_exe = $probeExe; probe_sha256 = $probeHash
      hook_dll = $hookDll; hook_sha256 = $hookHash
      stage = $stage; profile = $profileDir; owner_pid = $ownerProc.Id
      broker_exe = $brokerExe; install_json = $installJson; service_exe = $serviceExe
      service_port = [int]$installDoc.port; warmed_service_pid = [long]$svcPid
      mcp_port = $mcpPort
      hkcu_lookup_managed = $true; hkcu_clsid_managed = $true
      prep_breakdown_ms = [ordered]@{
        deploy_ms = [math]::Round($swDeploy.Elapsed.TotalMilliseconds, 1)
        owner_ready_ms = [math]::Round($swOwner.Elapsed.TotalMilliseconds, 1)
        cl_hook_ms = [math]::Round($swCl.Elapsed.TotalMilliseconds, 1)
        csc_probe_ms = [math]::Round($swCsc.Elapsed.TotalMilliseconds, 1)
        panel_warm_ms = [math]::Round($swPanelWarm.Elapsed.TotalMilliseconds, 1)
      }
    }
    $state | ConvertTo-Json | Set-Content -LiteralPath $statePath -Encoding utf8
    $prepWatch.Stop()
    Write-Host ('PREPARE_SUMMARY ' + ([ordered]@{ ok = $true; wall_ms = [math]::Round($prepWatch.Elapsed.TotalMilliseconds, 1); service_pid = $svcPid; mcp_port = $mcpPort; breakdown_ms = $state.prep_breakdown_ms } | ConvertTo-Json -Compress))
    exit 0
  } catch {
    Remove-ManagedClsidOverride $stagedDll
    Restore-HkLookup (Join-Path $Root 'hkcu-lookup-backup.json')
    throw
  }
}

if ($Phase -in @('WinFormsA', 'WinFormsB', 'NotepadA', 'NotepadB')) {
  $hostKind = $Phase.Substring(0, $Phase.Length - 1)
  $qlCase = $Phase.Substring($Phase.Length - 1, 1).ToLowerInvariant()
  $st = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
  $curProbeHash = (Get-FileHash -LiteralPath $st.probe_exe -Algorithm SHA256).Hash
  if ($curProbeHash -ne $st.probe_sha256) { throw "Prebuilt probe hash changed between PREPARE and $Phase" }
  $curHookHash = (Get-FileHash -LiteralPath $st.hook_dll -Algorithm SHA256).Hash
  if ($curHookHash -ne $st.hook_sha256) { throw "Prebuilt hook hash changed between PREPARE and $Phase" }
  if (-not (Get-Process -Id $st.owner_pid -ErrorAction SilentlyContinue)) { throw 'Prepared Rime owner not running' }
  $stagedDll = Join-Path $st.stage 'autoime_ime.dll'
  if (-not (Get-AddonDll $clsidKey $stagedDll)) { throw "Managed HKCU CLSID override missing or different before $Phase" }

  Set-EnvForProfile $st.profile $st.stage
  $env:QL_TSFT_HOOK_DLL = [string]$st.hook_dll
  Remove-Item Env:QL_NOTEPAD_PID -ErrorAction SilentlyContinue
  Remove-Item Env:QL_USE_PRESPAWN_NP -ErrorAction SilentlyContinue
  Remove-Item Env:QL_NP_HOOK_OUT -ErrorAction SilentlyContinue
  if ($hostKind -eq 'Notepad') {
    # Probe spawns Notepad without QL_* env so TIP discovers broker via HKCU.
    Remove-Item Env:QL_BROKER_EXE -ErrorAction SilentlyContinue
    Remove-Item Env:QL_LOOKUP_INSTALL -ErrorAction SilentlyContinue
  } else {
    $env:QL_BROKER_EXE = [string]$st.broker_exe
    $env:QL_LOOKUP_INSTALL = [string]$st.install_json
  }

  $mode = $hostKind.ToLowerInvariant() + '-' + $qlCase
  $outJson = Join-Path $Root ('ql-probe-' + $mode + '-result.json')
  if (Test-Path -LiteralPath $outJson) { Remove-Item -LiteralPath $outJson -Force }
  $caseName = 'QuickLookup' + $hostKind + $qlCase.ToUpperInvariant()
  $outLog = Join-Path $Root ("probe-" + $mode + ".stdout.log")
  $errLog = Join-Path $Root ("probe-" + $mode + ".stderr.log")
  $phaseWatch = [Diagnostics.Stopwatch]::StartNew()
  $pArgs = @($mode, [string]$st.broker_exe, [string]$st.install_json, [string]$st.stage, $outJson)
  $proc = Start-Process -FilePath $st.probe_exe -ArgumentList $pArgs -PassThru -NoNewWindow -RedirectStandardOutput $outLog -RedirectStandardError $errLog
  $probeTimeout = $false
  try {
    $proc | Wait-Process -Timeout 12 -ErrorAction Stop
  } catch {
    $probeTimeout = $true
    & taskkill.exe /PID $proc.Id /T /F 2>$null | Out-Null
  }
  $phaseWatch.Stop()
  Remove-Item Env:QL_BROKER_EXE -ErrorAction SilentlyContinue
  Remove-Item Env:QL_LOOKUP_INSTALL -ErrorAction SilentlyContinue
  Get-Content -LiteralPath $outLog -ErrorAction SilentlyContinue

  if ($probeTimeout) {
    Write-Host ("HOST_PHASE {0} exit=1 timeout=true wall_ms={1:F1}" -f $Phase, $phaseWatch.Elapsed.TotalMilliseconds)
    exit 1
  }
  $probeRc = $proc.ExitCode
  if (-not (Test-Path -LiteralPath $outJson)) { throw "$Phase probe produced no result json (rc=$probeRc)" }
  $res = Get-Content -LiteralPath $outJson -Raw | ConvertFrom-Json
  $probeMs = [double]$res.elapsed_ms
  $wallMs = [math]::Round($phaseWatch.Elapsed.TotalMilliseconds, 3)
  $ok = ($probeRc -eq 0 -and $res.ok -eq $true -and [int]$res.failures -eq 0 -and $probeMs -le 10000 -and $wallMs -le 10000)
  Write-Host ('NATIVE_CASE {0} ms={1:F3}' -f $caseName, $probeMs)
  Write-Host ('NATIVE_TOTAL ms={0:F3}' -f $wallMs)
  Write-Host ('PROBE_PHASE_WALL {0} ms={1:F3} probe_rc={2}' -f $caseName, $wallMs, $probeRc)
  $summary = [ordered]@{
    phase = $Phase; mode = $mode; ok = $ok; probe_rc = $probeRc
    probe_elapsed_ms = $probeMs; phase_wall_ms = $wallMs
    probe_sha256 = $curProbeHash; hook_sha256 = $curHookHash
    out_json = $outJson; checks = $res.checks
  }
  ($summary | ConvertTo-Json -Depth 6) | Set-Content -LiteralPath (Join-Path $Root ("phase-" + $Phase + ".json")) -Encoding utf8
  Write-Host ("HOST_PHASE {0} exit={1} wall_ms={2:F1} probe_ms={3:F1}" -f $Phase, $(if ($ok) { 0 } else { 1 }), $wallMs, $probeMs)
  exit $(if ($ok) { 0 } else { 1 })
}

# Cleanup phase: stop only processes/registry values verified to belong to this state.
$tClean0 = [Diagnostics.Stopwatch]::StartNew()
if (Test-Path -LiteralPath $statePath) {
  $st = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
  & $st.broker_exe panel-close --install $st.install_json 2>$null | Out-Null
  Start-Sleep -Milliseconds 300
  $phJson = Join-Path ([string]$st.root) 'panel-state\panel-host.json'
  if (Test-Path -LiteralPath $phJson) {
    try {
      $ph = Get-Content -LiteralPath $phJson -Raw | ConvertFrom-Json
      $phPid = [int]$ph.pid
      if ($phPid -gt 0) {
        $phProc = Get-CimInstance Win32_Process -Filter "ProcessId = $phPid" -ErrorAction SilentlyContinue
        if ($phProc -and $phProc.CommandLine -and $phProc.CommandLine.Contains('panel-host') -and $phProc.CommandLine.Contains([string]$st.install_json)) {
          Stop-Process -Id $phPid -Force -ErrorAction SilentlyContinue
        }
      }
    } catch {}
  }
  $stagedDll = Join-Path $st.stage 'autoime_ime.dll'
  Remove-ManagedClsidOverride $stagedDll
  if ($st.PSObject.Properties['hkcu_lookup_managed'] -and $st.hkcu_lookup_managed) {
    Restore-HkLookup (Join-Path $Root 'hkcu-lookup-backup.json')
  }
  Get-CimInstance Win32_Process | Where-Object {
    $_.Name -eq 'Notepad.exe' -and $_.CommandLine -like '*ql-notepad-*.txt*'
  } | ForEach-Object {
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
  if ($st.stage -and (Test-Path -LiteralPath $st.stage)) {
    Remove-Item -LiteralPath ([string]$st.stage) -Recurse -Force -ErrorAction SilentlyContinue
  }
  $tClean0.Stop()
  Write-Host ('CLEANUP done wall_ms=' + [math]::Round($tClean0.Elapsed.TotalMilliseconds, 1) + ' clsid_present=' + (Test-ClsActiveOverride) + ' hk_lookup_exists=' + (Test-Path -LiteralPath $hkLookupKey))
} else {
  $tClean0.Stop()
  Write-Host 'CLEANUP already clean'
}
exit 0
