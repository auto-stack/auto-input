# Windows 离线语音输入

## 键盘与工具栏

中文候选窗或已展开的面板中，按 F1 或点最左侧麦克风开始录音。没有候选窗时裸 F1 留给宿主，按 Ctrl+Shift+F1 开始。如果原设置将这个组合键分配给表情，保留原设置，可在输入设置中把表情改为 Ctrl+Shift+F3。

看到“正在聆听”后说话，录音条显示峰值和时长。再次按 F1、点麦克风或按 Enter 停止并在本机识别，最长 30 秒。预览时用 ↑↓ 或滚轮翻页，按 Enter 确认一次，Esc 或 F1 放弃。按住键不会连续切换。缺少语音包、设备不可用、无声或识别失败时面板给出提示，F1 重试，Esc 退出。

## 编辑与取消

原编辑器保留焦点。密码、PIN、只读、禁用及不能验证的编辑目标不能录音。取消恢复候选和高亮，切换到 F3 表情或 F5 符号会丢弃语音结果。切焦、失效或选区变化时关闭语音面板。没有自动上屏。空闲时确认会替换当前选区或插入光标位置。已有完整拼音候选时，按表情面板相同规则一次提交高亮词和听写文字，仅对候选执行原学习。分词局部页需先完成选字。

## 本机处理

独立进程使用 Windows 默认录音设备采集 16 kHz 单声道 PCM。标准识别器为 CPU 版 sherpa-onnx 1.12.29 和 SenseVoice INT8，基础包默认且可独立运行。只在用户发起后打开设备，最长录音 30 秒。输入法不上传、不写音频文件、不记录听写正文。按次启动有模型加载开销；未接入云端转写或音频外发。

