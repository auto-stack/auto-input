# Explicit preparation only. No network access in the IME or the worker.
param([Parameter(Mandatory)][string]$Directory)
$ErrorActionPreference = 'Stop'
$root = (New-Item -ItemType Directory -Force -Path $Directory).FullName
function Expand-VoiceAsset([string]$Name, [string]$Release, [string]$Folder, [string]$Hash) {
    $archive = Join-Path $root "$Name.tar.bz2"
    if (!(Test-Path -LiteralPath $archive)) {
        & curl.exe --fail --location --retry 2 --output "$archive.part" "https://github.com/k2-fsa/sherpa-onnx/releases/download/$Release/$Folder.tar.bz2"
        if ($LASTEXITCODE) { throw "Download failed for $Name" }
        if ((Get-FileHash "$archive.part").Hash -ne $Hash) { throw "SHA256 mismatch for $Name" }
        Move-Item -LiteralPath "$archive.part" -Destination $archive
    }
    if ((Get-FileHash $archive).Hash -ne $Hash) { throw "SHA256 mismatch for $archive" }
    & tar.exe -xf $archive -C $root
    if ($LASTEXITCODE) { throw "Cannot extract $Name" }
}
Expand-VoiceAsset sdk v1.12.29 sherpa-onnx-v1.12.29-win-x64-shared-MD-Release-no-tts 6bc7c3d341b7ab2e277720d044150ced6cd20cbd3bde061872db9cff6140bff1
Expand-VoiceAsset model asr-models sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17 7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e
Write-Host "Ready: -DAUTOIME_VOICE_ROOT=$root"
