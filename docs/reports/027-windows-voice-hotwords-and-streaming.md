# PLAN-027 交付报告：Windows 语音热词、流式预览与听写整理

2026-12-24 · 已交付归档 · 范围：Windows 开发版可选语音增强（热词与增强离线模型对照、可取消预热与设备释放）、本地流式中间预览（可选 Paraformer）与离线整句定稿、基于 PLAN-026 F4 接口的可选语音定稿整理（差异展示、原稿恢复与单次确认）。标准 SenseVoice 基础包与默认配置保留独立可用；真人麦克风主观听写按授权边界单列未验。

## 1. 交付身份与文档

- **计划与修订**：PLAN-027 r2，执行方式按 §8 在 `D:/autostack/auto-input` 主检出 `main` 直接开发（无独立 Plan worktree/分支）。
- **提交链**：`base_commit` `58cc8a2` → 冻结 `7c7ab89` → 各阶段工作提交 → `code_commit`（最终全部产品代码、测试与脚本）`f68695dfdba787a282a97a65759fc47e83d71111` → `test_evidence_commit` `d93798162ed5024cbe45c01733da1bac4bb9736d` → `reviewed_commit` `a5b4e54f5b1fc73d857d8e2f7a3833943a607ee4` → `review_landing_commit` `97aa02fe9a3359890eb4871a294334aea5c1ced2`（纯文档复审落盘）。直接落盘于 `main`，无 worktree 分支合并/rebase。
- **关联记录**：最终复审 [`docs/reviews/027-windows-voice-hotwords-and-streaming.md`](../reviews/027-windows-voice-hotwords-and-streaming.md)（`review_scope: final` 独立子代理 `agent-2` + 主会话只读核对，`outcome: pass`，0 阻断 findings）；折叠证据与 SHA-256 清单 [`docs/plans/evidence/027/manifest.json`](../plans/evidence/027/manifest.json)；归档计划 [`docs/plans/archived/027-windows-voice-hotwords-and-streaming.md`](../plans/archived/027-windows-voice-hotwords-and-streaming.md)。
- **正式规范增量**：SD-01 [`docs/specs/autoime/voice-panel.md`](../specs/autoime/voice-panel.md)（sha256 `a375d28a847633a1e3555ecd49022e21834e0ac125fea324f6c110980eacd67f`）；SD-02 [`docs/specs/autoime/ai-assistant.md`](../specs/autoime/ai-assistant.md)（sha256 `b9c5554c14e223a2690093226df1c5c539fe734380d7e1b0f8f98588bc4186be`）。`new_spec_components` 无新增文件，`touched_goals` 为空，无 `specs.json` 改动。
- **兼容与未发布范围**：TSF 注册 GUID、安装器 AppId、Rime 方案、用户数据根与持久化格式保持升级兼容；`settings.ini` 新增 5 个语音键缺省读取与旧档回读已测兼容。基础安装包保持轻量 SenseVoice，不下载或捆绑增强模型与流式模型（模型/ORT 不入 git、不入基础包）。本计划交付 Windows 开发版，未替换或发布用户已安装的 `C:\Program Files\AutoIME` 版本（其 DLL SHA-256 与测试前基线一致，测试后 HKCU CLSID 覆盖已移除）。

## 2. 实际交付范围与默认决策

