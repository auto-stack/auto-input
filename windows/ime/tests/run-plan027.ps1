#Requires -Version 7.0
# PLAN-027 staged dual-host and real worker orchestrator.
# Invoke phases with direct shell file redirection (e.g. `> log.txt 2>&1` from a
# shell or pwsh -File log) rather than PowerShell `*>` stream capture, because
# long-lived background owner/aaid/provider children can hold captured pipes open.
# Never compiles C/C++ in test phases: `Prepare` stages prebuilt Debug binaries
# from -BuildDir (autoime_ime.dll, autoime_engine.exe, autoime_deploy.exe and
# voice\autoime_voice.exe), verifies model file hashes via prepare.ps1, deploys an
# isolated profile, starts controlled providers + real aaid, and prebuilds the
# static HostAccept C# helper DLL once. Host phases enforce NATIVE_CASE and
# NATIVE_TOTAL <=10s. Program Files is never modified; HKCU COM override is
# temporary and removed in finally.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Prepare', 'WinForms', 'Notepad', 'WorkerChecks', 'Cleanup')][string]$Phase,
  [string]$Root = 'D:\autostack\plan-artifacts\plan-027\auto-input\host-state',
  [string]$BuildDir = 'D:\autostack\plan-artifacts\plan-027\auto-input\build-debug',
  [string]$AssetsRoot = 'D:\autostack\plan-artifacts\plan-027\auto-input\assets',
  [string]$AaidExe = 'D:\autostack\auto-ai\target\debug\aaid.exe',
  [string]$RimeDir = '',
  [string]$PythonExe = 'python'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $RimeDir) { $RimeDir = Join-Path $repo 'windows\installer\stage\rime' }
$Root = [IO.Path]::GetFullPath($Root)
if ($Root.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Root must be outside the repository checkout'
}
$statePath = Join-Path $Root 'state.json'
$clsidKey = 'HKCU:\Software\Classes\CLSID\{02E1E367-4389-429E-B13C-483EB5555D37}'
$pfDll = Join-Path $env:ProgramFiles 'AutoIME\autoime_ime.dll'

function Get-FreePort {
  $l = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
  $l.Start()
  try { return $l.LocalEndpoint.Port } finally { $l.Stop() }
}
function Wait-HttpOk([string]$url, [int]$timeoutMs) {
  $deadline = [Environment]::TickCount64 + $timeoutMs
  while ([Environment]::TickCount64 -lt $deadline) {
    try {
      $r = Invoke-WebRequest -Uri $url -TimeoutSec 1 -UseBasicParsing
      if ($r.StatusCode -eq 200) { return $true }
    } catch { }
    Start-Sleep -Milliseconds 40
  }
  return $false
}
function Set-EnvForProfile([string]$profileDir, [string]$stageDir, [string]$daemonUrl) {
  $env:AUTOIME_RIME_USER_DATA_DIR = $profileDir
  $env:AUTOIME_RESOURCES_DIR = Join-Path $stageDir 'resources'
  $env:AUTOIME_SETTINGS_FILE = Join-Path $profileDir 'settings.ini'
  $env:AUTOIME_ENGINE_EXE = Join-Path $stageDir 'autoime_engine.exe'
  $env:AUTOIME_RIME_DLL = Join-Path $stageDir 'rime.dll'
  $env:AUTOIME_RIME_SHARED_DATA_DIR = Join-Path $stageDir 'data'
  $env:AAID_URL = $daemonUrl
  $env:AUTOIME_AAID_CONFIG = Join-Path $Root 'ai-daemon.at'
}

