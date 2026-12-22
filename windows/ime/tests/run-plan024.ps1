#Requires -Version 7.0
# PLAN-024 long-sentence boundary and grammar A/B runner.
# Build layout: rime.dll, data/, autoime_engine.exe, autoime_deploy.exe, resources/.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'Boundary', 'Replay', 'Upgrade')][string]$Phase,
  [Parameter(Mandatory)][string]$BaselineBuild,
  [string]$CandidateBuild = '',
  [string]$CandidateRevision = '',
  [Parameter(Mandatory)][string]$Root,
  [string]$Probe = "$PSScriptRoot/../../probe/build/rime_probe.exe",
  [ValidatePattern('^[a-z0-9-]+$')][string]$Case,
  [switch]$SkipAbAssertions
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$wall = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path "$PSScriptRoot/../../..").Path
$corpusPath = Join-Path $repo 'shared/tests/long-sentences.json'
$corpus = Get-Content -Raw -LiteralPath $corpusPath | ConvertFrom-Json -AsHashtable
$manifest = Get-Content -Raw -LiteralPath (Join-Path $repo 'windows/installer/bundle-manifest.json') |
  ConvertFrom-Json
if (-not $CandidateBuild) { $CandidateBuild = $BaselineBuild }
if (-not $CandidateRevision) { $CandidateRevision = [string]$corpus.frozen_baseline_revision }
$Probe = (Resolve-Path -LiteralPath $Probe).Path
$Root = [IO.Path]::GetFullPath($Root)
$profileHome = Join-Path $env:LOCALAPPDATA 'AutoIME'
if ($Root.StartsWith($profileHome, [StringComparison]::OrdinalIgnoreCase) -or
    $Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Use a separate scratch directory outside the checkout and user profile'
}
if ($Case) {
  $allIds = @($corpus.cases.id) + @($corpus.boundary_cases.id)
  if ($Case -cnotin $allIds) { throw "Unknown case id: $Case" }
}