1. **模型准备与锁定（`windows/voice/prepare.ps1`）**：修正系统 PATH 中 GNU tar 对 `D:` 盘符冒号误判远程主机的问题（改用系统 `System32\tar.exe` bsdtar 绝对路径）；基础调用仍只准备 SDK 1.12.29 与 SenseVoice INT8，新增 `-Enhanced` 下载并校验 FunASR Nano INT8 `2025-12-30`（含 Qwen3-0.6B tokenizer）与 streaming Paraformer bilingual INT8 的 tar.bz2 SHA-256 和逐文件 SHA-256（跳过已校验文件的重解压，每次仍核哈希），`-VoiceStage` 组装可选 `funasr-nano/`、`paraformer/` 子目录并生成 `voice-model-manifest.json`（版本、体积、SHA-256、许可 SPDX 与上游链接、最低硬件）。许可归属：SenseVoice/FunASR MIT，Fun-ASR-Nano 权重与 Paraformer 模型 Apache-2.0，Qwen3 tokenizer Apache-2.0（`THIRD-PARTY-NOTICES.md` 已登记可选包声明；正式发行增强包时须随包附完整 MIT/Apache 许可文本并复核原始模型卡——同 T-01 冻结说明）。
2. **离线模型与热词对照（`windows/voice/main.cpp`）**：保留 `autoime_voice.exe --wav <file>` 默认 SenseVoice 纯文本输出与退出码兼容；新增 `--model`、`--model-dir`、`--hotwords`、`--repeat`、`--json`、`--stream-wav` 评测入口与显式非零退出码。FunASR C 配置显式设置上游非零默认参数（`max_new_tokens=512`、`temperature=1e-6f`、`top_p=0.8f`、`itn=1` 等），热词为逗号分隔字符串传给 `funasr_nano.hotwords`。worker 在模型加载前按 T-01 冻结精确字节数（`FileExactSizeW` 11 项）预检模型与 tokenizer/Paraformer 文件，防止截断/小假文件送入 onnxruntime 崩溃；增强不可用或离线 `kModel` 解码失败回退标准 SenseVoice，标准损坏返回 `kModel` 且无正文。
3. **热词白名单与隐私**：仅在用户开启 `voice_hotwords_enabled`（默认 0）时取本地设置 `voice_hotword_terms`（空则默认本地项目词 `AutoInput,AutoLang,LLVM,Cargo`），经 `SanitizeHotwordList` 剔除引号/反引号/控制符/尖括号项、去重、限 8 词、单词 ≤64 UTF-8 字节、CSV ≤511 字节后写入共享内存；worker 读取后立即清零 `Channel.hotwords`（实测 `hotwords_wiped=True`），面板释放前再次擦除；热词绝不随整理请求外发，也不自动读整库个人词。
4. **预热、模拟采集、设备与释放**：可选 `voice_preheat`（默认 1）在 worker 后台线程并行加载离线识别器与录音重叠；预热加载线程只捕获堆 `shared_ptr` 状态，取消/早退时 detach 并立即 `ExitProcess` 终止进程回收，不等模型加载完成且绝不触碰已解除映射的共享内存。`waveIn` 仅在显式录音期间持有，`Recorder` 作用域结束先 `waveInReset`/unprepare/`waveInClose` 并置 `device_held=0`、`recording=0`，然后才离线定稿；取消先 300ms 优雅窗口再回退有界 `TerminateProcess`，心跳 2500ms 失效自动释放。每次听写 worker 进程退出即释放模型内存（0 常驻识别器、0 常驻后台进程）。`AUTOIME_VOICE_SIM_WAV` 为显式测试/演练注入：非空即锁 `sim_active=1` 模拟喂入而不开麦，路径超长/不可读/非 16kHz 一律 `kInvalid` 绝不回退开真麦；音频只驻内存，不落盘不外发；stderr 仅输出无正文指标。
5. **流式预览与可恢复整句（`channel.h`、`policy.h`、`voice_panel.*`）**：`paraformer/` 文件齐全且 `voice_stream_preview`（默认 **0**）开启时，worker 后台线程实时解码 Paraformer 中间稿，以奇偶 seqlock 发布到 `Channel.partial_text`（不写 `Channel.text`）。`VoicePanel` seqlock 读一致帧并经 `FragmentGate` 按会话与单调序号过滤（拒绝零序号、重复/乱序、跨会话、定稿后及关窗片段），只写 `partial_preview()` 绘制「流式预览仅参考」；`text()` 只装离线整句定稿，IME 仅在 `Preview` 态 Enter 提交 `text()`。`Channel` 尺寸尾部扩展 `sim_active` 后总长 8772B，驱动偏移独立核对一致。
6. **语音定稿整理（`ai_assistant.*`、`ai_panel.*`、`textservice.cpp`、`voice_diff.h`）**：复用 PLAN-026 `AiJobCenter` 与规范 `CompletionRequest`（本地单候选 `model_chain` + loopback/.at 核验；远程仍需既有 `ai_remote_enabled` 许可与手动切换）。语音 Preview 按裸 `F4`（有拼音组合时也优先取语音 Preview 来源）打开 `kVoicePreview` 助手，输入为当前最终转写快照，`focus_input_` 恒 false（Tab/点击输入框/编辑/`Ctrl+V` 均不能改字）；按 `7` 或专用「整理(7)」按钮（`HitTidy`，非语音来源矩形为空）触发追加枚举 `AiAction::kVoiceTidy`（原 `kAiActionCount=6` 与 1–6 键不变）。结果区 `result()` 保持纯文本、绘制区展示整理稿与 `BuildVoiceDiffSummary` 差异；Enter 回填语音 Preview 不直写编辑器，`F2` 恢复原转写（跨多次整理仍恢复最初原稿），用户再在语音 Preview 确认一次才上屏且不重复写入。`Esc`/取消/`Ctrl+Shift+F4`/`F2` 在目标仍有效时返回打开前语音预览零请求；无助手、503、超时或空结果进 Error 且可按 Enter/Esc 回原语音预览继续离线确认上屏；切焦或目标失效关闭并丢弃迟到回包。试用窗口 `autoime_voice_trial.exe` 支持空闲 `M/H/S/P` 手动切换选项。

