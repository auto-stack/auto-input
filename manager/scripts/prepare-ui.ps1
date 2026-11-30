# Prepare the AutoUI/AV desktop host and source-bound ui980 provider.
param(
  [Parameter(Mandatory)][string]$BuildDirectory,
  [string]$OutputDirectory = '',
  [ValidateSet('debug', 'release')][string]$Configuration = 'debug'
)

$ErrorActionPreference = 'Stop'
$manager = Split-Path $PSScriptRoot -Parent
$repo = Split-Path $manager -Parent
$group = Split-Path $repo -Parent

function Resolve-SdkRoot([string]$name, [string]$override, [string]$marker) {
  foreach ($candidate in @($override, (Join-Path $group $name), "D:/autostack/$name")) {
    if ($candidate -and (Test-Path -LiteralPath (Join-Path $candidate $marker) -PathType Leaf)) {
      return (Resolve-Path -LiteralPath $candidate).Path.Replace('\', '/')
    }
  }
  throw "Missing $name SDK checkout ($marker)."
}

$lang = Resolve-SdkRoot 'auto-lang' $env:AUTO_LANG_ROOT 'experimental/ace/crates/core/Cargo.toml'
$ui = Resolve-SdkRoot 'auto-ui' $env:AUTO_UI_ROOT 'crates/auto-ui-runtime/Cargo.toml'
$uiLang = (Resolve-Path -LiteralPath (Join-Path $ui '../auto-lang')).Path.Replace('\', '/')
if ($uiLang -ne $lang) {
  throw "AutoUI resolves auto-lang at $uiLang, but this build selected $lang. Use matching sibling checkouts."
}
$langRevision = (git -C $lang rev-parse HEAD).Trim()
$uiRevision = (git -C $ui rev-parse HEAD).Trim()

$build = (New-Item -ItemType Directory -Force -Path $BuildDirectory).FullName
if (!$OutputDirectory) { $OutputDirectory = Join-Path $manager 'bin/phrase-ui' }
$output = (New-Item -ItemType Directory -Force -Path $OutputDirectory).FullName
$source = (Join-Path $manager 'ui-host/src/main.rs').Replace('\', '/')
$view = Join-Path $manager 'src/ui/app.at'
$sourceHash = (Get-FileHash -LiteralPath $source).Hash
$viewHash = (Get-FileHash -LiteralPath $view).Hash
$manifest = Join-Path $build 'Cargo.toml'
$lock = Join-Path $build 'Cargo.lock'
$toml = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $manager 'ui-host/Cargo.toml.in')
$toml.Replace('@AUTO_LANG_ROOT@', $lang).Replace('@AUTO_UI_ROOT@', $ui).Replace('@UI_ENTRY@', $source) |
  Set-Content -Encoding utf8NoBOM -LiteralPath $manifest
Copy-Item -LiteralPath (Join-Path $ui 'Cargo.lock') -Destination $lock -Force
& cargo metadata --offline --format-version 1 --manifest-path $manifest | Out-Null
if ($LASTEXITCODE -ne 0) { throw "Could not resolve the desktop host lockfile ($LASTEXITCODE)." }

$target = Join-Path $build 'target'
$flags = @('build', '--offline', '--locked', '--manifest-path', $manifest, '--target-dir', $target)
if ($Configuration -eq 'release') { $flags += '--release' }
$oldFlags = $env:RUSTFLAGS
$oldLinker = $env:CARGO_TARGET_X86_64_PC_WINDOWS_MSVC_LINKER
try {
  $env:CARGO_TARGET_X86_64_PC_WINDOWS_MSVC_LINKER = 'rust-lld.exe'
  $env:RUSTFLAGS = '-C link-arg=/STACK:33554432'
  if ($Configuration -eq 'release') { $env:RUSTFLAGS += ' -C target-feature=+crt-static' }
  & cargo @flags
  if ($LASTEXITCODE -ne 0) { throw "Could not build the desktop host ($LASTEXITCODE)." }
} finally {
  $env:RUSTFLAGS = $oldFlags
  $env:CARGO_TARGET_X86_64_PC_WINDOWS_MSVC_LINKER = $oldLinker
}

if ($langRevision -ne (git -C $lang rev-parse HEAD).Trim() -or
    $uiRevision -ne (git -C $ui rev-parse HEAD).Trim()) {
  throw 'An SDK checkout changed during the desktop build. Rebuild with stable revisions.'
}
if ($sourceHash -ne (Get-FileHash -LiteralPath $source).Hash -or
    $viewHash -ne (Get-FileHash -LiteralPath $view).Hash) {
  throw 'A desktop source changed during the build. Rebuild with stable sources.'
}
$exe = Join-Path $target "$Configuration/autoime-phrase-manager.exe"
$provider = Join-Path $output 'ui-provider'
$oldRoot = $env:ACE_NODE_DESKTOP_ROOT
$oldPrepared = $env:ACE_NODE_DESKTOP_PREPARED_RUSTC
try {
  $env:ACE_NODE_DESKTOP_ROOT = $provider
  $env:ACE_NODE_DESKTOP_PREPARED_RUSTC = $null
  $providerProcess = Start-Process -FilePath $exe -ArgumentList '--prepare-provider' -WindowStyle Hidden -Wait -PassThru
  if ($providerProcess.ExitCode -ne 0) {
    throw "Could not prepare the ui980 provider ($($providerProcess.ExitCode))."
  }
} finally {
  $env:ACE_NODE_DESKTOP_ROOT = $oldRoot
  $env:ACE_NODE_DESKTOP_PREPARED_RUSTC = $oldPrepared
}

$providerOut = Join-Path $provider 'out'
if ($Configuration -eq 'release') {
  # The SDK generates the provider source and its binding stamp. Build those
  # same inputs with the same toolchain and a static CRT for offline install.
  $providerSource = Join-Path $provider 'f0-provider-crate/src/lib.rs'
  $providerFlags = @('--edition', '2021', '--crate-type=cdylib,staticlib',
    '--crate-name', 'f0_text_provider', '--cap-lints', 'allow',
    '-Ctarget-feature=+crt-static', $providerSource, '--out-dir', $providerOut)
  & rustc @providerFlags
  if ($LASTEXITCODE -ne 0) { throw "Could not link the offline ui980 provider ($LASTEXITCODE)." }
}

Copy-Item -LiteralPath $exe -Destination $output -Force
@(
  "configuration=$Configuration"
  "auto_lang=$langRevision"
  "auto_ui=$uiRevision"
  "lock_sha256=$((Get-FileHash -LiteralPath $lock).Hash)"
  "launcher_sha256=$((Get-FileHash -LiteralPath $exe).Hash)"
  "host_sha256=$sourceHash"
  "view_sha256=$viewHash"
  foreach ($file in @('f0-build-stamp.txt', 'f0_text_provider.dll', 'f0_text_provider.lib')) {
    "provider=$file $((Get-FileHash -LiteralPath (Join-Path $providerOut $file)).Hash)"
  }
) | Set-Content -Encoding utf8NoBOM -LiteralPath (Join-Path $output 'identity.txt')
