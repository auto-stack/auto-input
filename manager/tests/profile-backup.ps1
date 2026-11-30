# AutoInput PLAN-005 profile backup/restore acceptance (V-01..V-04 automated).
#
# Drives the real autoime_engine.exe profile service with isolated synthetic
# profiles: layered export, read-only preview, a fresh-profile restore, a
# non-empty restore bound to the preview digest, rollback on staging/publish/
# verification failure, crash recovery between the directory swaps, owner
# coordination and malformed archive rejection.
#
# Usage:
#   pwsh -NoProfile -File manager/tests/profile-backup.ps1 [-Keep]
# Exit codes: 0 all checks pass, 2 preparation missing, 5 check failure.
param([switch]$Keep)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$manager = Split-Path -Parent $here
$repo = Split-Path -Parent $manager
$engine = Join-Path $repo 'windows/ime/build/autoime_engine.exe'
$deploy = Join-Path $repo 'windows/ime/build/autoime_deploy.exe'
$resources = Join-Path $repo 'shared/resources'
$rimeDll = Join-Path $repo 'windows/installer/stage/rime/rime.dll'
$rimeData = Join-Path $repo 'windows/installer/stage/rime/data'

foreach ($required in @($engine, $deploy, $resources, $rimeDll, $rimeData)) {
  if (-not (Test-Path $required)) {
    Write-Host "[plan005] preparation missing: $required" -ForegroundColor Red
    exit 2
  }
}

$env:AUTOIME_RIME_DLL = $rimeDll
$env:AUTOIME_RIME_SHARED_DATA_DIR = $rimeData
$env:AUTOIME_RESOURCES_DIR = $resources
$env:AUTOIME_ENGINE_EXE = $engine
$env:AUTOIME_DEPLOY_EXE = $deploy