## 3. 模型对照与冻结门槛结论（AC-01）

门槛与 20 项评测集（SAPI 确定性合成 13 项、确定性静音/噪声/加噪 3 项、上游公开样音 4 项，SHA-256 全锁定于 `shared/tests/voice-eval.json`）先于任何增强模型运行提交于 `7c7ab89`。实测（i5-13600KF、31.82 GiB、`num_threads=2` CPU）：

- SenseVoice 标准：术语召回 77.78%（14/18），非术语热词误插入 0，非术语语音 CER 3.53%，冷加载 p50 945.5ms，解码 p50/p95 94.0/174.2ms，峰值 WS 最大 547.73MB。
- FunASR Nano 无热词：术语召回 88.89%（16/18），误插入 0，CER 1.94%，解码 p50/p95 1507.5/3015.7ms，峰值 1617.11MB。
- FunASR Nano + 4 热词：术语召回 88.89%（16/18），误插入 0，CER 3.34%，冷加载 p50 2890.5ms，解码 p50/p95 1492.0/2587.0ms（暖重复 1719.0/3340.4ms），峰值 1616.82MB（≤2600MB 过）；纯静音三配置均空输出 rc=2；`noise_only_1` 上 FunASR 出现非正文标记 `/sil`（已如实记录）。热词修正了部分 `AutoLang`/`AutoInput` 大小写写法，但 `term_mixed_1` 在热词轮提前截断漏 `Cargo`，总命中实例数不变 → **相对无热词净增 0pp，未达事先冻结的 ≥20pp 术语收益门槛**。因此不推荐增强配置为默认，标准包与默认保持 SenseVoice；增强与热词作为已实现的可选本地能力保留给用户按需开启。
- 流式 Paraformer：36/40 有预览（纯静音与纯噪声均无输出、rc=2），首条非空预览模拟音频位置 p50=700ms（≤800 过）/p95=1450ms（超 1200ms 门），墙钟首预览 p50/p95=31/62ms，峰值 382.40MB（≤1200 过），术语召回 14/18、误插入 0、语音平均 CER 7.74%（高于离线整句，含中英空格/字母拆分差异）。印证「流式仅预览、离线整句定稿」，并据冻结延迟门把 `voice_stream_preview` 默认设为 0（用户显式开启或试用窗口 `S` 可用）。

