# Run Prepare once, then Replay. Build directories use the installed layout:
# autoime_engine.exe, autoime_deploy.exe, rime.dll, resources/, data/.
# Use -Case for a targeted four-way replay. Upgrade independently deploys the
# candidate into the old build's learned profile and then reopens it.
#Requires -Version 7.0
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'Replay', 'Upgrade')][string]$Phase,
  [Parameter(Mandatory)][string]$BaselineBuild,
  [Parameter(Mandatory)][string]$CandidateBuild,
  [Parameter(Mandatory)][ValidatePattern('^[0-9a-f]{40}$')][string]$CandidateRevision,
  [Parameter(Mandatory)][string]$Root,
  [string]$Probe = "$PSScriptRoot/../../probe/build/rime_probe.exe",
  [ValidatePattern('^[a-z0-9-]+$')][string]$Case
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$wall = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path "$PSScriptRoot/../../..").Path
$corpusPath = Join-Path $repo 'shared/tests/word-sentence-quality.json'
$corpus = Get-Content -Raw -LiteralPath $corpusPath | ConvertFrom-Json -AsHashtable
$manifest = Get-Content -Raw -LiteralPath (Join-Path $repo 'windows/installer/bundle-manifest.json') |
  ConvertFrom-Json
$Probe = (Resolve-Path -LiteralPath $Probe).Path
$Root = [IO.Path]::GetFullPath($Root)
$profileHome = Join-Path $env:LOCALAPPDATA 'AutoIME'
if ($Root.StartsWith($profileHome, [StringComparison]::OrdinalIgnoreCase) -or
    $Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Use a separate scratch directory outside the checkout and user profile'
}
if ($Case -and ($Phase -ne 'Replay' -or $Case -cnotin $corpus.cases.id)) {
  throw "Unknown replay case: $Case"
}

