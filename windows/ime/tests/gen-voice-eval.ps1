# PLAN-027 T-01 explicit preparation stage: deterministic licensed SAPI speech
# and synthetic silence/noise. Never invoked from inside a daily test body.
param(
  [Parameter(Mandatory)][string]$WavDir,
  [string]$ManifestPath = ''
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Speech
$root = (New-Item -ItemType Directory -Force -Path $WavDir).FullName
$tmpDir = Join-Path $root '_segments'
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$zh = 'Microsoft Huihui Desktop'
$en = 'Microsoft David Desktop'
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)

function Get-WavPcm([string]$path) {
  $b = [IO.File]::ReadAllBytes($path)
  if ($b.Length -lt 44 -or [Text.Encoding]::ASCII.GetString($b, 0, 4) -ne 'RIFF') { throw "Bad wav $path" }
  $pos = 12
  while ($pos + 8 -le $b.Length) {
    $id = [Text.Encoding]::ASCII.GetString($b, $pos, 4)
    $sz = [BitConverter]::ToUInt32($b, $pos + 4)
    if ($id -eq 'data') {
      $out = New-Object byte[] $sz
      [Array]::Copy($b, $pos + 8, $out, 0, [int]$sz)
      return ,$out
    }
    $pos += 8 + [int]$sz + ([int]$sz % 2)
  }
  throw "No data chunk in $path"
}

function Write-Wav16([string]$path, [byte[]]$pcm) {
  $sr = 16000
  $hdr = New-Object byte[] 44
  $ms = New-Object IO.MemoryStream
  $bw = New-Object IO.BinaryWriter($ms)
  $bw.Write([Text.Encoding]::ASCII.GetBytes('RIFF'))
  $bw.Write([uint32](36 + $pcm.Length))
  $bw.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt '))
  $bw.Write([uint32]16)
  $bw.Write([uint16]1)
  $bw.Write([uint16]1)
  $bw.Write([uint32]$sr)
  $bw.Write([uint32]($sr * 2))
  $bw.Write([uint16]2)
  $bw.Write([uint16]16)
  $bw.Write([Text.Encoding]::ASCII.GetBytes('data'))
  $bw.Write([uint32]$pcm.Length)
  $hdr = $ms.ToArray()
  [IO.File]::WriteAllBytes($path, $hdr + $pcm)
}

$cases = @(
  @{ id='term_autoinput_1'; cat='term'; terms=@('AutoInput'); ref='我们用 AutoInput 输入这段中文'; segs=@(@{v='zh';t='我们用 '}, @{v='en';t='AutoInput'}, @{v='zh';t=' 输入这段中文'}) },
  @{ id='term_llvm_1'; cat='term'; terms=@('LLVM'); ref='编译器使用 LLVM 后端生成机器码'; segs=@(@{v='zh';t='编译器使用 '}, @{v='en';t='LLVM'}, @{v='zh';t=' 后端生成机器码'}) },
  @{ id='term_cargo_1'; cat='term'; terms=@('Cargo'); ref='项目通过 Cargo 构建依赖包'; segs=@(@{v='zh';t='项目通过 '}, @{v='en';t='Cargo'}, @{v='zh';t=' 构建依赖包'}) },
  @{ id='term_autolang_1'; cat='term'; terms=@('AutoLang'); ref='脚本语言 AutoLang 负责自动化测试'; segs=@(@{v='zh';t='脚本语言 '}, @{v='en';t='AutoLang'}, @{v='zh';t=' 负责自动化测试'}) },
  @{ id='term_mixed_1'; cat='term'; terms=@('AutoInput','LLVM','Cargo'); ref='AutoInput 底层由 LLVM 优化并通过 Cargo 打包'; segs=@(@{v='en';t='AutoInput'}, @{v='zh';t=' 底层由 '}, @{v='en';t='LLVM'}, @{v='zh';t=' 优化并通过 '}, @{v='en';t='Cargo'}, @{v='zh';t=' 打包'}) },
  @{ id='term_cargo_2'; cat='term'; terms=@('Cargo'); ref='这个模块需要 Cargo 重新编译'; segs=@(@{v='zh';t='这个模块需要 '}, @{v='en';t='Cargo'}, @{v='zh';t=' 重新编译'}) },
  @{ id='digits_1'; cat='digits'; terms=@(); ref='编号是一二三四五六七八九零'; segs=@(@{v='zh';t='编号是一二三四五六七八九零'}) },
  @{ id='digits_2'; cat='digits'; terms=@(); ref='版本号一点二点三共发布五次'; segs=@(@{v='zh';t='版本号一点二点三共发布五次'}) },
  @{ id='hom_1'; cat='homophone'; terms=@(); ref='输入法的公式计算功能很有用'; segs=@(@{v='zh';t='输入法的公式计算功能很有用'}) },
  @{ id='hom_2'; cat='homophone'; terms=@(); ref='编译原理课程讲解词法分析与语法树'; segs=@(@{v='zh';t='编译原理课程讲解词法分析与语法树'}) },
  @{ id='hom_3'; cat='homophone'; terms=@(); ref='这个模块通过缓存提高运行速度'; segs=@(@{v='zh';t='这个模块通过缓存提高运行速度'}) },
  @{ id='gen_1'; cat='general'; terms=@(); ref='明天上午九点在会议室讨论项目进度'; segs=@(@{v='zh';t='明天上午九点在会议室讨论项目进度'}) },
  @{ id='gen_2'; cat='general'; terms=@(); ref='请把文件保存到桌面并备份重要数据'; segs=@(@{v='zh';t='请把文件保存到桌面并备份重要数据'}) }
)

