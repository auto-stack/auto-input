#Requires -Version 7.0
# PLAN-025 A/B/C/D orchestrator on one prebuilt Debug build.
# A = native pool (grammar off, neural off), B = verified zh-hant grammar,
# C = A + same local reranker, D = B + same local reranker.
# Preparation builds nothing and runs outside unit-test bodies.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'Replay', 'Commit', 'Boundary', 'Fallback', 'Latency', 'All')][string]$Phase,
  [string]$Root = 'D:\autostack\plan-artifacts\plan-025\ab-025',
  [string]$Layout = 'D:\autostack\plan-artifacts\plan-025\work\layout',
  [string]$BuildDir = 'D:\autostack\plan-artifacts\plan-025\work\win-ime-build',
  [string]$ProbeDir = 'D:\autostack\plan-artifacts\plan-025\work\win-probe-build',
  [string]$OrtLib = 'D:\autostack\plan-artifacts\plan-025\work\ort\onnxruntime-win-x64-1.22.0\lib\onnxruntime.dll',
  [string]$GrammarModel = 'D:\autostack\plan-artifacts\plan-025\work\models\wanxiang-lts-zh-hant.gram',
  [string]$NeuralModel = 'D:\autostack\plan-artifacts\plan-025\work\models\rerank-8x448.ort',
  [int]$LatencyRuns = 3
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$wall = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path "$PSScriptRoot/../../..").Path
$corpusPath = Join-Path $repo 'shared/tests/long-sentences.json'
$homophonePath = Join-Path $repo 'shared/tests/neural-homophone.json'
$corpus = Get-Content -Raw -LiteralPath $corpusPath | ConvertFrom-Json
$homophoneCorpus = Get-Content -Raw -LiteralPath $homophonePath | ConvertFrom-Json
$bundleManifest = Get-Content -Raw -LiteralPath (Join-Path $repo 'windows/installer/bundle-manifest.json') | ConvertFrom-Json
$gramManifest = Get-Content -Raw -LiteralPath (Join-Path $Layout 'resources/grammar-model.json') | ConvertFrom-Json
$neuralManifest = Get-Content -Raw -LiteralPath (Join-Path $Layout 'resources/neural-model.json') | ConvertFrom-Json
$selProp = $neuralManifest.models.PSObject.Properties[[string]$neuralManifest.selected_model]
if ($null -eq $selProp) { throw 'selected_model missing from neural-model.json' }
$sel = $selProp.Value
$Probe = (Resolve-Path -LiteralPath (Join-Path $ProbeDir 'rime_probe.exe')).Path
$SharedProbe = (Resolve-Path -LiteralPath (Join-Path $ProbeDir 'rime_shared_probe.exe')).Path
$Root = [IO.Path]::GetFullPath($Root)
$profileHome = Join-Path $env:LOCALAPPDATA 'AutoIME'
if ($Root.StartsWith($profileHome, [StringComparison]::OrdinalIgnoreCase) -or
    $Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Root must be outside the checkout and user profile'
}
$Layout = [IO.Path]::GetFullPath($Layout)
$BuildDir = [IO.Path]::GetFullPath($BuildDir)

$script:MasterPaths = @{
  a_cold = Join-Path $Root 'a-cold'
  b_cold = Join-Path $Root 'b-cold'
  a_learned = Join-Path $Root 'a-learned'
  b_learned = Join-Path $Root 'b-learned'
}

function Save-Json([string]$Path, $Value) {
  $dir = Split-Path -Parent $Path
  if ($dir) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
  $Value | ConvertTo-Json -Depth 60 | Set-Content -LiteralPath $Path -Encoding utf8
}

function Read-RowsLog([string]$Path) {
  return @((Get-Content -LiteralPath $Path -Encoding utf8 | Where-Object { $_.StartsWith('QUALITY_ROW ', [StringComparison]::Ordinal) }) |
    ForEach-Object { $_.Substring(12) | ConvertFrom-Json })
}