function Get-Build([string]$Path, [string]$Revision) {
  $path = (Resolve-Path -LiteralPath $Path).Path
  $hashes = [ordered]@{}
  foreach ($entry in $manifest.files) {
    $hash = (Get-FileHash -LiteralPath (Join-Path $path $entry.dest)).Hash
    if ($hash -cne $entry.sha256) { throw "Bundle hash mismatch: $path/$($entry.dest)" }
    $hashes[$entry.dest] = $hash
  }
  foreach ($file in 'autoime_engine.exe', 'autoime_deploy.exe') {
    $hashes[$file] = (Get-FileHash -LiteralPath (Join-Path $path $file)).Hash
  }
  foreach ($file in (Get-ChildItem -LiteralPath "$path/resources" -File -Recurse | Sort-Object FullName)) {
    $relative = [IO.Path]::GetRelativePath($path, $file.FullName).Replace('\', '/')
    $hashes[$relative] = (Get-FileHash -LiteralPath $file.FullName).Hash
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
  $Value | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath $Path -Encoding utf8
}

function Copy-Profile([string]$Source, [string]$Destination, [string]$LearningSource) {
  New-Item -ItemType Directory -Path $Destination | Out-Null
  foreach ($item in (Get-ChildItem -Force -LiteralPath $Source)) {
    $from = $item.FullName
    if ($LearningSource -and $item.Name -ceq 'autoime_user.userdb') {
      $from = Join-Path $LearningSource $item.Name
    }
    Copy-Item -Recurse -Force -LiteralPath $from -Destination $Destination
  }
}

function Deploy-Profile($Build, [string]$Profile, [string]$Log) {
  Use-Build $Build $Profile
  $watch = [Diagnostics.Stopwatch]::StartNew()
  & (Join-Path $Build.path 'autoime_deploy.exe') --resources-dir (Join-Path $Build.path 'resources') `
    --user-data-dir $Profile *> $Log
  $code = $LASTEXITCODE
  if ($code -ne 0) { throw "Deploy exited $code. See $Log" }
  return $watch.Elapsed.TotalSeconds
}

function Read-Probe($Build, [string]$Profile, [string]$Action, [string]$Log, [string]$Id = '') {
  Use-Build $Build $Profile
  $only = @()
  if ($Id) { $only = @('--quality-case', $Id) }
  & $Probe --resources-dir (Join-Path $Build.path 'resources') --user-data-dir $Profile `
    --quality-cases $corpusPath --quality-phase $Action @only *> $Log
  $code = $LASTEXITCODE
  if ($code -ne 0) { throw "$Action exited $code. See $Log" }
  $rows = @(
    Get-Content -LiteralPath $Log -Encoding utf8 |
      Where-Object { $_.StartsWith('QUALITY_ROW ', [StringComparison]::Ordinal) } |
      ForEach-Object { $_.Substring(12) | ConvertFrom-Json -AsHashtable }
  )
  $expected = switch ($Action) {
    'counts' { $corpus.learning_checks.Count }
    'train' { $corpus.training.Count }
    default { if ($Id) { 1 } else { $corpus.cases.Count } }
  }
  if ($rows.Count -ne $expected -or ($rows | Where-Object { -not $_.valid })) {
    throw "Invalid or incomplete $Action report. See $Log"
  }
  return $rows
}

function Assert-Counts($Rows, [bool]$Learned) {
  foreach ($check in $corpus.learning_checks) {
    $row = $Rows | Where-Object { $_.id -ceq $check.id }
    $want = if ($Learned) { $check.expected } else { -1 }
    if ($row.count -ne $want -or $row.reading -cne $check.reading -or $row.text -cne $check.target) {
      throw "Unexpected contribution for $($check.id): $($row.count), expected $want"
    }
  }
}

function Find-Row($Rows, [string]$Id) {
  $row = $Rows | Where-Object { $_.id -ceq $Id }
  if (-not $row) { throw "Missing row for $Id" }
  return $row
}

function First-Rank($Rows, [string]$Id) { return (Find-Row $Rows $Id).menus[0].rank }

function Assert-Matrix($States) {
  $baseline = $States['baseline-cold']
  $candidate = $States['candidate-cold']
  $contract = $corpus.assertions
  foreach ($id in $contract.top_five) {
    if ((First-Rank $candidate.ranks $id) -notin 1..5) { throw "Cold top-five failed: $id" }
  }
  $gains = 0
  foreach ($id in $contract.word_gains) {
    $before = (Find-Row $baseline.ranks $id).menus[0]
    $after = (Find-Row $candidate.ranks $id).menus[0]
    if (($before.status -ceq 'absent' -and $after.rank -gt 0) -or
        ($before.rank -gt 0 -and $after.rank -gt 0 -and $after.rank -lt $before.rank)) {
      ++$gains
    }
  }
  if ($gains -lt 2) { throw "Only $gains word gains" }
  $sentence = $contract.sentence_gain
  $old = (Find-Row $baseline.commits $sentence).attempts[0]
  $new = (Find-Row $candidate.commits $sentence).attempts[0]
  $beforeRank = (Find-Row $baseline.ranks $sentence).menus[0]
  $nextRank = First-Rank $candidate.ranks $sentence
  if (-not ($new.success -and (-not $old.success -or
      ($nextRank -gt 0 -and ($beforeRank.status -ceq 'absent' -or
        ($beforeRank.rank -gt 0 -and $nextRank -lt $beforeRank.rank))) -or
      ($new.confirmations -lt $old.confirmations -and
        $new.flips -le $old.flips -and $new.switches -le $old.switches)))) {
    throw "Frozen sentence did not improve: $sentence"
  }
  foreach ($label in 'baseline', 'candidate') {
    $cold = $States["$label-cold"]
    $learned = $States["$label-learned"]
    $improved = @($contract.learning_gains | Where-Object {
      $before = First-Rank $cold.ranks $_
      $after = First-Rank $learned.ranks $_
      $after -gt 0 -and $after -lt $before
    })
    if ($improved.Count -eq 0) { throw "No rank improvement after restarting $label" }
    foreach ($id in $contract.retained_controls) {
      if ((First-Rank $cold.ranks $id) -notin 1..5 -or
          (First-Rank $learned.ranks $id) -notin 1..5) { throw "Missing same-code control: $label/$id" }
    }
  }
  foreach ($caseId in $corpus.cases.id) {
    foreach ($state in 'cold', 'learned') {
      $old = (Find-Row $States["baseline-$state"].commits $caseId).attempts[0]
      $new = (Find-Row $States["candidate-$state"].commits $caseId).attempts[0]
      if (-not $new.success -or ($old.success -and $old.text -cne $new.text)) {
        throw "Candidate $state did not commit $caseId"
      }
    }
  }
  return $gains
}

$builds = [ordered]@{
  baseline = Get-Build $BaselineBuild $corpus.baseline
  candidate = Get-Build $CandidateBuild $CandidateRevision
}
$identity = [ordered]@{
  corpus = (Get-FileHash -LiteralPath $corpusPath).Hash
  probe = (Get-FileHash -LiteralPath $Probe).Hash
  builds = $builds
}
$stamp = Join-Path $Root 'identity.json'
$variables = 'AUTOIME_RIME_DLL','AUTOIME_RIME_SHARED_DATA_DIR','AUTOIME_ENGINE_EXE',
  'AUTOIME_RIME_SCHEMA','AUTOIME_SETTINGS_FILE','AUTOIME_RIME_USER_DATA_DIR'
$previous = @{}
foreach ($key in $variables) { $previous[$key] = [Environment]::GetEnvironmentVariable($key) }
try {
  if ($Phase -eq 'Prepare') {
    New-Item -ItemType Directory -Path $Root | Out-Null
    $times = [ordered]@{}
    foreach ($label in $builds.Keys) {
      $build = $builds[$label]
      $cold = Join-Path $Root "$label-cold"
      $training = Join-Path $Root "$label-training"
      $learned = Join-Path $Root "$label-learned"
      $time = Deploy-Profile $build $cold (Join-Path $Root "$label-deploy.log")
      $trainingWatch = [Diagnostics.Stopwatch]::StartNew()
      Copy-Profile $cold $training ''
      $null = Read-Probe $build $training 'train' (Join-Path $Root "$label-training.log")
      Copy-Profile $cold $learned $training
      $times[$label] = @{ deploy = $time; train_and_copy = $trainingWatch.Elapsed.TotalSeconds }
    }
    Save-Json (Join-Path $Root 'prepare-times.json') $times
    Save-Json $stamp $identity
    return
  }
  $serialized = $identity | ConvertTo-Json -Depth 30
  if (-not (Test-Path -LiteralPath $stamp -PathType Leaf) -or
      (Get-Content -LiteralPath $stamp -Raw).Trim() -cne $serialized.Trim()) {
    throw 'Build identity changed or preparation missing. Run Prepare in a fresh scratch root.'
  }
  $run = (New-Item -ItemType Directory -Path (Join-Path $Root ("$Phase-" + [guid]::NewGuid().ToString('N')))).FullName
  if ($Phase -eq 'Upgrade') {
    $profile = Join-Path $run 'profile'
    Copy-Profile (Join-Path $Root 'baseline-learned') $profile ''
    $deployment = Deploy-Profile $builds.candidate $profile (Join-Path $run 'deploy.log')
    $rankProfile = Join-Path $run 'rank-profile'
    Copy-Profile $profile $rankProfile ''
    $ranks = @(Read-Probe $builds.candidate $rankProfile 'rank' (Join-Path $run 'rank.log') 'ctl-li-xian')
    $commitProfile = Join-Path $run 'commit-profile'
    Copy-Profile $profile $commitProfile ''
    $commits = @(Read-Probe $builds.candidate $commitProfile 'commit' (Join-Path $run 'commit.log') 'ctl-li-xian')
    $counts = Read-Probe $builds.candidate $profile 'counts' (Join-Path $run 'counts.log')
    Assert-Counts $counts $true
    if ((First-Rank $ranks 'ctl-li-xian') -ne 1 -or -not $commits[0].attempts[0].success) {
      throw 'The old learned name could not be selected after upgrading'
    }
    Save-Json (Join-Path $run 'upgrade.json') @{
      identity = $identity; ranks = $ranks; commits = $commits; counts = $counts
      deployment_seconds = $deployment; elapsed_seconds = $wall.Elapsed.TotalSeconds
    }
    Write-Output $run
    return
  }

  $states = [ordered]@{}
  foreach ($label in $builds.Keys) {
    foreach ($kind in 'cold', 'learned') {
      $state = "$label-$kind"
      $build = $builds[$label]
      $source = Join-Path $Root $state
      $rankProfile = Join-Path $run "$state-ranked"
      $rankWatch = [Diagnostics.Stopwatch]::StartNew()
      Copy-Profile $source $rankProfile ''
      $ranks = @(Read-Probe $build $rankProfile 'rank' (Join-Path $run "$state-rank.log") $Case)
      $rankWall = $rankWatch.Elapsed.TotalSeconds
      $counts = @()
      if (-not $Case) {
        $countProfile = Join-Path $run "$state-counted"
        Copy-Profile $source $countProfile ''
        $counts = Read-Probe $build $countProfile 'counts' (Join-Path $run "$state-count.log")
        Assert-Counts $counts ($kind -eq 'learned')
      }
      $results = foreach ($id in $ranks.id) {
        $caseWatch = [Diagnostics.Stopwatch]::StartNew()
        $profile = Join-Path $run "$state-$id"
        Copy-Profile $source $profile ''
        try {
          $result = @(Read-Probe $build $profile 'commit' (Join-Path $run "$state-$id.log") $id)[0]
        } finally {
          $resolved = (Resolve-Path -LiteralPath $profile).Path
          if (-not $resolved.StartsWith($run + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
            throw "Invalid scratch profile path: $resolved"
          }
          Remove-Item -LiteralPath $resolved -Recurse -Force
        }
        $result.case_seconds = $caseWatch.Elapsed.TotalSeconds
        if ($result.case_seconds -gt 10) {
          throw "Replay exceeded 10 seconds: $state/$id ($($result.case_seconds))"
        }
        $result
      }
      $states[$state] = @{ ranks = $ranks; commits = @($results); counts = $counts; rank_wall_seconds = $rankWall }
    }
  }
  $report = Join-Path $run 'matrix.json'
  $result = [ordered]@{ identity = $identity; states = $states; elapsed_seconds = $wall.Elapsed.TotalSeconds }
  Save-Json $report $result
  Write-Output $report
  if (-not $Case) {
    $result.word_gains = Assert-Matrix $states
    Save-Json $report $result
  }
} finally {
  foreach ($key in $variables) {
    [Environment]::SetEnvironmentVariable($key, $previous[$key])
  }
}
