#Requires -Version 7.0
# PLAN-024 V-02/V-03 orchestrator: A0 (pre-change baseline), A1 (new code with
# grammar disabled), B (same new code with verified grammar model enabled).
# Layout layout: rime.dll, data/, autoime_engine.exe, autoime_deploy.exe, resources/.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'Boundary', 'Replay', 'Upgrade', 'Fallback')][string]$Phase,
  [Parameter(Mandatory)][string]$BaselineBuild,
  [Parameter(Mandatory)][string]$NewBuild,
  [Parameter(Mandatory)][string]$GrammarModel,
  [Parameter(Mandatory)][string]$Root,
  [string]$Probe = "$PSScriptRoot/../../probe/build/rime_probe.exe",
  [string]$SharedProbe = '',
  [string]$BaselineRevision = '',
  [string]$NewRevision = '',
  [ValidatePattern('^[a-z0-9-]+$')][string]$Case,
  [string]$ExistingRunDir = '',
  [string]$LatencyLogDir = '',
  [int]$LatencyRuns = 3
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$wall = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path "$PSScriptRoot/../../..").Path
$corpusPath = Join-Path $repo 'shared/tests/long-sentences.json'
$corpus = Get-Content -Raw -LiteralPath $corpusPath | ConvertFrom-Json -AsHashtable
$manifest = Get-Content -Raw -LiteralPath (Join-Path $repo 'windows/installer/bundle-manifest.json') | ConvertFrom-Json
if (-not $SharedProbe) { $SharedProbe = Join-Path (Split-Path -Parent $Probe) 'rime_shared_probe.exe' }
if (-not $BaselineRevision) { $BaselineRevision = [string]$corpus.frozen_baseline_revision }
if (-not $NewRevision) { $NewRevision = $BaselineRevision }
$Probe = (Resolve-Path -LiteralPath $Probe).Path
$Root = [IO.Path]::GetFullPath($Root)
$profileHome = Join-Path $env:LOCALAPPDATA 'AutoIME'
if ($Root.StartsWith($profileHome, [StringComparison]::OrdinalIgnoreCase) -or
    $Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Use a separate scratch root outside the checkout and user profile'
}
$GrammarModel = (Resolve-Path -LiteralPath $GrammarModel).Path
if ($Case -and ($Case -cnotin (@($corpus.cases.id) + @($corpus.boundary_cases.id)))) {
  throw "Unknown case id: $Case"
}

