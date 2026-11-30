[CmdletBinding(DefaultParameterSetName='Run')]
param(
  [Parameter(Mandatory, ParameterSetName='Prepare')][switch]$Prepare,
  [Parameter(Mandatory, ParameterSetName='Run')]
  [ValidatePattern('^[a-z-]+$')]
  [string]$Case,
  [Parameter(Mandatory)][string]$Artifacts,
  [string]$AutoLangRoot,
  [string]$RuntimeRoot = (Join-Path $env:ProgramFiles 'AutoIME')
)

$ErrorActionPreference = 'Stop'
$stopwatch = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$runtime = (Resolve-Path -LiteralPath $RuntimeRoot).Path
$artifactsRoot = [IO.Path]::GetFullPath($Artifacts)
$provider = 'autoime_rime_replay'
$release = Get-Content -LiteralPath "$repo/windows/installer/bundle-manifest.json" -Raw | ConvertFrom-Json
$caseFile = Join-Path $repo 'shared/tests/ace-av-librime.json'
$currentFile = Join-Path $artifactsRoot 'current.json'

function Hash([string]$path) {
  (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
}

function Assert-OrdinaryPath([string]$path) {
  for ($item = Get-Item -LiteralPath $path -Force; $item; $item = $item.Parent) {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
      throw "Probe path contains a reparse point: $($item.FullName)"
    }
  }
}

