# AutoInput PLAN-029 acceptance orchestrator.
#
# Daily preparation is separate: this script never builds. Pass a prepared
# Debug build directory (default windows/ime/build-debug) with fixture,
# engine, deploy and TSF DLL. Native fixtures and existing regressions run in
# every mode; real WinForms/Notepad phases additionally need an unlocked
# interactive desktop. -SkipHost records that those phases were NOT_RUN.
param(
  [string]$BuildDir = "",
  [string]$OutDir = "",
  [switch]$Keep,
  [switch]$SkipHost,
  [switch]$SkipLegacy
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$ime = Split-Path -Parent $here
$repo = Split-Path -Parent (Split-Path -Parent $ime)
if ([string]::IsNullOrWhiteSpace($BuildDir)) { $BuildDir = Join-Path $ime 'build-debug' }
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$helper = Join-Path $BuildDir 'HostAccept.dll'
if (-not $SkipHost) {
  $source = Join-Path $here 'host-acceptance.ps1'
  if (!(Test-Path -LiteralPath "$helper.sha256") -or !(Test-Path -LiteralPath $helper) -or
      (Compare-Object @(Get-Content -LiteralPath "$helper.sha256") @(
        (Get-FileHash -LiteralPath $source).Hash, (Get-FileHash -LiteralPath $helper).Hash))) {
    throw 'Missing or stale HostAccept.dll. Run prepare-host-helper.ps1 -BuildDir <Debug build> first.'
  }
  Add-Type -LiteralPath $helper
}
$fixture = Join-Path $BuildDir 'autoime_fixture.exe'
$engine = Join-Path $BuildDir 'autoime_engine.exe'
$deploy = Join-Path $BuildDir 'autoime_deploy.exe'
$buildDll = Join-Path $BuildDir 'autoime_ime.dll'
$cache = Join-Path $BuildDir 'CMakeCache.txt'
$rimeDll = Join-Path $repo 'windows/installer/stage/rime/rime.dll'
$rimeData = Join-Path $repo 'windows/installer/stage/rime/data'
$resources = Join-Path $repo 'shared/resources'
foreach ($required in @($fixture, $engine, $deploy, $buildDll, $cache, $rimeDll, $rimeData, $resources)) {
  if (-not (Test-Path -LiteralPath $required)) {
    Write-Host "[plan029] preparation missing: $required"
    exit 2
  }
}
if (-not (Select-String -LiteralPath $cache -Pattern '^CMAKE_BUILD_TYPE:STRING=Debug\r?$' -Quiet)) {
  Write-Host "[plan029] preparation refused: BuildDir must be a Debug build (test discipline)"
  exit 2
}

if ([string]::IsNullOrWhiteSpace($OutDir)) {
  $OutDir = Join-Path $env:TEMP ('autoime-plan029-out-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$nativeLog = Join-Path $OutDir 'native.log'
$settingsLog = Join-Path $OutDir 'run-plan004.log'
$backupLog = Join-Path $OutDir 'profile-backup.log'
$coordOwnerLog = Join-Path $OutDir 'coordination-owner-restore.log'
$coordStaleLog = Join-Path $OutDir 'coordination-stale-confirm.log'
$hostPaths = Join-Path $OutDir 'host-path.txt'
$results = [ordered]@{
  plan = 'PLAN-029'
  generated_at = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ')
  git_head = (& git -C $repo rev-parse HEAD).Trim()
  debug_build = $BuildDir
  fixture_sha256 = (Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash
  engine_sha256 = (Get-FileHash -LiteralPath $engine -Algorithm SHA256).Hash
  dll_sha256 = (Get-FileHash -LiteralPath $buildDll -Algorithm SHA256).Hash
  phases = [ordered]@{}
  host = [ordered]@{ status = if ($SkipHost) { 'NOT_RUN' } else { 'PENDING' }; note = if ($SkipHost) { 'requested by -SkipHost; real desktop hosts not exercised' } else { '' } }
}
$script:failed = $false
$env:AUTOIME_RIME_DLL = $rimeDll
$env:AUTOIME_RIME_SHARED_DATA_DIR = $rimeData
$env:AUTOIME_RESOURCES_DIR = $resources
$env:AUTOIME_ENGINE_EXE = $engine
$env:AUTOIME_DEPLOY_EXE = $deploy

function Invoke-Logged([string]$Label, [string]$LogPath, [scriptblock]$Run) {
  $watch = [Diagnostics.Stopwatch]::StartNew()
  $oldPreference = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try {
    $lines = & $Run 2>&1 | ForEach-Object { "$_" }
    $exitCode = $LASTEXITCODE
  } finally {
    $ErrorActionPreference = $oldPreference
  }
  $lines | Set-Content -LiteralPath $LogPath -Encoding UTF8
  foreach ($line in $lines) { Write-Host $line }
  $watch.Stop()
  $results.phases[$Label] = [ordered]@{
    exit = $exitCode
    wall_ms = [math]::Round($watch.Elapsed.TotalMilliseconds, 3)
    log = $LogPath
  }
  if ($exitCode -ne 0) { $script:failed = $true }
  return $exitCode
}

$nativeCases = @(
  'programming_vocabulary_contract', 'programming_vocabulary_store',
  'vocabulary_learning_state', 'programming_vocabulary_profile',
  'programming_vocabulary_owner_pipe', 'programming_vocabulary_legacy_gate',
  'settings_window_load_error', 'tsf_segment_commit',
  'english_prefix_lookup', 'english_initials_records', 'english_phrase_profile',
  'english_phrase_manager', 'english_owner_candidates', 'sensitive_unready',
  'user_settings_store', 'settings_owner_pipe'
)
Invoke-Logged 'native-fixture' $nativeLog { & $fixture @nativeCases } | Out-Null
$casesRun = @(Select-String -LiteralPath $nativeLog -Pattern '^CASE (\w+) ms=[\d.]+ failures=0$' |
  ForEach-Object { $_.Matches[0].Groups[1].Value })
if (Compare-Object $nativeCases $casesRun) { throw "Missing or failed fixture cases. See $nativeLog" }
foreach ($entry in Select-String -LiteralPath $nativeLog -Pattern '^CASE (programming_vocabulary_\w+|vocabulary_learning_state) ms=([\d.]+) ') {
  if ([double]$entry.Matches[0].Groups[2].Value -gt 10000) {
    Write-Host "FAIL $($entry.Matches[0].Groups[1].Value) exceeds 10 seconds"
    $script:failed = $true
  }
}
if (-not $SkipLegacy) {
  Invoke-Logged 'run-plan004' $settingsLog {
    & pwsh -NoProfile -File (Join-Path $here 'run-plan004.ps1') -BuildDir $BuildDir
  } | Out-Null
  Invoke-Logged 'profile-backup' $backupLog {
    & pwsh -NoProfile -File (Join-Path $repo 'manager/tests/profile-backup.ps1') -BuildDir $BuildDir
  } | Out-Null
  Invoke-Logged 'profile-write-owner-restore' $coordOwnerLog {
    & pwsh -NoProfile -File (Join-Path $repo 'manager/tests/profile-write-coordination.ps1') `
      -Case owner-restore -BuildDir $BuildDir
  } | Out-Null
  Invoke-Logged 'profile-write-stale-confirm' $coordStaleLog {
    & pwsh -NoProfile -File (Join-Path $repo 'manager/tests/profile-write-coordination.ps1') `
      -Case stale-confirm -BuildDir $BuildDir
  } | Out-Null
}

$profile = $null
$stage = $null
$owner = $null
$createdHkcu = $false
$hkcu = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
try {
  if (!$SkipHost -and ![HostAccept]::HasHostDesktop()) {
    $results.host = [ordered]@{ status = 'NOT_RUN'; note = 'desktop locked or foreground unavailable before host setup' }
    $script:failed = $true
  } elseif (!$SkipHost) {
    $hostRoot = Join-Path $env:TEMP ('autoime-plan029-host-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $stage = Join-Path $hostRoot 'stage'
    New-Item -ItemType Directory -Force $stage | Out-Null
    foreach ($name in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
      Copy-Item -LiteralPath (Join-Path $BuildDir $name) -Destination (Join-Path $stage $name) -Force
    }
    New-Item -ItemType Directory -Force (Join-Path $stage 'resources') | Out-Null
    Copy-Item -Path (Join-Path $resources '*') -Destination (Join-Path $stage 'resources') -Recurse -Force
    New-Item -ItemType Directory -Force (Join-Path $stage 'data') | Out-Null
    Copy-Item -LiteralPath $rimeDll -Destination (Join-Path $stage 'rime.dll') -Force
    Copy-Item -Path (Join-Path $rimeData '*') -Destination (Join-Path $stage 'data') -Recurse -Force

    $profile = Join-Path $env:TEMP ('autoime-host-user-plan029-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Force $profile | Out-Null
    $env:AUTOIME_RIME_DLL = Join-Path $stage 'rime.dll'
    $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stage 'data'
    $env:AUTOIME_RESOURCES_DIR = Join-Path $stage 'resources'
    $env:AUTOIME_ENGINE_EXE = Join-Path $stage 'autoime_engine.exe'
    $env:AUTOIME_RIME_USER_DATA_DIR = $profile
    $env:AUTOIME_SETTINGS_FILE = Join-Path $profile 'settings.ini'
    $init = & (Join-Path $stage 'autoime_deploy.exe') `
      --resources-dir $env:AUTOIME_RESOURCES_DIR --user-data-dir $profile 2>&1 | Out-String
    $initExit = $LASTEXITCODE
    $init | Set-Content -LiteralPath (Join-Path $OutDir 'host-profile-init.log') -Encoding UTF8
    Write-Host $init
    if ($initExit -ne 0) { throw "host profile preparation failed (exit $initExit)" }
    @(
      'version=1', 'traditional=0', 'full_width=0', 'ascii_punct=0',
      'programmer_mode=1', 'english_candidates=1',
      'programming_vocabulary_learning=1', 'generation=1'
    ) -join "`n" | Set-Content -LiteralPath (Join-Path $profile 'settings.ini') -Encoding ASCII -NoNewline
    $env:AUTOIME_HOST_LOG = Join-Path $OutDir 'host-owner.log'
    $owner = Start-Process -FilePath (Join-Path $stage 'autoime_engine.exe') `
      -ArgumentList @('--serve', '--resources-dir', $env:AUTOIME_RESOURCES_DIR,
                      '--user-data-dir', $profile, '--idle-exit-ms', '600000') `
      -RedirectStandardOutput (Join-Path $OutDir 'host-owner.out.log') `
      -RedirectStandardError (Join-Path $OutDir 'host-owner.err.log') `
      -WindowStyle Hidden -PassThru
    Start-Sleep -Milliseconds 900
    $check = & (Join-Path $stage 'autoime_engine.exe') --settings-get `
      --resources-dir $env:AUTOIME_RESOURCES_DIR --user-data-dir $profile 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0 -or $check -notmatch '"via":"owner"') {
      throw "host owner did not start for the isolated profile: $check"
    }
    Set-Content -LiteralPath $hostPaths -Encoding UTF8 -Value @($profile, $stage, $owner.Id)

    $hostStatus = 0
    $phases = @(
      @{ label = 'host-winforms-learn'; args = @('-EnglishCase', '-EnglishCoverage', 'ProgrammingVocabulary', '-VocabularyStage', 'WinFormsLearn', '-NativeHost', 'WinForms') },
      @{ label = 'host-notepad-select-learn'; args = @('-EnglishCase', '-EnglishCoverage', 'ProgrammingVocabulary', '-VocabularyStage', 'NotepadSelectLearn', '-NativeHost', 'Notepad') },
      @{ label = 'host-winforms-select'; args = @('-EnglishCase', '-EnglishCoverage', 'ProgrammingVocabulary', '-VocabularyStage', 'WinFormsSelect', '-NativeHost', 'WinForms') },
      @{ label = 'host-winforms-stale'; args = @('-EnglishCase', '-EnglishCoverage', 'ProgrammingVocabulary', '-VocabularyStage', 'WinFormsStale', '-NativeHost', 'WinForms') }
    )
    foreach ($phase in $phases) {
      if (![HostAccept]::HasHostDesktop()) { throw "desktop unavailable before $($phase.label)" }
      $log = Join-Path $OutDir ($phase.label + '.log')
      $arguments = @('-NoProfile', '-File', (Join-Path $here 'host-acceptance.ps1'),
        '-StagedInstallDir', $stage, '-BuildDll', (Join-Path $stage 'autoime_ime.dll'),
        '-NativeProfile', $profile, '-KeepUserDir', '-PrebuiltHostHelperDll', $helper) + $phase.args
      $code = Invoke-Logged $phase.label $log { & pwsh @arguments }
      if ($code -ne 0) { $hostStatus = $code; break }
      if ($results.phases[$phase.label].wall_ms -gt 10000) {
        $hostStatus = 1
        Write-Host "FAIL $($phase.label) exceeds 10 seconds including setup and cleanup"
      }
    }
    $results.host = [ordered]@{
      status = if ($hostStatus -eq 0) { 'PASS' } else { 'FAIL' }
      profile = $profile
      note = 'WinForms/Notepad real TSF phases'
    }
    if ($hostStatus -ne 0) { $script:failed = $true }
  }
} catch {
  $results.host = [ordered]@{ status = 'FAIL'; note = "$_" }
  $script:failed = $true
  Write-Host "[plan029] host phase failed: $_"
} finally {
  if ($owner -and -not $owner.HasExited) {
    $cmd = (Get-CimInstance Win32_Process -Filter "ProcessId=$($owner.Id)" -ErrorAction SilentlyContinue).CommandLine
    if ($cmd -and $cmd -like "*$profile*") { Stop-Process -Id $owner.Id -Force -ErrorAction SilentlyContinue }
  }
  # Remove only our own staged override if an interrupted host script left it.
  if (Test-Path $hkcu) {
    $inproc = Join-Path $hkcu 'InprocServer32'
    $value = ''
    try { $value = [string](Get-Item -LiteralPath $inproc -ErrorAction Stop).GetValue('') } catch {}
    if ($stage -and $value -and $value.StartsWith($stage, [StringComparison]::OrdinalIgnoreCase)) {
      Remove-Item -LiteralPath $hkcu -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
  if ($owner -and -not $SkipHost) {
    # The host script's COM override lives under HKCU only when staged mode ran.
    $stillThere = Test-Path 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
    $results.host['override_removed'] = -not $stillThere
  }
  if (-not $Keep) {
    if ($stage) { Remove-Item -Recurse -Force (Split-Path -Parent $stage) -ErrorAction SilentlyContinue }
    if ($profile) { Remove-Item -Recurse -Force $profile -ErrorAction SilentlyContinue }
  }
  if ($stage) {
    $results.phases['host-stage'] = [ordered]@{ stage = $stage; profile = $profile }
  }
  $measurements = @()
  Get-ChildItem -LiteralPath $OutDir -Filter '*.log' -File -ErrorAction SilentlyContinue |
    Sort-Object Name | ForEach-Object {
      $logName = $_.Name
      Select-String -LiteralPath $_.FullName -Pattern '^VOCAB_(TIMING|LATENCY)' |
        ForEach-Object {
          $measurements += [ordered]@{ log = $logName; line = $_.Line }
        }
    }
  if ($measurements.Count -gt 0) { $results.measurements = $measurements }
  $results | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $OutDir 'summary.json') -Encoding UTF8
}

Write-Host ("[plan029] summary=" + (Join-Path $OutDir 'summary.json'))
if ($results.host.status -eq 'NOT_RUN') {
  Write-Host ('[plan029] NOT_RUN real desktop hosts: ' + $results.host.note)
}
if ($script:failed) { exit 1 }
exit 0