function Get-Build([string]$Path, [string]$Revision, [string]$Mode, [string]$Model) {
  $path = (Resolve-Path -LiteralPath $Path).Path
  $hashes = [ordered]@{}
  foreach ($entry in $manifest.files) {
    $full = Join-Path $path $entry.dest
    $hash = (Get-FileHash -LiteralPath $full -Algorithm SHA256).Hash
    if ($hash -cne $entry.sha256) { throw "Locked bundle hash mismatch: $full" }
    $hashes[$entry.dest] = $hash
  }
  foreach ($file in 'autoime_engine.exe', 'autoime_deploy.exe') {
    $hashes[$file] = (Get-FileHash -LiteralPath (Join-Path $path $file) -Algorithm SHA256).Hash
  }
  foreach ($file in (Get-ChildItem -LiteralPath "$path/resources" -File -Recurse | Sort-Object FullName)) {
    $rel = [IO.Path]::GetRelativePath($path, $file.FullName).Replace('\', '/')
    $hashes[$rel] = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
  }
  return [ordered]@{
    path = $path; revision = $Revision; grammar_mode = $Mode; grammar_model = $Model
    sha256 = $hashes
  }
}

$builds = [ordered]@{
  a0 = Get-Build $BaselineBuild $BaselineRevision 'disabled' ''
  a1 = Get-Build $NewBuild $NewRevision 'disabled' ''
  b  = Get-Build $NewBuild $NewRevision 'enabled' $GrammarModel
}

function Use-Build($Build, [string]$Profile) {
  $env:AUTOIME_RIME_DLL = Join-Path $Build.path 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $Build.path 'data'
  $env:AUTOIME_ENGINE_EXE = Join-Path $Build.path 'autoime_engine.exe'
  $env:AUTOIME_RIME_SCHEMA = 'autoime_pinyin'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $Profile 'settings.ini'
  $env:AUTOIME_RIME_USER_DATA_DIR = $Profile
  if ($Build.grammar_mode -eq 'enabled') {
    $env:AUTOIME_GRAMMAR_ENABLE = '1'
    $env:AUTOIME_GRAMMAR_MODEL = [string]$Build.grammar_model
  } else {
    $env:AUTOIME_GRAMMAR_ENABLE = '0'
    $env:AUTOIME_GRAMMAR_MODEL = ''
  }
}

function Save-Json([string]$Path, $Value) {
  $Value | ConvertTo-Json -Depth 50 | Set-Content -LiteralPath $Path -Encoding utf8
}

function Remove-TreeFast([string]$ResolvedPath) {
  if (-not (Test-Path -LiteralPath $ResolvedPath)) { return }
  $psi = [System.Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = 'cmd.exe'
  $psi.Arguments = '/c rd /s /q "' + $ResolvedPath + '"'
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $p = [System.Diagnostics.Process]::Start($psi)
  $null = $p.WaitForExit(30000)
}

function Copy-Profile([string]$Source, [string]$Destination, [string]$LearningSource = '') {
  Remove-TreeFast $Destination
  $argsR = @($Source, $Destination, '/E', '/COPY:DAT', '/DCOPY:DAT', '/R:0', '/W:0', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/MT:8')
  & robocopy.exe @argsR | Out-Null
  if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE): $Source -> $Destination" }
  if ($LearningSource) {
    $dstDb = Join-Path $Destination 'autoime_user.userdb'
    Remove-TreeFast $dstDb
    $srcDb = Join-Path $LearningSource 'autoime_user.userdb'
    $argsDb = @($srcDb, $dstDb, '/E', '/COPY:DAT', '/DCOPY:DAT', '/R:0', '/W:0', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/MT:8')
    & robocopy.exe @argsDb | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy userdb failed ($LASTEXITCODE)" }
  }
}

function Remove-OwnedDir([string]$Path, [string]$RunRoot) {
  if (-not (Test-Path -LiteralPath $Path)) { return }
  $resolved = (Resolve-Path -LiteralPath $Path).Path
  $base = [IO.Path]::GetFullPath($RunRoot).TrimEnd('\')
  if (-not $resolved.StartsWith($base + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to remove path outside run root: $resolved"
  }
  Remove-TreeFast $resolved
}

function Seed-FixturePhrase($Build, [string]$Profile) {
  New-Item -ItemType Directory -Force -Path $Profile | Out-Null
  $template = Join-Path $Build.path 'resources/custom_phrase.txt'
  $body = [IO.File]::ReadAllText($template)
  $extra = [string]$corpus.fixture.custom_phrase_extra_line
  if (-not $body.Contains($extra)) { $body = $body.TrimEnd("`r", "`n") + "`n" + $extra + "`n" }
  [IO.File]::WriteAllText((Join-Path $Profile 'custom_phrase.txt'), $body, [Text.UTF8Encoding]::new($false))
}

function Deploy-Profile($Build, [string]$Profile, [string]$Log, [switch]$SeedPhrase) {
  Use-Build $Build $Profile
  if ($SeedPhrase) { Seed-FixturePhrase $Build $Profile }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $proc = Start-Process -FilePath (Join-Path $Build.path 'autoime_deploy.exe') -ArgumentList @(
    '--resources-dir', (Join-Path $Build.path 'resources'), '--user-data-dir', $Profile
  ) -PassThru -WindowStyle Hidden -RedirectStandardOutput $Log -RedirectStandardError "$Log.stderr"
  if (-not $proc.WaitForExit(240000)) {
    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    throw "Deploy timed out for $Profile; see $Log"
  }
  $code = $proc.ExitCode
  $sw.Stop()
  $out = @(Get-Content -LiteralPath $Log -Encoding utf8)
  $jsonLine = @($out | Where-Object { $_.Trim().StartsWith('{') -and $_ -like '*"ready"*' })[-1]
  if ($code -ne 0 -or -not $jsonLine) { throw "Deploy failed for $Profile; see $Log" }
  $j = $jsonLine | ConvertFrom-Json
  if (-not $j.ready -or $j.fallback -or $j.schema -cne 'autoime_pinyin') {
    throw "Deploy not primary-ready for $Profile; see $Log"
  }
  $gState = if ($j.PSObject.Properties['grammar_state']) { [string]$j.grammar_state } else { 'not-supported-pre-plan' }
  $gDetail = if ($j.PSObject.Properties['grammar_detail']) { [string]$j.grammar_detail } else { 'pre-change-deploy-tool' }
  return [ordered]@{
    seconds = $sw.Elapsed.TotalSeconds
    deploy_ms = [long]$j.deploy_ms
    schema = [string]$j.schema
    resources_version = [string]$j.resources_version
    grammar_state = $gState
    grammar_detail = $gDetail
    yaml_present = (Test-Path -LiteralPath (Join-Path $Profile 'autoime_grammar.yaml'))
  }
}

function Read-Probe($Build, [string]$Profile, [string]$PhaseName, [string]$Log,
                    [string]$Id = '', [string]$LogDir = '') {
  $prevLogEnv = [Environment]::GetEnvironmentVariable('AUTOIME_RIME_LOG_DIR')
  $prevGE = [Environment]::GetEnvironmentVariable('AUTOIME_GRAMMAR_ENABLE')
  $prevGM = [Environment]::GetEnvironmentVariable('AUTOIME_GRAMMAR_MODEL')
  try {
    Use-Build $Build $Profile
    Remove-Item Env:AUTOIME_GRAMMAR_ENABLE -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue
    if ($LogDir) {
      New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
      $env:AUTOIME_RIME_LOG_DIR = $LogDir
    } else {
      Remove-Item Env:AUTOIME_RIME_LOG_DIR -ErrorAction SilentlyContinue
    }
    $argsList = @('--resources-dir', (Join-Path $Build.path 'resources'), '--user-data-dir', $Profile,
      '--quality-cases', $corpusPath, '--quality-phase', $PhaseName)
    if ($Id) { $argsList += @('--quality-case', $Id) }
    $proc = Start-Process -FilePath $Probe -ArgumentList $argsList -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput $Log -RedirectStandardError "$Log.stderr"
    if (-not $proc.WaitForExit(60000)) {
      Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
      $proc.WaitForExit()
      throw "Probe $PhaseName/$Id timed out after 60s. See $Log"
    }
    $code = $proc.ExitCode
    $rows = @(Get-Content -LiteralPath $Log -Encoding utf8 | Where-Object { $_.StartsWith('QUALITY_ROW ', [StringComparison]::Ordinal) } |
      ForEach-Object { $_.Substring(12) | ConvertFrom-Json -AsHashtable })
    if ($code -ne 0 -or $rows.Count -eq 0 -or @($rows | Where-Object { -not $_.valid }).Count -gt 0) {
      throw "Probe $PhaseName/$Id exited $code or invalid rows. See $Log"
    }
    return $rows
  } finally {
    [Environment]::SetEnvironmentVariable('AUTOIME_RIME_LOG_DIR', $prevLogEnv)
    [Environment]::SetEnvironmentVariable('AUTOIME_GRAMMAR_ENABLE', $prevGE)
    [Environment]::SetEnvironmentVariable('AUTOIME_GRAMMAR_MODEL', $prevGM)
  }
}

function Assert-Counts($Rows, [bool]$Learned) {
  foreach ($check in $corpus.learning_checks) {
    $row = @($Rows | Where-Object { $_.id -ceq $check.id })[0]
    if (-not $row) { throw "Missing learning check row: $($check.id)" }
    $want = if ($Learned) { [int]$check.expected } else { -1 }
    if ([int]$row.count -ne $want -or $row.reading -cne $check.reading -or $row.text -cne $check.target) {
      throw "Unexpected learning count for $($check.id): $($row.count) expected $want"
    }
  }
}

function Find-Row($Rows, [string]$Id) {
  $row = @($Rows | Where-Object { $_.id -ceq $Id })[0]
  if (-not $row) { throw "Missing row for $Id" }
  return $row
}

$identity = [ordered]@{
  corpus = (Get-FileHash -LiteralPath $corpusPath -Algorithm SHA256).Hash
  probe = (Get-FileHash -LiteralPath $Probe -Algorithm SHA256).Hash
  shared_probe = (Get-FileHash -LiteralPath $SharedProbe -Algorithm SHA256).Hash
  grammar_manifest = (Get-FileHash -LiteralPath (Join-Path $builds['b'].path 'resources/grammar-model.json') -Algorithm SHA256).Hash
  grammar_model_sha256 = (Get-FileHash -LiteralPath $GrammarModel -Algorithm SHA256).Hash
  builds = $builds
}
$stamp = Join-Path $Root 'ab-identity.json'
$variables = 'AUTOIME_RIME_DLL', 'AUTOIME_RIME_SHARED_DATA_DIR', 'AUTOIME_ENGINE_EXE',
  'AUTOIME_RIME_SCHEMA', 'AUTOIME_SETTINGS_FILE', 'AUTOIME_RIME_USER_DATA_DIR',
  'AUTOIME_GRAMMAR_ENABLE', 'AUTOIME_GRAMMAR_MODEL', 'AUTOIME_RIME_LOG_DIR'
$previous = @{}
foreach ($key in $variables) { $previous[$key] = [Environment]::GetEnvironmentVariable($key) }
try {
  if ($Phase -eq 'Prepare') {
    New-Item -ItemType Directory -Force -Path $Root | Out-Null
    $prep = [ordered]@{}
    foreach ($label in 'a0', 'a1', 'b') {
      $build = $builds[$label]
      $cold = Join-Path $Root "$label-cold"
      $training = Join-Path $Root "$label-training"
      $learned = Join-Path $Root "$label-learned"
      foreach ($d in $cold, $training, $learned) { Remove-OwnedDir $d $Root }
      $deploy = Deploy-Profile $build $cold (Join-Path $Root "$label-deploy.log") -SeedPhrase
      $coldCopy = Join-Path $Root "$label-cold-check"
      Copy-Profile $cold $coldCopy
      $coldCounts = Read-Probe $build $coldCopy 'counts' (Join-Path $Root "$label-cold-counts.log")
      Assert-Counts $coldCounts $false
      Remove-OwnedDir $coldCopy $Root
      Copy-Profile $cold $training
      $trained = Read-Probe $build $training 'train' (Join-Path $Root "$label-training.log")
      if (@($trained).Count -ne $corpus.training.Count) { throw "Incomplete training for $label" }
      Copy-Profile $cold $learned $training
      Remove-OwnedDir $training $Root
      $learnCopy = Join-Path $Root "$label-learned-check"
      Copy-Profile $learned $learnCopy
      $learnCounts = Read-Probe $build $learnCopy 'counts' (Join-Path $Root "$label-learned-counts.log")
      Assert-Counts $learnCounts $true
      Remove-OwnedDir $learnCopy $Root
      foreach ($kind in 'cold', 'learned') {
        $verify = Join-Path $Root "$label-$kind-stampcheck"
        try {
          Copy-Profile (Join-Path $Root "$label-$kind") $verify
          $null = Read-Probe $build $verify 'rank' (Join-Path $Root "$label-$kind-stampcheck.log") 'ls-anchor'
        } finally { Remove-OwnedDir $verify $Root }
      }
      $compiled = Get-Content -Raw -LiteralPath (Join-Path $cold 'build/autoime_pinyin.schema.yaml')
      $prep[$label] = [ordered]@{
        deploy = $deploy
        cold_grammar_yaml_sha256 = if (Test-Path (Join-Path $cold 'autoime_grammar.yaml')) {
          (Get-FileHash (Join-Path $cold 'autoime_grammar.yaml') -Algorithm SHA256).Hash } else { '' }
        compiled_has_language = [regex]::IsMatch($compiled, '(?m)^\s*language:\s*\S+')
        userdb_files = @(Get-ChildItem -LiteralPath (Join-Path $cold 'autoime_user.userdb') -File | ForEach-Object { $_.Name }).Count
      }
    }
    Save-Json (Join-Path $Root 'prepare-summary.json') $prep
    Save-Json $stamp $identity
    Write-Output (Join-Path $Root 'prepare-summary.json')
    return
  }

  $serialized = $identity | ConvertTo-Json -Depth 50
  if (-not (Test-Path -LiteralPath $stamp -PathType Leaf) -or
      (Get-Content -LiteralPath $stamp -Raw).Trim() -cne $serialized.Trim()) {
    throw 'Identity changed or preparation missing. Run Prepare in a fresh root.'
  }
  $run = (New-Item -ItemType Directory -Path (Join-Path $Root ("$Phase-" + [guid]::NewGuid().ToString('N')))).FullName

  if ($Phase -eq 'Boundary') {
    $ids = if ($Case) { @($Case) } else { @($corpus.boundary_cases.id) }
    $rows = @()
    foreach ($id in $ids) {
      foreach ($label in 'a0', 'a1', 'b') {
        foreach ($mode in 'boundary', 'boundary-remote') {
          $sw = [Diagnostics.Stopwatch]::StartNew()
          $profile = Join-Path $run "$label-$mode-$id"
          try {
            Copy-Profile (Join-Path $Root "$label-cold") $profile
            $row = @(Read-Probe $builds[$label] $profile $mode (Join-Path $run "$label-$mode-$id.log") $id)[0]
            $row['case_id'] = $id
            $row['label'] = $label
            $row['mode'] = $mode
          } finally { Remove-OwnedDir $profile $run }
          $sw.Stop()
          $row['case_seconds'] = $sw.Elapsed.TotalSeconds
          if ([double]$row['case_seconds'] -gt 10) {
            throw "Boundary exceeded 10s: $label/$mode/$id ($($row['case_seconds']))"
          }
          $rows += $row
        }
      }
    }
    $report = Join-Path $run 'boundary.json'
    Save-Json $report ([ordered]@{ identity = $identity; rows = $rows; elapsed_seconds = $wall.Elapsed.TotalSeconds })
    Write-Output $report
    return
  }

  if ($Phase -eq 'Fallback') {
    # Start from the enabled B cold master; deploy disabled, missing, bad-size and
    # bad-hash states on independent profile copies and compare with A0/A1 pools.
    $aPool = @()
    $aProfile = Join-Path $run 'a1-pool'
    $aLogDir = Join-Path $run 'logs-a1-sentence'
    Copy-Profile (Join-Path $Root 'a1-cold') $aProfile
    try { $aPool = @(Read-Probe $builds['a1'] $aProfile 'sentence' (Join-Path $run 'a1-sentence.log') '' $aLogDir) }
    finally { Remove-OwnedDir $aProfile $run }

    $bLogProfile = Join-Path $run 'b-grammar-pool'
    $bLogDir = Join-Path $run 'logs-b-sentence'
    Copy-Profile (Join-Path $Root 'b-cold') $bLogProfile
    $bLogRows = @()
    try {
      $bLogRows = @(Read-Probe $builds.b $bLogProfile 'sentence' (Join-Path $run 'b-grammar-sentence.log') '' $bLogDir)
      $bGramDiff = @()
      foreach ($r in $aPool) {
        $o = Find-Row $bLogRows ([string]$r['id'])
        if ($r['first'] -cne $o['first'] -or [int]$r['text_rank'] -ne [int]$o['text_rank']) { $bGramDiff += $r['id'] }
      }
    } finally { Remove-OwnedDir $bLogProfile $run }
    $readLogs = { param([string]$Dir)
      ((Get-ChildItem -LiteralPath $Dir -File -ErrorAction SilentlyContinue | ForEach-Object {
        Get-Content -Raw -LiteralPath $_.FullName }) -join "`n")
    }
    $bLogText = & $readLogs $bLogDir
    $aLogText = & $readLogs $aLogDir
    $bGramDbLoad = @($bLogText -split "`n" | Where-Object { $_ -match 'gram_db\.cc:\d+\] loading gram db:' }).Count
    $bGramDbArray = @($bLogText -split "`n" | Where-Object { $_ -match 'gram_db\.cc:\d+\] found double array image of size' }).Count
    $aGramDbLoad = @($aLogText -split "`n" | Where-Object { $_ -match 'gram_db\.cc:\d+\] loading gram db:' }).Count
    $bTop5DiffCount = 0
    foreach ($r in $aPool) {
      $o = Find-Row $bLogRows ([string]$r['id'])
      if (($r['top5'] -join '|') -cne ($o['top5'] -join '|')) { ++$bTop5DiffCount }
    }
    $modelLoadEvidence = [ordered]@{
      b_gramdb_loading_count = $bGramDbLoad
      b_gramdb_array_count = $bGramDbArray
      b_log_use_grammar = $bLogText.Contains('use grammar:')
      b_log_failed_gram = $bLogText.Contains('failed to load grammar database')
      a1_gramdb_loading_count = $aGramDbLoad
      b_diff_ids_vs_A1 = $bGramDiff
      b_top5_diff_count_vs_A1 = $bTop5DiffCount
      ok = ($bGramDbLoad -gt 0 -and $bGramDbArray -gt 0 -and
        $bLogText.Contains('use grammar:') -and
        (-not $bLogText.Contains('failed to load grammar database')) -and
        ($aGramDbLoad -eq 0) -and ($bGramDiff.Count -gt 0 -or $bTop5DiffCount -gt 0))
    }

    $badSize = Join-Path $run 'bad-size.gram'
    [IO.File]::WriteAllBytes($badSize, (New-Object byte[] 1024))
    $badHash = Join-Path $run 'bad-hash.gram'
    $fs = [IO.File]::Open($badHash, [IO.FileMode]::CreateNew)
    $magic = [Text.Encoding]::ASCII.GetBytes('Rime::Grammar/1.0')
    $fs.Write($magic, 0, $magic.Length)
    $fs.SetLength([int64](Get-Item -LiteralPath $GrammarModel).Length)
    $fs.Close()

    $cases = @(
      @{ id = 'disable'; mode = 'disabled'; model = '' },
      @{ id = 'missing-dir'; mode = 'enabled'; model = (Join-Path $run 'no-model-dir') },
      @{ id = 'missing-file'; mode = 'enabled'; model = (Join-Path $run 'no-model-dir/wanxiang-lts-zh-hans.gram') },
      @{ id = 'bad-size'; mode = 'enabled'; model = $badSize },
      @{ id = 'bad-hash'; mode = 'enabled'; model = $badHash }
    )
    $outCases = [ordered]@{}
    foreach ($c in $cases) {
      $profile = Join-Path $run "case-$($c.id)"
      Copy-Profile (Join-Path $Root 'b-cold') $profile
      $bMod = [ordered]@{ path = $builds.b.path; grammar_mode = $c.mode; grammar_model = [string]$c.model }
      $deploy = Deploy-Profile $bMod $profile (Join-Path $run "$($c.id)-deploy.log")
      $poolCopy = Join-Path $run "case-$($c.id)-pool"
      Copy-Profile $profile $poolCopy
      try {
        $pool = @(Read-Probe $builds.b $poolCopy 'sentence' (Join-Path $run "$($c.id)-pool.log"))
      } finally { Remove-OwnedDir $poolCopy $run }
      $countCopy = Join-Path $run "case-$($c.id)-count"
      Copy-Profile $profile $countCopy
      try { $counts = @(Read-Probe $builds.b $countCopy 'counts' (Join-Path $run "$($c.id)-count.log")) }
      finally { Remove-OwnedDir $countCopy $run }
      Assert-Counts $counts $false
      $diffIds = @()
      foreach ($r in $aPool) {
        $o = Find-Row $pool ([string]$r['id'])
        if ($r['first'] -cne $o['first'] -or [int]$r['text_rank'] -ne [int]$o['text_rank']) { $diffIds += $r['id'] }
      }
      $compiled = Get-Content -Raw -LiteralPath (Join-Path $profile 'build/autoime_pinyin.schema.yaml')
      $outCases[$c.id] = [ordered]@{
        deploy = $deploy
        yaml_present = $deploy.yaml_present
        pool_diff_ids_vs_A1 = $diffIds
        pool_identical_to_A1 = ($diffIds.Count -eq 0)
        compiled_has_language = [regex]::IsMatch($compiled, '(?m)^\s*language:\s*\S+')
      }
    }

    # Also check post-B corruption with env cleared on next process restart:
    # persistence still points at missing model -> continues A fallback.
    $persistProfile = Join-Path $run 'persist-restart'
    Copy-Profile (Join-Path $Root 'b-cold') $persistProfile
    $modOverride = [ordered]@{ path = $builds.b.path; grammar_mode = 'enabled'; grammar_model = (Join-Path $run 'no-model-dir') }
    $null = Deploy-Profile $modOverride $persistProfile (Join-Path $run 'persist-missing-deploy.log')
    $restartCopy = Join-Path $run 'persist-restart-copy'
    Copy-Profile $persistProfile $restartCopy
    $savedE = $env:AUTOIME_GRAMMAR_ENABLE
    $savedM = $env:AUTOIME_GRAMMAR_MODEL
    try {
      Use-Build $builds.b $restartCopy
      Remove-Item Env:AUTOIME_GRAMMAR_ENABLE -ErrorAction SilentlyContinue
      Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue
      & $Probe --resources-dir "$($builds.b.path)/resources" --user-data-dir $restartCopy `
        --quality-cases $corpusPath --quality-phase sentence *> (Join-Path $run 'persist-restart-probe.log')
      if ($LASTEXITCODE -ne 0) { throw "Restart probe failed: $LASTEXITCODE" }
      $restartRows = @(Get-Content -LiteralPath (Join-Path $run 'persist-restart-probe.log') -Encoding utf8 |
        Where-Object { $_.StartsWith('QUALITY_ROW ') } | ForEach-Object { $_.Substring(12) | ConvertFrom-Json -AsHashtable })
    } finally {
      [Environment]::SetEnvironmentVariable('AUTOIME_GRAMMAR_ENABLE', $savedE)
      [Environment]::SetEnvironmentVariable('AUTOIME_GRAMMAR_MODEL', $savedM)
    }
    $restartDiff = @()
    foreach ($r in $aPool) {
      $o = Find-Row $restartRows ([string]$r['id'])
      if ($r['first'] -cne $o['first'] -or [int]$r['text_rank'] -ne [int]$o['text_rank']) { $restartDiff += $r['id'] }
    }

    $ok = $true
    foreach ($key in $outCases.Keys) { $ok = $ok -and [bool]$outCases[$key].pool_identical_to_A1 -and (-not $outCases[$key].yaml_present) }
    $ok = $ok -and ($outCases['missing-file'].deploy.grammar_detail -eq 'missing' -or $outCases['missing-dir'].deploy.grammar_detail -eq 'missing')
    $ok = $ok -and ($outCases['bad-size'].deploy.grammar_detail -eq 'model-size-mismatch')
    $ok = $ok -and ($outCases['bad-hash'].deploy.grammar_detail -eq 'model-sha256-mismatch')
    $ok = $ok -and ($restartDiff.Count -eq 0) -and [bool]$modelLoadEvidence.ok
    $result = [ordered]@{
      identity = $identity; cases = $outCases; model_load_evidence = $modelLoadEvidence
      restart_without_env_pool_identical_to_A1 = ($restartDiff.Count -eq 0)
      ok = $ok; elapsed_seconds = $wall.Elapsed.TotalSeconds
    }
    Save-Json (Join-Path $run 'fallback.json') $result
    Write-Output (Join-Path $run 'fallback.json')
    if (-not $ok) { throw "Fallback verification failed; see $run/fallback.json" }
    return
  }

  if ($Phase -eq 'Upgrade') {
    $results = [ordered]@{}
    foreach ($mode in 'b-grammar', 'b-missing-fallback') {
      $profile = Join-Path $run "upgrade-$mode"
      Copy-Profile (Join-Path $Root 'a0-learned') $profile
      $bMod = if ($mode -eq 'b-grammar') { $builds.b } else {
        [ordered]@{ path = $builds.b.path; grammar_mode = 'enabled'; grammar_model = (Join-Path $run 'missing-model-dir') }
      }
      $deploy = Deploy-Profile $bMod $profile (Join-Path $run "$mode-deploy.log")
      $countsCopy = Join-Path $run "$mode-counts"
      Copy-Profile $profile $countsCopy
      $counts = Read-Probe $builds.b $countsCopy 'counts' (Join-Path $run "$mode-counts.log")
      Assert-Counts $counts $true
      Remove-OwnedDir $countsCopy $run
      $commitRows = @{}
      foreach ($cid in 'prot-container', 'learn-mohe') {
        $one = Join-Path $run "$mode-commit-$cid"
        Copy-Profile $profile $one
        try {
          $oneRows = @(Read-Probe $builds.b $one 'commit' (Join-Path $run "$mode-$cid.log") $cid)
          $commitRows[$cid] = $oneRows[0]
        } finally { Remove-OwnedDir $one $run }
      }
      $results[$mode] = [ordered]@{
        deploy = $deploy
        counts_preserved = $true
        container_commit_ok = [bool]$commitRows['prot-container']['attempts'][0]['success']
        mohe_commit_ok = [bool]$commitRows['learn-mohe']['attempts'][0]['success']
        mohe_confirmations = [int]$commitRows['learn-mohe']['attempts'][0]['confirmations']
      }
    }
    $ok = $results['b-grammar'].deploy.grammar_state -eq 'ready' -and
      $results['b-grammar'].container_commit_ok -and $results['b-grammar'].mohe_commit_ok -and
      $results['b-missing-fallback'].deploy.grammar_state -eq 'missing' -and
      -not $results['b-missing-fallback'].deploy.yaml_present -and
      $results['b-missing-fallback'].container_commit_ok -and $results['b-missing-fallback'].mohe_commit_ok
    $result = [ordered]@{ identity = $identity; modes = $results; ok = $ok; elapsed_seconds = $wall.Elapsed.TotalSeconds }
    Save-Json (Join-Path $run 'upgrade.json') $result
    Write-Output (Join-Path $run 'upgrade.json')
    if (-not $ok) { throw "Upgrade checks failed; see $run/upgrade.json" }
    return
  }

  function Measure-SharedLatency($Build, [string]$Tag) {
    Use-Build $Build (Join-Path $run "$Tag-unused-profile")
    $logDir = Join-Path $run "logs-shared-$Tag"
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
    $env:AUTOIME_RIME_LOG_DIR = $logDir
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $proc = Start-Process -FilePath $SharedProbe -ArgumentList @(
      '--engine', (Join-Path $Build.path 'autoime_engine.exe'),
      '--resources-dir', (Join-Path $Build.path 'resources')
    ) -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $run "$Tag-shared.log") `
      -RedirectStandardError (Join-Path $run "$Tag-shared.err.log")
    $maxWs = 0L
    $maxPeak = 0L
    while (-not $proc.HasExited) {
      foreach ($p in (Get-CimInstance Win32_Process -Filter "Name='autoime_engine.exe'" -ErrorAction SilentlyContinue |
          Where-Object { $_.ParentProcessId -eq $proc.Id })) {
        $gp = Get-Process -Id $p.ProcessId -ErrorAction SilentlyContinue
        if ($gp) {
          if ($gp.WorkingSet64 -gt $maxWs) { $maxWs = $gp.WorkingSet64 }
          if ($gp.PeakWorkingSet64 -gt $maxPeak) { $maxPeak = $gp.PeakWorkingSet64 }
        }
      }
      Start-Sleep -Milliseconds 100
    }
    $sw.Stop()
    if (-not $proc.WaitForExit(5000)) {
      Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
      throw "shared probe did not exit cleanly for $Tag"
    }
    $outText = Get-Content -LiteralPath (Join-Path $run "$Tag-shared.log") -Raw
    $p50 = 0.0; $p95 = 0.0
    if ($outText -match 'ipc_key_to_snapshot_latency=([A-Z]+)\s+ms=[0-9.]+\s+detail:\s+n=(\d+)\s+p50=([0-9.]+)ms\s+p95=([0-9.]+)ms') {
      $latPass = $Matches[1] -eq 'PASS'
      $latN = [int]$Matches[2]
      $p50 = [double]$Matches[3]
      $p95 = [double]$Matches[4]
    } else {
      throw "Could not parse ipc_key_to_snapshot_latency from $Tag-shared.log"
    }
    $fails = @([regex]::Matches($outText, 'RESULT ([a-z0-9_]+)=FAIL') | ForEach-Object { $_.Groups[1].Value })
    $logs = (Get-ChildItem -LiteralPath $logDir -File -ErrorAction SilentlyContinue | ForEach-Object {
      Get-Content -Raw -LiteralPath $_.FullName }) -join "`n"
    return [ordered]@{
      p50_ms = $p50; p95_ms = $p95; samples = $latN; latency_pass = $latPass
      owner_max_working_set_mb = [math]::Round($maxWs / 1048576.0, 3)
      owner_peak_working_set_mb = [math]::Round($maxPeak / 1048576.0, 3)
      log_loaded_gram = [regex]::IsMatch($logs, 'gram_db\.cc:\d+\] loading gram db:')
      suite_all_pass = ($fails.Count -eq 0); failed_checks = $fails
      wall_seconds = [math]::Round($sw.Elapsed.TotalSeconds, 3)
    }
  }

  # Replay phase: A0/A1/B x cold/learned pool and commit matrix plus latency/memory.
  $reuseDir = ''
  if ($ExistingRunDir) {
    $reuseDir = (Resolve-Path -LiteralPath $ExistingRunDir).Path
    if (-not $reuseDir.StartsWith($Root + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
      throw "ExistingRunDir must be inside Root: $reuseDir"
    }
  }
  function Read-RowsLog([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Missing replay log: $Path" }
    $rows = @(Get-Content -LiteralPath $Path -Encoding utf8 |
      Where-Object { $_.StartsWith('QUALITY_ROW ', [StringComparison]::Ordinal) } |
      ForEach-Object { $_.Substring(12) | ConvertFrom-Json -AsHashtable })
    if ($rows.Count -eq 0 -or @($rows | Where-Object { -not $_.valid }).Count -gt 0) {
      throw "Invalid or empty replay log: $Path"
    }
    return $rows
  }

  $states = [ordered]@{}
  foreach ($label in 'a0', 'a1', 'b') {
    $build = $builds[$label]
    foreach ($kind in 'cold', 'learned') {
      $state = "$label-$kind"
      $source = Join-Path $Root $state
      $poolRows = @()
      $commits = @()
      $poolWallSeconds = 0.0
      if ($reuseDir) {
        foreach ($r in (Read-RowsLog (Join-Path $reuseDir "$state-pool.log"))) {
          if ($r['status'] -eq 'skipped') { continue }
          if ([double]$r['ms'] -gt 10000) { throw "Reused pool probe ms >10s: $state/$($r['id'])" }
          $r['group'] = (Find-Row $corpus.cases ([string]$r['id']))['group']
          $poolRows += $r
        }
        $commitIds = if ($Case) { @($Case) } else { @($corpus.cases.id) }
        foreach ($id in $commitIds) {
          $rr = @(Read-RowsLog (Join-Path $reuseDir "$state-commit-$id.log"))
          if ($rr.Count -ne 1 -or $rr[0]['attempts'].Count -eq 0) { throw "Invalid reused commit row: $state/$id" }
          if ([double]$rr[0]['ms'] -gt 10000) { throw "Reused commit probe ms >10s: $state/$id" }
          $commits += $rr[0]
        }
      } else {
        $poolProfile = Join-Path $run "$state-pool"
        $poolWatch = [Diagnostics.Stopwatch]::StartNew()
        try {
          Copy-Profile $source $poolProfile
          $allPool = Read-Probe $build $poolProfile 'sentence' (Join-Path $run "$state-pool.log")
        } finally {
          Remove-OwnedDir $poolProfile $run
          $poolWatch.Stop()
        }
        $poolWallSeconds = [math]::Round($poolWatch.Elapsed.TotalSeconds, 3)
        foreach ($r in $allPool) {
          if ($r['status'] -eq 'skipped') { continue }
          $r['case_seconds'] = [double]$r['ms'] / 1000.0
          $r['group'] = (Find-Row $corpus.cases ([string]$r['id']))['group']
          if ([double]$r['case_seconds'] -gt 10) { throw "Pool case >10s: $state/$($r['id'])" }
          $poolRows += $r
        }
        $commitIds = if ($Case) { @($Case) } else { @($corpus.cases.id) }
        foreach ($id in $commitIds) {
          $sw = [Diagnostics.Stopwatch]::StartNew()
          $profile = Join-Path $run "$state-commit-$id"
          try {
            Copy-Profile $source $profile
            $r = @(Read-Probe $build $profile 'commit' (Join-Path $run "$state-commit-$id.log") $id)[0]
          } finally {
            Remove-OwnedDir $profile $run
          }
          $sw.Stop()
          $r['case_seconds'] = $sw.Elapsed.TotalSeconds
          if ([double]$r['case_seconds'] -gt 10) { throw "Commit case >10s: $state/$id ($($r['case_seconds']))" }
          $commits += $r
        }
      }
      $states[$state] = [ordered]@{
        pool = $poolRows
        commits = $commits
        pool_session_wall_seconds = $poolWallSeconds
        max_pool_probe_ms = [math]::Round((($poolRows | ForEach-Object { [double]$_['ms'] } | Measure-Object -Maximum).Maximum), 3)
        max_commit_probe_ms = [math]::Round((($commits | ForEach-Object { [double]$_['ms'] } | Measure-Object -Maximum).Maximum), 3)
        mean_pool_peak_ws_mb = [math]::Round((($poolRows | ForEach-Object { [double]$_['peak_working_set_mb'] } | Measure-Object -Average).Average), 3)
        mean_pool_working_set_mb = [math]::Round((($poolRows | ForEach-Object { [double]$_['working_set_mb'] } | Measure-Object -Average).Average), 3)
        commit_success_count = @($commits | Where-Object { $_.attempts[0]['success'] }).Count
        commit_total_count = $commits.Count
      }
    }
  }

  $latencyRunMap = [ordered]@{}
  foreach ($label in 'a0', 'a1', 'b') {
    $runsList = @()
    if ($LatencyRuns -gt 0) {
      for ($r = 1; $r -le $LatencyRuns; ++$r) {
        $runsList += ,(Measure-SharedLatency $builds[$label] "$label-lat-$r")
      }
    } else {
      if (-not $LatencyLogDir) { $LatencyLogDir = $reuseDir }
      if (-not $LatencyLogDir) { throw 'LatencyRuns 0 requires latency log dir' }
      foreach ($r in 1, 2, 3) {
        $slog = Get-Content -Raw -LiteralPath (Join-Path $LatencyLogDir "$label-lat-$r-shared.log")
        $m = [regex]::Match($slog, 'ipc_key_to_snapshot_latency=([A-Z]+)\s+ms=[0-9.]+\s+detail:\s+n=(\d+)\s+p50=([0-9.]+)ms\s+p95=([0-9.]+)ms')
        if (-not $m.Success) { throw "No saved latency log for $label run $r" }
        $logsDir = Join-Path $LatencyLogDir "logs-shared-$label-lat-$r"
        $ltxt = (Get-ChildItem -LiteralPath $logsDir -File | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
        $runsList += ,[ordered]@{
          p50_ms = [double]$m.Groups[3].Value; p95_ms = [double]$m.Groups[4].Value
          samples = [int]$m.Groups[2].Value; latency_pass = ($m.Groups[1].Value -eq 'PASS')
          owner_max_working_set_mb = 0.0; owner_peak_working_set_mb = 0.0
          log_loaded_gram = [regex]::IsMatch($ltxt, 'gram_db\.cc:\d+\] loading gram db:')
          suite_all_pass = (-not $slog.Contains('=FAIL')); failed_checks = @(); wall_seconds = 0.0
        }
      }
    }
    $latencyRunMap[$label] = $runsList
  }
  $latency = [ordered]@{}
  foreach ($label in 'a0', 'a1', 'b') {
    $runs = $latencyRunMap[$label]
    $p95s = @($runs | ForEach-Object { [double]$_['p95_ms'] })
    $p50s = @($runs | ForEach-Object { [double]$_['p50_ms'] })
    $expectGram = ($label -eq 'b')
    $gramMatch = @($runs | Where-Object { [bool]$_['log_loaded_gram'] -eq $expectGram }).Count -eq $runs.Count
    $latency[$label] = [ordered]@{
      run_count = $runs.Count
      p95_values_ms = $p95s
      p50_values_ms = $p50s
      p95_min_ms = [math]::Round(($p95s | Measure-Object -Minimum).Minimum, 3)
      p95_max_ms = [math]::Round(($p95s | Measure-Object -Maximum).Maximum, 3)
      p50_mean_ms = [math]::Round(($p50s | Measure-Object -Average).Average, 3)
      latency_all_pass = (@($runs | Where-Object { -not $_['latency_pass'] }).Count -eq 0) -and ($p95s | Measure-Object -Maximum).Maximum -le 10.0
      suite_all_pass_all_runs = (@($runs | Where-Object { -not $_['suite_all_pass'] }).Count -eq 0)
      owner_max_working_set_mb_max = ($runs | ForEach-Object { [double]$_['owner_max_working_set_mb'] } | Measure-Object -Maximum).Maximum
      owner_peak_working_set_mb_max = ($runs | ForEach-Object { [double]$_['owner_peak_working_set_mb'] } | Measure-Object -Maximum).Maximum
      model_load_log_matches_expectation = $gramMatch
      raw_runs = $runs
    }
  }

  $evalGroups = @('long-sentence', 'context-homophone')
  function Get-RowOrNull($Rows, [string]$Id) {
    foreach ($item in $Rows) { if ([string]$item['id'] -ceq $Id) { return $item } }
    return $null
  }
  function Compare-Pools($Before, $After, [string[]]$OnlyIds = @()) {
    $pairs = @()
    foreach ($r in $Before) {
      if ($OnlyIds.Count -gt 0 -and $r['id'] -cnotin $OnlyIds) { continue }
      $afterRow = Get-RowOrNull $After ([string]$r['id'])
      if ($null -ne $afterRow) { $pairs += ,@($r, $afterRow) }
    }
    $top1B = 0; $top1A = 0; $top5B = 0; $top5A = 0
    $rankDiffs = 0
    $gains1 = @(); $lost1 = @(); $gains5 = @(); $lost5 = @(); $changed = @()
    foreach ($pair in $pairs) {
      $b = $pair[0]; $a = $pair[1]
      $bt1 = ([int]$b['text_rank'] -eq 1); $at1 = ([int]$a['text_rank'] -eq 1)
      $bt5 = [bool]$b['top5_hit']; $at5 = [bool]$a['top5_hit']
      if ($bt1) { ++$top1B }; if ($at1) { ++$top1A }
      if ($bt5) { ++$top5B }; if ($at5) { ++$top5A }
      if ($at1 -and -not $bt1) { $gains1 += $b['id'] }
      if ($bt1 -and -not $at1) { $lost1 += $b['id'] }
      if ($at5 -and -not $bt5) { $gains5 += $b['id'] }
      if ($bt5 -and -not $at5) { $lost5 += $b['id'] }
      if ($b['first'] -cne $a['first']) { $changed += $b['id'] }
      if ([int]$b['text_rank'] -ne [int]$a['text_rank']) { ++$rankDiffs }
    }
    $denom = $top1B
    return [ordered]@{
      compared = $pairs.Count
      top1_before = $top1B; top1_after = $top1A; top1_net_gain = $top1A - $top1B
      top5_before = $top5B; top5_after = $top5A; top5_net_gain = $top5A - $top5B
      top1_gained = $gains1; top1_lost = $lost1
      top5_gained = $gains5; top5_lost = $lost5
      mischange_count = $lost1.Count
      mischange_denominator = $denom
      mischange_rate = if ($denom -gt 0) { [math]::Round($lost1.Count / $denom, 4) } else { 0.0 }
      changed_top1_count = $changed.Count
      text_rank_diff_count = $rankDiffs
      changed_top1_ids = $changed
    }
  }

  function Test-ProtectedPass($StateData, [string]$Id) {
    $entry = Find-Row $corpus.cases $Id
    if ([string]$entry['form'] -in @('raw', 'segmented', 'cancel')) {
      $cr = Get-RowOrNull $StateData.commits $Id
      if ($null -eq $cr) { return $false }
      return [bool]$cr['attempts'][0]['success']
    }
    $r = Get-RowOrNull $StateData.pool $Id
    if ($null -eq $r) { return $false }
    if ([string]$entry['match'] -ceq 'text') { return ([int]$r['text_rank'] -in 1..5) }
    return [bool]$r['top5_hit']
  }

  $protectedColdReg = @()
  foreach ($pidValue in @($corpus.assertions.cold_protected_ids)) {
    if ((Test-ProtectedPass $states['a0-cold'] $pidValue) -and -not (Test-ProtectedPass $states['b-cold'] $pidValue)) {
      $protectedColdReg += $pidValue
    }
  }
  $protectedLearnedReg = @()
  foreach ($pidValue in @($corpus.assertions.cold_protected_ids) + @($corpus.assertions.learned_only_ids)) {
    if ((Test-ProtectedPass $states['a0-learned'] $pidValue) -and -not (Test-ProtectedPass $states['b-learned'] $pidValue)) {
      $protectedLearnedReg += $pidValue
    }
  }

  $groupTable = [ordered]@{}
  $groups = @($corpus.cases | ForEach-Object { [string]$_['group'] } | Sort-Object -Unique)
  foreach ($g in $groups) {
    $bPool = @($states['b-cold'].pool | Where-Object { $_['group'] -ceq $g })
    $basePool = @($states['a0-cold'].pool | Where-Object { $_['group'] -ceq $g })
    $groupTable[$g] = [ordered]@{
      count = $bPool.Count
      a0_top1 = @($basePool | Where-Object { [int]$_['text_rank'] -eq 1 }).Count
      b_top1 = @($bPool | Where-Object { [int]$_['text_rank'] -eq 1 }).Count
      a0_top5 = @($basePool | Where-Object { [bool]$_['top5_hit'] }).Count
      b_top5 = @($bPool | Where-Object { [bool]$_['top5_hit'] }).Count
    }
  }

  $evalIds = @($corpus.cases | Where-Object { $_.group -cin $evalGroups } | ForEach-Object { [string]$_.id })
  $cmpEvalBA0 = Compare-Pools $states['a0-cold'].pool $states['b-cold'].pool $evalIds
  $cmpAllBA0 = Compare-Pools $states['a0-cold'].pool $states['b-cold'].pool
  $cmpEvalBA1 = Compare-Pools $states['a1-cold'].pool $states['b-cold'].pool $evalIds
  $cmpA1vsA0 = Compare-Pools $states['a0-cold'].pool $states['a1-cold'].pool

  $abCommitDiffs = @()
  $fewerConfIds = @(); $moreConfIds = @()
  $confSumA0 = 0; $confSumB = 0; $confPairs = 0
  foreach ($cid in $corpus.cases.id) {
    $ca = (Find-Row $states['a0-cold'].commits $cid).attempts[0]
    $cb = (Find-Row $states['b-cold'].commits $cid).attempts[0]
    if ($ca.text -cne $cb.text -or [int]$ca.confirmations -ne [int]$cb.confirmations -or
        [bool]$ca.success -ne [bool]$cb.success) { $abCommitDiffs += $cid }
    if ($ca.success -and $cb.success) {
      $confSumA0 += [int]$ca.confirmations
      $confSumB += [int]$cb.confirmations
      ++$confPairs
      if ([int]$cb.confirmations -lt [int]$ca.confirmations) { $fewerConfIds += $cid }
      elseif ([int]$cb.confirmations -gt [int]$ca.confirmations) { $moreConfIds += $cid }
    }
  }

  $enableRecommended = ([int]$cmpEvalBA0.top1_net_gain -gt 0) -and
    ([int]$cmpEvalBA0.top5_net_gain -ge 0) -and ($protectedColdReg.Count -eq 0) -and
    ($protectedLearnedReg.Count -eq 0) -and [bool]$latency['b'].latency_all_pass -and
    [bool]$latency['b'].model_load_log_matches_expectation -and
    ([bool]$latency['a0'].model_load_log_matches_expectation)
  $summary = [ordered]@{
    eval_ids = $evalIds
    compare_b_vs_a0_eval = $cmpEvalBA0
    compare_b_vs_a0_all_cold = $cmpAllBA0
    compare_b_vs_a1_eval = $cmpEvalBA1
    compare_a1_vs_a0_cold = $cmpA1vsA0
    a1_disabled_matches_a0_pool = ([int]$cmpA1vsA0.changed_top1_count -eq 0 -and [int]$cmpA1vsA0.text_rank_diff_count -eq 0 -and $cmpA1vsA0.top5_gained.Count -eq 0 -and $cmpA1vsA0.top5_lost.Count -eq 0)
    group_table_cold = $groupTable
    protected_cold_regressions = $protectedColdReg
    protected_learned_regressions = $protectedLearnedReg
    commit_success = [ordered]@{
      a0_cold = $states['a0-cold'].commit_success_count
      a1_cold = $states['a1-cold'].commit_success_count
      b_cold = $states['b-cold'].commit_success_count
      a0_learned = $states['a0-learned'].commit_success_count
      b_learned = $states['b-learned'].commit_success_count
      total = $states['b-cold'].commit_total_count
    }
    confirmations_on_both_success_cold = [ordered]@{
      compared_cases = $confPairs
      sum_a0 = $confSumA0; sum_b = $confSumB
      fewer_ids = $fewerConfIds; more_ids = $moreConfIds
    }
    cold_commit_diffs_b_vs_a0 = $abCommitDiffs
    latency_section7 = $latency
    memory_pool = [ordered]@{
      a0_mean_working_set_mb = $states['a0-cold'].mean_pool_working_set_mb
      a1_mean_working_set_mb = $states['a1-cold'].mean_pool_working_set_mb
      b_mean_working_set_mb = $states['b-cold'].mean_pool_working_set_mb
      a0_mean_peak_ws_mb = $states['a0-cold'].mean_pool_peak_ws_mb
      b_mean_peak_ws_mb = $states['b-cold'].mean_pool_peak_ws_mb
    }
    enable_recommended = $enableRecommended
  }
  $result = [ordered]@{
    identity = $identity
    runner_script_sha256 = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash
    evidence_mode = if ($reuseDir) { 'reused-validated-raw-probe-rows-same-identity-plus-fresh-latency' } else { 'fresh-full-run' }
    reused_probe_logs_from = $reuseDir
    summary = $summary; states = $states
    elapsed_seconds = $wall.Elapsed.TotalSeconds
  }
  $report = Join-Path $run 'matrix.json'
  Save-Json $report $result
  Write-Output $report
  Write-Output ($summary | ConvertTo-Json -Depth 8 -Compress)
  if (-not [bool]$summary.a1_disabled_matches_a0_pool) {
    throw "A1 (disabled) pool changed relative to A0 baseline; see $report"
  }
  return
} finally {
  foreach ($key in $variables) {
    [Environment]::SetEnvironmentVariable($key, $previous[$key])
  }
}