$items = @()
$gap = New-Object byte[] (2 * [int](0.08 * 16000))
foreach ($c in $cases) {
  $pcm = New-Object System.Collections.Generic.List[byte]
  $first = $true
  foreach ($sg in $c.segs) {
    $v = if ($sg.v -eq 'zh') { $zh } else { $en }
    $sf = Join-Path $tmpDir ($c.id + '_' + $sg.v + '.wav')
    $synth = New-Object System.Speech.Synthesis.SpeechSynthesizer
    $synth.SelectVoice($v)
    $synth.Rate = 0
    $synth.Volume = 100
    $synth.SetOutputToWaveFile($sf, $fmt)
    $synth.Speak([string]$sg.t)
    $synth.Dispose()
    if (-not $first) { $pcm.AddRange($gap) }
    $first = $false
    $pcm.AddRange((Get-WavPcm $sf))
  }
  $bytes = $pcm.ToArray()
  $outFile = Join-Path $root ($c.id + '.wav')
  Write-Wav16 $outFile $bytes
  $items += [ordered]@{ id=$c.id; category=$c.cat; ref=$c.ref; terms=$c.terms; file=($c.id + '.wav'); sha256=(Get-FileHash $outFile -Algorithm SHA256).Hash.ToLowerInvariant(); bytes=$bytes.Length + 44; source='SAPI' }
}

function Next-Gauss([System.Random]$r) {
  $u1 = 1.0 - $r.NextDouble()
  $u2 = $r.NextDouble()
  return [Math]::Sqrt(-2.0 * [Math]::Log($u1)) * [Math]::Cos(2.0 * [Math]::PI * $u2)
}

$sr = 16000
$silPcm = New-Object byte[] (2 * $sr * 3 / 2)
$p = Join-Path $root 'silence_1.wav'
Write-Wav16 $p $silPcm
$items += [ordered]@{ id='silence_1'; category='silence'; ref=''; terms=@(); file='silence_1.wav'; sha256=(Get-FileHash $p -Algorithm SHA256).Hash.ToLowerInvariant(); bytes=$silPcm.Length + 44; source='synthetic' }

$rng = [System.Random]::new(20261224)
$noiseBytes = New-Object byte[] (2 * $sr * 3 / 2)
for ($i = 0; $i -lt $noiseBytes.Length / 2; ++$i) {
  $s = [int][Math]::Round(500.0 * (Next-Gauss $rng))
  $s = [Math]::Max(-32768, [Math]::Min(32767, $s))
  [BitConverter]::GetBytes([int16]$s).CopyTo($noiseBytes, $i * 2)
}
$p = Join-Path $root 'noise_only_1.wav'
Write-Wav16 $p $noiseBytes
$items += [ordered]@{ id='noise_only_1'; category='noise'; ref=''; terms=@(); file='noise_only_1.wav'; sha256=(Get-FileHash $p -Algorithm SHA256).Hash.ToLowerInvariant(); bytes=$noiseBytes.Length + 44; source='synthetic' }

$basePcm = Get-WavPcm (Join-Path $root 'term_cargo_1.wav')
$sumSq = 0.0
$n = $basePcm.Length / 2
for ($i = 0; $i -lt $n; ++$i) { $x = [BitConverter]::ToInt16($basePcm, $i * 2); $sumSq += $x * $x }
$rms = [Math]::Sqrt($sumSq / $n)
$sigma = $rms / [Math]::Pow(10.0, 12.0 / 20.0)
$mixBytes = New-Object byte[] $basePcm.Length
for ($i = 0; $i -lt $n; ++$i) {
  $v = [BitConverter]::ToInt16($basePcm, $i * 2) + $sigma * (Next-Gauss $rng)
  $s = [int][Math]::Round($v)
  $s = [Math]::Max(-32768, [Math]::Min(32767, $s))
  [BitConverter]::GetBytes([int16]$s).CopyTo($mixBytes, $i * 2)
}
$p = Join-Path $root 'term_cargo_noisy.wav'
Write-Wav16 $p $mixBytes
$items += [ordered]@{ id='term_cargo_noisy'; category='term_noise'; ref='项目通过 Cargo 构建依赖包'; terms=@('Cargo'); file='term_cargo_noisy.wav'; sha256=(Get-FileHash $p -Algorithm SHA256).Hash.ToLowerInvariant(); bytes=$mixBytes.Length + 44; source='synthetic+noise' }

Remove-Item -LiteralPath $tmpDir -Recurse -Force

if ($ManifestPath -ne '') {
  $m = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
  $byId = @{}
  foreach ($it in $items) { $byId[$it.id] = $it }
  $fail = 0
  foreach ($it in $m.items) {
    if ($it.source -eq 'upstream') { continue }
    $got = $byId[$it.id]
    if ($null -eq $got -or $got.sha256 -ne $it.sha256) {
      Write-Host ("MISMATCH " + $it.id + " expected=" + $it.sha256 + " got=" + $(if ($got) { $got.sha256 } else { 'missing' }))
      $fail++
    }
  }
  if ($fail -gt 0) { throw "$fail sample hashes differ from frozen manifest" }
  Write-Host ("Verified all non-upstream sample hashes against " + $ManifestPath)
}
$items | ConvertTo-Json -Depth 5 | ForEach-Object { [IO.File]::WriteAllText((Join-Path $root 'generated-sapi-noise.json'), $_, (New-Object System.Text.UTF8Encoding($false))) }
Write-Host ("Prepared " + $items.Count + " synthetic/SAPI samples in " + $root)
