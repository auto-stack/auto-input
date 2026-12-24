# Explicit preparation only. No network access in the IME or the worker.
param(
    [Parameter(Mandatory)][string]$Directory,
    [switch]$Enhanced,
    [string]$VoiceStage = ''
)
$ErrorActionPreference = 'Stop'
$root = (New-Item -ItemType Directory -Force -Path $Directory).FullName
$tarBin = Join-Path $env:SystemRoot 'System32\tar.exe'
if (!(Test-Path -LiteralPath $tarBin)) { $tarBin = 'tar.exe' }

$SenseModelDir = 'sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17'
$FunAsrDir = 'sherpa-onnx-funasr-nano-int8-2025-12-30'
$ParaDir = 'sherpa-onnx-streaming-paraformer-bilingual-zh-en'
$SdkDir = 'sherpa-onnx-v1.12.29-win-x64-shared-MD-Release-no-tts'

$SenseFiles = @{
    'model.int8.onnx' = 'c71f0ce00bec95b07744e116345e33d8cbbe08cef896382cf907bf4b51a2cd51'
    'tokens.txt' = 'f449eb28dc567533d7fa59be34e2abca8784f771850c78a47fb731a31429a1dc'
    'LICENSE' = '221c6df10b0931a5629adad671ea48fb7747e034c414b6d2bfa275bc3dd4ea17'
}
$FunAsrFiles = @{
    'encoder_adaptor.int8.onnx' = 'd0246c823f2c34133ae0efee395d8a189c8f92643e3432f866939ee34d34492c'
    'llm.int8.onnx' = '7f0c5a508b41474b1b1ec1cdbdefafd2cf8b3642c6915a0a425265b7b7d2c960'
    'embedding.int8.onnx' = 'a05d2816e284fcca29a5dccb2c14b9edeb638fd983a84cd4a447248889b6a408'
    'Qwen3-0.6B\vocab.json' = 'ca10d7e9fb3ed18575dd1e277a2579c16d108e32f27439684afa0e10b1440910'
    'Qwen3-0.6B\merges.txt' = '8831e4f1a044471340f7c0a83d7bd71306a5b867e95fd870f74d0c5308a904d5'
    'Qwen3-0.6B\tokenizer.json' = 'aeb13307a71acd8fe81861d94ad54ab689df773318809eed3cbe794b4492dae4'
}
$ParaFiles = @{
    'encoder.int8.onnx' = '81a70226a8934e6ed92aa1d4fc486b428b5398e2f2619ed4897b7294cab90e9a'
    'decoder.int8.onnx' = 'f3cca9f77bb9d93c8fcbfb63ae617b6b1ee96818df3aa3b151c40658fe38594f'
    'tokens.txt' = '59aba8873a2ed1e122c25fee421e25f283b63290efbde85c1f01a853d83cb6e6'
}

