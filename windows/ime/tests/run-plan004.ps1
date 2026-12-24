# AutoInput PLAN-004 acceptance: input preferences (简繁 / 字宽 / 标点).
#
# Automated half of the plan's V-01..V-04: defaults for a new profile, an older
# profile keeping the values it carries, the real candidate and commit text for
# every switch, cross-process persistence, and the failure path. The desktop
# entry (language bar / tray icon / settings window) and the installed package
# are the manual half (see the plan's T-04).
#
# Usage: powershell -ExecutionPolicy Bypass -File windows\ime\tests\run-plan004.ps1
# Exit codes: 0 all checks pass, 2 preparation missing, 5 at least one check
# failed.
param(
  [string]$Root = "",
  [switch]$Keep,
  [string]$BuildDir = ""
)

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$ime = Split-Path -Parent $here
$repo = Split-Path -Parent (Split-Path -Parent $ime)
if ([string]::IsNullOrWhiteSpace($BuildDir)) { $BuildDir = Join-Path $ime "build" }
$engine = Join-Path $BuildDir "autoime_engine.exe"
$resources = Join-Path $repo "shared\resources"
$rimeDll = Join-Path $repo "windows\installer\stage\rime\rime.dll"
$rimeData = Join-Path $repo "windows\installer\stage\rime\data"

if (-not (Test-Path $engine)) {
  Write-Host "[plan004] ERROR: preparation missing - $engine (run windows\ime\build.cmd)"
  exit 2
}
if (-not (Test-Path $rimeDll)) {
  Write-Host "[plan004] ERROR: preparation missing - $rimeDll"
  exit 2
}

if ([string]::IsNullOrWhiteSpace($Root)) {
  $Root = Join-Path $env:TEMP ("autoime-plan004-" + [guid]::NewGuid().ToString("N").Substring(0, 8))
}
$user = Join-Path $Root "profile"
New-Item -ItemType Directory -Force -Path $user | Out-Null
$settingsFile = Join-Path $Root "settings.ini"
$env:AUTOIME_RIME_DLL = $rimeDll
$env:AUTOIME_RIME_SHARED_DATA_DIR = $rimeData
$env:AUTOIME_SETTINGS_FILE = $settingsFile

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
  param([string[]]$Arguments)
  $env:AUTOIME_RIME_USER_DATA_DIR = $user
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
function Set-Settings([string]$Spec) {
  return Invoke-Engine -Arguments @("--settings-set", $Spec)
}
function Type-Keys([string]$Keys) {
  return Invoke-Engine -Arguments @("--type", $Keys, "--commit-first")
}

Write-Output ""
Write-Host "[plan004] V-01 defaults for a new profile"
$defaults = Invoke-Engine -Arguments @("--settings-get")
Check ($null -ne $defaults -and $defaults.ok) "settings file is readable"
Check (-not $defaults.traditional) "default 简体"
Check (-not $defaults.full_width) "default 半角"
Check (-not $defaults.ascii_punct) "default 中文标点"
Check ($defaults.programmer_mode -eq 1) "programmer preset on by default"
Check (-not (Test-Path -LiteralPath $settingsFile)) "reading defaults does not create a settings file"

Write-Output ""
Write-Host "[plan004] V-01 an older profile keeps what it carries"
@("version=1", "programmer_mode=0", "generation=4") -join "`n" |
  Set-Content -Path $settingsFile -Encoding ASCII -NoNewline
$legacy = Invoke-Engine -Arguments @("--settings-get")
Check ($null -ne $legacy -and $legacy.ok) "old profile is still readable"
Check ($legacy.programmer_mode -eq 0) "explicitly disabled programmer mode is preserved"
Check (-not $legacy.traditional -and -not $legacy.full_width -and -not $legacy.ascii_punct) "missing keys take their defaults"
Check ($legacy.generation -eq 4) "generation preserved"
@("version=1", "traditional=1") -join "`n" |
  Set-Content -Path $settingsFile -Encoding ASCII -NoNewline
$partial = Invoke-Engine -Arguments @("--settings-get")
Check ($partial.ok -and $partial.traditional -eq 1 -and $partial.programmer_mode -eq 1) "old profile missing programmer_mode uses the new default"
Set-Settings "programmer_mode=0" | Out-Null

Write-Output ""
Write-Host "[plan004] V-02 简繁: same pinyin, different output"
Set-Settings "traditional=0" | Out-Null
$simple = Type-Keys "hanzi"
Check ($null -ne $simple -and $simple.ok) "simplified run succeeds"
Check ($simple.preedit -eq "han zi") "pre-edit is the pinyin composition"
Check ($simple.candidates[0] -eq "汉字") "simplified candidate"
Check ($simple.committed -eq "汉字") "simplified commit matches the candidate"
Set-Settings "traditional=1" | Out-Null
$trad = Type-Keys "hanzi"
Check ($null -ne $trad -and $trad.ok) "traditional run succeeds"
Check ($trad.candidates[0] -eq "漢字") "traditional candidate"
Check ($trad.committed -eq "漢字") "traditional commit matches the candidate"
Set-Settings "traditional=0" | Out-Null
$back = Type-Keys "hanzi"
Check ($back.committed -eq "汉字") "switching back restores 简体"

