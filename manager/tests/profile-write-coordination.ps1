# PLAN-012. Each invocation runs one isolated case against prepared tools.
param(
  [Parameter(Mandatory)][ValidateSet('cli-restore', 'owner-restore', 'stale-confirm', 'term-rollback')][string]$Case,
  [string]$ManagerExe
)

$ErrorActionPreference = 'Stop'
$timer = [Diagnostics.Stopwatch]::StartNew()
$manager = Split-Path -Parent $PSScriptRoot
$repo = Split-Path -Parent $manager
if (-not $ManagerExe) { $ManagerExe = Join-Path $manager 'bin/autoime-config.exe' }
$engine = Join-Path $repo 'windows/ime/build/autoime_engine.exe'
$deploy = Join-Path $repo 'windows/ime/build/autoime_deploy.exe'
$resources = Join-Path $repo 'shared/resources'
$env:AUTOIME_RIME_DLL = Join-Path $repo 'windows/installer/stage/rime/rime.dll'
$env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $repo 'windows/installer/stage/rime/data'
$env:AUTOIME_RESOURCES_DIR = $resources
$env:AUTOIME_ENGINE_EXE = $engine
$env:AUTOIME_DEPLOY_EXE = $deploy
foreach ($path in @($ManagerExe, $engine, $deploy, $resources, $env:AUTOIME_RIME_DLL, $env:AUTOIME_RIME_SHARED_DATA_DIR)) {
  if (-not (Test-Path $path)) { throw "preparation missing: $path" }
}

$root = Join-Path ([IO.Path]::GetTempPath()) ("autoime-plan012-" + [guid]::NewGuid().ToString("N"))
$target = Join-Path $root "Target"
$settings = Join-Path $root "target.ini"
$children = [Collections.Generic.List[hashtable]]::new()
$script:checks = 0

function Check([bool]$Condition, [string]$Label) {
  if (-not $Condition) { throw $Label }
  $script:checks++
  Write-Host "[plan012] ok $Label"
}

function Start-Child([string]$Exe, [string[]]$Arguments, [string]$Settings, [hashtable]$Overrides = @{}, [switch]$Owner) {
  $info = [Diagnostics.ProcessStartInfo]::new($Exe)
  $info.UseShellExecute = $false
  $info.CreateNoWindow = $true
  $info.RedirectStandardOutput = $true
  $info.RedirectStandardError = $true
  $info.Environment["AUTOIME_SETTINGS_FILE"] = $Settings
  foreach ($arg in $Arguments) { $info.ArgumentList.Add($arg) }
  foreach ($key in $Overrides.Keys) { $info.Environment[$key] = $Overrides[$key] }
  $proc = [Diagnostics.Process]::Start($info)
  $child = @{ Proc = $proc; Err = $proc.StandardError.ReadToEndAsync() }
  $children.Add($child)
  if ($Owner) {
    do {
      $line = $proc.StandardOutput.ReadLineAsync()
      if (-not $line.Wait(5000) -or -not $line.Result) { throw "engine owner did not start listening" }
    } until ($line.Result.Contains('"listening":true'))
  }
  $child.Out = $proc.StandardOutput.ReadToEndAsync()
  return $child
}

function Complete-Child($Child) {
  if (-not $Child.Proc.WaitForExit(8000)) { throw "fixture child did not exit: $($Child.Proc.Id)" }
  return @{ Code = $Child.Proc.ExitCode; Out = $Child.Out.Result; Err = $Child.Err.Result }
}

function Invoke-Engine([string]$Dir, [string]$Settings, [string[]]$Arguments) {
  return (Complete-Child (Start-Child $engine ($Arguments + @("--user-data-dir", $Dir)) $Settings))
}

function Read-Json($Result) {
  return ($Result.Out -split "\r?\n" | Where-Object { $_.StartsWith("{") } | Select-Object -Last 1 | ConvertFrom-Json -ErrorAction Stop)
}