function Assert-ProbeRoot {
  $production = [IO.Path]::GetFullPath((Join-Path $env:LOCALAPPDATA 'AutoIME'))
  foreach ($protected in $production,$repo) {
    if ($artifactsRoot -eq $protected -or
        $artifactsRoot.StartsWith("$protected\", [StringComparison]::OrdinalIgnoreCase)) {
      throw 'The probe requires a scratch root outside the production profile and repository'
    }
  }
  $existing = $artifactsRoot
  while (-not (Test-Path -LiteralPath $existing -PathType Container)) {
    $existing = [IO.Path]::GetDirectoryName($existing)
    if (-not $existing) { throw 'Scratch drive is unavailable' }
  }
  Assert-OrdinaryPath $existing
}

function Source-Files {
  Get-ChildItem -LiteralPath $PSScriptRoot -Recurse -File | ForEach-Object FullName
  "$repo/windows/probe/rime_api.h"
  "$repo/windows/probe/rime_probe.cpp"
  "$repo/windows/installer/bundle-manifest.json"
  "$repo/shared/tests/en-admission.json"
  $caseFile
}

function Invoke-Tool([string]$tool, [string[]]$arguments) {
  & $tool @arguments
  if ($LASTEXITCODE -ne 0) { throw "Tool failed ($LASTEXITCODE): $tool" }
}

function Check-Bundle {
  foreach ($file in $release.files) {
    $path = Join-Path $runtime $file.dest
    if ((Hash $path) -ne $file.sha256) { throw "bundle SHA-256 mismatch: $($file.dest)" }
  }
}

Assert-ProbeRoot
if ($Prepare) {
  if (-not $AutoLangRoot) { $AutoLangRoot = $env:AUTO_LANG_ROOT }
  if (-not $AutoLangRoot) {
    $sibling = Join-Path $repo '../auto-lang'
    $AutoLangRoot = if (Test-Path -LiteralPath $sibling) { $sibling } else { 'D:/autostack/auto-lang' }
  }
  $lang = (Resolve-Path -LiteralPath $AutoLangRoot).Path
  $ace = (Join-Path $lang 'experimental/ace').Replace('\','/')
  $target = Join-Path $ace 'target'
  Check-Bundle
  New-Item -ItemType Directory -Path $artifactsRoot -Force | Out-Null
  Assert-OrdinaryPath $artifactsRoot
  $stage = Join-Path $artifactsRoot ('prepared-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Path "$stage/host/src","$stage/provider-src","$stage/pristine" | Out-Null
  (Get-Content -LiteralPath "$PSScriptRoot/host/Cargo.toml.in" -Raw).Replace('@ACE@',$ace) |
    Set-Content -LiteralPath "$stage/host/Cargo.toml" -Encoding utf8
  Copy-Item -LiteralPath "$PSScriptRoot/host/main.rs" -Destination "$stage/host/src/main.rs"
  Copy-Item -LiteralPath "$ace/Cargo.lock" -Destination "$stage/host/Cargo.lock"
  Invoke-Tool cargo @('build','--offline','--manifest-path',"$ace/Cargo.toml",'-p','ace-aac-bridge','--example','prepare_foreign','--target-dir',$target)
  Invoke-Tool cargo @('build','--offline','--manifest-path',"$stage/host/Cargo.toml",'--target-dir',$target)
  Copy-Item -LiteralPath "$target/debug/autoime-av-replay.exe" -Destination "$stage/av.exe"
  Get-ChildItem -LiteralPath "$PSScriptRoot/provider" -File | Copy-Item -Destination "$stage/provider-src"
  Copy-Item -LiteralPath "$repo/windows/probe/rime_api.h" -Destination "$stage/provider-src"
  Invoke-Tool "$target/debug/examples/prepare_foreign.exe" @("$stage/closure",'--c-provider',"$stage/provider-src",$provider)
  Push-Location $repo
  try { Invoke-Tool cmd @('/c','windows\probe\build.cmd -DCMAKE_BUILD_TYPE=Debug') }
  finally { Pop-Location }
  Copy-Item -LiteralPath "$repo/windows/probe/build/rime_probe.exe" -Destination "$stage/cpp.exe"
  $resources = Join-Path $repo 'shared/resources'
  Invoke-Tool "$runtime/autoime_deploy.exe" @('--resources-dir',$resources,'--user-data-dir',"$stage/pristine")
  if (-not (Test-Path -LiteralPath "$stage/pristine/build/autoime_pinyin.schema.yaml")) {
    throw 'Prepared profile did not deploy autoime_pinyin'
  }
  $files = @{}
  $bound = @((Source-Files)) + @("$stage/av.exe","$stage/cpp.exe","$stage/closure/$provider.dll",
    "$stage/closure/$provider.descriptor.json","$runtime/autoime_deploy.exe") +
    @(Get-ChildItem -LiteralPath $resources,"$stage/pristine" -Recurse -File |
      Where-Object FullName -NotMatch '\.userdb(?:[\\/]|$)' | ForEach-Object FullName)
  foreach ($file in $bound) { $files[$file] = Hash $file }
  $receipt = [ordered]@{ stage=$stage; runtime=$runtime; auto_lang=(git -C $lang rev-parse HEAD)
    auto_input=(git -C $repo rev-parse HEAD); prepared_files=$files; dll_sha256=(Hash "$runtime/rime.dll") }
  $receipt | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $currentFile -Encoding utf8
  Write-Output "PREPARED path=$stage ms=$($stopwatch.ElapsedMilliseconds)"
  return
}

if (-not (Test-Path -LiteralPath $currentFile)) { throw 'Run explicit -Prepare before replay' }
$cases = Get-Content -LiteralPath $caseFile -Raw | ConvertFrom-Json -AsHashtable
$caseSpec = @($cases.cases | Where-Object id -eq $Case)
if ($cases.format -ne 'autoime-ace-av-replay@1' -or $caseSpec.Count -ne 1) {
  throw "Unknown replay case: $Case"
}
$caseSpec = $caseSpec[0]
$receipt = Get-Content -LiteralPath $currentFile -Raw | ConvertFrom-Json -AsHashtable
$stage = $receipt.stage
if ($receipt.runtime -ne $runtime -or [IO.Path]::GetDirectoryName($stage) -ne $artifactsRoot) {
  throw 'Runtime or preparation directory differs from receipt'
}
Assert-OrdinaryPath $stage
Assert-OrdinaryPath "$stage/pristine"
if (Get-ChildItem -LiteralPath "$stage/pristine" -Force -Recurse -Attributes ReparsePoint) {
  throw 'Prepared profile contains a reparse point'
}
Check-Bundle
foreach ($file in $receipt.prepared_files.GetEnumerator()) {
  if ((Hash $file.Key) -ne $file.Value) { throw "Prepared material changed: $($file.Key). Run -Prepare again" }
}

$runs = Join-Path $artifactsRoot 'replays'
New-Item -ItemType Directory -Path $runs -Force | Out-Null
Assert-OrdinaryPath $runs
$runDir = Join-Path $runs ([guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path "$runDir/profile" | Out-Null
$profile = (Resolve-Path -LiteralPath "$runDir/profile").Path

function Replay([string]$scenario, [string]$dll, [string]$userDir, [int]$openError = 0, [switch]$Interrupt) {
  $opening = (@('open',$dll,"$runtime/data",$runDir,$userDir) -join "`n").Replace('\','/')
  $literal = $opening | ConvertTo-Json -Compress
  $source = (Get-Content -LiteralPath "$PSScriptRoot/replay.at" -Raw) + "`n" +
    (Get-Content -LiteralPath "$PSScriptRoot/cases/$scenario.at" -Raw)
  $source = $source.Replace('@OPEN@',$literal).Replace('@OPEN_ERROR@',[string]$openError)
  $source | Set-Content -LiteralPath "$runDir/replay.at" -Encoding utf8
  $arguments = @("$stage/closure",$provider,"$runDir/replay.at")
  if ($Interrupt) { $arguments += '--interrupt' }
  $output = & "$stage/av.exe" @arguments
  $code = $LASTEXITCODE
  if ($Interrupt) {
    if ($code -ne 73) { throw "Expected forced-exit code 73, got $code" }
    return
  }
  if ($code) { throw "AV worker failed with code $code" }
  return $output | ConvertFrom-Json
}

function Confirm-Offsets($result) {
  $utf8 = [Text.UTF8Encoding]::new($false,$true)
  $bytes = $utf8.GetBytes($result.frames[1])
  $offsets = @($result.frames[2].Split(',') | ForEach-Object { [int]$_ })
  $units = @($offsets | ForEach-Object { $utf8.GetString($bytes,0,$_).Length })
  if ($offsets.Count -ne 3 -or ($offsets -join ',') -ne '9,6,9' -or ($units -join ',') -ne '5,2,5') {
    throw 'Independent UTF-8 slicing did not confirm Rime cursor and selection offsets'
  }
}

$dll = "$runtime/rime.dll"
$expectedExit = $caseSpec.exit
try {
  Get-ChildItem -LiteralPath "$stage/pristine" -Force | Where-Object Name -NotMatch '\.userdb$' |
    Copy-Item -Destination $profile -Recurse
  $result = switch ($Case) {
    'missing-dll' { Replay 'rejected-open' "$runDir/absent.dll" $profile $caseSpec.value }
    'unsafe-profile' { Replay 'rejected-open' $dll (Join-Path $env:LOCALAPPDATA 'AutoIME/rime') $caseSpec.value }
    'profile-escape' { Replay 'rejected-open' $dll "$runDir/../../$([IO.Path]::GetFileName($stage))/pristine" $caseSpec.value }
    'recovery' { Replay 'interrupt' $dll $profile -Interrupt; Replay 'chinese' $dll $profile }
    'cpp-control' {
      $control = Get-Content -LiteralPath "$repo/shared/tests/en-admission.json" -Raw | ConvertFrom-Json
      $control.cases = @($control.cases | Where-Object id -In 'ctl-nihao','en-SQ-explicit','en-s-single')
      if ($control.cases.Count -ne 3) { throw 'Missing differential cases' }
      $control | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$runDir/control.json" -Encoding utf8
      $cppArgs = @('--rime-dll',$dll,'--shared-data-dir',"$runtime/data",'--user-data-dir',$profile,
        '--schema','autoime_pinyin','--cases',"$runDir/control.json",'--cases-only','--require-prepared','--keep')
      $cpp = & "$stage/cpp.exe" @cppArgs
      $cppExit = $LASTEXITCODE
      $cpp | Out-Host
      if ($cppExit) { throw "C++ differential probe failed with code $cppExit" }
    }
    default { Replay $Case $dll $profile }
  }
  if ($Case -eq 'admission' -and [IO.Path]::GetFullPath($result.frames[2]) -ne [IO.Path]::GetFullPath($dll)) {
    throw 'Module identity differs from the locked DLL'
  }
  if ($Case -eq 'offsets') { Confirm-Offsets $result }
  if ($Case -ne 'cpp-control') {
    if ($expectedExit -eq 0 -and $Case -notin 'learning','cancel-learning' -and $result.value -ne 0) {
      throw "Unexpected AV result: $($result.value)"
    }
    if ($caseSpec.Contains('value') -and $result.value -ne $caseSpec.value) {
      throw "Expected rejected-open status $($caseSpec.value), got $($result.value)"
    }
    if ($caseSpec.frames) {
      foreach ($frame in $caseSpec.frames.GetEnumerator()) {
        if ($result.frames[[int]$frame.Key - 1] -cne $frame.Value) {
          throw "AV frame $($frame.Key) differs from the replay fixture for $Case"
        }
      }
    }
    if ($result.dispatches -lt 1) { throw 'Replay did not dispatch a foreign call' }
    $result | ConvertTo-Json -Depth 4 -Compress
  }
} finally {
  $casePath = (Resolve-Path -LiteralPath $runDir).Path
  Assert-OrdinaryPath $casePath
  if ([IO.Path]::GetDirectoryName($casePath) -ne (Resolve-Path -LiteralPath $runs).Path -or
      (Get-ChildItem -LiteralPath $casePath -Recurse -Force -Attributes ReparsePoint)) {
    throw "Cannot clean replay directory safely: $casePath"
  }
  Remove-Item -LiteralPath $casePath -Recurse -Force
}
$stopwatch.Stop()
if ($stopwatch.Elapsed.TotalSeconds -gt 10) { throw "Case $Case exceeded 10 seconds" }
Write-Output "CASE $Case ms=$($stopwatch.ElapsedMilliseconds) profile=$profile librime=$($receipt.dll_sha256)"
exit $expectedExit
