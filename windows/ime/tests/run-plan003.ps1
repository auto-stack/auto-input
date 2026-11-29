# AutoInput PLAN-003 acceptance: personal Chinese lexicon and quick-add entry.
#
# Automated half of the plan's V-02..V-05: reading resolution (unambiguous and
# ambiguous), the save transaction, the three spellings of one record, restart
# isolation, the negative control and the failure path. Everything runs in an
# isolated profile; the installed product, the tray/language-bar entry and the
# windows themselves are the manual half (see the plan's T-04).
#
# Cost (PLAN-003 review F5): the engine operations of one profile state run as
# ONE process through `--batch` (the engine starts lazily, only a redeploy
# compiles), and the shared corpus is replayed with `rime_probe --cases-only`,
# which loads the engine's build without a maintenance of its own when the
# engine's build stamp matches. An engine start whose inputs are unchanged
# takes the non-full maintenance (build stamp). The same assertions are made
# as before; what changed is the number of dictionary passes, not what is
# checked. Recall inside a transaction step is read with `--personal-recall`,
# the production verifier.
#
# Evidence (PLAN-003 review F13): profile-a is a profile in which the word was
# saved through the transaction. The exact commands to replay the corpus
# against it (and to recreate such a profile) are printed at the end; rerun
# with -Keep to keep the profile on disk.
#
# Usage: powershell -ExecutionPolicy Bypass -File windows\ime\tests\run-plan003.ps1 [-Keep]
# Exit codes: 0 all checks pass, 2 preparation missing, 5 at least one check
# failed.
param(
  [string]$Root = "",
  [switch]$Keep
)

$ErrorActionPreference = "Stop"
$wall = [Diagnostics.Stopwatch]::StartNew()
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$ime = Split-Path -Parent $here
$repo = Split-Path -Parent (Split-Path -Parent $ime)
$engine = Join-Path $ime "build\autoime_engine.exe"
$probe = Join-Path $repo "windows\probe\build\rime_probe.exe"
$resources = Join-Path $repo "shared\resources"
$cases = Join-Path $repo "shared\tests\personal-lexicon.json"
$rimeDll = Join-Path $repo "windows\installer\stage\rime\rime.dll"
$rimeData = Join-Path $repo "windows\installer\stage\rime\data"

if (-not (Test-Path $engine)) {
  Write-Host "[plan003] ERROR: preparation missing - $engine (run windows\ime\build.cmd)"
  exit 2
}
if (-not (Test-Path $probe)) {
  Write-Host "[plan003] ERROR: preparation missing - $probe (run windows\probe\build.cmd)"
  exit 2
}
if (-not (Test-Path $rimeDll)) {
  Write-Host "[plan003] ERROR: preparation missing - $rimeDll"
  exit 2
}

if ([string]::IsNullOrWhiteSpace($Root)) {
  $Root = Join-Path $env:TEMP ("autoime-plan003-" + [guid]::NewGuid().ToString("N").Substring(0, 8))
}
$userA = Join-Path $Root "profile-a"
$userB = Join-Path $Root "profile-b"
New-Item -ItemType Directory -Force -Path $userA | Out-Null

$env:AUTOIME_RIME_DLL = $rimeDll
$env:AUTOIME_RIME_SHARED_DATA_DIR = $rimeData
$env:AUTOIME_SETTINGS_FILE = Join-Path $Root "settings.ini"

