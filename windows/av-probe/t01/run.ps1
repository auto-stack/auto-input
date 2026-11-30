[CmdletBinding(DefaultParameterSetName='Run')]
param(
  [Parameter(Mandatory, ParameterSetName='Prepare')][switch]$Prepare,
  [Parameter(Mandatory, ParameterSetName='Run')][ValidateSet('Version','MissingDll')][string]$Case,
  [Parameter(Mandatory)][string]$Artifacts,
  [string]$AutoLangRoot,
  [string]$RuntimeRoot = (Join-Path $env:ProgramFiles 'AutoIME')
)

$ErrorActionPreference = 'Stop'
$watch = [Diagnostics.Stopwatch]::StartNew()
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
if (-not $AutoLangRoot) { $AutoLangRoot = $env:AUTO_LANG_ROOT }
if (-not $AutoLangRoot) {
  $sibling = Join-Path $repo '../auto-lang'
  $AutoLangRoot = if (Test-Path -LiteralPath $sibling) { $sibling } else { 'D:/autostack/auto-lang' }
}
if (-not (Test-Path -LiteralPath $AutoLangRoot)) { throw "AutoLang root not found: $AutoLangRoot" }
$target = Join-Path (Resolve-Path -LiteralPath $AutoLangRoot).Path 'experimental/ace/target/debug'
$provider = 'autoime_rime_info'
$closure = Join-Path $Artifacts 'closure'
$runtime = (Resolve-Path -LiteralPath $RuntimeRoot).Path
$dll = Join-Path $runtime 'rime.dll'
$lock = Get-Content (Join-Path $repo 'windows/installer/bundle-manifest.json') -Raw | ConvertFrom-Json
$entry = $lock.files | Where-Object path -eq 'rime.dll'
if (-not $entry) { throw 'rime.dll is missing from the installer bundle manifest' }
$hash = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
if ($hash -ne $entry.sha256) { throw "rime.dll SHA-256 differs from the bundle manifest: $hash" }

if ($Prepare) {
  $tool = Join-Path $target 'examples/prepare_foreign.exe'
  if (-not (Test-Path -LiteralPath $tool)) { throw "Build the ACE prepare_foreign example first: $tool" }
  $project = Join-Path $Artifacts 'provider-src'
  New-Item -ItemType Directory -Path $project -Force | Out-Null
  Copy-Item (Join-Path $PSScriptRoot 'autoime_rime_info*') -Destination $project
  Copy-Item (Join-Path $repo 'windows/probe/rime_api.h') -Destination $project
  & $tool $closure --c-provider $project $provider
  if ($LASTEXITCODE -ne 0) { throw "ACE provider preparation failed: $LASTEXITCODE" }
  return
}

$worker = Join-Path $target 'av-worker.exe'
if (-not (Test-Path -LiteralPath $worker)) { throw "Build the ACE av-worker first: $worker" }
$probePath = if ($Case -eq 'Version') { $dll } else { Join-Path $Artifacts 'absent/rime.dll' }
if ($Case -eq 'MissingDll' -and (Test-Path -LiteralPath $probePath)) { throw 'Missing DLL control must not exist' }
$probePath = [IO.Path]::GetFullPath($probePath).Replace('\','/')
if ($probePath.Contains('"')) { throw 'The DLL path cannot be represented in the probe source' }
$source = "use.c $provider`nfn main() int { return rime_version(`"$probePath`") }"
$request = @{
  recipe = 'ac-av/language-source-run-v1'
  nonce = '0' * 64
  source_b64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($source))
  source_path = 'autoinput-rime-version.at'
  entry = 'd_main'
  steps = @(@{ op = 'run' })
  caps = @('ac.source.language.av/v1','foreign.scalar','foreign.resource')
  foreign = @{ kind = 'c'; provider = $provider; artifact_root = [IO.Path]::GetFullPath($closure) }
} | ConvertTo-Json -Depth 8 -Compress
$response = $request | & $worker case-serve
if ($LASTEXITCODE -ne 0) { throw "ACE worker failed: $LASTEXITCODE" }
$response | Write-Output
$result = $response | ConvertFrom-Json
if (-not $result.ok.steps) { throw 'ACE worker returned no language-source result' }
$step = $result.ok.steps[0]
$watch.Stop()
$expected = if ($Case -eq 'Version') { 11301 } else { -2 }
if ($step.outcome -ne 'success' -or $step.value -ne $expected -or $watch.ElapsedMilliseconds -gt 10000) {
  throw "Expected AV result $expected for $Case in under 10 s"
}
Write-Output "CASE $Case value=$($step.value) ms=$($watch.ElapsedMilliseconds) path=$probePath locked_sha256=$hash"