function Test-VerifiedFiles([string]$BaseDir, [hashtable]$Files) {
    foreach ($rel in $Files.Keys) {
        $p = Join-Path $BaseDir $rel
        if (!(Test-Path -LiteralPath $p)) { return $false }
        if ((Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLowerInvariant() -ne $Files[$rel]) {
            return $false
        }
    }
    return $true
}

function Assert-VerifiedFiles([string]$BaseDir, [hashtable]$Files, [string]$Label) {
    if (!(Test-VerifiedFiles $BaseDir $Files)) { throw "File hash verification failed for $Label in $BaseDir" }
}

function Expand-VoiceAsset([string]$Name, [string]$Release, [string]$Folder, [string]$Hash) {
    $archive = Join-Path $root "$Name.tar.bz2"
    if (!(Test-Path -LiteralPath $archive)) {
        & curl.exe --fail --location --retry 3 --output "$archive.part" "https://github.com/k2-fsa/sherpa-onnx/releases/download/$Release/$Folder.tar.bz2"
        if ($LASTEXITCODE) { throw "Download failed for $Name" }
        if ((Get-FileHash "$archive.part" -Algorithm SHA256).Hash.ToLowerInvariant() -ne $Hash.ToLowerInvariant()) { throw "SHA256 mismatch for $Name" }
        Move-Item -LiteralPath "$archive.part" -Destination $archive -Force
    }
    if ((Get-FileHash $archive -Algorithm SHA256).Hash.ToLowerInvariant() -ne $Hash.ToLowerInvariant()) { throw "SHA256 mismatch for $archive" }
    & $tarBin -xjf $archive -C $root
    if ($LASTEXITCODE) { throw "Cannot extract $Name" }
}

$sdkBase = Join-Path $root $SdkDir
$sdkLib = Join-Path $sdkBase 'lib\sherpa-onnx-c-api.dll'
if (!(Test-Path -LiteralPath $sdkLib)) {
    Expand-VoiceAsset sdk v1.12.29 sherpa-onnx-v1.12.29-win-x64-shared-MD-Release-no-tts 6bc7c3d341b7ab2e277720d044150ced6cd20cbd3bde061872db9cff6140bff1
}
if (!(Test-Path -LiteralPath $sdkLib)) { throw "SDK missing after extract" }

$modelBase = Join-Path $root $SenseModelDir
if (!(Test-VerifiedFiles $modelBase $SenseFiles)) {
    Expand-VoiceAsset model asr-models $SenseModelDir 7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e
}
Assert-VerifiedFiles $modelBase $SenseFiles 'SenseVoice INT8'

$manifest = [ordered]@{
    schema = 'autoime-voice-models/1'
    min_hardware = 'Windows x64, AVX2-capable CPU (onnxruntime CPU provider), >=4 GB RAM for enhanced offline, >=2 GB RAM for standard/streaming; 16 kHz mono mic for live dictation'
    sdk = [ordered]@{ name = $SdkDir; version = '1.12.29'; license = 'Apache-2.0'; source = 'https://github.com/k2-fsa/sherpa-onnx/tree/v1.12.29' }
    models = @(
        [ordered]@{
            id = 'sensevoice-int8'; dir = $SenseModelDir; role = 'standard_offline'
            archive_sha256 = '7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e'
            license = 'MIT (upstream FunASR/SenseVoice); model bundle LICENSE points to FunASR license page'
            upstream = 'https://github.com/FunAudioLLM/SenseVoice'
            files = @($SenseFiles.Keys | Sort-Object | ForEach-Object { $p = Join-Path $modelBase $_; [ordered]@{ path = $_; bytes = (Get-Item -LiteralPath $p).Length; sha256 = $SenseFiles[$_] } })
        }
    )
}

if ($Enhanced) {
    $faBase = Join-Path $root $FunAsrDir
    if (!(Test-VerifiedFiles $faBase $FunAsrFiles)) {
        Expand-VoiceAsset funasr-nano asr-models $FunAsrDir eb43d7ccc2e86b243f6a03b7df361033dda66db9523d1a92bf6aca2b50c9476b
    }
    Assert-VerifiedFiles $faBase $FunAsrFiles 'FunASR Nano INT8'

    $paBase = Join-Path $root $ParaDir
    if (!(Test-VerifiedFiles $paBase $ParaFiles)) {
        Expand-VoiceAsset paraformer-online asr-models $ParaDir 5462a1fce42693deae572af1e8c4687124b12aa85fe61ff4d3168bb5280e205f
    }
    Assert-VerifiedFiles $paBase $ParaFiles 'Streaming Paraformer INT8'

    $manifest.models += @(
        [ordered]@{
            id = 'funasr-nano-int8-2025-12-30'; dir = $FunAsrDir; role = 'enhanced_offline_hotwords'
            archive_sha256 = 'eb43d7ccc2e86b243f6a03b7df361033dda66db9523d1a92bf6aca2b50c9476b'
            license = 'Apache-2.0 (FunAudioLLM/Fun-ASR model); MIT (ONNX export tooling)'
            upstream = 'https://github.com/FunAudioLLM/Fun-ASR'
            files = @($FunAsrFiles.Keys | Sort-Object | ForEach-Object { $p = Join-Path $faBase $_; [ordered]@{ path = $_; bytes = (Get-Item -LiteralPath $p).Length; sha256 = $FunAsrFiles[$_] } })
        },
        [ordered]@{
            id = 'streaming-paraformer-bilingual-int8'; dir = $ParaDir; role = 'streaming_preview'
            archive_sha256 = '5462a1fce42693deae572af1e8c4687124b12aa85fe61ff4d3168bb5280e205f'
            license = 'Apache-2.0 (ModelScope paraformer_asr_nat-zh-cn-16k-common-vocab8404-online)'
            upstream = 'https://www.modelscope.cn/models/damo/speech_paraformer_asr_nat-zh-cn-16k-common-vocab8404-online'
            files = @($ParaFiles.Keys | Sort-Object | ForEach-Object { $p = Join-Path $paBase $_; [ordered]@{ path = $_; bytes = (Get-Item -LiteralPath $p).Length; sha256 = $ParaFiles[$_] } })
        }
    )

    if ($VoiceStage -ne '') {
        $stage = (New-Item -ItemType Directory -Force -Path $VoiceStage).FullName
        $faOut = Join-Path $stage 'funasr-nano'
        $tokOut = Join-Path $faOut 'Qwen3-0.6B'
        $paOut = Join-Path $stage 'paraformer'
        New-Item -ItemType Directory -Force -Path $tokOut, $paOut | Out-Null
        foreach ($f in @('encoder_adaptor.int8.onnx', 'llm.int8.onnx', 'embedding.int8.onnx')) {
            Copy-Item -LiteralPath (Join-Path $faBase $f) -Destination (Join-Path $faOut $f) -Force
        }
        foreach ($f in @('vocab.json', 'merges.txt', 'tokenizer.json')) {
            Copy-Item -LiteralPath (Join-Path $faBase "Qwen3-0.6B\$f") -Destination (Join-Path $tokOut $f) -Force
        }
        foreach ($f in @('encoder.int8.onnx', 'decoder.int8.onnx', 'tokens.txt')) {
            Copy-Item -LiteralPath (Join-Path $paBase $f) -Destination (Join-Path $paOut $f) -Force
        }
    }
}

[IO.File]::WriteAllText((Join-Path $root 'voice-model-manifest.json'), ($manifest | ConvertTo-Json -Depth 8), (New-Object System.Text.UTF8Encoding($false)))
Write-Host "Ready: -DAUTOIME_VOICE_ROOT=$root (Enhanced=$($Enhanced.IsPresent))"