function Get-Build([string]$Path, [string]$Revision) {
  $path = (Resolve-Path -LiteralPath $Path).Path
  $hashes = [ordered]@{}
  foreach ($entry in $manifest.files) {
    $full = Join-Path $path $entry.dest
    $hash = (Get-FileHash -LiteralPath $full).Hash
    if ($hash -cne $entry.sha256) { throw "Bundle hash mismatch: $full" }
    $hashes[$entry.dest] = $hash
  }
  foreach ($file in 'autoime_engine.exe', 'autoime_deploy.exe') {
    $hashes[$file] = (Get-FileHash -LiteralPath (Join-Path $path $file)).Hash
  }
  foreach ($file in (Get-ChildItem -LiteralPath "$path/resources" -File -Recurse | Sort-Object FullName)) {
    $relative = [IO.Path]::GetRelativePath($path, $file.FullName).Replace('\', '/')
    $hashes[$relative] = (Get-FileHash -LiteralPath $file.FullName).Hash
  }
  foreach ($file in (Get-ChildItem -LiteralPath "$path/data" -File -Filter '*.gram' -ErrorAction SilentlyContinue)) {
    $hashes["data/$($file.Name)"] = (Get-FileHash -LiteralPath $file.FullName).Hash
  }
  return [ordered]@{ path = $path; revision = $Revision; sha256 = $hashes }
}

function Use-Build($Build, [string]$Profile) {
  $env:AUTOIME_RIME_DLL = Join-Path $Build.path 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $Build.path 'data'
  $env:AUTOIME_ENGINE_EXE = Join-Path $Build.path 'autoime_engine.exe'
  $env:AUTOIME_RIME_SCHEMA = 'autoime_pinyin'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $Profile 'settings.ini'
  $env:AUTOIME_RIME_USER_DATA_DIR = $Profile
}

function Save-Json([string]$Path, $Value) {
  $Value | ConvertTo-Json -Depth 40 | Set-Content -LiteralPath $Path -Encoding utf8
}

function Seed-FixturePhrase([string]$Profile) {
  New-Item -ItemType Directory -Force -Path $Profile | Out-Null
  $template = Join-Path $script:currentResources 'custom_phrase.txt'
  $body = [IO.File]::ReadAllText($template)
  $extra = [string]$corpus.fixture.custom_phrase_extra_line
  if (-not $body.Contains($extra)) { $body = $body.TrimEnd("`r", "`n") + "`n" + $extra + "`n" }
  [IO.File]::WriteAllText((Join-Path $Profile 'custom_phrase.txt'), $body, [Text.UTF8Encoding]::new($false))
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

function Deploy-Profile($Build, [string]$Profile, [string]$Log, [switch]$SeedPhrase) {
  Use-Build $Build $Profile
  if ($SeedPhrase) {
    $script:currentResources = Join-Path $Build.path 'resources'
    Seed-FixturePhrase $Profile
  }
  $watch = [Diagnostics.Stopwatch]::StartNew()
  & (Join-Path $Build.path 'autoime_deploy.exe') --resources-dir (Join-Path $Build.path 'resources') `
    --user-data-dir $Profile *> $Log
  $code = $LASTEXITCODE
  $body = Get-Content -LiteralPath $Log -Raw
  if ($code -ne 0) { throw "Deploy exited $code ($Profile). See $Log`n$body" }
  return [ordered]@{ seconds = $watch.Elapsed.TotalSeconds; result = $body.Trim() }
}

function Read-Probe($Build, [string]$Profile, [string]$Action, [string]$Log,
                    [string]$Id = '', [string]$CustomPhase = '') {
  Use-Build $Build $Profile
  $phaseName = if ($CustomPhase) { $CustomPhase } else { $Action }
  $argsList = @('--resources-dir', (Join-Path $Build.path 'resources'),
    '--user-data-dir', $Profile, '--quality-cases', $corpusPath,
    '--quality-phase', $phaseName)
  if ($Id) { $argsList += @('--quality-case', $Id) }
  $errLog = "$Log.stderr"
  $pwatch = [Diagnostics.Stopwatch]::StartNew()
  $proc = Start-Process -FilePath $Probe -ArgumentList $argsList -PassThru `
    -WindowStyle Hidden -RedirectStandardOutput $Log -RedirectStandardError $errLog
  $finished = $proc.WaitForExit(30000)
  $pwatch.Stop()
  if (-not $finished) {
    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    $proc.WaitForExit()
    throw "$phaseName timed out after 30s. See $Log"
  }
  $code = $proc.ExitCode
  $lines = @(Get-Content -LiteralPath $Log -Encoding utf8)
  $teardownMs = 0.0
  foreach ($l in $lines) {
    if ($l.StartsWith('QUALITY_TEARDOWN ms=')) { $teardownMs = [double]$l.Substring(20) }
  }
  $rows = @($lines | Where-Object { $_.StartsWith('QUALITY_ROW ', [StringComparison]::Ordinal) } |
    ForEach-Object {
      $r = $_.Substring(12) | ConvertFrom-Json -AsHashtable
      $r['probe_wall_seconds'] = [math]::Round($pwatch.Elapsed.TotalSeconds, 6)
      $r['probe_teardown_ms'] = $teardownMs
      $r
    })
  if ($code -ne 0 -or $rows.Count -eq 0 -or ($rows | Where-Object { -not $_.valid })) {
    throw "$phaseName exited $code or invalid rows. See $Log"
  }
  return $rows
}

function Assert-Counts($Rows, [bool]$Learned) {
  foreach ($check in $corpus.learning_checks) {
    $row = @($Rows | Where-Object { $_.id -ceq $check.id })[0]
    if (-not $row) { throw "Missing learning check row: $($check.id)" }
    $want = if ($Learned) { [int]$check.expected } else { -1 }
    if ([int]$row.count -ne $want -or $row.reading -cne $check.reading -or $row.text -cne $check.target) {
      throw "Unexpected contribution for $($check.id): $($row.count), expected $want"
    }
  }
}

function Find-Row($Rows, [string]$Id) {
  $row = @($Rows | Where-Object { $_.id -ceq $Id })[0]
  if (-not $row) { throw "Missing row for $Id" }
  return $row
}

$builds = [ordered]@{
  baseline = Get-Build $BaselineBuild $CandidateRevision
  candidate = Get-Build $CandidateBuild $CandidateRevision
}
$identity = [ordered]@{
  corpus = (Get-FileHash -LiteralPath $corpusPath).Hash
  probe = (Get-FileHash -LiteralPath $Probe).Hash
  builds = $builds
}
$stamp = Join-Path $Root 'identity.json'
$variables = 'AUTOIME_RIME_DLL', 'AUTOIME_RIME_SHARED_DATA_DIR', 'AUTOIME_ENGINE_EXE',
  'AUTOIME_RIME_SCHEMA', 'AUTOIME_SETTINGS_FILE', 'AUTOIME_RIME_USER_DATA_DIR',
  'AUTOIME_GRAMMAR_ENABLE', 'AUTOIME_GRAMMAR_MODEL', 'AUTOIME_RIME_LOG_DIR'
$previous = @{}
foreach ($key in $variables) { $previous[$key] = [Environment]::GetEnvironmentVariable($key) }
try {
  if ($Phase -eq 'Prepare') {
    New-Item -ItemType Directory -Force -Path $Root | Out-Null
    $times = [ordered]@{}
    foreach ($label in 'baseline', 'candidate') {
      $build = $builds[$label]
      $cold = Join-Path $Root "$label-cold"
      $training = Join-Path $Root "$label-training"
      $learned = Join-Path $Root "$label-learned"
      $null = Remove-OwnedDir $cold $Root
      $null = Remove-OwnedDir $training $Root
      $null = Remove-OwnedDir $learned $Root
      $deploy = Deploy-Profile $build $cold (Join-Path $Root "$label-deploy.log") -SeedPhrase
      $coldCountsProfile = Join-Path $Root "$label-cold-counts"
      $null = Remove-OwnedDir $coldCountsProfile $Root
      Copy-Profile $cold $coldCountsProfile
      $coldCounts = Read-Probe $build $coldCountsProfile 'counts' (Join-Path $Root "$label-cold-counts.log")
      Assert-Counts $coldCounts $false
      Remove-OwnedDir $coldCountsProfile $Root
      $trainingWatch = [Diagnostics.Stopwatch]::StartNew()
      Copy-Profile $cold $training
      $trained = Read-Probe $build $training 'train' (Join-Path $Root "$label-training.log")
      if (@($trained).Count -ne $corpus.training.Count) { throw "Incomplete training rows for $label" }
      Copy-Profile $cold $learned $training
      Remove-OwnedDir $training $Root
      $learnedCountsProfile = Join-Path $Root "$label-learned-counts"
      $null = Remove-OwnedDir $learnedCountsProfile $Root
      Copy-Profile $learned $learnedCountsProfile
      $learnedCounts = Read-Probe $build $learnedCountsProfile 'counts' (Join-Path $Root "$label-learned-counts.log")
      Assert-Counts $learnedCounts $true
      Remove-OwnedDir $learnedCountsProfile $Root
      $times[$label] = @{
        deploy_seconds = $deploy.seconds
        deploy = $deploy.result
        train_and_copy_seconds = $trainingWatch.Elapsed.TotalSeconds
      }
    }
    foreach ($label in 'baseline', 'candidate') {
      foreach ($kind in 'cold', 'learned') {
        $master = Join-Path $Root "$label-$kind"
        $verify = Join-Path $Root "$label-$kind-stampcheck"
        $null = Remove-OwnedDir $verify $Root
        try {
          Copy-Profile $master $verify
          $null = Read-Probe $builds[$label] $verify 'rank' (Join-Path $Root "$label-$kind-stampcheck.log") 'ls-anchor'
        } finally {
          Remove-OwnedDir $verify $Root
        }
      }
    }
    Save-Json (Join-Path $Root 'prepare-times.json') $times
    Save-Json $stamp $identity
    Write-Output (Join-Path $Root 'prepare-times.json')
    return
  }

  $serialized = $identity | ConvertTo-Json -Depth 40
  if (-not (Test-Path -LiteralPath $stamp -PathType Leaf) -or
      (Get-Content -LiteralPath $stamp -Raw).Trim() -cne $serialized.Trim()) {
    throw 'Build identity changed or preparation missing. Run Prepare in a fresh scratch root.'
  }
  $run = (New-Item -ItemType Directory -Path (Join-Path $Root ("$Phase-" + [guid]::NewGuid().ToString('N')))).FullName

  if ($Phase -eq 'Boundary') {
    $ids = if ($Case) { @($Case) } else { @($corpus.boundary_cases.id) }
    $rows = @()
    $overruns = @()
    foreach ($id in $ids) {
      foreach ($label in 'baseline', 'candidate') {
        $build = $builds[$label]
        foreach ($mode in 'boundary', 'boundary-remote') {
          $watch = [Diagnostics.Stopwatch]::StartNew()
          $profile = Join-Path $run "$label-$mode-$id"
          $copySeconds = 0.0; $probeSeconds = 0.0; $cleanupSeconds = 0.0
          try {
            $copyWatch = [Diagnostics.Stopwatch]::StartNew()
            Copy-Profile (Join-Path $Root "$label-cold") $profile
            $copyWatch.Stop()
            $copySeconds = $copyWatch.Elapsed.TotalSeconds
            $probeStart = [Diagnostics.Stopwatch]::StartNew()
            $result = @(Read-Probe $build $profile 'boundary' (Join-Path $run "$label-$mode-$id.log") $id $mode)
            $probeStart.Stop()
            $probeSeconds = $probeStart.Elapsed.TotalSeconds
            if ($result.Count -ne 1) { throw "Expected one boundary row for $id" }
            $row = $result[0]
            $row['case_id'] = $id
            $row['label'] = $label
            $row['mode'] = $mode
          } finally {
            $cleanWatch = [Diagnostics.Stopwatch]::StartNew()
            Remove-OwnedDir $profile $run
            $cleanWatch.Stop()
            $cleanupSeconds = $cleanWatch.Elapsed.TotalSeconds
            $watch.Stop()
          }
          $row['copy_seconds'] = [math]::Round($copySeconds, 4)
          $row['probe_seconds'] = [math]::Round($probeSeconds, 4)
          $row['cleanup_seconds'] = [math]::Round($cleanupSeconds, 4)
          $row['case_seconds'] = [math]::Round($watch.Elapsed.TotalSeconds, 4)
          $rows += $row
          if ([double]$row['case_seconds'] -gt 10) {
            $overruns += "$label/$mode/${id}:$($row['case_seconds'])"
          }
        }
      }
    }
    $report = Join-Path $run 'boundary.json'
    Save-Json $report ([ordered]@{
      identity = $identity; rows = $rows; overruns = $overruns
      elapsed_seconds = $wall.Elapsed.TotalSeconds
    })
    Write-Output $report
    if ($overruns.Count -gt 0) { throw "Boundary overruns: $($overruns -join ', ')" }
    return
  }

  if ($Phase -eq 'Upgrade') {
    $profile = Join-Path $run 'profile'
    Copy-Profile (Join-Path $Root 'baseline-learned') $profile
    $deploy = Deploy-Profile $builds.candidate $profile (Join-Path $run 'deploy.log')
    $rankProfile = Join-Path $run 'rank-profile'
    Copy-Profile $profile $rankProfile
    $ranks = Read-Probe $builds.candidate $rankProfile 'rank' (Join-Path $run 'rank.log') 'learn-mohe'
    $counts = Read-Probe $builds.candidate $profile 'counts' (Join-Path $run 'counts.log')
    Assert-Counts $counts $true
    $commitProfile = Join-Path $run 'commit-profile'
    Copy-Profile $profile $commitProfile
    $commits = Read-Probe $builds.candidate $commitProfile 'commit' (Join-Path $run 'commit.log') 'prot-container'
    $attempt = $commits[0].attempts[0]
    $result = [ordered]@{
      identity = $identity
      deployment = $deploy
      ranks = $ranks
      attempts = @($attempt)
      counts = $counts
      mohe_rank = $ranks[0].menus[0].rank
      container_commit_ok = $attempt.success
      ok = ([bool]$attempt.success -and [int]$ranks[0].menus[0].rank -gt 0)
      elapsed_seconds = $wall.Elapsed.TotalSeconds
    }
    Save-Json (Join-Path $run 'upgrade.json') $result
    if (-not $result.ok) { throw "Upgrade verification failed; see $run/upgrade.json" }
    Write-Output (Join-Path $run 'upgrade.json')
    return
  }

  # Replay: candidate-pool observation ('sentence') plus commit matrix.
  $states = [ordered]@{ }
  foreach ($label in 'baseline', 'candidate') {
    $build = $builds[$label]
    foreach ($kind in 'cold', 'learned') {
      $state = "$label-$kind"
      $source = Join-Path $Root $state
      $rankProfile = Join-Path $run "$state-pool"
      $poolWatch = [Diagnostics.Stopwatch]::StartNew()
      try {
        Copy-Profile $source $rankProfile
        $allPool = Read-Probe $build $rankProfile 'sentence' (Join-Path $run "$state-pool.log")
      } finally {
        Remove-OwnedDir $rankProfile $run
      }
      $poolWallSeconds = $poolWatch.Elapsed.TotalSeconds
      $poolRows = @()
      foreach ($r in $allPool) {
        if ($r['status'] -eq 'skipped') { continue }
        if ($Case -and $r['id'] -cne $Case) { continue }
        $r['case_seconds'] = [double]$r['ms'] / 1000.0
        if ([double]$r['case_seconds'] -gt 10) {
          throw "Sentence pool case exceeded 10s: $state/$($r['id']) ($($r['case_seconds']))"
        }
        $poolRows += $r
      }
      $commitIds = if ($Case) { @($Case) } else { @($corpus.cases.id) }
      $commits = @()
      foreach ($id in $commitIds) {
        $caseWatch = [Diagnostics.Stopwatch]::StartNew()
        $profile = Join-Path $run "$state-commit-$id"
        try {
          Copy-Profile $source $profile
          $r = @(Read-Probe $build $profile 'commit' (Join-Path $run "$state-commit-$id.log") $id)[0]
        } finally {
          Remove-OwnedDir $profile $run
        }
        $r['case_seconds'] = $caseWatch.Elapsed.TotalSeconds
        if ([double]$r.case_seconds -gt 10) {
          throw "Commit case exceeded 10s: $state/$id ($($r.case_seconds))"
        }
        $commits += $r
      }
      $states[$state] = @{
        pool = $poolRows
        commits = $commits
        pool_wall_seconds = $poolWallSeconds
      }
    }
  }

  $summary = [ordered]@{
    top1_net_gain = 0
    top5_net_gain = 0
    protected_regressions = @()
    baseline_correct_to_wrong = @()
    mischange_denominator = 0
    key_p95_max_ms = 0.0
  }
  $basePool = $states['baseline-cold'].pool
  $candPool = $states['candidate-cold'].pool
  foreach ($row in $basePool) {
    $next = Find-Row $candPool $row['id']
    $bTop1 = ($row.rank -eq 1)
    $cTop1 = ($next.rank -eq 1)
    if ($bTop1 -and -not $cTop1) {
      $summary.top1_net_gain -= 1
      $summary.baseline_correct_to_wrong += $row.id
    } elseif ($cTop1 -and -not $bTop1) {
      $summary.top1_net_gain += 1
    }
    $bTop5 = [bool]$row.top5_hit
    $cTop5 = [bool]$next.top5_hit
    if ($bTop5 -and -not $cTop5) { $summary.top5_net_gain -= 1 }
    elseif ($cTop5 -and -not $bTop5) { $summary.top5_net_gain += 1 }
    if ($bTop1) {
      $summary.mischange_denominator += 1
      if (-not $cTop1) { }
    }
    if ($row.id -cin @($corpus.assertions.cold_protected_ids)) {
      $entry = Find-Row $corpus.cases $row.id
      $bPass = if ([string]$entry.match -ceq 'text') { [int]$row.text_rank -gt 0 -and [int]$row.text_rank -le 5 } else { [bool]$row.top5_hit }
      $cPass = if ([string]$entry.match -ceq 'text') { [int]$next.text_rank -gt 0 -and [int]$next.text_rank -le 5 } else { [bool]$next.top5_hit }
      if ($bPass -and -not $cPass) { $summary.protected_regressions += $row.id }
    }
  }
  $report = Join-Path $run 'matrix.json'
  Save-Json $report ([ordered]@{
    identity = $identity
    states = $states
    summary = $summary
    elapsed_seconds = $wall.Elapsed.TotalSeconds
  })
  Write-Output $report
} finally {
  foreach ($key in $variables) {
    [Environment]::SetEnvironmentVariable($key, $previous[$key])
  }
}