function Remove-TreeFast([string]$ResolvedPath) {
  if (-not (Test-Path -LiteralPath $ResolvedPath)) { return }
  $psi = [System.Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = 'cmd.exe'
  $psi.Arguments = '/c rd /s /q "' + $ResolvedPath + '"'
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $p = [System.Diagnostics.Process]::Start($psi)
  if (-not $p.WaitForExit(30000)) {
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    throw "rd cleanup timed out: $ResolvedPath"
  }
  if (Test-Path -LiteralPath $ResolvedPath) {
    Remove-Item -LiteralPath $ResolvedPath -Recurse -Force -ErrorAction SilentlyContinue
  }
  if (Test-Path -LiteralPath $ResolvedPath) { throw "Failed to remove $ResolvedPath" }
}

function Remove-OwnedDir([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { return }
  $resolved = (Resolve-Path -LiteralPath $Path).Path
  $base = [IO.Path]::GetFullPath($Root).TrimEnd('\')
  if (-not $resolved.StartsWith($base + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to remove path outside run root: $resolved"
  }
  Remove-TreeFast $resolved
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

function Get-HeavyCompilerCount {
  return @((Get-Process -Name rustc, cargo, cl, link, msbuild, cc1plus, ninja -ErrorAction SilentlyContinue)).Count
}

function Use-CommonEnv([string]$Profile) {
  $env:AUTOIME_RIME_DLL = Join-Path $Layout 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $Layout 'data'
  $env:AUTOIME_ENGINE_EXE = Join-Path $Layout 'autoime_engine.exe'
  $env:AUTOIME_RIME_SCHEMA = 'autoime_pinyin'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $Profile 'settings.ini'
  $env:AUTOIME_RIME_USER_DATA_DIR = $Profile
  $env:AUTOIME_RESOURCES_DIR = Join-Path $Layout 'resources'
}

function Invoke-QualityProbe {
  param(
    [Parameter(Mandatory)][string]$SourceProfile,
    [Parameter(Mandatory)][string]$PhaseName,
    [Parameter(Mandatory)][string]$Log,
    [string]$Group = 'a',
    [string]$Case = '',
    [string]$CorpusFile = $corpusPath,
    [hashtable]$NeuralEnv = @{},
    [string]$LogDir = '',
    [switch]$NoCopy,
    [int]$TimeoutMs = 60000
  )
  $tag = [guid]::NewGuid().ToString('N').Substring(0, 10)
  $prof = if ($NoCopy) { $SourceProfile } else { Join-Path $Root "run\tmp-prof-$tag" }
  $prevNeural = @{}
  foreach ($k in @('AUTOIME_NEURAL_MODEL', 'AUTOIME_NEURAL_ORT_LIB', 'AUTOIME_NEURAL_MANIFEST',
                   'AUTOIME_NEURAL_TIMEOUT_MS', 'AUTOIME_NEURAL_ENABLE', 'AUTOIME_RIME_LOG_DIR')) {
    $prevNeural[$k] = [Environment]::GetEnvironmentVariable($k)
  }
  try {
    if (-not $NoCopy) { Copy-Profile $SourceProfile $prof }
    Use-CommonEnv $prof
    Remove-Item Env:AUTOIME_GRAMMAR_ENABLE -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_NEURAL_MODEL -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_NEURAL_ORT_LIB -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_NEURAL_MANIFEST -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_NEURAL_TIMEOUT_MS -ErrorAction SilentlyContinue
    $env:AUTOIME_NEURAL_ENABLE = '0'
    if ($PhaseName -in @('neural', 'neural-commit') -and $Group -in @('c', 'd')) {
      $env:AUTOIME_NEURAL_MODEL = $NeuralModel
      $env:AUTOIME_NEURAL_ORT_LIB = $OrtLib
      $env:AUTOIME_NEURAL_MANIFEST = Join-Path $Layout 'resources\neural-model.json'
      $env:AUTOIME_NEURAL_TIMEOUT_MS = '50'
      $env:AUTOIME_NEURAL_ENABLE = '1'
    }
    foreach ($k in $NeuralEnv.Keys) {
      if ($null -eq $NeuralEnv[$k] -or $NeuralEnv[$k] -eq '') {
        Remove-Item ("Env:" + $k) -ErrorAction SilentlyContinue
      } else {
        [Environment]::SetEnvironmentVariable($k, [string]$NeuralEnv[$k])
      }
    }
    if ($LogDir) {
      New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
      $env:AUTOIME_RIME_LOG_DIR = $LogDir
    } else {
      Remove-Item Env:AUTOIME_RIME_LOG_DIR -ErrorAction SilentlyContinue
    }
    $argsList = @('--resources-dir', (Join-Path $Layout 'resources'), '--user-data-dir', $prof,
      '--quality-cases', $CorpusFile, '--quality-phase', $PhaseName)
    if ($Case) { $argsList += @('--quality-case', $Case) }
    $newDir = Split-Path -Parent $Log
    if ($newDir) { New-Item -ItemType Directory -Force -Path $newDir | Out-Null }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $proc = Start-Process -FilePath $Probe -ArgumentList $argsList -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput $Log -RedirectStandardError "$Log.stderr"
    if (-not $proc.WaitForExit($TimeoutMs)) {
      Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
      $proc.WaitForExit()
      throw "Probe $PhaseName/$Group/$Case timed out after $TimeoutMs ms. See $Log"
    }
    $proc.WaitForExit()
    $sw.Stop()
    $code = $proc.ExitCode
    $outLines = @(Get-Content -LiteralPath $Log -Encoding utf8 -ErrorAction SilentlyContinue)
    $rows = @($outLines | Where-Object { $_.StartsWith('QUALITY_ROW ', [StringComparison]::Ordinal) } |
      ForEach-Object { $_.Substring(12) | ConvertFrom-Json })
    $prepMs = 0.0
    $initLine = ''
    foreach ($l in $outLines) {
      if ($l -like 'QUALITY_PREPARE ms=*') { $prepMs = [double]($l -replace '^QUALITY_PREPARE ms=([0-9.]+).*', '$1') }
      if ($l.StartsWith('NEURAL_MODEL_INIT ', [StringComparison]::Ordinal)) { $initLine = $l }
    }
    if ($code -ne 0 -or $rows.Count -eq 0 -or @($rows | Where-Object { -not $_.valid }).Count -gt 0) {
      throw "Probe $PhaseName/$Group/$Case exited $code or invalid rows. See $Log"
    }
    $expectedCount = 1
    if ($PhaseName -eq 'counts') { $expectedCount = @($corpus.learning_checks).Count }
    elseif ($PhaseName -eq 'train') { $expectedCount = @($corpus.training).Count }
    elseif ($PhaseName -in @('pool', 'pool-remote', 'neural', 'sentence')) {
      $expectedCount = @((Get-Content -Raw -LiteralPath $CorpusFile | ConvertFrom-Json).cases).Count
    } elseif ($PhaseName -in @('boundary', 'boundary-remote')) {
      if ($Case) { $expectedCount = 1 } else { $expectedCount = @($corpus.boundary_cases).Count }
    }
    if ($rows.Count -ne $expectedCount) {
      throw "Probe $PhaseName returned $($rows.Count) rows, expected $expectedCount ($Log)"
    }
    $maxMs = ($rows | ForEach-Object { [double]$_.ms } | Measure-Object -Maximum).Maximum
    if ($maxMs -gt 10000) { throw "Probe $PhaseName row ms $maxMs > 10000 ($Log)" }
    return [ordered]@{
      rows = $rows; wall_ms = [math]::Round($sw.Elapsed.TotalMilliseconds, 1)
      prep_ms = $prepMs; init_line = $initLine; max_row_ms = [math]::Round([double]$maxMs, 3)
      log = $Log
    }
  } finally {
    foreach ($k in $prevNeural.Keys) {
      [Environment]::SetEnvironmentVariable($k, $prevNeural[$k])
    }
    if (-not $NoCopy -and (Test-Path -LiteralPath $prof)) {
      Remove-OwnedDir $prof
      if (Test-Path -LiteralPath $prof) { throw "Temporary profile copy not removed: $prof" }
    }
  }
}

function Assert-Counts($Rows, [bool]$Learned) {
  foreach ($check in $corpus.learning_checks) {
    $row = @($Rows | Where-Object { $_.id -ceq $check.id })[0]
    $want = if ($Learned) { [int]$check.expected } else { -1 }
    if (-not $row -or [int]$row.count -ne $want -or $row.reading -cne $check.reading) {
      throw "Unexpected learning count for $($check.id): $($row.count) expected $want"
    }
  }
}

function Deploy-Profile([string]$Profile, [bool]$GrammarOn, [string]$Log) {
  Remove-OwnedDir $Profile
  New-Item -ItemType Directory -Force -Path $Profile | Out-Null
  $body = [IO.File]::ReadAllText((Join-Path $Layout 'resources/custom_phrase.txt'))
  $extra = [string]$corpus.fixture.custom_phrase_extra_line
  if (-not $body.Contains($extra)) { $body = $body.TrimEnd("`r", "`n") + "`n" + $extra + "`n" }
  [IO.File]::WriteAllText((Join-Path $Profile 'custom_phrase.txt'), $body, [Text.UTF8Encoding]::new($false))
  Use-CommonEnv $Profile
  $env:AUTOIME_GRAMMAR_ENABLE = if ($GrammarOn) { '1' } else { '0' }
  $env:AUTOIME_GRAMMAR_MODEL = if ($GrammarOn) { $GrammarModel } else { '' }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  try {
    $proc = Start-Process -FilePath (Join-Path $Layout 'autoime_deploy.exe') -ArgumentList @(
      '--resources-dir', (Join-Path $Layout 'resources'), '--user-data-dir', $Profile
    ) -PassThru -WindowStyle Hidden -RedirectStandardOutput $Log -RedirectStandardError "$Log.stderr"
    if (-not $proc.WaitForExit(240000)) {
      Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
      $proc.WaitForExit()
      throw "Deploy timed out for $Profile"
    }
    $proc.WaitForExit()
  } finally {
    Remove-Item Env:AUTOIME_GRAMMAR_ENABLE -ErrorAction SilentlyContinue
    Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue
  }
  $sw.Stop()
  $lines = @(Get-Content -LiteralPath $Log -Encoding utf8 | Where-Object { $_.Trim().StartsWith('{') })
  $j = $lines[-1] | ConvertFrom-Json
  $wantState = if ($GrammarOn) { 'ready' } else { 'disabled' }
  if ($proc.ExitCode -ne 0 -or -not $j.ready -or $j.fallback -or $j.schema -cne 'autoime_pinyin' -or $j.grammar_state -cne $wantState) {
    throw "Deploy failed state check for ${Profile}: $($j | ConvertTo-Json -Compress)"
  }
  return [ordered]@{ wall_seconds = [math]::Round($sw.Elapsed.TotalSeconds, 2); grammar_state = $j.grammar_state; detail = $j.grammar_detail }
}

function Find-Row($Rows, [string]$Id) {
  foreach ($r in $Rows) { if ($r.id -ceq $Id) { return $r } }
  return $null
}
function Find-Entry([string]$Id) {
  foreach ($c in $corpus.cases) { if ($c.id -ceq $Id) { return $c } }
  return $null
}
function Test-TargetText([string]$Text, $Entry) {
  if (-not $Entry -or [string]::IsNullOrEmpty($Text)) { return $false }
  if ($Text -ceq [string]$Entry.target) { return $true }
  if ($Entry.PSObject.Properties['alternatives']) {
    foreach ($alt in $Entry.alternatives) { if ($Text -ceq [string]$alt) { return $true } }
  }
  return $false
}

function Get-PoolTextArray($Row) {
  return @($Row.pool | ForEach-Object { [string]$_.text })
}
function Test-NativePoolSame($RowA, $RowB) {
  if ($null -eq $RowA -or $null -eq $RowB) { return $false }
  $pa = @(Get-PoolTextArray $RowA)
  $pb = @(Get-PoolTextArray $RowB)
  if ($pa.Count -ne $pb.Count) { return $false }
  for ($i = 0; $i -lt $pa.Count; ++$i) { if ($pa[$i] -cne $pb[$i]) { return $false } }
  return ($RowA.raw_scanned -eq $RowB.raw_scanned -and $RowA.termination -ceq $RowB.termination -and
          $RowA.native_first -ceq $RowB.native_first -and $RowA.text_rank -eq $RowB.text_rank -and
          $RowA.rank -eq $RowB.rank)
}

function Measure-ViewComparison($BaseRows, $ViewRows, [string[]]$Ids, [string]$Mode) {
  $t1Before = 0; $t1After = 0; $t5Before = 0; $t5After = 0
  $covT5Before = 0; $covT5After = 0
  $gains1 = @(); $lost1 = @(); $gains5 = @(); $lost5 = @()
  $mischange = 0; $mischangeDenom = 0; $orderChangedCount = 0; $rerankableCount = 0
  $rerankableBaseCount = 0; $inPoolCount = 0; $scoreMs = @()
  foreach ($id in $Ids) {
    $b = Find-Row $BaseRows $id
    $a = Find-Row $ViewRows $id
    if ($null -eq $b -or $null -eq $a) { continue }
    $e = Find-Entry $id
    $bt1 = [int]$b.text_rank -eq 1
    $at1 = [int]$a.text_rank -eq 1
    $bt5 = [bool]$b.top5_cover
    $at5 = [bool]$a.top5_cover
    if ($Mode -eq 'view') {
      $bt1 = Test-TargetText ([string]$b.view_first) $e
      $at1 = Test-TargetText ([string]$a.view_first) $e
      $bt5 = ([int]$b.view_rank -ge 1 -and [int]$b.view_rank -le 5)
      $at5 = ([int]$a.view_rank -ge 1 -and [int]$a.view_rank -le 5)
      if ($a.PSObject.Properties['order_changed'] -and $a.order_changed) { ++$orderChangedCount }
      $scoreMs += [double]$a.score_ms
    }
    if ($b.rerankable) { ++$rerankableBaseCount }
    if ($a.rerankable) { ++$rerankableCount }
    if ($a.pool_index -ge 0) { ++$inPoolCount }
    if ($bt1) { ++$t1Before }; if ($at1) { ++$t1After }
    if ($bt5) { ++$t5Before }; if ($at5) { ++$t5After }
    if ($bt5) { ++$covT5Before }; if ($at5) { ++$covT5After }
    if ($at1 -and -not $bt1) { $gains1 += $id }
    if ($bt1 -and -not $at1) { $lost1 += $id }
    if ($at5 -and -not $bt5) { $gains5 += $id }
    if ($bt5 -and -not $at5) { $lost5 += $id }
    $nativeFirstOk = if ($Mode -eq 'view') { Test-TargetText ([string]$a.native_first) $e } else { $bt1 }
    if ($nativeFirstOk) {
      ++$mischangeDenom
      if (-not $at1) { ++$mischange }
    }
  }
  $sSorted = @($scoreMs | Sort-Object)
  $sp95 = 0.0
  if ($sSorted.Count -gt 0) { $sp95 = $sSorted[[int][math]::Floor(($sSorted.Count - 1) * 0.95)] }
  return [ordered]@{
    compared = $Ids.Count
    top1_before = $t1Before; top1_after = $t1After; top1_net_gain = $t1After - $t1Before
    top5_before = $t5Before; top5_after = $t5After; top5_net_gain = $t5After - $t5Before
    top1_gained = $gains1; top1_lost = $lost1; top5_gained = $gains5; top5_lost = $lost5
    mischange_count = $mischange; mischange_denominator = $mischangeDenom
    rerankable_base_count = $rerankableBaseCount; rerankable_count = $rerankableCount
    order_changed_count = $orderChangedCount; target_in_pool_count = $inPoolCount
    score_ms_p95 = [math]::Round($sp95, 3)
  }
}

function Get-StateMetrics($Rows) {
  $nonSk = @($Rows | Where-Object { $_.status -ne 'skipped' })
  $evalIds = @($corpus.cases | Where-Object { $_.group -cin @('long-sentence', 'context-homophone') } | ForEach-Object { $_.id })
  $eval17 = @($nonSk | Where-Object { $_.id -cin $evalIds })
  $grpCounts = [ordered]@{}
  foreach ($g in ($nonSk | ForEach-Object { $_.target_group } | Sort-Object -Unique)) {
    $grpCounts[$g] = @($nonSk | Where-Object { $_.target_group -ceq $g }).Count
  }
  $byForm = [ordered]@{}
  foreach ($f in ($Rows | ForEach-Object { (Find-Entry $_.id).form } | Where-Object { $_ } | Sort-Object -Unique)) {
    $sub = @($nonSk | Where-Object { (Find-Entry $_.id).form -ceq $f })
    $byForm[$f] = [ordered]@{
      count = $sub.Count
      rerankable = @($sub | Where-Object { $_.rerankable }).Count
      order_changed = @($sub | Where-Object { $_.PSObject.Properties['order_changed'] -and $_.order_changed }).Count
      native_text_top1 = @($sub | Where-Object { [int]$_.text_rank -eq 1 }).Count
      view_top1 = @($sub | Where-Object { Test-TargetText ([string]$_.view_first) (Find-Entry $_.id) }).Count
    }
  }
  return [ordered]@{
    non_skipped = $nonSk.Count
    target_in_pool = @($nonSk | Where-Object { $_.pool_index -ge 0 }).Count
    target_group_counts = $grpCounts
    rerankable_pool_count = @($nonSk | Where-Object { $_.rerankable }).Count
    eval17_rerankable = @($eval17 | Where-Object { $_.rerankable }).Count
    eval17_count = $eval17.Count
    order_changed_count = @($nonSk | Where-Object { $_.PSObject.Properties['order_changed'] -and $_.order_changed }).Count
    page_preserved_count = @($nonSk | Where-Object { $_.page_preserved }).Count
    native_text_top1 = @($nonSk | Where-Object { [int]$_.text_rank -eq 1 }).Count
    native_cover_top5 = @($nonSk | Where-Object { $_.top5_cover }).Count
    view_top1 = @($nonSk | Where-Object { Test-TargetText ([string]$_.view_first) (Find-Entry $_.id) }).Count
    view_top5 = @($nonSk | Where-Object { [int]$_.view_rank -ge 1 -and [int]$_.view_rank -le 5 }).Count
    eval17_view_top1 = @($eval17 | Where-Object { Test-TargetText ([string]$_.view_first) (Find-Entry $_.id) }).Count
    eval17_native_text_top1 = @($eval17 | Where-Object { [int]$_.text_rank -eq 1 }).Count
    eval17_view_top5 = @($eval17 | Where-Object { [int]$_.view_rank -ge 1 -and [int]$_.view_rank -le 5 }).Count
    mean_working_set_mb = [math]::Round(($nonSk | ForEach-Object { [double]$_.working_set_mb } | Measure-Object -Average).Average, 3)
    mean_peak_working_set_mb = [math]::Round(($nonSk | ForEach-Object { [double]$_.peak_working_set_mb } | Measure-Object -Average).Average, 3)
    max_row_ms = [math]::Round(($nonSk | ForEach-Object { [double]$_.ms } | Measure-Object -Maximum).Maximum, 3)
    by_form = $byForm
  }
}

function Test-ProtectedPoolRow($Row, $Entry, [bool]$UseView) {
  if ($null -eq $Row -or $null -eq $Entry) { return $false }
  if ($UseView) {
    return ([int]$Row.view_rank -ge 1 -and [int]$Row.view_rank -le 5)
  }
  if ([string]$Entry.match -ceq 'text') { return ([int]$Row.text_rank -in 1,2,3,4,5) }
  return [bool]$Row.top5_cover
}

function Get-NetworkSnapshot([int[]]$Pids) {
  $tcp = 0; $udp = 0
  foreach ($pidVal in $Pids) {
    try { $tcp += @((Get-NetTCPConnection -OwningProcess $pidVal -ErrorAction SilentlyContinue)).Count } catch {}
    try { $udp += @((Get-NetUDPEndpoint -OwningProcess $pidVal -ErrorAction SilentlyContinue)).Count } catch {}
  }
  return [ordered]@{ tcp_connections = $tcp; udp_endpoints = $udp }
}

function Test-BoundaryRowInvariants($Row) {
  $retypeOk = [bool]$Row.retype_matches_straight
  $noAuto = ([int]$Row.auto_commit_count -eq 0)
  $spaceOk = ([int]$Row.space_commit_count -eq 1 -and [string]$Row.space_remaining_preedit -ceq '' -and -not [bool]$Row.space_is_composing)
  $segOk = $true
  if (-not [string]::IsNullOrEmpty([string]$Row.segment_keys)) { $segOk = [bool]$Row.segment_cancel_clean }
  return ($retypeOk -and $noAuto -and $spaceOk -and $segOk)
}

$allEnvKeys = @('AUTOIME_RIME_DLL', 'AUTOIME_RIME_SHARED_DATA_DIR', 'AUTOIME_ENGINE_EXE', 'AUTOIME_RIME_SCHEMA',
  'AUTOIME_SETTINGS_FILE', 'AUTOIME_RIME_USER_DATA_DIR', 'AUTOIME_RESOURCES_DIR', 'AUTOIME_GRAMMAR_ENABLE',
  'AUTOIME_GRAMMAR_MODEL', 'AUTOIME_NEURAL_ENABLE', 'AUTOIME_NEURAL_MODEL', 'AUTOIME_NEURAL_ORT_LIB',
  'AUTOIME_NEURAL_MANIFEST', 'AUTOIME_NEURAL_TIMEOUT_MS', 'AUTOIME_RIME_LOG_DIR', 'AUTOIME_RESOURCES_DIR',
  'AUTOIME_FIXTURE_PROFILE_BASE', 'AUTOIME_TEST_NEURAL_MODEL', 'AUTOIME_TEST_NEURAL_ORT_LIB')
$savedEnv = @{}
foreach ($k in $allEnvKeys) { $savedEnv[$k] = [Environment]::GetEnvironmentVariable($k) }

try {
  if ($Phase -in @('Prepare', 'All')) {
    $prepWall = [Diagnostics.Stopwatch]::StartNew()
    New-Item -ItemType Directory -Force -Path $Root | Out-Null
    foreach ($exe in 'autoime_engine.exe', 'autoime_deploy.exe') {
      Copy-Item -LiteralPath (Join-Path $BuildDir $exe) -Destination (Join-Path $Layout $exe) -Force
    }
    $resDst = Join-Path $Layout 'resources'
    if (Test-Path -LiteralPath $resDst) { Remove-Item -LiteralPath $resDst -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $resDst | Out-Null
    $tracked = & git -C $repo ls-files shared/resources
    foreach ($rel in $tracked) {
      if (-not $rel) { continue }
      $sub = $rel.Substring('shared/resources'.Length).TrimStart('/')
      $dst = Join-Path $resDst $sub
      New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dst) | Out-Null
      Copy-Item -LiteralPath (Join-Path $repo $rel) -Destination $dst -Force
    }
    $hashes = [ordered]@{}
    foreach ($entry in $bundleManifest.files) {
      $full = Join-Path $Layout $entry.dest
      $h = (Get-FileHash -LiteralPath $full -Algorithm SHA256).Hash
      if ($h -cne $entry.sha256) { throw "Bundle hash mismatch: $full" }
      $hashes[$entry.dest] = $h
    }
    foreach ($f in 'autoime_engine.exe', 'autoime_deploy.exe') {
      $hashes[$f] = (Get-FileHash -LiteralPath (Join-Path $Layout $f) -Algorithm SHA256).Hash
    }
    $hashes['rime_probe.exe'] = (Get-FileHash -LiteralPath $Probe -Algorithm SHA256).Hash
    $hashes['rime_shared_probe.exe'] = (Get-FileHash -LiteralPath $SharedProbe -Algorithm SHA256).Hash
    $hashes['lua/autoime_segment.lua'] = (Get-FileHash -LiteralPath (Join-Path $resDst 'lua/autoime_segment.lua') -Algorithm SHA256).Hash

    $neuralDir = Split-Path -Parent $NeuralModel
    $modelFile = Join-Path $neuralDir $sel.file_name
    $metaFile = Join-Path $neuralDir $sel.meta_file
    $vocabFile = Join-Path $neuralDir $sel.vocab_file
    if ((Resolve-Path -LiteralPath $NeuralModel).Path -ne (Resolve-Path -LiteralPath $modelFile).Path) {
      throw "NeuralModel must be the manifest selected_model file $modelFile"
    }
    foreach ($pair in @(@($modelFile, $sel.bytes, $sel.sha256), @($metaFile, $sel.meta_bytes, $sel.meta_sha256),
                        @($vocabFile, $sel.vocab_bytes, $sel.vocab_sha256))) {
      if ((Get-Item -LiteralPath $pair[0]).Length -ne [int64]$pair[1] -or
          (Get-FileHash -LiteralPath $pair[0] -Algorithm SHA256).Hash -cne $pair[2]) {
        throw "Neural manifest mismatch for $($pair[0])"
      }
    }
    if ((Get-Item -LiteralPath $GrammarModel).Length -ne [int64]$gramManifest.bytes -or
        (Get-FileHash -LiteralPath $GrammarModel -Algorithm SHA256).Hash -cne $gramManifest.sha256) {
      throw 'Grammar model does not match grammar-model.json'
    }
    $gramManifestLock = Get-Content -Raw -LiteralPath (Join-Path $repo 'shared/resources/grammar-model.json') | ConvertFrom-Json
    if ($gramManifestLock.sha256 -cne $gramManifest.sha256) { throw 'Layout grammar manifest differs from repo' }

    $headRev = (& git -C $repo rev-parse HEAD).Trim()
    $dirty = & git -C $repo status --porcelain -- core windows/engine windows/probe windows/ime windows/installer shared/resources linux
    if (@($dirty).Count -gt 0) { throw "Product code dirty relative to git HEAD; commit before formal run: $($dirty -join ', ')" }
    $identity = [ordered]@{
      git_head = $headRev
      runner_script_sha256 = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash
      corpus_sha256 = (Get-FileHash -LiteralPath $corpusPath -Algorithm SHA256).Hash
      homophone_corpus_sha256 = (Get-FileHash -LiteralPath $homophonePath -Algorithm SHA256).Hash
      neural_manifest_sha256 = (Get-FileHash -LiteralPath (Join-Path $resDst 'neural-model.json') -Algorithm SHA256).Hash
      grammar_manifest_sha256 = (Get-FileHash -LiteralPath (Join-Path $resDst 'grammar-model.json') -Algorithm SHA256).Hash
      selected_model = [string]$neuralManifest.selected_model
      neural_model_sha256 = $sel.sha256
      neural_model_bytes = [int64]$sel.bytes
      grammar_model_sha256 = $gramManifest.sha256
      ort_lib_sha256 = (Get-FileHash -LiteralPath $OrtLib -Algorithm SHA256).Hash
      files = $hashes
    }
    Save-Json (Join-Path $Root 'plan025-identity.json') $identity

    $deployInfo = [ordered]@{}
    $deployInfo.a_cold = Deploy-Profile $script:MasterPaths.a_cold $false (Join-Path $Root 'deploy-a-cold.log')
    $deployInfo.b_cold = Deploy-Profile $script:MasterPaths.b_cold $true (Join-Path $Root 'deploy-b-cold.log')
    foreach ($label in 'a', 'b') {
      $cold = $script:MasterPaths["${label}_cold"]
      $training = Join-Path $Root "$label-training"
      $learned = $script:MasterPaths["${label}_learned"]
      Copy-Profile $cold $training
      $tr = Invoke-QualityProbe -SourceProfile $training -PhaseName 'train' -Group $label -NoCopy `
        -Log (Join-Path $Root "train-$label.log")
      if ($tr.rows.Count -ne @($corpus.training).Count) { throw "Incomplete training for $label" }
      Copy-Profile $cold $learned $training
      Remove-OwnedDir $training

      $cc = Join-Path $Root "cold-check-$label"
      Copy-Profile $cold $cc
      $coldCounts = Invoke-QualityProbe -SourceProfile $cc -PhaseName 'counts' -Group $label -NoCopy `
        -Log (Join-Path $Root "counts-cold-$label.log")
      Assert-Counts $coldCounts.rows $false
      Remove-OwnedDir $cc

      $lc = Join-Path $Root "learned-check-$label"
      Copy-Profile $learned $lc
      $learnedCounts = Invoke-QualityProbe -SourceProfile $lc -PhaseName 'counts' -Group $label -NoCopy `
        -Log (Join-Path $Root "counts-learned-$label.log")
      Assert-Counts $learnedCounts.rows $true
      Remove-OwnedDir $lc
    }
    $aLogDir = Join-Path $Root 'logs-prepare-a'
    $bLogDir = Join-Path $Root 'logs-prepare-b'
    Remove-OwnedDir $aLogDir; Remove-OwnedDir $bLogDir
    Invoke-QualityProbe -SourceProfile $script:MasterPaths.a_cold -PhaseName 'pool' -Group a -LogDir $aLogDir -Log (Join-Path $Root 'prepare-a-pool.log') | Out-Null
    Invoke-QualityProbe -SourceProfile $script:MasterPaths.b_cold -PhaseName 'pool' -Group b -LogDir $bLogDir -Log (Join-Path $Root 'prepare-b-pool.log') | Out-Null
    $aLogs = (Get-ChildItem -LiteralPath $aLogDir -File -ErrorAction SilentlyContinue | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
    $bLogs = (Get-ChildItem -LiteralPath $bLogDir -File -ErrorAction SilentlyContinue | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
    $aGram = [regex]::IsMatch($aLogs, 'gram_db\.cc:\d+\] loading gram db:')
    $bGram = [regex]::IsMatch($bLogs, 'gram_db\.cc:\d+\] loading gram db:')
    if ($aGram -or -not $bGram) { throw "Grammar load evidence mismatch: A=$aGram B=$bGram" }
    Save-Json (Join-Path $Root 'prepare.json') ([ordered]@{
      ok = $true; wall_seconds = [math]::Round($prepWall.Elapsed.TotalSeconds, 2)
      deploy = $deployInfo; identity = $identity
      gram_log_a_loaded = $aGram; gram_log_b_loaded = $bGram
      master_paths = $script:MasterPaths
    })
    Write-Output ('PREPARE_OK ' + (Join-Path $Root 'prepare.json'))
    if ($Phase -eq 'Prepare') { return }
  }

  $identity = Get-Content -Raw -LiteralPath (Join-Path $Root 'plan025-identity.json') | ConvertFrom-Json
  $selectedId = [string]$identity.selected_model

  if ($Phase -in @('Replay', 'All')) {
    $outDir = Join-Path $Root 'replay'
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $states = [ordered]@{}
    foreach ($kind in 'cold', 'learned') {
      $srcA = if ($kind -eq 'cold') { $script:MasterPaths.a_cold } else { $script:MasterPaths.a_learned }
      $srcB = if ($kind -eq 'cold') { $script:MasterPaths.b_cold } else { $script:MasterPaths.b_learned }
      foreach ($g in 'a', 'b', 'c', 'd') {
        $src = if ($g -in @('a', 'c')) { $srcA } else { $srcB }
        $phaseName = if ($g -in @('a', 'b')) { 'pool' } else { 'neural' }
        $res = Invoke-QualityProbe -SourceProfile $src -PhaseName $phaseName -Group $g `
          -Log (Join-Path $outDir "$g-$kind-pool.log") -LogDir (Join-Path $outDir "logs-$g-$kind-pool")
        $rows = $res.rows
        if ($g -in @('c', 'd')) {
          $expectedSha = ([string]$identity.neural_model_sha256).ToLowerInvariant()
          $expectedBytes = [int64]$identity.neural_model_bytes
          $initOk = ($res.init_line -match "status=ready model_id=$selectedId bytes=$expectedBytes sha256=$expectedSha")
          if (-not $initOk) { throw "Neural model init not verified for $g-${kind}: $($res.init_line)" }
        }
        $sentenceRows = $null
        if ($g -in @('a', 'b')) {
          $sres = Invoke-QualityProbe -SourceProfile $src -PhaseName 'sentence' -Group $g `
            -Log (Join-Path $outDir "$g-$kind-sentence.log")
          $sentenceRows = $sres.rows
        }
        $states["$g-$kind"] = [ordered]@{
          pool = $rows; sentence = $sentenceRows; init_line = $res.init_line
          pool_wall_ms = $res.wall_ms; prep_ms = $res.prep_ms; max_row_ms = $res.max_row_ms
        }
      }
    }
    $aRemote = Invoke-QualityProbe -SourceProfile $script:MasterPaths.a_cold -PhaseName 'pool-remote' -Group a `
      -Log (Join-Path $outDir 'a-cold-pool-remote.log')
    $localPoolSameRemote = $true
    foreach ($r in @($states['a-cold'].pool | Where-Object { $_.status -ne 'skipped' })) {
      $rr = Find-Row $aRemote.rows $r.id
      if (-not (Test-NativePoolSame $r $rr)) { $localPoolSameRemote = $false }
    }

    $blindObj = Get-Content -Raw -LiteralPath $corpusPath | ConvertFrom-Json
    for ($i = 0; $i -lt $blindObj.cases.Count; $i += 2) {
      $blindObj.cases[$i].target = '不存在的目标词XYZ' + $i
    }
    $blindCorpus = Join-Path $outDir 'blind-corpus.json'
    $blindObj | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $blindCorpus -Encoding utf8
    $blindA = Invoke-QualityProbe -SourceProfile $script:MasterPaths.a_cold -PhaseName 'pool' -Group a -CorpusFile $blindCorpus `
      -Log (Join-Path $outDir 'blind-a-pool.log')
    $blindC = Invoke-QualityProbe -SourceProfile $script:MasterPaths.a_cold -PhaseName 'neural' -Group c -CorpusFile $blindCorpus `
      -Log (Join-Path $outDir 'blind-c-neural.log')
    $blindPoolSame = $true; $blindViewSame = $true
    foreach ($r in @($states['a-cold'].pool | Where-Object { $_.status -ne 'skipped' })) {
      $ba = Find-Row $blindA.rows $r.id
      $bc = Find-Row $blindC.rows $r.id
      $origC = Find-Row $states['c-cold'].pool $r.id
      if ($r.raw_scanned -ne $ba.raw_scanned -or $r.termination -cne $ba.termination -or
          (@(Get-PoolTextArray $r) -join "`n") -cne (@(Get-PoolTextArray $ba) -join "`n")) {
        $blindPoolSame = $false
      }
      if ($null -eq $origC -or $null -eq $bc -or
          (@($origC.view | ForEach-Object { $_.text }) -join "`n") -cne (@($bc.view | ForEach-Object { $_.text }) -join "`n") -or
          $r.native_first -cne $bc.native_first) {
        $blindViewSame = $false
      }
    }

    $cNativeMatchesA = $true; $dNativeMatchesB = $true
    foreach ($r in $states['a-cold'].pool) {
      $rc = Find-Row $states['c-cold'].pool $r.id
      if ($r.status -ne 'skipped' -and -not (Test-NativePoolSame $r $rc)) { $cNativeMatchesA = $false }
    }
    foreach ($r in $states['b-cold'].pool) {
      $rd = Find-Row $states['d-cold'].pool $r.id
      if ($r.status -ne 'skipped' -and -not (Test-NativePoolSame $r $rd)) { $dNativeMatchesB = $false }
    }

    $evalIds = @($corpus.cases | Where-Object { $_.group -cin @('long-sentence', 'context-homophone') } | ForEach-Object { [string]$_.id })
    $nonSkIds = @($corpus.cases.id)
    $hist = [ordered]@{
      a_main17_text_top1 = @($states['a-cold'].sentence | Where-Object { $_.id -cin $evalIds -and [int]$_.text_rank -eq 1 }).Count
      b_main17_text_top1 = @($states['b-cold'].sentence | Where-Object { $_.id -cin $evalIds -and [int]$_.text_rank -eq 1 }).Count
      a_all_cold_text_top1 = @($states['a-cold'].sentence | Where-Object { $_.status -ne 'skipped' -and [int]$_.text_rank -eq 1 }).Count
      b_all_cold_text_top1 = @($states['b-cold'].sentence | Where-Object { $_.status -ne 'skipped' -and [int]$_.text_rank -eq 1 }).Count
      a_main17_top5_hit = @($states['a-cold'].sentence | Where-Object { $_.id -cin $evalIds -and $_.top5_hit }).Count
      b_main17_top5_hit = @($states['b-cold'].sentence | Where-Object { $_.id -cin $evalIds -and $_.top5_hit }).Count
      a_all_cold_top5_hit = @($states['a-cold'].sentence | Where-Object { $_.status -ne 'skipped' -and $_.top5_hit }).Count
      b_all_cold_top5_hit = @($states['b-cold'].sentence | Where-Object { $_.status -ne 'skipped' -and $_.top5_hit }).Count
    }
    $histExp = [ordered]@{ a_main17_text_top1 = 12; b_main17_text_top1 = 13; a_all_cold_text_top1 = 28; b_all_cold_text_top1 = 29; a_main17_top5_hit = 12; b_main17_top5_hit = 13; a_all_cold_top5_hit = 30; b_all_cold_top5_hit = 31 }
    $histMatch = $true
    foreach ($k in $histExp.Keys) { if ([int]$hist[$k] -ne [int]$histExp[$k]) { $histMatch = $false } }

    $stateSummary = [ordered]@{}
    foreach ($kind in 'cold', 'learned') {
      foreach ($g in 'a', 'b', 'c', 'd') {
        $stateSummary["$g-$kind"] = Get-StateMetrics $states["$g-$kind"].pool
      }
    }

    $ghStates = [ordered]@{}
    foreach ($g in 'a', 'b', 'c', 'd') {
      $src = if ($g -in @('a', 'c')) { $script:MasterPaths.a_cold } else { $script:MasterPaths.b_cold }
      $phaseName = if ($g -in @('a', 'b')) { 'pool' } else { 'neural' }
      $r = Invoke-QualityProbe -SourceProfile $src -PhaseName $phaseName -Group $g -CorpusFile $homophonePath `
        -Log (Join-Path $outDir "gh-$g-cold-pool.log")
      $ghStates[$g] = $r.rows
    }
    $ghTable = @()
    foreach ($c in $homophoneCorpus.cases) {
      $ra = Find-Row $ghStates.a $c.id; $rb = Find-Row $ghStates.b $c.id
      $rc = Find-Row $ghStates.c $c.id; $rd = Find-Row $ghStates.d $c.id
      $ghTable += [ordered]@{
        id = $c.id; context = [string]$c.context
        target = $c.target; a_pool_first = $ra.view_first; c_view_first = $rc.view_first
        b_pool_first = $rb.view_first; d_view_first = $rd.view_first
        a_target_text_rank = [int]$ra.text_rank; c_view_rank = [int]$rc.view_rank
        b_target_text_rank = [int]$rb.text_rank; d_view_rank = [int]$rd.view_rank
        c_order_changed = [bool]$rc.order_changed; d_order_changed = [bool]$rd.order_changed
        c_neural_status = $rc.neural_status; d_neural_status = $rd.neural_status
        c_score_ms = $rc.score_ms; d_score_ms = $rd.score_ms
      }
    }

    $gramLogs = @{}
    foreach ($g in 'a', 'b', 'c', 'd') {
      $txt = (Get-ChildItem -LiteralPath (Join-Path $outDir "logs-$g-cold-pool") -File -ErrorAction SilentlyContinue | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
      $gramLogs[$g] = [regex]::IsMatch($txt, 'gram_db\.cc:\d+\] loading gram db:')
    }

    $matrix = [ordered]@{
      identity_head = $identity.git_head
      runner_script_sha256 = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash
      selected_model = $selectedId
      historical_sentence_check = $hist
      expected_024_historical = $histExp
      historical_matches_024 = $histMatch
      collection_invariance = [ordered]@{
        c_native_equals_a = $cNativeMatchesA; d_native_equals_b = $dNativeMatchesB
        local_pool_equals_remote_pool_a = $localPoolSameRemote
        blind_pool_identical = $blindPoolSame; blind_view_identical = $blindViewSame
      }
      state_metrics = $stateSummary
      comparisons = [ordered]@{
        cold_c_vs_a_eval17_view = Measure-ViewComparison $states['a-cold'].pool $states['c-cold'].pool $evalIds 'view'
        cold_c_vs_a_all_view = Measure-ViewComparison $states['a-cold'].pool $states['c-cold'].pool $nonSkIds 'view'
        cold_d_vs_b_eval17_view = Measure-ViewComparison $states['b-cold'].pool $states['d-cold'].pool $evalIds 'view'
        cold_d_vs_b_all_view = Measure-ViewComparison $states['b-cold'].pool $states['d-cold'].pool $nonSkIds 'view'
        learned_c_vs_a_all_view = Measure-ViewComparison $states['a-learned'].pool $states['c-learned'].pool $nonSkIds 'view'
        learned_d_vs_b_all_view = Measure-ViewComparison $states['b-learned'].pool $states['d-learned'].pool $nonSkIds 'view'
        cold_d_vs_c_all_view = Measure-ViewComparison $states['c-cold'].pool $states['d-cold'].pool $nonSkIds 'view'
        cold_b_vs_a_all_text = Measure-ViewComparison $states['a-cold'].pool $states['b-cold'].pool $nonSkIds 'native-text'
        cold_b_vs_a_eval17_text = Measure-ViewComparison $states['a-cold'].pool $states['b-cold'].pool $evalIds 'native-text'
      }
      grammar_log_evidence = $gramLogs
      homophone_extra_table = $ghTable
      rows = $states
    }
    Save-Json (Join-Path $outDir 'matrix.json') $matrix
    if (-not $cNativeMatchesA -or -not $dNativeMatchesB -or -not $localPoolSameRemote -or
        -not $blindPoolSame -or -not $blindViewSame -or -not $histMatch) {
      throw "Replay invariance or historical 024 check failed; see $outDir\matrix.json"
    }
    Write-Output ('REPLAY_OK ' + (Join-Path $outDir 'matrix.json') + ' hist_match=' + $histMatch)
    if ($Phase -eq 'Replay') { return }
  }

  if ($Phase -in @('Commit', 'All')) {
    $outDir = Join-Path $Root 'commit'
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $commitRes = [ordered]@{}
    foreach ($kind in 'cold', 'learned') {
      foreach ($g in 'a', 'b', 'c', 'd') {
        $src = if ($g -in @('a', 'c')) {
          if ($kind -eq 'cold') { $script:MasterPaths.a_cold } else { $script:MasterPaths.a_learned }
        } else {
          if ($kind -eq 'cold') { $script:MasterPaths.b_cold } else { $script:MasterPaths.b_learned }
        }
        $nativeRows = @()
        $policyRows = @()
        $maxNativeCaseS = 0.0; $maxPolicyCaseS = 0.0
        foreach ($id in $corpus.cases.id) {
          if ($g -in @('a', 'b')) {
            $swN = [Diagnostics.Stopwatch]::StartNew()
            $nr = Invoke-QualityProbe -SourceProfile $src -PhaseName 'commit' -Group $g -Case $id `
              -Log (Join-Path $outDir "$g-$kind-native-$id.log")
            $swN.Stop()
            $maxNativeCaseS = [math]::Max($maxNativeCaseS, $swN.Elapsed.TotalSeconds)
            $nativeRows += $nr.rows[0]
          }
          $swP = [Diagnostics.Stopwatch]::StartNew()
          $cr = Invoke-QualityProbe -SourceProfile $src -PhaseName 'neural-commit' -Group $g -Case $id `
            -Log (Join-Path $outDir "$g-$kind-neuralpol-$id.log")
          $swP.Stop()
          $maxPolicyCaseS = [math]::Max($maxPolicyCaseS, $swP.Elapsed.TotalSeconds)
          $policyRows += $cr.rows[0]
        }
        if ($maxNativeCaseS -gt 10.0 -or $maxPolicyCaseS -gt 10.0) {
          throw "Commit per-case copy+probe+cleanup >10s for $g-$kind (native=$maxNativeCaseS policy=$maxPolicyCaseS)"
        }
        $key = "$g-$kind"
        $sumConf = 0; $succCount = 0; $selectedFail = 0
        foreach ($r in $policyRows) {
          $att = $r.attempts[0]
          if ($att.success) { ++$succCount; $sumConf += [int]$att.confirmations }
          if ($att.used_neural_top1 -and -not $att.selected) { ++$selectedFail }
        }
        $commitRes[$key] = [ordered]@{
          native_commit_success = if ($nativeRows.Count -gt 0) { @($nativeRows | Where-Object { $_.attempts[0].success }).Count } else { $null }
          native_commit_confirm_sum = if ($nativeRows.Count -gt 0) { ($nativeRows | ForEach-Object { [int]$_.attempts[0].confirmations } | Measure-Object -Sum).Sum } else { $null }
          top1_policy_success = $succCount
          top1_policy_total = $policyRows.Count
          top1_policy_confirm_sum_on_success = $sumConf
          top1_policy_selected_failures = $selectedFail
          max_native_case_seconds = [math]::Round($maxNativeCaseS, 3)
          max_policy_case_seconds = [math]::Round($maxPolicyCaseS, 3)
          native_commit_rows = $nativeRows
          top1_policy_rows = $policyRows
        }
        Write-Output ("COMMIT_GROUP_DONE $key native=$($commitRes[$key].native_commit_success) top1_policy=$succCount/$($policyRows.Count) conf_sum=$sumConf")
      }
    }
    Save-Json (Join-Path $outDir 'commit-matrix.json') ([ordered]@{
      identity_head = $identity.git_head
      runner_script_sha256 = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash
      states = $commitRes
    })
    Write-Output ('COMMIT_OK ' + (Join-Path $outDir 'commit-matrix.json'))
    if ($Phase -eq 'Commit') { return }
  }

  if ($Phase -in @('Boundary', 'All')) {
    $outDir = Join-Path $Root 'boundary'
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $bRows = @()
    $overruns = @()
    $invFails = @()
    $top1DiffAC = @(); $top1DiffBD = @()
    $byKey = @{}
    foreach ($id in $corpus.boundary_cases.id) {
      foreach ($g in 'a', 'b', 'c', 'd') {
        $src = if ($g -in @('a', 'c')) { $script:MasterPaths.a_cold } else { $script:MasterPaths.b_cold }
        foreach ($mode in 'boundary', 'boundary-remote') {
          $sw = [Diagnostics.Stopwatch]::StartNew()
          $profile = Join-Path $Root "run\bnd-$g-$mode-$id"
          try {
            Copy-Profile $src $profile
            $result = Invoke-QualityProbe -SourceProfile $profile -PhaseName $mode -Group $g -NoCopy -Case $id `
              -Log (Join-Path $outDir "$g-$mode-$id.log")
          } finally {
            Remove-OwnedDir $profile
          }
          $sw.Stop()
          $row = $result.rows[0]
          $invOk = Test-BoundaryRowInvariants $row
          $rec = [ordered]@{
            id = $id; group = $g; mode = $mode; ms = $row.ms
            case_seconds = [math]::Round($sw.Elapsed.TotalSeconds, 4)
            invariants_ok = $invOk; removed = -not (Test-Path -LiteralPath $profile)
            top1 = $row.top1; space_text = $row.space_text
            warm_key_p50_ms = [double]$row.warm_key_p50_ms
            warm_key_p95_ms = [double]$row.warm_key_p95_ms
          }
          $bRows += $rec
          if ($rec.case_seconds -gt 10) { $overruns += "$g-$mode-$id" }
          if (-not $invOk) { $invFails += "$g-$mode-$id" }
          if ($mode -eq 'boundary') {
            $k = "$g-$id"
            $byKey[$k] = $row
          }
        }
      }
    }
    foreach ($c in $corpus.boundary_cases) {
      $id = $c.id
      foreach ($pr in @(@('a', 'c'), @('b', 'd'))) {
        $r1 = $byKey["$($pr[0])-$id"]; $r2 = $byKey["$($pr[1])-$id"]
        if ($r1.top1 -cne $r2.top1 -or $r1.space_text -cne $r2.space_text) {
          if ($pr[0] -eq 'a') { $top1DiffAC += $id } else { $top1DiffBD += $id }
        }
      }
    }
    $maxCaseS = ($bRows | ForEach-Object { [double]$_.case_seconds } | Measure-Object -Maximum).Maximum
    Save-Json (Join-Path $outDir 'boundary.json') ([ordered]@{
      identity_head = $identity.git_head
      runs = $bRows.Count; overruns_over_10s = $overruns; invariant_failures = $invFails
      max_case_seconds = [math]::Round([double]$maxCaseS, 4)
      top1_or_space_diff_c_vs_a_local = $top1DiffAC; top1_or_space_diff_d_vs_b_local = $top1DiffBD
      all_clean = ($overruns.Count -eq 0 -and $invFails.Count -eq 0 -and $top1DiffAC.Count -eq 0 -and $top1DiffBD.Count -eq 0)
      rows = $bRows
    })
    $bAllClean = ($overruns.Count -eq 0 -and $invFails.Count -eq 0 -and $top1DiffAC.Count -eq 0 -and $top1DiffBD.Count -eq 0)
    if (-not $bAllClean) { throw "Boundary invariants/overruns/diffs failed; see $outDir\boundary.json" }
    Write-Output ('BOUNDARY_OK max_case_s=' + [math]::Round([double]$maxCaseS, 3))
    if ($Phase -eq 'Boundary') { return }
  }

  if ($Phase -in @('Fallback', 'All')) {
    $outDir = Join-Path $Root 'fallback'
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $aRowsAll = Read-RowsLog (Join-Path $Root 'replay/a-cold-pool.log')
    $bRowsAll = Read-RowsLog (Join-Path $Root 'replay/b-cold-pool.log')
    $scratchFault = Join-Path $Root 'fault-models'
    Remove-OwnedDir $scratchFault
    $missDir = Join-Path $scratchFault 'missing'
    $corDir = Join-Path $scratchFault 'corrupt'
    $missMetaDir = Join-Path $scratchFault 'missing-with-meta'
    New-Item -ItemType Directory -Force -Path $missDir, $corDir, $missMetaDir | Out-Null
    $corFile = Join-Path $corDir $sel.file_name
    [IO.File]::WriteAllBytes($corFile, (New-Object byte[] 2048))
    $neuralSrcDir = Split-Path -Parent $NeuralModel
    foreach ($dir in @($corDir, $missMetaDir)) {
      Copy-Item -LiteralPath (Join-Path $neuralSrcDir $sel.meta_file) -Destination (Join-Path $dir $sel.meta_file)
      Copy-Item -LiteralPath (Join-Path $neuralSrcDir $sel.vocab_file) -Destination (Join-Path $dir $sel.vocab_file)
    }

    $modes = [ordered]@{
      disabled = [ordered]@{ AUTOIME_NEURAL_MODEL = ''; AUTOIME_NEURAL_ORT_LIB = ''; AUTOIME_NEURAL_TIMEOUT_MS = '50' }
      missing_model = [ordered]@{ AUTOIME_NEURAL_MODEL = (Join-Path $missDir $sel.file_name); AUTOIME_NEURAL_ORT_LIB = $OrtLib; AUTOIME_NEURAL_TIMEOUT_MS = '50' }
      missing_file_with_meta = [ordered]@{ AUTOIME_NEURAL_MODEL = (Join-Path $missMetaDir $sel.file_name); AUTOIME_NEURAL_ORT_LIB = $OrtLib; AUTOIME_NEURAL_TIMEOUT_MS = '50' }
      corrupt_model = [ordered]@{ AUTOIME_NEURAL_MODEL = $corFile; AUTOIME_NEURAL_ORT_LIB = $OrtLib; AUTOIME_NEURAL_TIMEOUT_MS = '50' }
      forced_timeout = [ordered]@{ AUTOIME_NEURAL_MODEL = $NeuralModel; AUTOIME_NEURAL_ORT_LIB = $OrtLib; AUTOIME_NEURAL_TIMEOUT_MS = '0' }
    }
    $fallbackSummary = [ordered]@{}
    foreach ($mname in $modes.Keys) {
      $cRun = Invoke-QualityProbe -SourceProfile $script:MasterPaths.a_cold -PhaseName 'neural' -Group c -NeuralEnv $modes[$mname] `
        -Log (Join-Path $outDir "c-cold-$mname.log")
      $dRun = Invoke-QualityProbe -SourceProfile $script:MasterPaths.b_cold -PhaseName 'neural' -Group d -NeuralEnv $modes[$mname] `
        -Log (Join-Path $outDir "d-cold-$mname.log")
      $cSameA = $true; $dSameB = $true
      $statusC = @{}; $statusD = @{}
      foreach ($r in $cRun.rows) {
        if ($r.status -eq 'skipped') { continue }
        $ns = [string]$r.neural_status
        $statusC[$ns] = 1 + [int]($statusC[$ns] ?? 0)
        $ar = Find-Row $aRowsAll $r.id
        if ($r.native_first -cne $ar.native_first -or
            (@($r.view | ForEach-Object { $_.text }) -join "`n") -cne (@($ar.pool | ForEach-Object { $_.text }) -join "`n") -or
            -not $r.page_preserved) { $cSameA = $false }
      }
      foreach ($r in $dRun.rows) {
        if ($r.status -eq 'skipped') { continue }
        $ns = [string]$r.neural_status
        $statusD[$ns] = 1 + [int]($statusD[$ns] ?? 0)
        $br = Find-Row $bRowsAll $r.id
        if ($r.native_first -cne $br.native_first -or
            (@($r.view | ForEach-Object { $_.text }) -join "`n") -cne (@($br.pool | ForEach-Object { $_.text }) -join "`n") -or
            -not $r.page_preserved) { $dSameB = $false }
      }
      $fallbackSummary[$mname] = [ordered]@{
        c_equals_a_view = $cSameA; d_equals_b_view = $dSameB
        c_status_counts = $statusC; d_status_counts = $statusD
        c_init_line = $cRun.init_line; d_init_line = $dRun.init_line
      }
    }

    # Real async owner fault tests via fixture helper (bounded 60s each).
    $fixtureExe = Join-Path $BuildDir 'autoime_fixture.exe'
    $env:AUTOIME_RIME_DLL = Join-Path $Layout 'rime.dll'
    $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $Layout 'data'
    $env:AUTOIME_RESOURCES_DIR = Join-Path $Layout 'resources'
    $env:AUTOIME_FIXTURE_PROFILE_BASE = $script:MasterPaths.a_cold
    $env:AUTOIME_SETTINGS_FILE = Join-Path $Root 'fallback-fixture-settings.ini'
    $env:AUTOIME_TEST_NEURAL_MODEL = $NeuralModel
    $env:AUTOIME_TEST_NEURAL_ORT_LIB = $OrtLib
    $env:AUTOIME_NEURAL_MANIFEST = Join-Path $Layout 'resources\neural-model.json'
    $ownerFaults = @()
    foreach ($fk in 'timeout', 'corrupt') {
      $flog = Join-Path $outDir "owner-fault-$fk.log"
      $ferr = Join-Path $outDir "owner-fault-$fk.err.log"
      $swf = [Diagnostics.Stopwatch]::StartNew()
      $fp = Start-Process -FilePath $fixtureExe -ArgumentList @('--neural-fault', $fk) -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $flog -RedirectStandardError $ferr
      if (-not $fp.WaitForExit(60000)) {
        Stop-Process -Id $fp.Id -Force -ErrorAction SilentlyContinue
        $fp.WaitForExit()
        throw "owner fault $fk timed out"
      }
      $swf.Stop()
      $txt = Get-Content -LiteralPath $flog -Raw -Encoding utf8
      $line = (@($txt -split "`r?`n" | Where-Object { $_ -like 'NEURAL_OWNER_FAULT *' }))[0]
      $ownerFaults += [ordered]@{ kind = $fk; exit_code = $fp.ExitCode; wall_ms = [math]::Round($swf.Elapsed.TotalMilliseconds, 1); line = $line }
    }
    Remove-OwnedDir $scratchFault
    $allModesPass = $true
    foreach ($k in $fallbackSummary.Keys) {
      if (-not $fallbackSummary[$k].c_equals_a_view -or -not $fallbackSummary[$k].d_equals_b_view) { $allModesPass = $false }
    }
    $ownerFaultsPass = (@($ownerFaults | Where-Object { $_.exit_code -ne 0 }).Count -eq 0)
    Save-Json (Join-Path $outDir 'fallback.json') ([ordered]@{
      identity_head = $identity.git_head
      modes = $fallbackSummary; owner_faults = $ownerFaults
      remaining_temp_copies = @(Get-ChildItem -LiteralPath (Join-Path $Root 'run') -Directory -Filter 'tmp-prof-*' -ErrorAction SilentlyContinue).Count
      all_pass = ($allModesPass -and $ownerFaultsPass)
    })
    if (-not ($allModesPass -and $ownerFaultsPass)) { throw 'Fallback checks failed; see fallback.json' }
    Write-Output ('FALLBACK_OK pass=' + ($allModesPass -and $ownerFaultsPass))
    if ($Phase -eq 'Fallback') { return }
  }

  if ($Phase -in @('Latency', 'All')) {
    $outDir = Join-Path $Root 'latency'
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    function Measure-SharedOne([string]$Label, [string]$TagSuffix) {
      $tag = "$Label-$TagSuffix"
      $logDir = Join-Path $outDir "logs-$tag"
      New-Item -ItemType Directory -Force -Path $logDir | Out-Null
      Use-CommonEnv (Join-Path $Root "latency-unused-$Label")
      Remove-Item Env:AUTOIME_GRAMMAR_ENABLE -ErrorAction SilentlyContinue
      Remove-Item Env:AUTOIME_GRAMMAR_MODEL -ErrorAction SilentlyContinue
      Remove-Item Env:AUTOIME_NEURAL_MODEL -ErrorAction SilentlyContinue
      Remove-Item Env:AUTOIME_NEURAL_ORT_LIB -ErrorAction SilentlyContinue
      Remove-Item Env:AUTOIME_NEURAL_MANIFEST -ErrorAction SilentlyContinue
      Remove-Item Env:AUTOIME_NEURAL_TIMEOUT_MS -ErrorAction SilentlyContinue
      if ($Label -in @('b', 'd')) {
        $env:AUTOIME_GRAMMAR_ENABLE = '1'
        $env:AUTOIME_GRAMMAR_MODEL = $GrammarModel
      } else {
        $env:AUTOIME_GRAMMAR_ENABLE = '0'
      }
      if ($Label -in @('c', 'd')) {
        $env:AUTOIME_NEURAL_ENABLE = '1'
        $env:AUTOIME_NEURAL_MODEL = $NeuralModel
        $env:AUTOIME_NEURAL_ORT_LIB = $OrtLib
        $env:AUTOIME_NEURAL_MANIFEST = Join-Path $Layout 'resources\neural-model.json'
        $env:AUTOIME_NEURAL_TIMEOUT_MS = '50'
      } else {
        $env:AUTOIME_NEURAL_ENABLE = '0'
      }
      $env:AUTOIME_RIME_LOG_DIR = $logDir
      $sOut = Join-Path $outDir "$tag-shared.log"
      $sErr = Join-Path $outDir "$tag-shared.err.log"
      $compilersAtStart = Get-HeavyCompilerCount
      $sw = [Diagnostics.Stopwatch]::StartNew()
      $proc = Start-Process -FilePath $SharedProbe -ArgumentList @(
        '--engine', (Join-Path $Layout 'autoime_engine.exe'),
        '--resources-dir', (Join-Path $Layout 'resources')
      ) -PassThru -WindowStyle Hidden -RedirectStandardOutput $sOut -RedirectStandardError $sErr
      $maxWs = 0L; $maxPeak = 0L
      $maxTcp = 0; $maxUdp = 0
      $compilersDuringMax = 0
      while (-not $proc.HasExited) {
        $owners = @(Get-CimInstance Win32_Process -Filter "Name='autoime_engine.exe'" -ErrorAction SilentlyContinue |
          Where-Object { $_.ParentProcessId -eq $proc.Id })
        $pidsNow = @($owners | ForEach-Object { [int]$_.ProcessId })
        foreach ($o in $owners) {
          $gp = Get-Process -Id $o.ProcessId -ErrorAction SilentlyContinue
          if ($gp) {
            if ($gp.WorkingSet64 -gt $maxWs) { $maxWs = $gp.WorkingSet64 }
            if ($gp.PeakWorkingSet64 -gt $maxPeak) { $maxPeak = $gp.PeakWorkingSet64 }
          }
        }
        if ($pidsNow.Count -gt 0) {
          $ns = Get-NetworkSnapshot $pidsNow
          if ($ns.tcp_connections -gt $maxTcp) { $maxTcp = $ns.tcp_connections }
          if ($ns.udp_endpoints -gt $maxUdp) { $maxUdp = $ns.udp_endpoints }
        }
        $cNow = Get-HeavyCompilerCount
        if ($cNow -gt $compilersDuringMax) { $compilersDuringMax = $cNow }
        Start-Sleep -Milliseconds 100
      }
      if (-not $proc.WaitForExit(5000)) {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
        throw "shared probe did not exit cleanly for $tag"
      }
      $sw.Stop()
      $outText = Get-Content -LiteralPath $sOut -Raw
      $p50 = 0.0; $p95 = 0.0; $latN = 0; $latPass = $false
      if ($outText -match 'ipc_key_to_snapshot_latency=([A-Z]+)\s+ms=[0-9.]+\s+detail:\s+n=(\d+)\s+p50=([0-9.]+)ms\s+p95=([0-9.]+)ms') {
        $latPass = $Matches[1] -eq 'PASS'
        $latN = [int]$Matches[2]
        $p50 = [double]$Matches[3]
        $p95 = [double]$Matches[4]
      } else {
        throw "Could not parse ipc_key_to_snapshot_latency from $sOut"
      }
      $fails = @([regex]::Matches($outText, 'RESULT ([a-z0-9_]+)=FAIL') | ForEach-Object { $_.Groups[1].Value })
      $logs = (Get-ChildItem -LiteralPath $logDir -File -ErrorAction SilentlyContinue | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
      return [ordered]@{
        p50_ms = $p50; p95_ms = $p95; samples = $latN; latency_pass = $latPass
        owner_max_working_set_mb = [math]::Round($maxWs / 1048576.0, 3)
        owner_peak_working_set_mb = [math]::Round($maxPeak / 1048576.0, 3)
        log_loaded_gram = [regex]::IsMatch($logs, 'gram_db\.cc:\d+\] loading gram db:')
        suite_all_pass = ($fails.Count -eq 0); failed_checks = $fails
        wall_seconds = [math]::Round($sw.Elapsed.TotalSeconds, 3)
        compilers_at_start = $compilersAtStart; compilers_max_during = $compilersDuringMax
        network_max_tcp = $maxTcp; network_max_udp = $maxUdp
      }
    }

    $latRuns = [ordered]@{}
    foreach ($label in 'a', 'b', 'c', 'd') {
      $list = @()
      for ($r = 1; $r -le $LatencyRuns; ++$r) {
        $list += ,(Measure-SharedOne $label "run$r")
        Write-Output ("LAT_RUN_DONE $label $r p95=$($list[-1].p95_ms) ws_peak=$($list[-1].owner_peak_working_set_mb)")
      }
      $latRuns[$label] = $list
    }
    $batch2 = [ordered]@{}
    foreach ($label in 'a', 'b', 'c', 'd') {
      $list = @()
      for ($r = 1; $r -le $LatencyRuns; ++$r) {
        $list += ,(Measure-SharedOne $label "b2-$r")
      }
      $batch2[$label] = $list
    }

    $fixtureExe = Join-Path $BuildDir 'autoime_fixture.exe'
    $env:AUTOIME_RIME_DLL = Join-Path $Layout 'rime.dll'
    $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $Layout 'data'
    $env:AUTOIME_RESOURCES_DIR = Join-Path $Layout 'resources'
    $env:AUTOIME_FIXTURE_PROFILE_BASE = $script:MasterPaths.a_cold
    $env:AUTOIME_SETTINGS_FILE = Join-Path $Root 'lat-fixture-settings.ini'
    $env:AUTOIME_TEST_NEURAL_MODEL = $NeuralModel
    $env:AUTOIME_TEST_NEURAL_ORT_LIB = $OrtLib
    $env:AUTOIME_NEURAL_MANIFEST = Join-Path $Layout 'resources\neural-model.json'
    $latOutFile = Join-Path $outDir 'neural-owner-lat.out.log'
    $latErrFile = Join-Path $outDir 'neural-owner-lat.err.log'
    $compilersBeforeOwnerLat = Get-HeavyCompilerCount
    $swLat = [Diagnostics.Stopwatch]::StartNew()
    $fproc = Start-Process -FilePath $fixtureExe -ArgumentList @('--neural-owner-lat') -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput $latOutFile -RedirectStandardError $latErrFile
    $latMaxTcp = 0; $latMaxUdp = 0; $nlatOwnerPeakMb = 0.0
    while (-not $fproc.HasExited) {
      $own = @(Get-CimInstance Win32_Process -Filter "Name='autoime_engine.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -like "*nlat-*" -and $_.ExecutablePath -like "*plan-025*" })
      foreach ($op in $own) {
        $gp = Get-Process -Id $op.ProcessId -ErrorAction SilentlyContinue
        if ($gp -and $gp.PeakWorkingSet64 -gt 0) {
          $mb = [math]::Round($gp.PeakWorkingSet64 / 1048576.0, 3)
          if ($mb -gt $nlatOwnerPeakMb) { $nlatOwnerPeakMb = $mb }
        }
      }
      if ($own.Count -gt 0) {
        $ns = Get-NetworkSnapshot @($own | ForEach-Object { [int]$_.ProcessId })
        if ($ns.tcp_connections -gt $latMaxTcp) { $latMaxTcp = $ns.tcp_connections }
        if ($ns.udp_endpoints -gt $latMaxUdp) { $latMaxUdp = $ns.udp_endpoints }
      }
      Start-Sleep -Milliseconds 60
    }
    $swLat.Stop()
    if (-not $fproc.WaitForExit(5000)) { Stop-Process -Id $fproc.Id -Force -ErrorAction SilentlyContinue }
    $ownerLatJson = $null
    foreach ($l in (Get-Content -LiteralPath $latOutFile -Encoding utf8)) {
      if ($l.StartsWith('NEURAL_OWNER_LAT ')) { $ownerLatJson = $l.Substring('NEURAL_OWNER_LAT '.Length) | ConvertFrom-Json }
    }
    $ownerLatExit = $fproc.ExitCode

    $summaryByLabel = @{}
    foreach ($label in 'a', 'b', 'c', 'd') {
      $runs = $latRuns[$label]
      $p95s = @($runs | ForEach-Object { [double]$_.p95_ms })
      $summaryByLabel[$label] = [ordered]@{
        run_count = $runs.Count
        p50_values_ms = @($runs | ForEach-Object { $_.p50_ms })
        p95_values_ms = $p95s
        p95_all_le_10 = (@($p95s | Where-Object { $_ -gt 10.0 }).Count -eq 0)
        latency_pass_all = (@($runs | Where-Object { -not $_.latency_pass }).Count -eq 0)
        suite_all_pass_all = (@($runs | Where-Object { -not $_.suite_all_pass }).Count -eq 0)
        owner_max_working_set_mb_max = ($runs | ForEach-Object { [double]$_.owner_max_working_set_mb } | Measure-Object -Maximum).Maximum
        owner_peak_working_set_mb_max = ($runs | ForEach-Object { [double]$_.owner_peak_working_set_mb } | Measure-Object -Maximum).Maximum
        gram_loaded_matches = (@($runs | Where-Object { $_.log_loaded_gram -ne ($label -in @('b', 'd')) }).Count -eq 0)
        max_network_tcp = ($runs | ForEach-Object { $_.network_max_tcp } | Measure-Object -Maximum).Maximum
        max_network_udp = ($runs | ForEach-Object { $_.network_max_udp } | Measure-Object -Maximum).Maximum
      }
    }
    $memBudgetMb = if ($selectedId -eq '25m') { 160.0 } else { 96.0 }
    $memDeltaCA = [double]$summaryByLabel['c'].owner_peak_working_set_mb_max - [double]$summaryByLabel['a'].owner_peak_working_set_mb_max
    $memDeltaDB = [double]$summaryByLabel['d'].owner_peak_working_set_mb_max - [double]$summaryByLabel['b'].owner_peak_working_set_mb_max
    Save-Json (Join-Path $outDir 'latency-memory.json') ([ordered]@{
      identity_head = $identity.git_head; selected_model = $selectedId
      owner_peak_working_set_budget_mb = $memBudgetMb
      summary = $summaryByLabel; runs = $latRuns; batch2 = $batch2
      memory_delta_owner_peak_c_minus_a_mb = [math]::Round($memDeltaCA, 3)
      memory_delta_owner_peak_d_minus_b_mb = [math]::Round($memDeltaDB, 3)
      memory_within_budget = ($memDeltaCA -le $memBudgetMb -and $memDeltaDB -le $memBudgetMb)
      note_shared_probe_loads_model = 'rime_shared_probe only sends normal keys; owner background model loads lazily on first neural request, so key-path owner WS delta reflects config-only footprint. Model-resident owner peak measured in owner_async_latency.owner_peak_mb.'
      owner_async_latency = [ordered]@{
        wall_seconds = [math]::Round($swLat.Elapsed.TotalSeconds, 3); exit_code = $ownerLatExit
        compilers_at_start = $compilersBeforeOwnerLat; owner_peak_working_set_mb = $nlatOwnerPeakMb
        max_tcp = $latMaxTcp; max_udp = $latMaxUdp; parsed = $ownerLatJson
      }
    })
    $memory_within_budget = ($memDeltaCA -le $memBudgetMb -and $memDeltaDB -le $memBudgetMb)
    $batch2AllPass = $true
    foreach ($g in 'a', 'b', 'c', 'd') {
      foreach ($r in $batch2[$g]) {
        if ($r.p95_ms -gt 10.0 -or -not $r.suite_all_pass -or $r.log_loaded_gram -ne ($g -in @('b', 'd'))) { $batch2AllPass = $false }
      }
    }
    $batch1Ac03Pass = (@($summaryByLabel.Values | Where-Object { -not $_.p95_all_le_10 -or -not $_.suite_all_pass_all -or -not $_.gram_loaded_matches -or $_.max_network_tcp -ne 0 -or $_.max_network_udp -ne 0 }).Count -eq 0)
    $latOk = $memory_within_budget -and $batch1Ac03Pass -and
      ($ownerLatExit -eq 0) -and ($null -ne $ownerLatJson) -and ([double]$ownerLatJson.e2e_p95_ms -le 100.0)
    [ordered]@{
      ac03_compliant_batch1_all_p95_le_10 = $batch1Ac03Pass
      batch2_retained_all_p95_le_10 = $batch2AllPass
      memory_within_budget = $memory_within_budget
      owner_async_within_budget = (($ownerLatExit -eq 0) -and ($null -ne $ownerLatJson) -and ([double]$ownerLatJson.e2e_p95_ms -le 100.0))
      lat_ok = $latOk
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outDir 'latency-ac03-gate.json') -Encoding utf8
    if (-not $latOk) { throw "Latency/memory gates failed (batches retained and saved); see $outDir\latency-memory.json" }
    Write-Output ('LATENCY_OK ' + (Join-Path $outDir 'latency-memory.json'))
    if ($Phase -eq 'Latency') { return }
  }
} finally {
  foreach ($k in $allEnvKeys) {
    [Environment]::SetEnvironmentVariable($k, $savedEnv[$k])
  }
}
exit 0