function New-SharedData {
  # Keep the production schema, Lua and DLL, with a small pinyin/stroke
  # vocabulary for repeatable transaction tests. The full corpora run in V-03.
  $locked = $env:AUTOIME_RIME_SHARED_DATA_DIR
  $small = Join-Path $root "rime-data"
  New-Item -ItemType Directory -Path $small -Force | Out-Null
  Get-ChildItem -LiteralPath $locked -Exclude "luna_pinyin.dict.yaml", "stroke.dict.yaml", "essay.txt" |
    Copy-Item -Destination $small -Recurse
  Set-Content -LiteralPath (Join-Path $small "luna_pinyin.dict.yaml") -Encoding utf8NoBOM -Value @(
    "---", "name: luna_pinyin", "version: '1'", "...", "你`tni`t100", "好`thao`t100", "你好`tni hao`t100"
  )
  Set-Content -LiteralPath (Join-Path $small "stroke.dict.yaml") -Encoding utf8NoBOM -Value @(
    "---", "name: stroke", "version: '1'", "...", "一`th`t100"
  )
  Set-Content -LiteralPath (Join-Path $small "essay.txt") -Encoding utf8NoBOM -Value "你好`t100"
  $env:AUTOIME_RIME_SHARED_DATA_DIR = $small
}

function New-Profile([string]$Dir, [string]$Phrase, [string]$Code) {
  New-Item -ItemType Directory -Path $Dir -Force | Out-Null
  Set-Content -LiteralPath (Join-Path $Dir "custom_phrase.txt") -Value "$Phrase`t$Code`t100" -Encoding utf8NoBOM
  Copy-Item (Join-Path $resources "autoime_user_terms.dict.yaml") $Dir
}

function Source-Hashes([string]$Dir) {
  $hashes = foreach ($file in @("custom_phrase.txt", "autoime_user_terms.dict.yaml")) {
    (Get-FileHash -LiteralPath (Join-Path $Dir $file)).Hash
  }
  return ($hashes -join ":")
}

function Read-Candidate([string]$Dir, [string]$Settings, [string]$Code, [string]$Text) {
  $result = Invoke-Engine $Dir $Settings @("--type", $Code)
  $json = Read-Json $result
  if ($result.Code -ne 0) { throw "recall exited $($result.Code): $($result.Out) $($result.Err)" }
  return ($json.candidates -ccontains $Text)
}

function Add-Term([string]$Dir, [string]$Settings, [string]$Code, [string]$Text) {
  return (Start-Child $ManagerExe @("terms", "add", "--code", $Code, "--text", $Text, "--user-data-dir", $Dir) $Settings)
}

function Test-StaleConfirm {
  $changed = Complete-Child (Add-Term $target $settings "ZXQC" "ConfirmTerm")
  Check ($changed.Code -eq 0) "term write commits ($($changed.Code) $($changed.Err))"
  $afterTerm = (Read-Json (Invoke-Engine $target $settings @("--profile-preview", $backup))).confirm
  Check ($afterTerm -and $afterTerm -ne $confirm) "preview binds the updated term source"
  $r = Invoke-Engine $target $settings @("--profile-restore", $backup, "--profile-confirm", $confirm)
  Check ($r.Code -eq 5) "restore rejects the old term confirmation with exit 5 (exit $($r.Code))"
  Check (Read-Candidate $target $settings "ZXQC" "ConfirmTerm") "term survives stale confirmation"
  $changed = Complete-Child (Start-Child $ManagerExe @("phrases", "add", "--code", "querenci",
    "--text", "确认词", "--user-data-dir", $target) $settings)
  Check ($changed.Code -eq 0) "phrase write commits ($($changed.Code) $($changed.Err))"
  $r = Invoke-Engine $target $settings @("--profile-restore", $backup, "--profile-confirm", $afterTerm)
  Check ($r.Code -eq 5) "restore rejects confirmation superseded by a phrase write (exit $($r.Code))"
  Check (Read-Candidate $target $settings "querenci" "确认词") "phrase survives stale confirmation"
}