Write-Output ""
Write-Host "[plan004] V-02 字宽: only the width rule changes"
$half = Type-Keys "vk:OEM_PLUS:shift"
Check ($half.committed -eq "+") "半角 Shift+= commits '+'"
$halfPunct = Type-Keys "vk:OEM_1"
Check ($halfPunct.committed -eq "；") "半角 分号 commits '；'"
Set-Settings "full_width=1" | Out-Null
$full = Type-Keys "vk:OEM_PLUS:shift"
Check ($full.committed -eq "＋") "全角 Shift+= commits '＋'"
$fullPunct = Type-Keys "vk:OEM_1"
Check ($fullPunct.committed -eq "；") "全角 leaves the punctuation rule alone"
Set-Settings "full_width=0" | Out-Null
$halfAgain = Type-Keys "vk:OEM_PLUS:shift"
Check ($halfAgain.committed -eq "+") "switching width back restores '+'"

Write-Output ""
Write-Host "[plan004] V-02 标点: the engine commits the English form itself"
$cn = Type-Keys "vk:OEM_1"
Check ($cn.committed -eq "；") "中文标点 commits '；'"
Set-Settings "ascii_punct=1" | Out-Null
$en = Type-Keys "vk:OEM_1"
Check ($null -ne $en -and $en.ok) "英文标点 run succeeds"
Check ([int]$en.operations -eq 1 -and [int]$en.declined -eq 0) "the engine consumes the key (nothing is left for the host to insert)"
Check ($en.committed -eq ";") "英文标点 commits ';'"
# P004-F1 (the review's reproduction): the punctuation used to be dropped.
$afterComposition = Type-Keys "nihao vk:OEM_1"
Check ($afterComposition.committed -eq "你好;") "英文标点: nihao + ';' commits '你好;' (the ';' is not lost)"
# P004-F5: width and punctuation are independent settings. In full width
# librime keeps the key and commits the full-width form of the typed character
# ('+' -> '＋', '.' -> '．'); only the style (．, not 。) follows the setting.
Set-Settings "full_width=1" | Out-Null
$fullEnPlus = Type-Keys "vk:OEM_PLUS:shift"
Check ($fullEnPlus.committed -eq "＋") "英文标点 + 全角: Shift+= commits '＋' (width still applies)"
$fullEnPeriod = Type-Keys "vk:OEM_PERIOD"
Check ($fullEnPeriod.committed -eq "．") "英文标点 + 全角: '.' is the English form in full width '．'"
Set-Settings "full_width=0" | Out-Null
Set-Settings "ascii_punct=0" | Out-Null
$cnAgain = Type-Keys "vk:OEM_1"
Check ($cnAgain.committed -eq "；") "switching punctuation back restores '；'"
$cnComposing = Type-Keys "nihao vk:OEM_1"
Check ($cnComposing.committed -eq "你好；") "中文标点: nihao + ';' commits '你好；'"

Write-Output ""
Write-Host "[plan004] V-04 command line and file format (P004-F8)"
$cli = Set-Settings "traditional=0"
Check ($null -ne $cli -and $cli.ok -and $cli.via -eq "local") "without a serving owner the command line writes the file itself"
@("version=2", "traditional=1") -join "`n" |
  Set-Content -Path $settingsFile -Encoding ASCII -NoNewline
$refused = Invoke-Engine -Arguments @("--settings-get")
Check ($null -ne $refused -and -not $refused.ok) "a file of an unknown format version is refused, not guessed at"
# Back to a valid file the next section can save over.
@("version=1", "traditional=0", "full_width=0", "ascii_punct=0", "programmer_mode=0", "generation=9") -join "`n" |
  Set-Content -Path $settingsFile -Encoding ASCII -NoNewline

Write-Output ""
Write-Host "[plan004] V-01/V-04 persistence across processes"
Set-Settings "traditional=1,full_width=1,ascii_punct=1" | Out-Null
$saved = Invoke-Engine -Arguments @("--settings-get")
Check ($saved.traditional -and $saved.full_width -and $saved.ascii_punct) "a new engine process reads the saved values"
$reopen = Type-Keys "hanzi"
Check ($reopen.committed -eq "漢字") "the new process applies them to a fresh session"
Check ($reopen.settings.traditional -and $reopen.settings.full_width -and $reopen.settings.ascii_punct) "the applied values are reported with the session"
Set-Settings "traditional=0,full_width=0,ascii_punct=0" | Out-Null

Write-Output ""
Write-Host "[plan004] V-04 failure path keeps the last valid settings"
$before = Get-Content -Raw $settingsFile
Set-ItemProperty -Path $settingsFile -Name IsReadOnly -Value $true
$failed = Set-Settings "traditional=1"
Set-ItemProperty -Path $settingsFile -Name IsReadOnly -Value $false
Check ($null -ne $failed -and -not $failed.ok) "a failed save is reported"
Check ((Get-Content -Raw $settingsFile) -eq $before) "the settings file is untouched"
$after = Invoke-Engine -Arguments @("--settings-get")
Check (-not $after.traditional) "the last valid value is still in effect"
$stillTyping = Type-Keys "hanzi"
Check ($stillTyping.committed -eq "汉字") "input keeps working after the failure"

Write-Output ""
Write-Host ("[plan004] SUMMARY checks={0} failures={1} root={2}" -f $script:checks, $script:failures, $Root)
if (-not $Keep) {
  Remove-Item -Recurse -Force $Root -ErrorAction SilentlyContinue
}
if ($script:failures -gt 0) { exit 5 }
exit 0