$root = Join-Path $env:TEMP ('autoime-plan005-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $root | Out-Null

$script:checks = 0
$script:failures = 0
function Check([bool]$Condition, [string]$Label) {
  $script:checks++
  if ($Condition) {
    Write-Host ("  ok   {0}" -f $Label) -ForegroundColor Green
  } else {
    $script:failures++
    Write-Host ("  FAIL {0}" -f $Label) -ForegroundColor Red
  }
}

function Invoke-Engine {
  param([string]$UserData, [string]$Settings, [string[]]$Arguments)
  $env:AUTOIME_RIME_USER_DATA_DIR = $UserData
  $env:AUTOIME_SETTINGS_FILE = $Settings
  $previous = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try {
    $lines = & $engine @Arguments 2>&1 | ForEach-Object { "$_" }
  } finally {
    $ErrorActionPreference = $previous
  }
  $script:lastExit = $LASTEXITCODE
  $json = $lines | Where-Object { $_ -match '^\{' } | Select-Object -Last 1
  if (-not $json) { return $null }
  return $json | ConvertFrom-Json
}

function New-Profile([string]$Path, [string]$Phrase, [string]$Code, [string]$Settings,
                     [int]$Traditional = 0, [int]$FullWidth = 0) {
  New-Item -ItemType Directory -Force -Path $Path | Out-Null
  & $deploy --resources-dir $resources --user-data-dir $Path | Out-Null
  Add-Content -Path (Join-Path $Path 'custom_phrase.txt') -Value '' -Encoding utf8
  Add-Content -Path (Join-Path $Path 'custom_phrase.txt') -Value "$Phrase`t$Code`t100" -Encoding utf8
  & $deploy --resources-dir $resources --user-data-dir $Path | Out-Null
  Invoke-Engine $Path $Settings @('--settings-set', "traditional=$Traditional,full_width=$FullWidth,ascii_punct=0,programmer_mode=0") | Out-Null
}

function Get-Digest([string]$File) {
  $preview = Invoke-Engine '' '' @('--profile-preview', $File)
  if (-not $preview -or -not $preview.ok) { return '' }
  return $preview.digest
}

# --- archive mutation helpers (malformed inputs with a valid trailer) -------

function Read-Archive([string]$Path) {
  $bytes = [IO.File]::ReadAllBytes($Path)
  $manifestLen = [BitConverter]::ToUInt32($bytes, 8)
  $entryCount = [BitConverter]::ToUInt32($bytes, 12)
  $manifest = [Text.Encoding]::UTF8.GetString($bytes, 24, $manifestLen)
  $lines = @($manifest -split "`n" | Where-Object { $_ -ne '' })
  $pos = 24 + $manifestLen
  $entries = @()
  for ($i = 0; $i -lt $entryCount; $i++) {
    $nameLen = [BitConverter]::ToUInt32($bytes, $pos); $pos += 4
    $name = [Text.Encoding]::UTF8.GetString($bytes, $pos, $nameLen); $pos += $nameLen
    $pos += 4  # flags
    $size = [BitConverter]::ToUInt64($bytes, $pos); $pos += 8
    $pos += 32  # digest, recomputed on rebuild
    $data = New-Object byte[] ([int]$size)
    [Array]::Copy($bytes, $pos, $data, 0, [int]$size); $pos += [int]$size
    $entries += [pscustomobject]@{ Name = $name; Data = $data }
  }
  return [pscustomobject]@{ Manifest = $lines; Entries = $entries }
}

function Build-Archive($Archive, [string]$Path) {
  $manifest = ([Text.Encoding]::UTF8.GetBytes((($Archive.Manifest -join "`n") + "`n")))
  $out = New-Object IO.MemoryStream
  $bw = New-Object IO.BinaryWriter($out)
  $bw.Write([Text.Encoding]::ASCII.GetBytes('AIPROF01'))
  $bw.Write([uint32]$manifest.Length)
  $bw.Write([uint32]$Archive.Entries.Count)
  $payload = 0
  foreach ($e in $Archive.Entries) { $payload += $e.Data.Length }
  $bw.Write([uint64]$payload)
  $bw.Write($manifest)
  $sha = [Security.Cryptography.SHA256]::Create()
  foreach ($e in $Archive.Entries) {
    $name = [Text.Encoding]::UTF8.GetBytes($e.Name)
    $bw.Write([uint32]$name.Length); $bw.Write($name)
    $bw.Write([uint32]0); $bw.Write([uint64]$e.Data.Length)
    $bw.Write($sha.ComputeHash($e.Data)); $bw.Write($e.Data)
  }
  $bw.Flush()
  $content = $out.ToArray()
  $trailer = $sha.ComputeHash($content)
  $final = New-Object byte[] ($content.Length + 32)
  [Array]::Copy($content, 0, $final, 0, $content.Length)
  [Array]::Copy($trailer, 0, $final, $content.Length, 32)
  [IO.File]::WriteAllBytes($Path, $final)
}

function Set-Trailer([string]$Path) {
  $bytes = [IO.File]::ReadAllBytes($Path)
  $sha = [Security.Cryptography.SHA256]::Create()
  $trailer = $sha.ComputeHash($bytes[0..($bytes.Length - 33)])
  [Array]::Copy($trailer, 0, $bytes, $bytes.Length - 32, 32)
  [IO.File]::WriteAllBytes($Path, $bytes)
}

function Copy-Archive([string]$Source, [string]$Destination) {
  Copy-Item -Path $Source -Destination $Destination -Force
  return Read-Archive $Destination
}

function Assert-Unchanged([string]$User, [string]$Settings, [string]$Label) {
  $rank = Invoke-Engine $User $Settings @('--personal-recall', '乙词', '--code', 'yici')
  $state = Invoke-Engine $User $Settings @('--settings-get')
  Check ($rank -and $rank.recall.full -eq 1) "$Label keeps the target phrase"
  Check ($state -and $state.traditional -eq 0) "$Label keeps the target settings"
}

try {
  Write-Host "[plan005] root: $root"
  $source = Join-Path $root 'source'
  $sourceSettings = Join-Path $root 'source-settings.ini'
  New-Profile $source '甲词' 'jiaci' $sourceSettings 1 1
  Invoke-Engine $source $sourceSettings @('--personal-add', '甲词短语', '--code', 'jia ci ci') | Out-Null
  # personal English term through the manager contract (real deploy + compile)
  & $manager/bin/autoime-config.exe terms add --code AS --text AutoScape --user-data-dir $source | Out-Null
  Check ($LASTEXITCODE -eq 0) 'source term add succeeds'
  for ($i = 0; $i -lt 5; $i++) {
    Invoke-Engine $source $sourceSettings @('--type', 'nihao', '--select-text', '妳好') | Out-Null
  }
  $learned = Invoke-Engine $source $sourceSettings @('--personal-recall', '妳好', '--code', 'ni hao')
  Check ($learned -and $learned.recall.full -eq 1) 'source learning rank is distinctive (1)'

  $backup = Join-Path $root 'source.aipb'
  $b = Invoke-Engine $source $sourceSettings @('--profile-backup', $backup)
  Check ($script:lastExit -eq 0 -and $b.ok) 'V-01 backup succeeds'
  $digest = $b.digest
  Check ($digest -match '^[0-9a-f]{64}$') 'V-01 archive carries a SHA-256 digest'
  $layers = @{}
  foreach ($layer in $b.layers) { $layers[$layer.name] = $layer }
  Check ($layers['settings'].records -ge 5) 'V-01 settings layer has the persisted keys'
  Check ($layers['phrases'].records -eq 2) 'V-01 phrase layer counts the template row and the added entry'
  Check ($layers['terms'].records -eq 1) 'V-01 term layer counts one entry'
  Check ($layers['personal'].records -eq 1) 'V-01 personal layer counts one entry'
  Check ($layers['learning'].files -gt 0) 'V-01 learning layer carries the userdb files'

  $preview = Invoke-Engine '' '' @('--profile-preview', $backup)
  Check ($script:lastExit -eq 0 -and $preview.ok) 'V-01 preview succeeds'
  Check ($preview.digest -eq $digest) 'V-01 preview digest matches the backup'
  Check (($preview.layers | Measure-Object).Count -eq 5) 'V-01 preview lists all five layers'

  # ---- V-01: fresh-profile restore ----------------------------------------
  $fresh = Join-Path $root 'fresh'
  $freshSettings = Join-Path $root 'fresh-settings.ini'
  New-Item -ItemType Directory -Force -Path $fresh | Out-Null
  $r = Invoke-Engine $fresh $freshSettings @('--profile-restore', $backup,
                                             '--profile-confirm', $digest,
                                             '--profile-snapshot', (Join-Path $root 'fresh-snapshot.aipb'))
  Check ($script:lastExit -eq 0 -and $r.ok) 'V-01 fresh restore succeeds'
  $freshSettingsState = Invoke-Engine $fresh $freshSettings @('--settings-get')
  Check ($freshSettingsState.traditional -eq 1 -and $freshSettingsState.full_width -eq 1) 'V-01 settings restored'
  $phrase = Invoke-Engine $fresh $freshSettings @('--personal-recall', '甲词', '--code', 'jiaci')
  Check ($phrase.recall.full -eq 1) 'V-01 explicit phrase restored'
  $term = Invoke-Engine $fresh $freshSettings @('--type', 'AS')
  Check ($term.candidates -contains 'AutoScape') 'V-01 personal English term restored'
  $personal = Invoke-Engine $fresh $freshSettings @('--personal-recall', '甲词短语', '--code', 'jia ci ci')
  Check ($personal.recall.full -eq 1) 'V-01 personal Chinese entry restored'
  $freshLearned = Invoke-Engine $fresh $freshSettings @('--personal-recall', '妳好', '--code', 'ni hao')
  Check ($freshLearned.recall.full -eq 1) 'V-01 learning survives the restore and a new process'

  # ---- V-04: non-empty confirmation binding, snapshot, idempotence ---------
  $target = Join-Path $root 'target'
  $targetSettings = Join-Path $root 'target-settings.ini'
  New-Profile $target '乙词' 'yici' $targetSettings
  Assert-Unchanged $target $targetSettings 'V-04 before restore'
  $missing = Invoke-Engine $target $targetSettings @('--profile-restore', $backup)
  Check ($script:lastExit -eq 5 -and -not $missing.ok) 'V-04 non-empty restore without the digest is refused'
  Assert-Unchanged $target $targetSettings 'V-04 refused restore'
  $wrong = Invoke-Engine $target $targetSettings @('--profile-restore', $backup, '--profile-confirm', ('0' * 64))
  Check ($script:lastExit -eq 5 -and -not $wrong.ok) 'V-04 a stale digest is refused'
  Assert-Unchanged $target $targetSettings 'V-04 stale restore'
  $snapshot = Join-Path $root 'target-before.aipb'
  $ok = Invoke-Engine $target $targetSettings @('--profile-restore', $backup,
                                                '--profile-confirm', $digest,
                                                '--profile-snapshot', $snapshot)
  Check ($script:lastExit -eq 0 -and $ok.ok -and $ok.snapshot -eq $snapshot) 'V-04 confirmed restore reports its snapshot'
  Check (Test-Path $snapshot) 'V-04 the pre-restore snapshot exists'
  $oldPreview = Invoke-Engine '' '' @('--profile-preview', $snapshot)
  Check ($oldPreview.ok -and $oldPreview.digest -ne $digest) 'V-04 the snapshot is an independent restore point'
  $targetPhrase = Invoke-Engine $target $targetSettings @('--personal-recall', '甲词', '--code', 'jiaci')
  Check ($targetPhrase.recall.full -eq 1) 'V-04 confirmed restore replaced the target'
  $repeat = Invoke-Engine $target $targetSettings @('--profile-restore', $backup, '--profile-confirm', $digest)
  Check ($script:lastExit -eq 0 -and $repeat.ok) 'V-04 the same backup restores again (idempotent)'
  $repeatPhrase = Invoke-Engine $target $targetSettings @('--personal-recall', '甲词', '--code', 'jiaci')
  $repeatLearned = Invoke-Engine $target $targetSettings @('--personal-recall', '妳好', '--code', 'ni hao')
  Check ($repeatPhrase.recall.full -eq 1 -and $repeatLearned.recall.full -eq 1) 'V-04 repeated restore keeps phrases and learning'
  $snapPreview = Invoke-Engine '' '' @('--profile-preview', $snapshot)
  $restoreSnap = Invoke-Engine $target $targetSettings @('--profile-restore', $snapshot,
                                                         '--profile-confirm', $snapPreview.digest)
  Check ($script:lastExit -eq 0 -and $restoreSnap.ok) 'V-04 the pre-restore snapshot restores the old profile'
  $oldPhrase = Invoke-Engine $target $targetSettings @('--personal-recall', '乙词', '--code', 'yici')
  Check ($oldPhrase.recall.full -eq 1) 'V-04 the restored snapshot returns the old phrase'

  # ---- V-02: malformed archives are rejected before any write -------------
  $badDir = Join-Path $root 'bad'
  New-Item -ItemType Directory -Force -Path $badDir | Out-Null
  function Reject([string]$File, [string]$Label) {
    $p = Invoke-Engine '' '' @('--profile-preview', $File)
    Check ($script:lastExit -eq 3 -and -not $p.ok) "V-02 preview rejects $Label"
    $rr = Invoke-Engine $target $targetSettings @('--profile-restore', $File, '--profile-confirm', $digest)
    Check ($script:lastExit -eq 3 -and -not $rr.ok) "V-02 restore rejects $Label"
    Assert-Unchanged $target $targetSettings "V-02 after $Label"
  }

  $bad = Join-Path $badDir 'trailer.aipb'
  Copy-Item $backup $bad
  $bytes = [IO.File]::ReadAllBytes($bad); $bytes[$bytes.Length - 1] = $bytes[$bytes.Length - 1] -bxor 0xFF
  [IO.File]::WriteAllBytes($bad, $bytes)
  Reject $bad 'a corrupt trailer'

  $bad = Join-Path $badDir 'magic.aipb'
  Copy-Item $backup $bad
  $bytes = [IO.File]::ReadAllBytes($bad); $bytes[0] = 0x42
  [IO.File]::WriteAllBytes($bad, $bytes); Set-Trailer $bad
  Reject $bad 'an unknown magic'

  $bad = Join-Path $badDir 'truncated.aipb'
  $bytes = [IO.File]::ReadAllBytes($backup)
  [IO.File]::WriteAllBytes($bad, $bytes[0..($bytes.Length - 11)])
  Reject $bad 'a truncated archive'

  $arc = Copy-Archive $backup (Join-Path $badDir 'version.aipb')
  $arc.Manifest = @($arc.Manifest | ForEach-Object { if ($_ -like 'version=*') { 'version=2' } else { $_ } })
  Build-Archive $arc (Join-Path $badDir 'version.aipb')
  Reject (Join-Path $badDir 'version.aipb') 'an unsupported format version'

  $arc = Copy-Archive $backup (Join-Path $badDir 'traversal.aipb')
  $arc.Entries[0].Name = '../evil.ini'
  Build-Archive $arc (Join-Path $badDir 'traversal.aipb')
  Reject (Join-Path $badDir 'traversal.aipb') 'a path traversal member'

  $arc = Copy-Archive $backup (Join-Path $badDir 'duplicate.aipb')
  $arc.Entries += $arc.Entries[0]
  Build-Archive $arc (Join-Path $badDir 'duplicate.aipb')
  Reject (Join-Path $badDir 'duplicate.aipb') 'a duplicate member'

  $arc = Copy-Archive $backup (Join-Path $badDir 'unknown.aipb')
  $arc.Entries[0].Name = 'evil.txt'
  Build-Archive $arc (Join-Path $badDir 'unknown.aipb')
  Reject (Join-Path $badDir 'unknown.aipb') 'an undeclared member'

  $arc = Copy-Archive $backup (Join-Path $badDir 'manifest.aipb')
  $arc.Manifest += 'bogus=1'
  Build-Archive $arc (Join-Path $badDir 'manifest.aipb')
  Reject (Join-Path $badDir 'manifest.aipb') 'an unknown manifest field'

  # ---- V-03: owner coordination, failure seams, crash recovery ------------
  $ownerProfile = Join-Path $root 'owner'
  $ownerSettings = Join-Path $root 'owner-settings.ini'
  New-Profile $ownerProfile '丙词' 'bingci' $ownerSettings
  $ownerLog = Join-Path $root 'owner.log'
  $ownerErr = Join-Path $root 'owner.err'
  $proc = Start-Process -FilePath $engine -ArgumentList @('--serve', '--resources-dir', $resources,
      '--user-data-dir', $ownerProfile, '--idle-exit-ms', '600000') -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput $ownerLog -RedirectStandardError $ownerErr
  Start-Sleep -Milliseconds 1200
  Check (-not $proc.HasExited) 'V-03 owner starts for the isolated profile'
  $ownerBackup = Join-Path $root 'owner.aipb'
  $ob = Invoke-Engine $ownerProfile $ownerSettings @('--profile-backup', $ownerBackup)
  Check ($script:lastExit -eq 0 -and $ob.ok) 'V-03 backup while an owner serves the profile'
  Start-Sleep -Milliseconds 300
  $proc.Refresh()
  Check ($proc.HasExited) 'V-03 the owner is stopped before the snapshot is taken'
  $ownerDigest = Get-Digest $ownerBackup
  $ownerTarget = Join-Path $root 'owner-target'
  $ownerTargetSettings = Join-Path $root 'owner-target-settings.ini'
  New-Profile $ownerTarget '丁词' 'dingci' $ownerTargetSettings
  $proc2 = Start-Process -FilePath $engine -ArgumentList @('--serve', '--resources-dir', $resources,
      '--user-data-dir', $ownerTarget, '--idle-exit-ms', '600000') -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput (Join-Path $root 'owner2.log') -RedirectStandardError (Join-Path $root 'owner2.err')
  Start-Sleep -Milliseconds 1200
  $rr = Invoke-Engine $ownerTarget $ownerTargetSettings @('--profile-restore', $ownerBackup, '--profile-confirm', $ownerDigest)
  Check ($script:lastExit -eq 0 -and $rr.ok) 'V-03 restore while an owner serves the target'
  Start-Sleep -Milliseconds 300
  $proc2.Refresh()
  Check ($proc2.HasExited) 'V-03 the target owner is stopped and invalidated'
  $ownerPhrase = Invoke-Engine $ownerTarget $ownerTargetSettings @('--personal-recall', '丙词', '--code', 'bingci')
  Check ($ownerPhrase.recall.full -eq 1) 'V-03 the restored target works after the owner restart'

  # staging validation failure -> no write
  $f = Join-Path $root 'fail-target'
  $fSettings = Join-Path $root 'fail-settings.ini'
  New-Profile $f '乙词' 'yici' $fSettings
  $env:AUTOIME_PROFILE_TEST_FAIL_STAGE = '1'
  $sf = Invoke-Engine $f $fSettings @('--profile-restore', $backup, '--profile-confirm', $digest)
  Remove-Item Env:AUTOIME_PROFILE_TEST_FAIL_STAGE
  Check ($script:lastExit -eq 6 -and -not $sf.ok) 'V-03 staging validation failure is reported'
  Assert-Unchanged $f $fSettings 'V-03 after staging failure'

  # publish failure -> old profile restored
  $env:AUTOIME_PROFILE_TEST_FAIL_PUBLISH = '1'
  $pf = Invoke-Engine $f $fSettings @('--profile-restore', $backup, '--profile-confirm', $digest)
  Remove-Item Env:AUTOIME_PROFILE_TEST_FAIL_PUBLISH
  Check ($script:lastExit -eq 6 -and $pf.rolled_back) 'V-03 publish failure rolls back'
  Assert-Unchanged $f $fSettings 'V-03 after publish failure'

  # post-publish verification failure -> rollback
  $env:AUTOIME_PROFILE_TEST_FAIL_VERIFY = '1'
  $vf = Invoke-Engine $f $fSettings @('--profile-restore', $backup, '--profile-confirm', $digest)
  Remove-Item Env:AUTOIME_PROFILE_TEST_FAIL_VERIFY
  Check ($script:lastExit -eq 6 -and $vf.rolled_back) 'V-03 post-publish verification failure rolls back'
  Assert-Unchanged $f $fSettings 'V-03 after verification failure'

  # crash between the directory swaps -> next operation settles the journal
  $env:AUTOIME_PROFILE_TEST_CRASH_PUBLISH = '1'
  Invoke-Engine $f $fSettings @('--profile-restore', $backup, '--profile-confirm', $digest) | Out-Null
  Remove-Item Env:AUTOIME_PROFILE_TEST_CRASH_PUBLISH
  Check (Test-Path ($f + '.restore-journal')) 'V-03 an interrupted publish leaves a journal'
  Check (-not (Test-Path $f) -and (Test-Path ($f + '.restore-old'))) 'V-03 the interrupted target is between swaps'
  $recovered = Join-Path $root 'recovered.aipb'
  $rv = Invoke-Engine $f $fSettings @('--profile-backup', $recovered)
  Check ($script:lastExit -eq 0 -and $rv.ok) 'V-03 the next operation recovers the interrupted profile'
  Check (-not (Test-Path ($f + '.restore-journal')) -and -not (Test-Path ($f + '.restore-old'))) 'V-03 recovery removes the journal and old tree'
  Assert-Unchanged $f $fSettings 'V-03 after crash recovery'

  # ---- V-03: two restores of the same profile do not interleave ------------
  $race = Join-Path $root 'race'
  $raceSettings = Join-Path $root 'race-settings.ini'
  New-Profile $race '乙词' 'yici' $raceSettings
  $env:AUTOIME_SETTINGS_FILE = $raceSettings
  $race1out = Join-Path $root 'race-1.out'; $race1err = Join-Path $root 'race-1.err'
  $race2out = Join-Path $root 'race-2.out'; $race2err = Join-Path $root 'race-2.err'
  $raceArgs = @('--profile-restore', $backup, '--profile-confirm', $digest,
                '--user-data-dir', $race)
  $p1 = Start-Process -FilePath $engine -ArgumentList $raceArgs -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput $race1out -RedirectStandardError $race1err
  Start-Sleep -Milliseconds 250
  $p2 = Start-Process -FilePath $engine -ArgumentList $raceArgs -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput $race2out -RedirectStandardError $race2err
  $p1.WaitForExit(); $p2.WaitForExit()
  $codes = @($p1.ExitCode, $p2.ExitCode)
  Check (($codes -contains 0) -and ($codes -contains 7)) 'V-03 a concurrent restore reports busy (0 + 7)'
  $racePhrase = Invoke-Engine $race $raceSettings @('--personal-recall', '甲词', '--code', 'jiaci')
  Check ($racePhrase.recall.full -eq 1) 'V-03 the winning restore leaves a complete profile'

  # ---- AC-05: the old TSV/deploy commands still work -----------------------
  $export = Join-Path $root 'phrases.tsv'
  & $manager/bin/autoime-config.exe phrases export --file $export --user-data-dir $source | Out-Null
  Check ($LASTEXITCODE -eq 0 -and (Select-String -Path $export -Pattern '甲词').Count -eq 1) 'AC-05 phrases export still works'
  $termExport = Join-Path $root 'terms.tsv'
  & $manager/bin/autoime-config.exe terms export --file $termExport --user-data-dir $source | Out-Null
  Check ($LASTEXITCODE -eq 0 -and (Select-String -Path $termExport -Pattern 'AutoScape').Count -eq 1) 'AC-05 terms export still works'
} finally {
  foreach ($name in @('AUTOIME_PROFILE_TEST_FAIL_STAGE', 'AUTOIME_PROFILE_TEST_FAIL_PUBLISH',
                      'AUTOIME_PROFILE_TEST_FAIL_VERIFY', 'AUTOIME_PROFILE_TEST_CRASH_PUBLISH')) {
    Remove-Item ("Env:" + $name) -ErrorAction SilentlyContinue
  }
  if (-not $Keep) {
    Remove-Item -Recurse -Force $root -ErrorAction SilentlyContinue
  } else {
    Write-Host "[plan005] kept: $root"
  }
}

$summary = [pscustomobject]@{ checks = $script:checks; failures = $script:failures }
Write-Host ("SUMMARY " + ($summary | ConvertTo-Json -Compress))
if ($script:failures -gt 0) { exit 5 }
exit 0