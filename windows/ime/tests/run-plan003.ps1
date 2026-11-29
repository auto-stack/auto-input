# AutoInput PLAN-003 acceptance: personal Chinese lexicon and quick-add entry.
#
# Automated half of the plan's V-02..V-05: reading resolution (unambiguous and
# ambiguous), the save transaction, the three spellings of one record, restart
# isolation, the negative control and the failure path. Everything runs in an
# isolated profile; the installed product, the tray/language-bar entry and the
# windows themselves are the manual half (see the plan's T-04).
#
# Usage: powershell -ExecutionPolicy Bypass -File windows\ime\tests\run-plan003.ps1
# Exit codes: 0 all checks pass, 2 preparation missing, 5 at least one check
# failed.
param(
  [string]$Root = "",
  [switch]$Keep
)

$ErrorActionPreference = "Stop"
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
New-Item -ItemType Directory -Force -Path $userA, $userB | Out-Null

$env:AUTOIME_RIME_DLL = $rimeDll
$env:AUTOIME_RIME_SHARED_DATA_DIR = $rimeData
$env:AUTOIME_SETTINGS_FILE = Join-Path $Root "settings.ini"

$script:checks = 0
$script:failures = 0
function Check([bool]$Condition, [string]$Label) {
  $script:checks++
  if ($Condition) {
    Write-Host ("  ok   {0}" -f $Label)
  } else {
    $script:failures++
    Write-Host ("  FAIL {0}" -f $Label)
  }
}
function Invoke-Engine {
  param([string]$UserDir, [string[]]$Arguments)
  $env:AUTOIME_RIME_USER_DATA_DIR = $UserDir
  # The engine logs deploy progress on stderr; native stderr must not be turned
  # into a terminating error by the surrounding preference.
  $previous = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    $lines = & $engine @Arguments 2>&1 | ForEach-Object { "$_" }
  } finally {
    $ErrorActionPreference = $previous
  }
  $json = $lines | Where-Object { $_ -match '^\{' } | Select-Object -Last 1
  if (-not $json) { return $null }
  return $json | ConvertFrom-Json
}
function Invoke-Probe {
  param([string]$UserDir)
  $previous = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    $log = & $probe --rime-dll $rimeDll --shared-data-dir $rimeData --schema autoime_pinyin `
      --resources-dir $resources --user-data-dir $UserDir --cases $cases 2>&1 |
      ForEach-Object { "$_" }
  } finally {
    $ErrorActionPreference = $previous
  }
  return $log
}

Write-Host "[plan003] reading source"
$source = Invoke-Engine -UserDir $userA -Arguments @("--reading-source")
Check ($null -ne $source -and $source.ok) "reading source loads"
Check ($source.sha256_prefix.Length -eq 16) "reading source identity is recorded ($($source.sha256_prefix))"

Write-Output ""
Write-Host "[plan003] V-02 reading resolution (T-01)"
$reading = Invoke-Engine -UserDir $userA -Arguments @("--reading", "奥司他韦")
Check ($null -ne $reading -and $reading.ok) "unambiguous entry resolves"
Check ($reading.options.Count -eq 1) "one reading, no confirmation"
Check ($reading.options[0].reading -eq "ao si ta wei") "reading is 'ao si ta wei'"
$ambiguous = Invoke-Engine -UserDir $userA -Arguments @("--reading", "长大")
Check ($null -ne $ambiguous -and $ambiguous.ok) "polyphonic entry resolves"
Check ($ambiguous.needs_confirmation) "polyphonic entry asks for confirmation"
Check ($ambiguous.options.Count -ge 2) "alternative readings are offered"
$rejected = Invoke-Engine -UserDir $userA -Arguments @("--reading", "auto")
Check ($null -ne $rejected -and -not $rejected.ok) "non-CJK entry is refused with a reason"

Write-Output ""
Write-Host "[plan003] V-03 save once, recall three spellings"
$added = Invoke-Engine -UserDir $userA -Arguments @("--personal-add", "奥司他韦")
Check ($null -ne $added -and $added.ok) "save succeeds"
Check ($added.reading -eq "ao si ta wei") "saved reading"
Check ($added.detail -match "核验召回") "save reports the verified recall"
$list = Invoke-Engine -UserDir $userA -Arguments @("--personal-list")
Check ($null -ne $list -and $list.count -eq 1) "exactly one personal record"
$probeLog = Invoke-Probe -UserDir $userA
$passed = ($probeLog | Select-String "SUMMARY").Line
Check ($passed -match '"cases": \{"total": 5, "pass": 5') "probe corpus passes (5/5)"
Check (($probeLog | Select-String "RESULT case-personal-full=PASS") -ne $null) "aositawei recalls the word"
Check (($probeLog | Select-String "RESULT case-personal-abbrev=PASS") -ne $null) "astw recalls the word"
Check (($probeLog | Select-String "RESULT case-personal-mixed=PASS") -ne $null) "asitw recalls the word"

Write-Output ""
Write-Host "[plan003] V-03 negative control (profile without the record)"
$negative = Invoke-Probe -UserDir $userB
Check (($negative | Select-String "RESULT case-personal-full=FAIL") -ne $null) "empty profile does not recall the word"
Check (($negative | Select-String "RESULT case-personal-control-plain=PASS") -ne $null) "ordinary pinyin unaffected in that profile"

Write-Output ""
Write-Host "[plan003] V-04 restart reads the same record"
$again = Invoke-Engine -UserDir $userA -Arguments @("--personal-list")
Check ($null -ne $again -and $again.count -eq 1) "a new engine process reads the record"
$restart = Invoke-Probe -UserDir $userA
Check (($restart | Select-String "RESULT case-personal-full=PASS") -ne $null) "aositawei still recalls after restart"
Check (($restart | Select-String "RESULT case-personal-abbrev=PASS") -ne $null) "astw still recalls after restart"
Check (($restart | Select-String "RESULT case-personal-mixed=PASS") -ne $null) "asitw still recalls after restart"

Write-Output ""
Write-Host "[plan003] V-05 idempotence, failure path and controlled delete"
$repeat = Invoke-Engine -UserDir $userA -Arguments @("--personal-add", "奥司他韦")
Check ($null -ne $repeat -and $repeat.ok -and $repeat.already) "saving the same text+reading is idempotent"
$table = Join-Path $userA "autoime_personal.dict.yaml"
$before = Get-Content -Raw $table
Set-ItemProperty -Path $table -Name IsReadOnly -Value $true
$blocked = Invoke-Engine -UserDir $userA -Arguments @("--personal-add", "新词")
Set-ItemProperty -Path $table -Name IsReadOnly -Value $false
Check ($null -ne $blocked -and -not $blocked.ok) "a failed save is reported as a failure"
Check ((Get-Content -Raw $table) -eq $before) "the previous table is untouched by the failure"
$still = Invoke-Probe -UserDir $userA
Check (($still | Select-String "RESULT case-personal-full=PASS") -ne $null) "the previous record is still recalled"
$removed = Invoke-Engine -UserDir $userA -Arguments @("--personal-delete", "奥司他韦")
Check ($null -ne $removed -and $removed.ok -and $removed.removed -eq 1) "delete removes the named record"
$afterDelete = Invoke-Probe -UserDir $userA
Check (($afterDelete | Select-String "RESULT case-personal-full=FAIL") -ne $null) "the deleted word is gone"
$listAfter = Invoke-Engine -UserDir $userA -Arguments @("--personal-list")
Check ($null -ne $listAfter -and $listAfter.count -eq 0) "no personal record remains"

Write-Output ""
Write-Host ("[plan003] SUMMARY checks={0} failures={1} root={2}" -f $script:checks, $script:failures, $Root)
if (-not $Keep) {
  Remove-Item -Recurse -Force $Root -ErrorAction SilentlyContinue
}
if ($script:failures -gt 0) { exit 5 }
exit 0