## 4. 验收结果、逐例时间与测试纪律（AC-02、AC-03）

全部最终结果绑定 `code_commit` `f68695d`（其后仅文档/证据提交，`git diff` 核实代码/测试/脚本/spec 零改动），由独立最终复审逐项核对通过：

| 范围 | 实测结果 | 准备/构建（ms） | 占用/资源等待（ms） | 测试执行（ms） | 清理与结果 |
|---|---|---|---|---|---|
| Debug 全目标增量构建 | 全部 6 个目标 rc=0 无链接错误 | 构建本体 2665.4 | 5098.3 | — | 显式准备阶段，无测试体内编译 |
| `Prepare` 显式准备 | rc=0；模型哈希、隔离 profile 部署、owner/aaid/提供方、HostAccept.dll 预编与 SHA 锁定 | 19019.5 | 5157.9 | — | 由最终 cleanup 回收后台进程 |
| 原生 14 选中例（`SUMMARY` 静态表 73；选 14 / 执行 14 / 选中跳过 0 / 未选 59） | `checks=689`、`failures=0`；14 例全部 ≤10s；`PREPARE` profile 准备 7798.836ms 单列 | 7798.836（非编译 profile prep） | 5036.2 | 例内合计 17181.476（进程墙钟 25021.0） | 进程内清理通过；rc=0 |
| WorkerChecks 10 子例 | 10/10 pass、`within_10s` 全 true | 复用预编二进制 | 5273.9 | 子例合计约 24007.8ms（逐值见下） | 驱动解除映射关句柄；rc=0 |
| WinForms 物理键宿主 | 25 checks 0 failures；HKCU 移除 True | 复用预编 | 4885.7 | `NATIVE_CASE` 7010.785、`NATIVE_TOTAL` 7564.039 | 外层阶段墙钟 8487.4ms；HKCU 现场复核不存在 |
| Notepad 物理键宿主 | 28 checks 0 failures；HKCU 移除 True；未触碰用户其他记事本文件 | 复用预编 | 24294.5（含一次外部编译占用等待） | `NATIVE_CASE` 7870.088、`NATIVE_TOTAL` 8363.789 | 外层阶段墙钟 9372.3ms；HKCU 现场复核不存在 |
| 最终 `Cleanup` | `program_files_unchanged:true`、`hkcu_clsid_absent:true` | — | — | — | 670.0ms，rc=0 |

**原生 14 例逐例耗时（含 setup 与清理）**：`voice_stream` 696.616ms、`voice_cleanup` 4296.767ms、`ai_actions` 3149.115ms、`ai_routing` 4798.314ms、`ai_commit` 3168.705ms、`tsf_segment_commit` 749.764ms、`voice_panel` 226.864ms、`user_settings_store` 73.884ms、`candidate_window_render_click` 20.647ms、`candidate_layout_wrap_narrow` 0.150ms、`stale_focus` 0.518ms、`sensitive_unready` 0.128ms、`shortcuts` 0.002ms、`candidate_click_version` 0.002ms。既有 `voice_panel`/`user_settings_store`/`stale_focus`/`sensitive_unready`/`tsf_segment_commit` 及布局/点击/`shortcuts` 均为既有用例不变条件复跑；其中 `ai_actions`/`ai_commit`/`voice_panel` 为相关路径回归。