语音包与词库独立。见 [Windows 准备与试用](../../../windows/README.md#离线语音输入)。

## 可选增强离线、热词、流式预览与空闲释放（PLAN-027 SD-01）

- **可选包与回退**：标准包保留 `model.int8.onnx`（SenseVoice INT8）与 `tokens.txt`。增强包可选子目录：`funasr-nano/`（FunASR Nano INT8 `2025-12-30`：`encoder_adaptor.int8.onnx` 238,277,200 B、`llm.int8.onnx` 600,339,316 B、`embedding.int8.onnx` 155,583,106 B、`Qwen3-0.6B` tokenizer 三件；上游 Fun-ASR 权重 Apache-2.0，ONNX 导出脚本 MIT）和 `paraformer/`（streaming Paraformer bilingual INT8：`encoder.int8.onnx` 165,462,184 B、`decoder.int8.onnx` 71,664,561 B、`tokens.txt` 75,756 B；上游模型 Apache-2.0）。每包文件大小与 SHA-256 由 `windows/voice/prepare.ps1` 锁定（`-Enhanced` 开启增强模型准备并逐文件校验，`-VoiceStage` 组装子目录，并输出 `voice-model-manifest.json` 含版本/摘要/许可/最小硬件）。最低硬件：Windows x64、支持 AVX2 的 CPU、标准/流式 ≥2 GB 可用内存、增强离线 ≥4 GB 可用内存。基础安装包不下载增强模型。增强离线或流式子目录缺失、文件大小不符冻结清单（逐文件精确字节数预检，防止截断/小假文件送入 onnxruntime 崩溃）或增强离线解码返回模型错误时回退标准 SenseVoice 整句路径；旧标准语音包在开启增强设置后仍按标准包工作。流式文件异常时跳过流式预览、保留离线定稿。
- **本地热词白名单**：`voice_hotwords_enabled`（默认 `0`）关闭时不下发热词。开启后仅从用户设置 `voice_hotword_terms`（UTF-8，≤512 字节）取本地有限术语，空设置时用本地项目白名单 `AutoInput,AutoLang,LLVM,Cargo`；`SanitizeHotwordList` 拒绝含单双引号/反引号、控制字符或 `<`/`>` 的词项、去重、最多 8 个、每项 ≤64 UTF-8 字节，逗号分隔后经匿名共享内存 `Channel.hotwords` 传给本地 worker 的 `funasr_nano.hotwords`（FunASR `itn=1`、确定性 `temperature=1e-6f`）。不自动读取整库个人词；worker 读取后立即清零共享热词缓冲，面板关闭/释放时再次擦除。热词只在本机 ASR 使用，不随整理请求外发。
- **流式预览与整句定稿分离**：`voice_stream_preview`（默认 `0`，按冻结门槛 p95 1450ms 超 1200ms 目标故保持用户显式开启；能力完整交付）开启且 `paraformer/` 文件齐全时，worker 内后台线程把录音 PCM 分片送入在线 Paraformer，用奇偶 seqlock（写前 `partial_seq` 加一为奇、写后加一变为偶）发布 UTF-8 中间稿到 `Channel.partial_text`（与 `session_id` 绑定）。IME 的 `VoicePanel` 用 seqlock 读一致快照并经 `FragmentGate` 按会话与单调序号过滤：零序号、重复/回退序号、旧会话片段、定稿后片段和关窗后片段一律拒绝。流式预览只写入 `partial_preview()` 供「流式预览仅参考」绘制，绝不进入 `text()` 提交缓冲；`textservice` 仅在 `Preview` 态按 Enter 提交 `text()`（录音中 Enter/F1 只是停止录音进入解码）。停录后 worker 先释放采集与录音设备，再用完整录音离线整句识别，最终以离线定稿写入 `text()` 并清空中间预览（`partial_is_final=1`）。
- **设备占用、预热与释放**：`waveIn` 仅在显式录音期间打开（`device_held=1`），`Recorder` 在离开采集作用域时先 `waveInReset`、unprepare、`waveInClose` 并置 `recording=0`、`device_held=0`，之后才进行任何离线模型加载或定稿解码。`voice_preheat`（默认 `1`）在 worker 后台线程并行加载离线识别器与录音重叠；取消（`cancel=1` 或面板 `Cancel`/`Hide`）立即停止采集并释放设备、跳过定稿解码并终止 worker，不等模型加载完成。面板 `Release` 先给 300ms 优雅退出窗口再回退 `TerminateProcess`（有界等待后关闭句柄与视图），保证旧子进程不会向已解除映射的内存写入或复活新会话。心跳超过 2500ms 未刷新自动释放退出；每次听写 worker 进程结束后全部模型内存由进程退出回收，不保留常驻后台进程。受限空闲模型复用策略由 `IdleModelCachePolicy` 约束：最多缓存 1 个识别器实例、TTL 上限 30 秒且从不持有麦克风。所有音频只驻内存，不落盘、不外发。
- **指标与隐私**：worker 仅在 stderr 输出无正文指标（模型类型、采样数、定稿解码耗时、预热加载耗时、退出状态、结束时 `device_held` 与部分序号），stdout 仍只输出 `--wav` 模式纯文本或 `--json` 指标 JSON。`AUTOIME_VOICE_SIM_WAV` 为测试/演练专用环境变量：设置后 worker 从指定授权 WAV 读 PCM 走真实流式/定稿链路而不打开麦克风，文件不可读时显式失败绝不回退偷开麦克风；生产听写不设置该变量。真人麦克风听写体验与未授权环境音不采集。
- **试用窗口**：`autoime_voice_trial.exe` 空闲时 `M` 切换增强模型、`H` 切换热词、`S` 切换流式预览、`P` 切换预热（录音中不热切换）；设置持久化键为 `voice_enhanced_offline`（默认 0）、`voice_hotwords_enabled`（默认 0）、`voice_stream_preview`（默认 0）、`voice_preheat`（默认 1）、`voice_hotword_terms`（默认空），旧 `settings.ini` 缺省键全部按默认值兼容读取。