function Invoke-OwnedRootCleanup {
  param([string]$CleanupRoot, [string]$CleanupProfile)
  $procNames = @('autoime_engine.exe', 'autoime_voice.exe', 'python.exe', 'aaid.exe')
  $targets = @(Get-CimInstance Win32_Process | Where-Object {
    ($procNames -contains $_.Name) -and $_.CommandLine -and
    ($_.CommandLine.Contains($CleanupRoot) -or
     ($CleanupProfile -and $_.CommandLine.Contains('--user-data-dir') -and $_.CommandLine.Contains($CleanupProfile)))
  })
  foreach ($t in $targets) {
    if ($t.ProcessId -ne $PID) { Stop-Process -Id $t.ProcessId -Force -ErrorAction SilentlyContinue }
  }
  if (Test-Path -LiteralPath $clsidKey) {
    $v = (Get-ItemProperty -LiteralPath (Join-Path $clsidKey 'InprocServer32') -ErrorAction SilentlyContinue).'(default)'
    if ($v -and $CleanupRoot -and [string]$v -eq (Join-Path $CleanupRoot 'stage\autoime_ime.dll')) {
      Remove-Item -LiteralPath $clsidKey -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
}

if ($Phase -eq 'Prepare') {
  $profileDir = ''
  try {
    $prepWatch = [Diagnostics.Stopwatch]::StartNew()
    if (Test-Path -LiteralPath $clsidKey) { throw "Pre-existing HKCU CLSID key found: $clsidKey" }
    foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
      if (-not (Test-Path -LiteralPath (Join-Path $BuildDir $f))) {
        throw "Prebuilt Debug binary missing (build explicitly first): $BuildDir\$f"
      }
    }
    foreach ($f in @('autoime_voice.exe', 'model.int8.onnx', 'tokens.txt', 'sherpa-onnx-c-api.dll', 'onnxruntime.dll')) {
      if (-not (Test-Path -LiteralPath (Join-Path $BuildDir "voice\$f"))) {
        throw "Prebuilt voice artifact missing in $BuildDir\voice: $f"
      }
    }
    if (-not (Test-Path -LiteralPath $AaidExe)) { throw "aaid.exe missing: $AaidExe" }
    if (Test-Path -LiteralPath $statePath) {
      try {
        $oldSt = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
        Invoke-OwnedRootCleanup -CleanupRoot $Root -CleanupProfile ([string]$oldSt.profile)
      } catch { }
    }
    if (Test-Path -LiteralPath $Root) { Remove-Item -LiteralPath $Root -Recurse -Force }
    New-Item -ItemType Directory -Force $Root | Out-Null

    $stage = Join-Path $Root 'stage'
    $stageVoice = Join-Path $stage 'voice'
    New-Item -ItemType Directory -Force $stageVoice | Out-Null
    foreach ($f in @('autoime_ime.dll', 'autoime_engine.exe', 'autoime_deploy.exe')) {
      Copy-Item -LiteralPath (Join-Path $BuildDir $f) -Destination (Join-Path $stage $f)
    }
    Copy-Item -LiteralPath (Join-Path $RimeDir 'rime.dll') -Destination (Join-Path $stage 'rime.dll')
    Copy-Item -LiteralPath (Join-Path $RimeDir 'data') -Destination (Join-Path $stage 'data') -Recurse
    Copy-Item -LiteralPath (Join-Path $repo 'shared\resources') -Destination (Join-Path $stage 'resources') -Recurse

    # Verify all standard + enhanced model hashes and stage optional subdirs.
    & pwsh.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $repo 'windows\voice\prepare.ps1') `
      -Directory $AssetsRoot -Enhanced -VoiceStage $stageVoice
    if ($LASTEXITCODE -ne 0) { throw "prepare.ps1 -Enhanced verification failed: $LASTEXITCODE" }
    foreach ($f in @('autoime_voice.exe', 'model.int8.onnx', 'tokens.txt', 'LICENSE',
                     'sherpa-onnx-c-api.dll', 'onnxruntime.dll', 'onnxruntime_providers_shared.dll')) {
      $src = Join-Path $BuildDir "voice\$f"
      if (-not (Test-Path -LiteralPath $src)) {
        $src = Join-Path $AssetsRoot "sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17\$f"
      }
      if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination (Join-Path $stageVoice $f) -Force }
    }
    foreach ($dll in @('sherpa-onnx-c-api.dll', 'onnxruntime.dll', 'onnxruntime_providers_shared.dll')) {
      if (-not (Test-Path -LiteralPath (Join-Path $stageVoice $dll))) {
        Copy-Item -LiteralPath (Join-Path $AssetsRoot "sherpa-onnx-v1.12.29-win-x64-shared-MD-Release-no-tts\lib\$dll") -Destination (Join-Path $stageVoice $dll) -Force
      }
    }
    Copy-Item -LiteralPath (Join-Path $AssetsRoot 'voice-model-manifest.json') -Destination (Join-Path $stageVoice 'voice-model-manifest.json') -Force

    # Old standard-only voice package layout (no funasr-nano, no paraformer dirs).
    $oldVoice = Join-Path $Root 'old-voice'
    Copy-Item -LiteralPath $stageVoice -Destination $oldVoice -Recurse -Force
    Remove-Item -LiteralPath (Join-Path $oldVoice 'funasr-nano'), (Join-Path $oldVoice 'paraformer') -Recurse -Force

    $localPort = Get-FreePort
    $remotePort = Get-FreePort
    $aaidPort = Get-FreePort
    $readyL = Join-Path $Root 'ready-local.json'
    $readyR = Join-Path $Root 'ready-remote.json'
    $pyScript = Join-Path $PSScriptRoot 'ai_controlled_provider.py'
    $pyL = Start-Process -FilePath $PythonExe -ArgumentList @($pyScript, '--port', "$localPort", '--ready-file', $readyL) -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $Root 'py-local.out') -RedirectStandardError (Join-Path $Root 'py-local.err')
    $pyR = Start-Process -FilePath $PythonExe -ArgumentList @($pyScript, '--port', "$remotePort", '--ready-file', $readyR) -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $Root 'py-remote.out') -RedirectStandardError (Join-Path $Root 'py-remote.err')
    if (-not (Wait-HttpOk "http://127.0.0.1:$localPort/__stats" 5000) -or
        -not (Wait-HttpOk "http://127.0.0.1:$remotePort/__stats" 5000)) {
      throw 'Controlled Python providers failed to become ready'
    }
    $listen = "127.0.0.1:$aaidPort"
    $daemonUrl = "http://$listen"
    $at = @"
daemon {
    listen_addr : "$listen"
    default_provider : "rem"
    default_model : "m-remote"
    tier_routing {
        min : [{ model : "m-remote", provider : "rem" }]
    }
    loc {
        kind : "openai"
        base_url : "http://127.0.0.1:$localPort/v1"
        auth_required : false
        models : [{ id : "m-local", tier : "min" }]
    }
    rem {
        kind : "openai"
        base_url : "http://127.0.0.1:$remotePort/v1"
        api_key : "controlled-remote-key"
        models : [{ id : "m-remote", tier : "min" }]
    }
}
"@
    $cfgPath = Join-Path $Root 'ai-daemon.at'
    [IO.File]::WriteAllText($cfgPath, $at, [Text.UTF8Encoding]::new($false))
    $aaidProc = Start-Process -FilePath $AaidExe -ArgumentList @('--config', $cfgPath, '--listen', $listen) -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $Root 'aaid.log') -RedirectStandardError (Join-Path $Root 'aaid.err.log')
    if (-not (Wait-HttpOk "$daemonUrl/v1/status" 5000)) { throw 'Real aaid failed to become ready during Prepare' }

    $profileDir = Join-Path $env:TEMP ('autoime-host-user-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Force $profileDir | Out-Null
    $ini = Join-Path $profileDir 'settings.ini'
    $iniText = @"
version=1
traditional=0
full_width=0
ascii_punct=0
programmer_mode=1
generation=0
english_candidates=0
ai_remote_enabled=0
ai_local_provider=loc
ai_local_model=m-local
ai_remote_provider=rem
ai_remote_model=m-remote
ai_daemon_url=$daemonUrl
voice_stream_preview=1
voice_preheat=1
voice_enhanced_offline=0
voice_hotwords_enabled=0
voice_hotword_terms=AutoInput,AutoLang,LLVM,Cargo
"@
    [IO.File]::WriteAllText($ini, $iniText, [Text.UTF8Encoding]::new($false))
    Set-EnvForProfile $profileDir $stage $daemonUrl
    & (Join-Path $stage 'autoime_deploy.exe') *> (Join-Path $Root 'deploy.log')
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath (Join-Path $profileDir 'build\autoime_pinyin.schema.yaml'))) {
      throw "Isolated profile deploy failed (code=$LASTEXITCODE)"
    }
    $ownerProc = Start-Process -FilePath (Join-Path $stage 'autoime_engine.exe') `
      -ArgumentList @('--serve', '--user-data-dir', $profileDir, '--resources-dir', (Join-Path $stage 'resources'), '--idle-exit-ms', '600000') `
      -WorkingDirectory $stage -PassThru -WindowStyle Hidden `
      -RedirectStandardOutput (Join-Path $Root 'owner.out.log') -RedirectStandardError (Join-Path $Root 'owner.err.log')
    $ownerReady = $false
    $deadline = [Environment]::TickCount64 + 10000
    while ([Environment]::TickCount64 -lt $deadline -and -not $ownerReady) {
      $out = & (Join-Path $stage 'autoime_engine.exe') --settings-get 2>$null | ConvertFrom-Json -ErrorAction SilentlyContinue
      if ($out -and $out.ok -and $out.via -eq 'owner') { $ownerReady = $true; break }
      Start-Sleep -Milliseconds 100
    }
    if (-not $ownerReady) { throw 'Isolated owner failed to serve prepared profile via owner pipe' }

    $helperDll = Join-Path $Root 'HostAccept.dll'
    $hostScriptPath = Join-Path $PSScriptRoot 'host-acceptance.ps1'
    $rawHostScript = [IO.File]::ReadAllText($hostScriptPath)
    $mHelper = [regex]::Match($rawHostScript, '(?s)Add-Type @"\r?\n(.*?)\r?\n"@')
    if (-not $mHelper.Success) { throw 'Cannot extract HostAccept C# helper' }
    Add-Type -TypeDefinition $mHelper.Groups[1].Value -OutputAssembly $helperDll
    $helperHash = (Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash

    # Host sample + exact standard worker output (explicit prep, outside test bodies).
    $canonPrep = (Resolve-Path (Join-Path $AssetsRoot '..\eval-canonical')).Path
    $hostSample = Join-Path $Root 'host-sample.wav'
    Copy-Item -LiteralPath (Join-Path $canonPrep 'gen_1.wav') -Destination $hostSample -Force
    if (-not (Test-Path -LiteralPath $hostSample)) { throw 'gen_1.wav canonical sample missing' }
    Push-Location $stageVoice
    try { $expectedText = (& (Join-Path $stageVoice 'autoime_voice.exe') --wav $hostSample 2>$null | Out-String).Trim() }
    finally { Pop-Location }
    if (-not $expectedText) { throw 'Baseline worker produced empty text on host sample' }

    # Synthesize >30s WAV by repeating PCM of gen_1.wav (explicit prep only).
    $longWav = Join-Path $Root 'sim-31s.wav'
    & $PythonExe -c @"
import wave, sys
src, dst = sys.argv[1], sys.argv[2]
w = wave.open(src, 'rb')
pcm = w.readframes(w.getnframes()); w.close()
target = 16000 * 315 // 10 * 2
out = (pcm * (target // len(pcm) + 1))[:target]
o = wave.open(dst, 'wb'); o.setnchannels(1); o.setsampwidth(2); o.setframerate(16000); o.writeframes(out); o.close()
"@ $hostSample $longWav
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $longWav)) { throw 'Failed to build 31.5s sample WAV' }

    $pfHash = if (Test-Path -LiteralPath $pfDll) { (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash } else { '' }
    $state = [ordered]@{
      root = $Root
      helper_dll = $helperDll
      helper_sha256 = $helperHash
      stage = $stage
      old_voice = $oldVoice
      stage_voice = $stageVoice
      profile = $profileDir
      daemon_url = $daemonUrl
      local_stats = "http://127.0.0.1:$localPort"
      remote_stats = "http://127.0.0.1:$remotePort"
      py_local_pid = $pyL.Id
      py_remote_pid = $pyR.Id
      aaid_pid = $aaidProc.Id
      owner_pid = $ownerProc.Id
      sample_wav = $hostSample
      long_wav = $longWav
      expected_text = $expectedText
      program_files_dll_sha256 = $pfHash
    }
    $state | ConvertTo-Json | Set-Content -LiteralPath $statePath -Encoding utf8
    $prepWatch.Stop()
    Write-Host ('PREPARE_SUMMARY ' + ([ordered]@{
      ok = $true; total_ms = [math]::Round($prepWatch.Elapsed.TotalMilliseconds, 1)
      expected_text = $expectedText; root = $Root
    } | ConvertTo-Json -Compress))
    exit 0
  } catch {
    Invoke-OwnedRootCleanup -CleanupRoot $Root -CleanupProfile $profileDir
    Write-Host 'PREPARE failed; rolled back owned processes and staged override'
    throw
  }
}

if (-not (Test-Path -LiteralPath $statePath)) {
  if ($Phase -eq 'Cleanup') {
    Write-Host 'CLEANUP already clean (no state.json)'
    exit 0
  }
  throw "state.json missing: $statePath (run Prepare first)"
}
$st = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json

if ($Phase -in @('WinForms', 'Notepad')) {
  $profileParent = Split-Path -Parent $st.profile
  $env:TEMP = $profileParent
  $env:TMP = $profileParent
  Set-EnvForProfile $st.profile $st.stage $st.daemon_url
  foreach ($pidToCheck in @($st.py_local_pid, $st.py_remote_pid, $st.aaid_pid, $st.owner_pid)) {
    if (-not (Get-Process -Id $pidToCheck -ErrorAction SilentlyContinue)) {
      throw "Prepared background process pid=$pidToCheck is no longer running (run Prepare again)"
    }
  }
  if (Test-Path -LiteralPath $clsidKey) { throw 'HKCU CLSID key already exists before host phase' }
  $helperDll = [string]$st.helper_dll
  if ((Get-FileHash -LiteralPath $helperDll -Algorithm SHA256).Hash -ne $st.helper_sha256) {
    throw 'Prebuilt HostAccept.dll hash mismatch'
  }
  $hostScript = Join-Path $PSScriptRoot 'host-acceptance.ps1'
  $hostArgs = @(
    '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $hostScript,
    '-NativeHost', $Phase, '-NativeProfile', $st.profile,
    '-BuildDll', (Join-Path $BuildDir 'autoime_ime.dll'),
    '-StagedInstallDir', $st.stage,
    '-LocalProviderStats', $st.local_stats,
    '-RemoteProviderStats', $st.remote_stats,
    '-PrebuiltHostHelperDll', $helperDll,
    '-VoiceCleanup',
    '-VoiceSampleWav', $st.sample_wav,
    '-VoiceExpectedText', $st.expected_text,
    '-VoiceTidiedText', '明天上午九点在会议室准时讨论进度'
  )
  $logFile = Join-Path $Root ("host-" + $Phase + '.log')
  $sw = [Diagnostics.Stopwatch]::StartNew()
  & pwsh.exe @hostArgs *> $logFile
  $code = $LASTEXITCODE
  $sw.Stop()
  Get-Content $logFile -ErrorAction SilentlyContinue
  Write-Host ("HOST_PHASE {0} exit={1} wall_ms={2:F1}" -f $Phase, $code, $sw.Elapsed.TotalMilliseconds)
  exit $code
}

if ($Phase -eq 'WorkerChecks') {
  $driver = Join-Path $PSScriptRoot 'voice_capture_driver.py'
  $voiceExe = Join-Path $st.stage_voice 'autoime_voice.exe'
  $canon = (Resolve-Path (Join-Path $Root '..\eval-canonical')).Path
  $results = @()
  $failCount = 0
  $runCase = {
    param([string]$name, [scriptblock]$fn, [double]$limitMs = 10000)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $ok = $false
    $detail = $null
    $err = ''
    try { $r = & $fn; $detail = $r; $ok = [bool]$r.pass } catch { $err = $_.Exception.Message }
    $sw.Stop()
    $wall = $sw.Elapsed.TotalMilliseconds
    $gate = ($wall -le $limitMs)
    if (-not $ok -or -not $gate) { $script:caseFails++ } else { $script:casePass++ }
    $line = [ordered]@{ case = $name; pass = $ok; within_10s = $gate; wall_ms = [math]::Round($wall, 1); detail = $detail; error = $err }
    $script:cases += $line
    Write-Host ('WORKER_CASE ' + ($line | ConvertTo-Json -Compress -Depth 5))
  }
  $script:cases = @()
  $script:caseFails = 0
  $script:casePass = 0

  & $runCase 'stream_preheat_full_pipeline' {
    $j = & python $driver --cwd $st.stage_voice --sim-wav $st.sample_wav --stream --preheat | ConvertFrom-Json
    @{ pass = ($j.exit_code -eq 0 -and $j.sim_active -eq 1 -and $j.recording_seen -and -not $j.device_held_end -and -not $j.recording_end -and $j.max_partial_seq -gt 0 -and $j.final_text -eq $st.expected_text); exit_code = $j.exit_code; max_partial_seq = $j.max_partial_seq; partial_sample = $j.partial_sample; final_text = $j.final_text; stderr = $j.stderr_metrics }
  }
  & $runCase 'funasr_hotwords_live_worker' {
    $faWav = Join-Path $canon 'term_autolang_1.wav'
    $j = & python $driver --cwd $st.stage_voice --sim-wav $faWav --model-kind 1 --hotwords 'AutoInput,AutoLang,LLVM,Cargo' --stream --preheat | ConvertFrom-Json
    $hit = ($j.final_text -match 'AutoLang')
    @{ pass = ($j.exit_code -eq 0 -and $j.sim_active -eq 1 -and $hit -and -not $j.device_held_end -and $j.hotwords_wiped_in_channel -eq $true); exit_code = $j.exit_code; final_text = $j.final_text; preheat_ms = $j.worker_preheat_ms; decode_ms = $j.worker_decode_ms; hotwords_wiped = $j.hotwords_wiped_in_channel }
  }
  & $runCase 'old_package_enhanced_fallback' {
    # Standard reference decode in old-voice (cwd must be its own dir for relative model).
    $faWav = Join-Path $canon 'term_autolang_1.wav'
    Push-Location $st.old_voice
    try { $ref = (& (Join-Path $st.old_voice 'autoime_voice.exe') --wav $faWav | Out-String).Trim() }
    finally { Pop-Location }
    $j = & python $driver --cwd $st.old_voice --sim-wav $faWav --model-kind 1 --hotwords 'AutoInput,AutoLang,LLVM,Cargo' --stream --preheat | ConvertFrom-Json
    @{ pass = ($j.exit_code -eq 0 -and $ref.Length -gt 0 -and $j.final_text -eq $ref -and -not $j.device_held_end); ref = $ref; final_text = $j.final_text; exit_code = $j.exit_code }
  }
  & $runCase 'corrupt_enhanced_model_fallback' {
    $cdir = Join-Path $Root 'corrupt-enhanced-voice'
    if (Test-Path -LiteralPath $cdir) { Remove-Item -LiteralPath $cdir -Recurse -Force }
    Copy-Item -LiteralPath $st.old_voice -Destination $cdir -Recurse -Force
    $fad = Join-Path $cdir 'funasr-nano'
    New-Item -ItemType Directory -Force (Join-Path $fad 'Qwen3-0.6B') | Out-Null
    foreach ($f in @('encoder_adaptor.int8.onnx', 'llm.int8.onnx', 'embedding.int8.onnx')) { Set-Content -LiteralPath (Join-Path $fad $f) -Value 'corrupt-not-onnx' -Encoding ascii }
    foreach ($f in @('vocab.json', 'merges.txt', 'tokenizer.json')) { Set-Content -LiteralPath (Join-Path $fad "Qwen3-0.6B\$f") -Value 'bad' -Encoding ascii }
    $faWav = Join-Path $canon 'term_autolang_1.wav'
    $j = & python $driver --cwd $cdir --sim-wav $faWav --model-kind 1 --hotwords 'AutoInput' --preheat --timeout-s 30 | ConvertFrom-Json
    @{ pass = ($j.exit_code -eq 0 -and $j.final_text.Length -gt 0 -and -not $j.device_held_end); exit_code = $j.exit_code; final_text = $j.final_text }
  }
  & $runCase 'corrupt_standard_model_no_text' {
    $cdir = Join-Path $Root 'corrupt-standard-voice'
    if (Test-Path -LiteralPath $cdir) { Remove-Item -LiteralPath $cdir -Recurse -Force }
    Copy-Item -LiteralPath $st.old_voice -Destination $cdir -Recurse -Force
    Set-Content -LiteralPath (Join-Path $cdir 'model.int8.onnx') -Value 'broken-model' -Encoding ascii
    $faWav = Join-Path $canon 'gen_1.wav'
    Push-Location $cdir
    try { $out = (& (Join-Path $cdir 'autoime_voice.exe') --wav $faWav 2>$null | Out-String).Trim(); $rc = $LASTEXITCODE }
    finally { Pop-Location }
    @{ pass = ($rc -ne 0 -and $out.Length -eq 0); rc = $rc; out_len = $out.Length }
  }
  & $runCase 'sim_30s_limit_and_release' {
    $j = & python $driver --cwd $st.stage_voice --sim-wav $st.long_wav --step-ms 1 --preheat --timeout-s 30 | ConvertFrom-Json
    @{ pass = ($j.exit_code -eq 0 -and $j.samples -eq 480000 -and -not $j.device_held_end -and -not $j.recording_end -and $j.final_text.Length -gt 0); samples = $j.samples; exit_code = $j.exit_code; decode_ms = $j.worker_decode_ms }
  }
  & $runCase 'preheat_cancel_release_500ms' {
    $j = & python $driver --cwd $st.stage_voice --sim-wav $st.long_wav --step-ms 25 --preheat --cancel-when-recording --timeout-s 15 | ConvertFrom-Json
    @{ pass = ($j.cancel_at_ms -ne $null -and $j.released_ms -ne $null -and $j.released_ms -le 500 -and $j.exit_code -ne 0 -and -not $j.final_text -and -not $j.device_held_end); cancel_to_release_ms = $j.released_ms; exit_ms = $j.exit_ms; exit_code = $j.exit_code }
  }
  & $runCase 'sim_overlong_path_never_opens_mic' {
    $longP = ('D:\autostack\plan-artifacts\plan-027\auto-input\nonexistent-' + ('x' * 300) + '.wav')
    $j = & python $driver --cwd $st.stage_voice --sim-wav $longP --preheat --timeout-s 8 | ConvertFrom-Json
    @{ pass = ($j.exit_code -eq 4 -and $j.sim_active -eq 1 -and -not $j.recording_seen -and $j.device_held_end -eq 0 -and $j.final_text.Length -eq 0); exit_code = $j.exit_code; sim_active = $j.sim_active; exit_ms = $j.exit_ms }
  }
  & $runCase 'corrupt_paraformer_skipped_offline_ok' {
    $cdir = Join-Path $Root 'corrupt-para-voice'
    if (Test-Path -LiteralPath $cdir) { Remove-Item -LiteralPath $cdir -Recurse -Force }
    Copy-Item -LiteralPath $st.old_voice -Destination $cdir -Recurse -Force
    $pad = Join-Path $cdir 'paraformer'
    New-Item -ItemType Directory -Force $pad | Out-Null
    foreach ($f in @('encoder.int8.onnx', 'decoder.int8.onnx', 'tokens.txt')) { Set-Content -LiteralPath (Join-Path $pad $f) -Value 'tiny-broken' -Encoding ascii }
    $j = & python $driver --cwd $cdir --sim-wav $st.sample_wav --stream --preheat | ConvertFrom-Json
    @{ pass = ($j.exit_code -eq 0 -and $j.sim_active -eq 1 -and $j.max_partial_seq -eq 0 -and $j.final_text -eq $st.expected_text); exit_code = $j.exit_code; partial_seq = $j.max_partial_seq; final_text = $j.final_text }
  }
  & $runCase 'real_winmm_probe_and_cancel_no_leak' {
    Push-Location $st.stage_voice
    try { $probe = (& $voiceExe --probe-device | ConvertFrom-Json) }
    finally { Pop-Location }
    $j = & python $driver --cwd $st.stage_voice --cancel-when-recording --timeout-s 5 | ConvertFrom-Json
    @{ pass = (-not $j.timed_out -and $probe.opened -eq $true -and $probe.closed -eq $true -and $probe.waveInOpen_rc -eq 0 -and $j.recording_seen -and $j.cancel_at_ms -ne $null -and $j.released_ms -ne $null -and $j.device_held_end -eq 0 -and $j.recording_end -eq 0 -and $j.sim_active -eq 0); probe_rc = $probe.waveInOpen_rc; devices = $probe.devices; capture_exit_code = $j.exit_code; released_ms = $j.released_ms }
  }

  Write-Host ('WORKER_SUMMARY ' + ([ordered]@{ passed = $script:casePass; failed = $script:caseFails; cases = $script:cases } | ConvertTo-Json -Depth 6 -Compress))
  if ($script:caseFails -gt 0) { exit 1 }
  exit 0
}

if ($Phase -eq 'Cleanup') {
  Invoke-OwnedRootCleanup -CleanupRoot $Root -CleanupProfile $st.profile
  if ($st.profile -and (Test-Path -LiteralPath $st.profile)) {
    Remove-Item -LiteralPath $st.profile -Recurse -Force -ErrorAction SilentlyContinue
  }
  $pfNow = if (Test-Path -LiteralPath $pfDll) { (Get-FileHash -LiteralPath $pfDll -Algorithm SHA256).Hash } else { '' }
  $pfSame = ($pfNow -eq $st.program_files_dll_sha256)
  $clsidGone = -not (Test-Path -LiteralPath $clsidKey)
  Write-Host ('CLEANUP_SUMMARY ' + ([ordered]@{ program_files_unchanged = $pfSame; hkcu_clsid_absent = $clsidGone } | ConvertTo-Json -Compress))
  if (-not $pfSame -or -not $clsidGone) { exit 1 }
  exit 0
}
