# Run via pwsh -NoProfile -File. Debug staging only, no installation or network changes.
# Explicitly build the binaries and run prepare-host-helper.ps1 before interactive checks.
param(
  [string]$BuildDir = (Join-Path $PSScriptRoot '../build-debug'),
  [string]$OutDir = '',
  [ValidateSet('All','Native','WinForms','Notepad')][string]$Scope = 'All',
  [ValidateSet('All','StrokeKeys','StrokeMouse','StrokeCancel','StrokeReadOnly')][string]$Case = 'All'
)
$ErrorActionPreference = 'Stop'
$clock = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$fixture = Join-Path $BuildDir 'autoime_fixture.exe'
$lookup = Join-Path $BuildDir 'autoime_offline_lookup_fixture.exe'
$bundle = Join-Path $repo 'windows/installer/stage/rime'
$driver = Join-Path $PSScriptRoot 'host-acceptance.ps1'
$helper = Join-Path $BuildDir 'HostAccept.dll'
if ($Scope -eq 'Notepad' -and $Case -eq 'StrokeReadOnly') { throw 'StrokeReadOnly requires WinForms' }
if ($Scope -eq 'Native' -and $Case -ne 'All') { throw '-Case selects host checks only' }
if (!(Select-String -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt') -Pattern '^CMAKE_BUILD_TYPE:STRING=Debug$' -Quiet)) {
  throw 'Prepare the CMake Debug build first'
}
if ($Scope -ne 'Native' -and (!(Test-Path -LiteralPath "$helper.sha256") -or !(Test-Path -LiteralPath $helper) -or
    (Compare-Object @(Get-Content -LiteralPath "$helper.sha256") @((Get-FileHash $driver).Hash,(Get-FileHash $helper).Hash)))) {
  throw 'Missing or stale HostAccept.dll. Run prepare-host-helper.ps1 first.'
}
$id = [guid]::NewGuid().ToString('N')
if (!$OutDir) { $OutDir = Join-Path $env:TEMP "autoime-plan020-results-$id" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$stage = Join-Path $env:TEMP "autoime-plan020-stage-$id"
$profile = Join-Path $env:TEMP "autoime-host-user-plan020-$id"
$hkcu = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
$owner = $null
$results = [ordered]@{
  scope = $Scope
  host_case = $Case
  head = (& git -C $repo rev-parse HEAD)
  hashes = [ordered]@{}
  runs = [ordered]@{}
  installed_offline = 'NOT_RUN'
}
function Invoke-StrokeCheck([string]$Name, [scriptblock]$Command, [bool]$EnforceBudget = $true) {
  $elapsed = [Diagnostics.Stopwatch]::StartNew()
  $lines = @(& $Command 2>&1 | ForEach-Object { "$_" })
  $rc = $LASTEXITCODE
  $elapsed.Stop()
  $lines | Set-Content -LiteralPath (Join-Path $OutDir "$Name.log") -Encoding utf8
  $lines | ForEach-Object { Write-Host $_ }
  $ms = $elapsed.Elapsed.TotalMilliseconds
  $results.runs[$Name] = @{ exit = $rc; wall_ms = $ms }
  Write-Host "[020] $Name rc=$rc wall_ms=$ms"
  if ($rc -ne 0 -or ($EnforceBudget -and $ms -gt 10000)) { throw "Failed $Name (rc=$rc wall_ms=$ms)" }
}

try {
  New-Item -ItemType Directory -Path $stage,$profile | Out-Null
  $resources = Join-Path $stage 'resources'
  $engine = Join-Path $stage 'autoime_engine.exe'
  foreach ($file in 'autoime_engine.exe','autoime_ime.dll','autoime_deploy.exe') {
    Copy-Item -LiteralPath (Join-Path $BuildDir $file) -Destination $stage
    $results.hashes[$file] = (Get-FileHash -LiteralPath (Join-Path $stage $file)).Hash
  }
  Copy-Item -LiteralPath (Join-Path $repo 'shared/resources') -Destination $resources -Recurse
  Copy-Item -LiteralPath (Join-Path $bundle 'rime.dll') -Destination $stage
  Copy-Item -LiteralPath (Join-Path $bundle 'data') -Destination $stage -Recurse
  $results.hashes['rime.dll'] = (Get-FileHash (Join-Path $stage 'rime.dll')).Hash
  if ($results.hashes['rime.dll'] -ne '2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B') {
    throw 'Unexpected librime identity'
  }
  $results.hashes['stroke.dict.yaml'] = (Get-FileHash (Join-Path $stage 'data/stroke.dict.yaml')).Hash
  if ($results.hashes['stroke.dict.yaml'] -ne '0FE1C1C0673F3564F16DEB1F659A75F3AD6A43E5308165DCCFB63FD94864F631') {
    throw 'Unexpected stroke dictionary identity'
  }
  $env:AUTOIME_RIME_DLL = Join-Path $stage 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stage 'data'
  $env:AUTOIME_RESOURCES_DIR = $resources
  $env:AUTOIME_ENGINE_EXE = $engine
  $env:AUTOIME_DEPLOY_EXE = Join-Path $stage 'autoime_deploy.exe'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $profile 'settings.ini'
  $env:AUTOIME_RIME_USER_DATA_DIR = $null
  Invoke-StrokeCheck 'prepare-profile' {
    & $env:AUTOIME_DEPLOY_EXE --resources-dir $resources --user-data-dir $profile
  } $false
  if ($Scope -in 'All','Native') {
    $results.hashes['fixture'] = (Get-FileHash $fixture).Hash
    $results.hashes['offline_lookup'] = (Get-FileHash $lookup).Hash
    $cases = @('stroke_panel','stroke_edit','symbol_panel_catalog_keys','symbol_panel_window_render_click',
      'emoji_panel_catalog_keys','emoji_conversion','candidate_window_render_click','candidate_click_version',
      'candidate_metrics_dpi','candidate_layout_wrap_narrow','tsf_segment_commit','programmer_mode_punctuation',
      'sensitive_unready','repeated_test','stale_focus','shortcuts')
    # All profile-backed cases clone this new, pristine deploy. No test shares
    # a writable learning DB. Exercise the base itself only after all clones.
    $env:AUTOIME_FIXTURE_PROFILE_BASE = $profile
    $env:AUTOIME_STROKE_BITMAP = Join-Path $OutDir 'stroke-panel.bmp'
    Invoke-StrokeCheck 'native' { & $fixture @cases } $false
    $native = Get-Content (Join-Path $OutDir 'native.log')
    foreach ($name in $cases) {
      $line = @($native -match "^CASE $name ms=([0-9.]+) failures=0$")
      if ($line.Count -ne 1) { throw "No successful CASE for $name" }
      if ($name -like 'stroke_*' -and $line[0] -match 'ms=([0-9.]+)' -and [double]$Matches[1] -gt 10000) {
        throw "Overtime $name"
      }
    }
    $env:AUTOIME_RIME_DLL = $null
    $env:AUTOIME_RIME_SHARED_DATA_DIR = $null
    $env:AUTOIME_RIME_SCHEMA = $null
    $env:AUTOIME_RIME_LOG_DIR = $null
    Invoke-StrokeCheck 'learning' { & $lookup learning-prepared $stage $resources (Join-Path $stage 'learning') }
    $env:AUTOIME_RIME_DLL = Join-Path $stage 'rime.dll'
    $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stage 'data'
    foreach ($mode in 'installed','failures','wire') {
      $argv = @($mode,$stage,$resources,$profile,(Join-Path $stage 'faults'))
      if ($mode -eq 'wire') { $argv += $engine }
      Invoke-StrokeCheck "staged-$mode" { & $lookup @argv }
    }
  }
  if ($Scope -ne 'Native') {
    if (Test-Path -LiteralPath $hkcu) { throw 'Existing per-user CLSID override, refusing to change it' }
    $env:AUTOIME_RIME_USER_DATA_DIR = $profile
    $owner = Start-Process -FilePath $engine -WindowStyle Hidden -PassThru -ArgumentList @(
        '--serve','--resources-dir',('"{0}"' -f $resources),'--user-data-dir',('"{0}"' -f $profile),
        '--idle-exit-ms','90000') -RedirectStandardOutput (Join-Path $OutDir 'owner.stdout.log') -RedirectStandardError (Join-Path $OutDir 'owner.stderr.log')
    Start-Sleep -Milliseconds 850
    $check = & $engine --settings-get --resources-dir $resources --user-data-dir $profile | ConvertFrom-Json
    if ($owner.HasExited -or $check.via -ne 'owner') { throw 'Isolated owner failed to start' }
    foreach ($editor in 'WinForms','Notepad') {
      if ($Scope -notin 'All',$editor) { continue }
      foreach ($test in 'StrokeKeys','StrokeMouse','StrokeCancel','StrokeReadOnly') {
        if ($Case -notin 'All',$test -or ($editor -eq 'Notepad' -and $test -eq 'StrokeReadOnly')) { continue }
        $hostArguments = @('-NoProfile','-File',$driver,'-StagedInstallDir',$stage,'-NativeProfile',$profile,
          '-BuildDll',(Join-Path $BuildDir 'autoime_ime.dll'),'-KeepUserDir','-PrebuiltHostHelperDll',$helper,
          '-NativeHost',$editor,'-ProgrammerCase',$test,'-EmojiEvidence',$OutDir)
        Invoke-StrokeCheck "$editor-$test" { & pwsh @hostArguments }
        if (Test-Path -LiteralPath $hkcu) { throw 'Staged override not removed' }
      }
    }
  }
} catch {
  $results.error = "$_"
  throw
} finally {
  $cleanup = [Diagnostics.Stopwatch]::StartNew()
  if ($owner -and !$owner.HasExited) {
    $cmdline = (Get-CimInstance Win32_Process -Filter "ProcessId=$($owner.Id)" -ErrorAction SilentlyContinue).CommandLine
    if ($cmdline -and $cmdline.Contains($profile)) { Stop-Process -Id $owner.Id -Force -ErrorAction SilentlyContinue }
  }
  if ($Scope -ne 'Native' -and (Test-Path -LiteralPath $hkcu)) {
    $inproc = Get-Item -LiteralPath (Join-Path $hkcu 'InprocServer32') -ErrorAction SilentlyContinue
    if ($inproc -and $inproc.GetValue('') -eq (Join-Path $stage 'autoime_ime.dll')) {
      Remove-Item -LiteralPath $hkcu -Recurse -Force
    }
  }
  if ($owner) {
    $results.override_removed = !(Test-Path -LiteralPath $hkcu)
    $results.owner_stopped = $owner.WaitForExit(1500)
  }
  foreach ($path in $stage,$profile) {
    if (!(Test-Path -LiteralPath $path)) { continue }
    $resolved = (Resolve-Path -LiteralPath $path).Path
    if ($resolved -ne [IO.Path]::GetFullPath($path) -or !$resolved.EndsWith($id)) { throw 'Unexpected scratch path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
  }
  $results.stage_removed = !(Test-Path -LiteralPath $stage)
  $results.profile_removed = !(Test-Path -LiteralPath $profile)
  $results.cleanup_ms = $cleanup.Elapsed.TotalMilliseconds
  $results.wall_ms = $clock.Elapsed.TotalMilliseconds
  $results | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $OutDir 'summary.json') -Encoding utf8
  Write-Host "[020] $OutDir/summary.json"
  if (!$results.stage_removed -or !$results.profile_removed -or
      ($owner -and (!$results.override_removed -or !$results.owner_stopped))) {
    Write-Warning "Isolated cleanup incomplete. See $OutDir/summary.json"
    if (!$results.error) { throw 'Isolated cleanup incomplete' }
  }
}