$script:checks = 0
$script:failures = 0
$script:phase_ms = 0
function Phase([string]$Name) {
  # Structural timing of one step (P003-F5): shows where the wall time goes.
  $now = $wall.ElapsedMilliseconds
  Write-Host ("[plan003]   {0} ms={1}" -f $Name, ($now - $script:phase_ms))
  $script:phase_ms = $now
}
function Check([bool]$Condition, [string]$Label) {
  $script:checks++
  if ($Condition) {
    Write-Host ("  ok   {0}" -f $Label)
  } else {
    $script:failures++
    Write-Host ("  FAIL {0}" -f $Label)
  }
}
# Runs engine operations on one profile in ONE process (`--batch`): each line
# is one operation, tab-separated. Returns the parsed JSON of every operation
# in order. The exit code is not inspected: a line whose failure is the
# expected outcome (the read-only save) makes it non-zero by design.
function Invoke-EngineBatch {
  param([string]$UserDir, [string[]]$Lines)
  $batchFile = Join-Path $Root ("batch-" + [guid]::NewGuid().ToString("N").Substring(0, 6) + ".txt")
  [IO.File]::WriteAllLines($batchFile, [string[]]$Lines, (New-Object System.Text.UTF8Encoding $false))
  $env:AUTOIME_RIME_USER_DATA_DIR = $UserDir
  # The engine logs deploy progress on stderr; native stderr must not be turned
  # into a terminating error by the surrounding preference.
  $previous = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    $lines = & $engine --batch $batchFile --resources-dir $resources --user-data-dir $UserDir 2>&1 |
      ForEach-Object { "$_" }
  } finally {
    $ErrorActionPreference = $previous
  }
  Remove-Item -Force $batchFile -ErrorAction SilentlyContinue
  $result = @()
  foreach ($line in $lines) {
    if ($line -match '^\{') { $result += ($line | ConvertFrom-Json) }
  }
  return $result
}
function Invoke-Probe {
  param([string]$UserDir)
  $previous = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    $log = & $probe --rime-dll $rimeDll --shared-data-dir $rimeData --schema autoime_pinyin `
      --resources-dir $resources --user-data-dir $UserDir --cases $cases --cases-only 2>&1 |
      ForEach-Object { "$_" }
  } finally {
    $ErrorActionPreference = $previous
  }
  return $log
}
function ProbePassed([string[]]$Log, [string]$CaseId) {
  return (($Log | Select-String ("RESULT case-" + $CaseId + "=PASS")) -ne $null)
}
function ProbeFailed([string[]]$Log, [string]$CaseId) {
  return (($Log | Select-String ("RESULT case-" + $CaseId + "=FAIL")) -ne $null)
}
function RecallAllPositive($Recall) {
  return ($null -ne $Recall) -and ($Recall.recall.full -gt 0) -and
    ($Recall.recall.abbrev -gt 0) -and ($Recall.recall.mixed -gt 0)
}
function RecallAllZero($Recall) {
  return ($null -ne $Recall) -and ($Recall.recall.full -eq 0) -and
    ($Recall.recall.abbrev -eq 0) -and ($Recall.recall.mixed -eq 0)
}

# Batch 1 = V-02 (reading source and resolution). The first operation that
# needs librime compiles the fresh profile once.
Write-Host "[plan003] V-02 reading resolution (T-01), one engine process"
$tab = [string][char]9
$first = Invoke-EngineBatch -UserDir $userA -Lines @(
  "--reading-source",
  ("--reading" + $tab + "奥司他韦"),
  ("--reading" + $tab + "长大"),
  ("--reading" + $tab + "auto"))
if ($first.Count -ne 4) {
  Write-Host ("[plan003] ERROR: expected 4 results from the first batch, got {0}" -f $first.Count)
  exit 5
}
$source = $first[0]
$reading = $first[1]
$ambiguous = $first[2]
$rejected = $first[3]
Phase "batch 1 (readings; compiles the fresh profile)"

Check ($null -ne $source -and $source.ok) "reading source loads"
Check ($source.sha256_prefix.Length -eq 16) "reading source identity is recorded ($($source.sha256_prefix))"
Check ($null -ne $reading -and $reading.ok) "unambiguous entry resolves"
Check ($reading.options.Count -eq 1) "one reading, no confirmation"
Check ($reading.options[0].reading -eq "ao si ta wei") "reading is 'ao si ta wei'"
Check ($null -ne $ambiguous -and $ambiguous.ok) "polyphonic entry resolves"
Check ($ambiguous.needs_confirmation) "polyphonic entry asks for confirmation"
Check ($ambiguous.options.Count -ge 2) "alternative readings are offered"
Check ($null -ne $rejected -and -not $rejected.ok) "non-CJK entry is refused with a reason"

# The negative control is a profile that never collected the word: a copy of
# profile-a taken BEFORE the save (same compiled dictionaries, empty table).
New-Item -ItemType Directory -Force -Path $userB | Out-Null
Copy-Item -Path (Join-Path $userA "*") -Destination $userB -Recurse -Force

# Batch 2 = the V-03 save in its own process.
Write-Host ""
Write-Host "[plan003] V-03 save once, recall three spellings"
$saved = Invoke-EngineBatch -UserDir $userA -Lines @(
  ("--personal-add" + $tab + "奥司他韦"),
  "--personal-list")
if ($saved.Count -ne 2) {
  Write-Host ("[plan003] ERROR: expected 2 results from the save batch, got {0}" -f $saved.Count)
  exit 5
}
$added = $saved[0]
$list = $saved[1]
Phase "batch 2 (save + list)"
Check ($null -ne $added -and $added.ok) "save succeeds"
Check ($added.reading -eq "ao si ta wei") "saved reading"
Check ($added.detail -match "核验召回") "save reports the verified recall"
Check ($null -ne $list -and $list.count -eq 1) "exactly one personal record"

$probeLog = Invoke-Probe -UserDir $userA
Phase "probe profile-a"
$passed = ($probeLog | Select-String "SUMMARY").Line
Check ($passed -match '"cases": \{"total": 5, "pass": 5') "probe corpus passes (5/5)"
Check (ProbePassed $probeLog "personal-full") "aositawei recalls the word"
Check (ProbePassed $probeLog "personal-abbrev") "astw recalls the word"
Check (ProbePassed $probeLog "personal-mixed") "asitw recalls the word"

Write-Host ""
Write-Host "[plan003] V-03 negative control (profile without the record)"
$negative = Invoke-Probe -UserDir $userB
Phase "probe profile-b"
Check (ProbeFailed $negative "personal-full") "empty profile does not recall the word"
Check (ProbePassed $negative "personal-control-plain") "ordinary pinyin unaffected in that profile"

Write-Host ""
Write-Host "[plan003] V-04 restart + V-05 idempotence and the read-only failure, one engine process"
$table = Join-Path $userA "autoime_personal.dict.yaml"
$before = Get-Content -Raw -Encoding UTF8 $table
Set-ItemProperty -Path $table -Name IsReadOnly -Value $true
$second = Invoke-EngineBatch -UserDir $userA -Lines @(
  "--personal-list",
  ("--personal-add" + $tab + "奥司他韦" + $tab + "--code" + $tab + "ao si ta wei"),
  ("--personal-add" + $tab + "新词" + $tab + "--code" + $tab + "xin ci"))
Set-ItemProperty -Path $table -Name IsReadOnly -Value $false
if ($second.Count -ne 3) {
  Write-Host ("[plan003] ERROR: expected 3 results from the second batch, got {0}" -f $second.Count)
  exit 5
}
$again = $second[0]
$repeat = $second[1]
$blocked = $second[2]
Phase "batch 3 (list + idempotent + read-only)"
Check ($null -ne $again -and $again.count -eq 1) "a new engine process reads the record"
Check ($null -ne $repeat -and $repeat.ok -and $repeat.already) "saving the same text+reading is idempotent"
Check ($null -ne $blocked -and -not $blocked.ok) "a failed save is reported as a failure"
Check ((Get-Content -Raw -Encoding UTF8 $table) -eq $before) "the previous table is untouched by the failure"

Write-Host ""
Write-Host "[plan003] V-04 recall after restart + V-05 controlled delete, one engine process"
$third = Invoke-EngineBatch -UserDir $userA -Lines @(
  ("--personal-recall" + $tab + "奥司他韦"),
  ("--personal-delete" + $tab + "奥司他韦"),
  ("--personal-recall" + $tab + "奥司他韦"),
  "--personal-list")
if ($third.Count -ne 4) {
  Write-Host ("[plan003] ERROR: expected 4 results from the third batch, got {0}" -f $third.Count)
  exit 5
}
$still = $third[0]
$removed = $third[1]
$gone = $third[2]
$listAfter = $third[3]
Phase "batch 4 (recall + delete + recall)"
Check (RecallAllPositive $still) "aositawei, astw and asitw still recall after restart (new engine process) and after the failed save"
Check ($null -ne $removed -and $removed.ok -and $removed.removed -eq 1) "delete removes the named record"
Check (RecallAllZero $gone) "the deleted word is gone (three spellings)"
Check ($null -ne $listAfter -and $listAfter.count -eq 0) "no personal record remains"

Write-Host ""
# PLAN-003 review F13: the corpus needs a profile in which the word was saved
# through the transaction. Print the commands that reproduce one, with the
# exact paths of this checkout, so the 5/5 can be replayed by anyone.
$probeCommand = "`"$probe`" --rime-dll `"$rimeDll`" --shared-data-dir `"$rimeData`" --schema autoime_pinyin --resources-dir `"$resources`" --user-data-dir `"$userA`" --cases `"$cases`" --cases-only"
$engineCommand = "`"$engine`" --resources-dir `"$resources`" --user-data-dir `"$userA`" --personal-add 奥司他韦"
Write-Host "[plan003] evidence (P003-F13): profile-a was saved through the transaction (kept on disk with -Keep)"
Write-Host "[plan003]   recreate such a profile from scratch (fresh empty directory):"
Write-Host "[plan003]     $engineCommand"
Write-Host "[plan003]   replay the corpus against it (expect `"cases`": {`"total`": 5, `"pass`": 5}):"
Write-Host "[plan003]     $probeCommand"
if ($Keep) {
  # Restore the record so the kept profile is exactly the evidence profile.
  $env:AUTOIME_RIME_USER_DATA_DIR = $userA
  $previous = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    $restored = & $engine --personal-add 奥司他韦 --resources-dir $resources --user-data-dir $userA 2>&1 |
      ForEach-Object { "$_" } | Where-Object { $_ -match '^\{' } | Select-Object -Last 1
  } finally {
    $ErrorActionPreference = $previous
  }
  Write-Host "[plan003]   kept: $Root (record saved again: $restored)"
}

Write-Host ""
Write-Host ("[plan003] SUMMARY checks={0} failures={1} wall_ms={2} root={3}" -f $script:checks, $script:failures, $wall.ElapsedMilliseconds, $Root)
if (-not $Keep) {
  Remove-Item -Recurse -Force $Root -ErrorAction SilentlyContinue
}
if ($script:failures -gt 0) { exit 5 }
exit 0