function Test-ContendedRestore {
  $prefix = "Local\AutoIME.Plan012." + [guid]::NewGuid().ToString("N")
  $entered = [Threading.EventWaitHandle]::new($false, "ManualReset", "$prefix-entered")
  $resume = [Threading.EventWaitHandle]::new($false, "ManualReset", "$prefix-resume")
  $ownerPath = $Case -eq "owner-restore"
  $mode = if ($ownerPath) { "--profile-owner-restore" } else { "--profile-restore" }
  $overrides = @{ AUTOIME_PROFILE_TEST_SWAP_EVENT = $prefix }
  if ($ownerPath) { $overrides.AUTOIME_PROFILE_TEST_FAIL_VERIFY = "1" }
  try {
    $restore = Start-Child $engine @($mode, $backup, "--profile-confirm", $confirm,
      "--user-data-dir", $target) $settings $overrides
    $wait = [Diagnostics.Stopwatch]::StartNew()
    while (-not $entered.WaitOne(50)) {
      if ($restore.Proc.HasExited) {
        $failure = Complete-Child $restore
        throw "restore exited before barrier ($($failure.Code) $($failure.Out) $($failure.Err))"
      }
      if ($wait.ElapsedMilliseconds -ge 8000) { throw "restore did not reach directory-swap barrier" }
    }
    $old = $target + ".restore-old"
    Check ((Source-Hashes $old) -eq $before) "old directory retains both source hashes"
    $alias = $target.ToLowerInvariant() + "\.\"
    $phrase = Start-Child $ManagerExe @("phrases", "add", "--code", "jingtai", "--text", "竞态词",
      "--user-data-dir", $alias) $settings
    $term = Add-Term $alias $settings "ZXQA" "ContendedTerm"
    if (-not $ownerPath) {
      $other = Join-Path $root "Other"
      $otherSettings = Join-Path $root "other.ini"
      $independent = Add-Term $other $otherSettings "ZXQB" "IndependentTerm"
    }
    $p = Complete-Child $phrase
    $t = Complete-Child $term
    $targetStillAbsent = -not (Test-Path -LiteralPath $target)
    Check ($p.Code -eq 7 -and $t.Code -eq 7 -and $targetStillAbsent) (
      "both writers report busy and leave no target (phrase=$($p.Code) term=$($t.Code) absent=$targetStillAbsent $($p.Err) $($t.Err))")
    if (-not $ownerPath) {
      $b = Complete-Child $independent
      Check ($b.Code -eq 0) "independent write commits during swap ($($b.Code) $($b.Err))"
    }
    Check ((Source-Hashes $old) -eq $before) "blocked writes preserve both rollback source hashes"
    $resume.Set() | Out-Null
    $r = Complete-Child $restore
    if ($ownerPath) {
      Check ($r.Code -eq 6 -and (Read-Json $r).rolled_back) "settings owner path rolls back after publish ($($r.Code) $($r.Out))"
      Check ((Source-Hashes $target) -eq $before) "settings owner rollback restores both hashes"
      $retry = Complete-Child (Add-Term $target $settings "ZXQA" "ContendedTerm")
      Check ($retry.Code -eq 0) "term retry succeeds after rollback ($($retry.Code) $($retry.Err))"
      Check (Read-Candidate $target $settings "ZXQA" "ContendedTerm") "fresh session recalls retried term"
    } else {
      Check ($r.Code -eq 0) "CLI restore commits ($($r.Code) $($r.Out))"
      Check (Read-Candidate $target $settings "jiaci" "甲词") "restored target recalls archived phrase"
      Check (Read-Candidate $other $otherSettings "ZXQB" "IndependentTerm") "independent profile recalls its term"
      Check (-not (Read-Candidate $target $settings "ZXQB" "IndependentTerm")) "independent term is absent from restored profile"
    }
  } finally {
    $resume.Set() | Out-Null
    $entered.Dispose()
    $resume.Dispose()
  }
}
function Test-TermRollback {
  $source = Join-Path $target "autoime_user_terms.dict.yaml"
  $snap = Join-Path $root "source.yaml"
  $staged = Join-Path $root "staged.yaml"
  Copy-Item -LiteralPath $source -Destination $snap
  Copy-Item -LiteralPath $snap -Destination $staged
  Add-Content -LiteralPath $staged -Value "RecoveredTerm`tZXQR`t100" -Encoding utf8NoBOM
  $verify = Join-Path $root "verify.tsv"
  Set-Content -LiteralPath $verify -Value "present`tZXQR`tWrongTerm" -Encoding utf8NoBOM
  $request = Join-Path $root "terms.req"
  Set-Content -LiteralPath $request -Value @(
    "user=$target", "dictionary=terms", "source=$snap", "staged=$staged", "verify=$verify"
  ) -Encoding utf8NoBOM
  $owner = Start-Child $engine @("--serve", "--user-data-dir", $target) $settings -Owner
  $apply = @("terms", "apply", "--request", $request)
  $failure = Complete-Child (Start-Child $deploy $apply $settings)
  Check ($failure.Code -eq 6 -and (Read-Json $failure).phrase_apply.rolled_back -eq 1) (
    "serving owner rolls back failed candidate check ($($failure.Code) $($failure.Out) $($failure.Err))")
  Check ((Source-Hashes $target) -eq $before) "term rollback restores both source hashes"
  $absent = Read-Candidate $target $settings "ZXQR" "RecoveredTerm"
  Check (-not $absent -and -not $owner.Proc.HasExited) "term is absent in a new session after rollback"
  $retry = Complete-Child (Add-Term ($target + "\.\") $settings "ZXQR" "RecoveredTerm")
  Check ($retry.Code -eq 0) "real CLI retries via the existing owner ($($retry.Code) $($retry.Err))"
  $recall = Read-Candidate $target $settings "ZXQR" "RecoveredTerm"
  Check ($recall -and -not $owner.Proc.HasExited) "owner session recalls retried term"
  $stale = Complete-Child (Start-Child $deploy $apply $settings)
  Check ($stale.Code -eq 5 -and (Read-Json $stale).phrase_apply.conflict -eq 1) "stale term source snapshot returns 5"
}

try {
  New-SharedData
  New-Profile $target "乙词" "yici"
  if ($Case -eq "owner-restore") {
    Check (Read-Candidate $target $settings "nihao" "你好") "owner target initialized before preview"
  }
  $before = Source-Hashes $target
  if ($Case -eq "term-rollback") {
    Test-TermRollback
  } else {
    $source = Join-Path $root "source"
    $backup = Join-Path $root "source.aipb"
    New-Profile $source "甲词" "jiaci"
    $b = Invoke-Engine $source (Join-Path $root "source.ini") @("--profile-backup", $backup)
    Check ($b.Code -eq 0) "backup created"
    $confirm = (Read-Json (Invoke-Engine $target $settings @("--profile-preview", $backup))).confirm
    Check ([bool]$confirm) "preview produced a confirmation"
    if ($Case -eq "stale-confirm") { Test-StaleConfirm } else { Test-ContendedRestore }
  }
} finally {
  foreach ($child in $children) {
    if (-not $child.Proc.HasExited) {
      $child.Proc.Kill($true)
      $child.Proc.WaitForExit()
    }
    $child.Proc.Dispose()
  }
  $resolved = [IO.Path]::GetFullPath($root)
  $prefix = [IO.Path]::Combine([IO.Path]::GetTempPath(), "autoime-plan012-")
  if (-not $resolved.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw "refusing to clean fixture root outside $prefix"
  }
  if (Test-Path -LiteralPath $resolved) { Remove-Item -LiteralPath $resolved -Recurse -Force }
  Write-Host "[plan012] $Case checks=$script:checks ms=$($timer.Elapsed.TotalMilliseconds)"
}