**WorkerChecks 10 子例墙钟（含 setup/子进程/清理）**：`stream_preheat_full_pipeline` 1595.1ms、`funasr_hotwords_live_worker` 7636.1ms、`old_package_enhanced_fallback` 3155.3ms、`corrupt_enhanced_model_fallback` 1996.1ms、`corrupt_standard_model_no_text` 139.1ms、`sim_30s_limit_and_release` 1825.8ms、`preheat_cancel_release_500ms` 143.9ms、`sim_overlong_path_never_opens_mic` 133.9ms、`corrupt_paraformer_skipped_offline_ok` 1413.6ms、`real_winmm_probe_and_cancel_no_leak` 388.7ms。预热取消到设备/录音标志释放实测 **27.512ms**（≤500ms 门）；真实 WinMM 开闭探测 `rc=0` 与真实开录即取消释放实测通过。

**测试纪律核对**：所有新增原生与脚本子用例均 ≤10s 并记录精确到毫秒的时间；原生 `CASE` 计时包裹含 RAII 清理；每日测试 Debug 增量；无测试体内 C/C++/C#/Rust 编译（`autoime_fixture` 自启作运行时模拟 worker 非编译，`HostAccept.dll` 在 Prepare 预编并锁哈希，宿主阶段只 `Add-Type -LiteralPath`）；无 `specs.json` 写入。三配置模型矩阵属独立基准车道顺序单进程运行（总墙钟 918.277s 单列），不占日常原生 10s 用例名额。

## 5. 复跑入口与未验/遗留范围

- 显式准备（联网）与构建：`pwsh -NoProfile -File windows/voice/prepare.ps1 -Directory <assets>`（加 `-Enhanced` 备可选模型）→ Debug 配置 `cmake -S windows/ime -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Debug -DAUTOIME_VOICE_ROOT=<assets>` 并构建全部目标。样音生成/核验：`windows/ime/tests/gen-voice-eval.ps1` 对照 `shared/tests/voice-eval.json`。
- 原生测试：在显式准备 Rime/AI 环境后运行 `<build>/autoime_fixture.exe voice_stream voice_cleanup voice_panel user_settings_store stale_focus sensitive_unready tsf_segment_commit candidate_layout_wrap_narrow candidate_window_render_click candidate_click_version shortcuts ai_actions ai_routing ai_commit`（选中 14 例；耗时词典 profile 准备由测试 runner 在计时外执行）。
- 宿主与 worker 车道：`windows/ime/tests/run-plan027.ps1`（`-BuildDir <build>`，默认 `-Root` 在仓外）分 `Prepare`/`WinForms`/`Notepad`/`WorkerChecks`/`Cleanup`。调用各阶段时用 bash/直接 OS 文件重定向（`> log 2>&1`），不要在外层用 PowerShell `*>` 捕获整个阶段脚本输出（Prepare 常驻孙进程句柄会持住 `*>` 管道 EOF）。

**未验范围（如实保留）**：
1. **真人对物理麦克风说话的主观听写未录制**：本机唯一采集设备为 `ToDesk Virtual Audio` 虚拟声卡；按 Plan §6 V-02「真实录音只在用户主动试用时进行」与不擅自采集用户环境音边界，未录用户语音。替代已验项包括真实 `waveInOpen`/`waveInClose` 开闭探测、真实开录即取消释放（`sim_active=0`）、以及授权 WAV 注入真实 `autoime_voice` worker 全链路解码、流式预览、F4 整理与双宿主物理键确认。用户可在装好可选语音包后用 `autoime_voice_trial.exe` 自行试用麦克风听写。
2. 推荐默认结论仅针对本次冻结评测集与 `2025-12-30` FunASR / bilingual Paraformer 模型；未来换模型版本须按预声明门槛重新对照，不直接改默认。

**最终复审非阻断观察（N-1–N-5）**：已在 Review §5 逐项记录（manifest 中间态备注字段残留但正式身份字段正确、策略辅助类与运行时等效路径说明、`partial_is_final` 读取说明、脚本内外层 `*>` 使用范围说明与 spec 对 `--stream-wav` stdout 的一行概述省略），均不影响行为与安全不变量；本次未改动已审代码与已审规范正文。
