---
plan_id: PLAN-027
status: archived
completion_kind: delivered
feature_name: Windows 语音热词、流式预览与听写整理
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-24
plan_revision: 2
current_step: 4
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/voice-panel.md, docs/specs/autoime/ai-assistant.md]
new_spec_components: []
touched_goals: []
---

# PLAN-027 Windows 语音热词、流式预览与听写整理

## 0. 变更摘要

在 F1 分段听写上验证可选增强模型、专业热词与流式预览，再接通 F4 整理。

## 1. 目标

降低从开始说话到看到文字的等待，提升中英混说和项目术语准确率。标准离线包仍可独立运行，完整转写可恢复。

## 2. 架构方案

保留独立本地进程，分离设备与模型生命周期。流式中间稿按会话和序号替换预览，定稿后才允许发起整理。整理只接收本次确认的文字。

## 3. 技术栈

Windows x64、WinMM、sherpa-onnx C API、SenseVoice INT8、FunASR Nano、流式 Paraformer、F4 文本动作接口。

## 4. 需求分析与背景调查

[路线与依赖](../../ROADMAP.md#智能输入与快查) · [智能输入设计 §4–§7](../../design/09-intelligent-input.md) · 优先级 P1。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[PLAN-023](023-windows-offline-voice.md) 与[语音规范](../../specs/autoime/voice-panel.md)已实现 30 秒分段录音与预览，`windows/voice/main.cpp` 每次停录后建识别器。现有两次中文样音回放约 2.31 和 2.68 秒，含加载时间，真实麦克风体验待验。`windows/voice/prepare.ps1` 锁定 SDK 1.12.29，可见 FunASR Nano 的热词字段，效果与模型兼容待测。参考 [CyIME](https://github.com/Cyletix/CyIME) 和 [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx/blob/master/sherpa-onnx/c-api/docs/offline-asr.dox)。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 标准包保留 SenseVoice。增强包优先比较 FunASR Nano 启用和关闭热词的差异。流式试验采用 Paraformer。若仍有质量缺口，再评估 Qwen3-ASR 0.6B / 1.7B。逐包记录版本、大小、许可、摘要和最低硬件。只从本机允许的术语中选取有限热词，验证同音误替换。
2. 测冷启、可取消预热和受限空闲复用。只有显式录音时才持有麦克风。保留时限、心跳和退出清理。流式片段带序号与最终标志，乱序、关窗与过期会话不能覆盖定稿。中间结果永不直接上屏。
3. 文本整理依赖 [PLAN-026](026-windows-autoai-assistant.md)。用户主动选择后仅发送已展示的最终转写。展示原稿、整理稿和差异，可恢复原稿，返回语音预览再由用户确认一次。无助手时保留原听写。

### T-01 实施冻结（work，2026-12-24）

在任何增强模型（FunASR Nano / Paraformer）运行前冻结现状、评测集与推荐门槛；冻结后不再据增强结果调参改线。

- **执行与基线身份**：按 §8 在 `D:/autostack/auto-input` 主检出 `main` 执行（无独立 worktree），基线提交 `58cc8a2`（用户既有 `docs/plans/DEBTS.md` 顶部两条未提交债务条目全程不碰、不纳入提交）。本计划自有暂存根 `D:/autostack/plan-artifacts/plan-027/auto-input/`（`plan-027/auto-forge` 为无关目录，不触碰）。T-01 未修改源码 SHA-256：`main.cpp=5d39916ea702eb51670cbc5849df8eec1a1ec81fc7119cb71069dbd113c56b78`、`channel.h=d183d9ef11927cdb1550d20c42a93a2babe2506f5c0208ba2e84234432bacf11`、`CMakeLists.txt=6e838eb9498412e7799d2c072bcad6d4e04ceab19d6564a3d437aedf952bc521`、`prepare.ps1=8479fba16e5b98d9d10a4a9ece455c617f565648a16a958f04352abc499805d4`、`trial.cpp=847df56df36e91c44ad1f86d03cfde69d949c81bff9cbfe8af98b37b1664a9c2`。
- **模型与运行库身份**（均在暂存 `assets/` 下载并核对，不入 git、不入基础包）：
  - 标准基线：sherpa-onnx SDK `v1.12.29`（`sherpa-onnx-v1.12.29-win-x64-shared-MD-Release-no-tts`，tar.bz2 SHA-256 `6bc7c3d341b7ab2e277720d044150ced6cd20cbd3bde061872db9cff6140bff1`）+ SenseVoice INT8 `2024-07-17`（tar.bz2 `7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e`，`model.int8.onnx` 239,233,841 B，SHA-256 见 `model-hashes.json` 并写入 `prepare.ps1` 锁定；上游 FunASR/SenseVoice 代码 MIT 许可，模型内 LICENSE 指向 FunASR 许可页，发布可选包前须补齐随包完整 MIT LICENSE 文本）。
  - 增强离线对照：Fun-ASR-Nano-2512 ONNX INT8 `2025-12-30`（tar.bz2 SHA-256 `eb43d7ccc2e86b243f6a03b7df361033dda66db9523d1a92bf6aca2b50c9476b`，`encoder_adaptor.int8.onnx` 238,277,200 B + `llm.int8.onnx` 600,339,316 B + `embedding.int8.onnx` 155,583,106 B + `Qwen3-0.6B` tokenizer 三件 15,871,340 B，模型推理文件合计约 994.2 MB；上游 Fun-ASR 权重 Apache-2.0，ONNX 导出脚本仓 MIT）。热词格式为逗号分隔字符串传入 `funasr_nano.hotwords`，`user_prompt` 默认 `"语音转写："`、`system_prompt` 默认 `"You are a helpful assistant."`、`itn=1`、`temperature=1e-6f`、`top_p=0.8f`、`seed=42`、`max_new_tokens=512`（C 结构体必须显式初始化这些非零默认值）。
  - 流式预览试验：streaming Paraformer bilingual zh-en INT8（`encoder.int8.onnx` 165,462,184 B + `decoder.int8.onnx` 71,664,561 B，`tokens.txt` 75,756 B，推理文件合计约 237.1 MB；模型卡 Apache-2.0，tar.bz2 SHA-256 `5462a1fce42693deae572af1e8c4687124b12aa85fe61ff4d3168bb5280e205f`）。最低硬件统一为 Windows x64、支持 AVX2 的 CPU（沿用 SenseVoice 同级 onnxruntime CPU 后端）、16 kHz 单声道采集、标准/流式可用内存 ≥2 GB、增强离线可用内存 ≥4 GB（增强离线空闲峰值预算见下）；模型版本、大小、许可、摘要均登记于本冻结与 `prepare.ps1`。
- **热词白名单与边界**：仅允许有限本地项目术语 `AutoInput`、`AutoLang`、`LLVM`、`Cargo`（上限 8 个词、单词 ≤64 UTF-8 字节，去重去空白、禁逗号/控制字符）。只由用户在本地显式开启后使用；不读取或外发整库个人词库，不随整理请求发送热词、流式中间稿或音频。
- **评测集**：`shared/tests/voice-eval.json`（20 项，SHA-256 逐条固定）。其中 13 项由本机 Windows SAPI 确定性合成（中文 `Microsoft Huihui Desktop`、英文 `Microsoft David Desktop`，rate=0、volume=100，分段各自合成后按 16 kHz 16-bit PCM 拼接、段间 80 ms 静音，生成器 `windows/ime/tests/gen-voice-eval.ps1` + 噪声合成脚本），覆盖 `AutoInput`/`LLVM`/`Cargo`/`AutoLang`、混合术语、数字、普通同音/近音对照、通用句；3 项为确定性合成静音、白噪声与 SNR 12 dB 加噪术语语音；4 项为上游模型包自带公开录音样音（带上游参考文本）。中文错误率主指标为去标点空白并小写化、阿拉伯数字映射中文数字后的字符 CER；术语召回按去空白标点大小写规范化后的词条命中计；误插入热词定义为参考文本不含该热词而输出包含该热词。
- **事先冻结的增强推荐门槛**（AC-01，未全部满足则保留 SenseVoice 标准默认、不推荐增强配置）：
  1. 术语收益：`term` + `term_noise` 样音的逐词条召回率，FunASR Nano+热词 ≥85%，且比 FunASR Nano 无热词高 ≥20 个百分点（绝对值），且高于 SenseVoice 标准基线。
  2. 通用误改与误替换：全部非术语样音中项目热词误插入次数 = 0；非术语语音样音平均 CER 相对 SenseVoice 基线恶化 ≤5 个百分点且相对 FunASR 无热词恶化 ≤3 个百分点；`silence_1` 纯静音必须无文本输出。
  3. 延迟：增强离线模型热识别器「停录至定稿」解码耗时（不含模型冷加载）p50 ≤3000 ms 且 p95 ≤4500 ms；冷加载模型耗时单列测量，预热取消信号响应 ≤500 ms。流式 Paraformer 模拟时钟分片下「语音起点至首条非空预览」p50 ≤800 ms 且 p95 ≤1200 ms。
  4. 内存：增强离线单次解码进程峰值工作集 ≤2600 MB；流式 Paraformer 进程峰值工作集 ≤1200 MB；空闲模型复用缓存最多 1 个识别器实例、空闲 TTL ≤30 秒且复用期间不持有录音设备。
- **真实设备与采样边界**：本机 `waveInGetNumDevs()` 报告 1 个采集设备（`麦克风 (ToDesk Virtual Audio)`，2 声道虚拟声卡），对 16 kHz 单声道 16-bit 做 `WAVE_FORMAT_QUERY` 返回 `MMSYSERR_INVALPARAM(11)`。按 §6/§10 不在无人确认时录制用户环境音：设备存在性、16 kHz 格式查询、开录/停录后句柄释放通过自动化接口与模拟采集时钟验证，真人麦克风听写质量与主观体验列入未验范围；宿主双端验证通过向真实 `autoime_voice` 工作进程注入上述授权 WAV 走真实解码/预览/整理/确认链路，不注入编辑器模拟文字。
- **复跑方式**：`windows/voice/prepare.ps1 -Directory <目录>` 显式准备并 SHA-256 校验各包（修正脚本内 tar 路径冒号导致 GNU tar 误连远程主机的问题）；评测与模型对照编排脚本 `windows/ime/tests/run-plan027.ps1`，基线/对照结果落 `D:/autostack/plan-artifacts/plan-027/auto-input/` 后折叠摘要与 SHA-256 索引到 `docs/plans/evidence/027/`。预热/复用/模拟时钟与流式乱序测试全部在原生 `autoime_fixture` 用例 `voice_stream`（及 `voice_panel`/`voice_cleanup`）中完成，每个新增用例含建清 ≤10s 并实测计时。

### 规范增量

- SD-01 `docs/specs/autoime/voice-panel.md` 从按次整句扩展为可选热词、流式预览和空闲释放。保留标准包、30 秒、确认及取消语义。对应 AC-01、AC-02。
- SD-02 `docs/specs/autoime/ai-assistant.md` 在 [PLAN-026](026-windows-autoai-assistant.md) 的动作接口上增加定稿整理回填。音频、流式中间稿、热词与个人词库不得外发。对应 AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

准备独立的许可样音和模拟采集时钟。基线在构建输出 voice 目录运行 `autoime_voice.exe --wav <样音>`，新增同样音的模型对照和分片回放。运行 `autoime_fixture.exe voice_panel tsf_segment_commit`，拟增 `autoime_fixture.exe voice_stream voice_cleanup`。真实录音只在用户主动试用时进行。

- V-01（AC-01）相同授权样本测标准、增强无热词和有热词，含 AutoInput、LLVM、Cargo、数字、同音普通词、静音与噪声。记录字错率、术语召回和误替换、首字及停录至定稿 p50/p95、峰值内存。
- V-02（AC-02）用模拟时钟跨 30 秒及空闲释放边界。分片乱序、取消、拒绝设备、模型损坏、进程退出和快速切焦，检查录音设备与会话释放。
- V-03（AC-03）模拟整理超时、返回后切焦、撤回原稿和重复确认。抓取受控服务端的合成请求核对仅定稿正文。记事本与 WinForms 验证实际听写、替换及失焦。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）同源模型比较可复跑且分清冷、热启动。只有术语收益、通用误改、延迟和内存通过事先冻结的门槛才推荐增强配置，否则保留标准默认。
- AC-02（work，V-02）支持本机流式预览和可恢复的整句路径，丢弃过期片段。未录音及结束后无设备占用，无原始音频落盘或外发。
- AC-03（work，V-03）整理完全可选，可回到原稿。无助手或请求失败可继续离线上屏，源文字与最终稿不会重复写入，真实设备及双宿主证据单列。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [x] T-01 冻结 `windows/voice/main.cpp` 现状和有授权的评测集，补齐 PLAN-023 真实设备基线，制定质量与延迟门槛。AC-01。
- [x] T-02 依赖 T-01。扩展 `windows/voice/prepare.ps1` 与识别适配，完成模型、热词、预热和释放对照。AC-01、AC-02。
- [x] T-03 依赖 T-02。扩展 `windows/voice/channel.h`、`windows/ime/voice_panel.cpp` 与试用窗口，验证流式顺序、超时及旧包回退。AC-02。
- [x] T-04 依赖 T-03 与 [PLAN-026](026-windows-autoai-assistant.md) 的文本动作接口。接入定稿整理、恢复和确认，完成双宿主验收及规范。AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-027 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

stage: work | plan_id: PLAN-027 | plan_revision: r2 | outcome: executing | tree: D:/autostack/auto-input (main，按 §8 主检出执行) | base_commit: 58cc8a25b691b02b7e559eba6c2203e07bc47867 | task_ids: T-01 in_progress | note: 已冻结现状 SHA-256、模型包/许可/体积、20 项评测集（shared/tests/voice-eval.json + gen-voice-eval.ps1）、热词白名单边界与增强推荐质量/延迟/内存门槛（见 §5 T-01 实施冻结），先于任何增强模型运行提交。本机录音设备仅 1 个 ToDesk 虚拟声卡，真人麦克风听写按 §10 单列未验。

### T-01–T-02 模型对照与冻结门槛判定（work，2026-12-24）

- **冻结提交与样本核验**：冻结提交 `7c7ab89`（先于任何 FunASR/Paraformer 运行）。`gen-voice-eval.ps1 -ManifestPath shared/tests/voice-eval.json` 独立重生成全部 16 个 SAPI/噪声样音并逐字节 SHA-256 核对通过；4 个上游样音复制入规范评测目录后全部 20 项 SHA-256 二次核验通过。硬件：Intel Core i5-13600KF、内存 31.82 GiB；三配置统一 `num_threads=2`、CPU provider、16 kHz 输入。基线未修改二进制（`main.cpp` sha256 `5d39916e…`，二进制 sha256 `27de7027…`）与扩展版 `--model sensevoice` 两轮结果一致。
- **三离线配置对照（20 样音 × 冷进程 2 轮 + 单进程 4 次重复暖解码；每进程含独立子进程墙钟/峰值工作集）**：

| 配置 | 术语召回（冷/暖） | 非术语热词误插入 | 非术语语音平均 CER | 冷加载 load_ms p50 | 识别器内 decode_ms p50 / p95（冷进程） | 暖重复 decode_ms p50 / p95（最大） | 峰值工作集最大 MB | 纯静音 / 纯噪声输出 |
|---|---|---|---|---|---|---|---|---|
| SenseVoice INT8（标准） | 14/18 = 77.78% | 0 | 3.53% | 945.5 ms | 94.0 / 174.2 ms | 94.0 / 172.0 ms（203） | 547.73 | 空（rc=2） / `그.` |
| FunASR Nano INT8 无热词 | 16/18 = 88.89% | 0 | 1.94% | 3265.5 ms | 1507.5 / 3015.7 ms | 1438.0 / 3728.6 ms（5203） | 1617.11 | 空（rc=2） / `嗯。` |
| FunASR Nano INT8 + 4 热词 | 16/18 = 88.89% | 0 | 3.34% | 2890.5 ms | 1492.0 / 2587.0 ms | 1719.0 / 3340.4 ms（5484） | 1616.82 | 空（rc=2） / `/sil` |

- **冻结门槛逐项判定**：
  - 术语收益：**不通过**。`funasr-hw` 绝对召回 88.89% ≥85% 且高于 SenseVoice 77.78%，但相对无热词 FunASR（88.89%）净增为 **0pp**（要求 ≥20pp）。热词把 `AutoLang` 精确大小写与部分 `AutoInput` 写法修好，但 `term_mixed_1` 在热词轮出现提前截断漏掉 `Cargo`，导致总命中实例数不变；另有噪声样音 FunASR 输出非正文标记 `/sil`。
  - 误改/误插入：**通过**。非术语热词误插入 0；`funasr-hw` 非术语语音平均 CER 3.34%（相对 SenseVoice 3.53% 不恶化、相对无热词 1.94% 差 +1.40pp ≤3pp）；纯静音三配置均无文本返回。
  - 延迟（离线）：**通过**。`funasr-hw` 解码 p50 1492/1719ms ≤3000ms，p95 2587/3340ms ≤4500ms；冷加载 p50 约 2.9s 单列。预热取消信号响应 ≤500ms 由 WorkerChecks 实测（见后）。
  - 内存（离线）：**通过**。峰值工作集最大 1616.82 MB ≤2600MB。
- **AC-01 结论**：因术语收益净增门槛未满足，**不推荐 FunASR 增强配置作为默认**，保留标准 SenseVoice 出厂默认（`voice_enhanced_offline` 默认 `0`）；增强与热词作为已实现的可选本地能力保留。原始 JSON 哈希：`matrix-summary.json=ea0b4cbd…`、`matrix-all.json` 及逐配置 cold/warm 文件 SHA-256 归档前折叠至 `docs/plans/evidence/027/`。
- **Paraformer 流式对照（`--stream-wav` 模拟时钟 100ms 分片 + 600ms 模拟收尾静音，40 次子进程）**：有非空预览的样音占 36/40（纯静音与纯噪声样音均无预览、rc=2，无误出文字）。首条非空预览对应模拟音频位置 p50=**700ms**（≤800 通过）、p95=**1450ms**（超 1200ms 门槛，对应有较长前导停顿样音）；实际墙钟首预览耗时 p50=31ms、p95=62ms；峰值工作集最大 **382.40 MB**（≤1200 通过）；术语召回 14/18，误插入 0；语音平均 CER 7.74%（高于离线整句路径，含中英混排空格/字母拆分与噪声英文差异），进一步印证流式结果只宜作中间预览、必须经离线整句定稿。因首预览模拟位置 p95 未过 1200ms 门槛，`voice_stream_preview` 出厂默认设为 `0`（用户显式开启或试用窗口 `S` 打开流式预览能力；默认关闭也不影响可选 `paraformer` 包下的离线整句路径）。

### T-03–T-04 实现与验证进展（work，2026-12-24；桌面锁屏外部阻塞未解锁）

- **原生测试（Debug `autoime_fixture.exe`）**：解锁前一次完整 16 筛选例 678 checks 0 failures（选中 16 例全执行 0 跳过，无 PREPARE 跳过项），其中新用例 `voice_stream` 687.450ms（含片段/空闲 TTL/模拟时钟 30s 与心跳/热词消毒边界与设置持久化）、`voice_cleanup` 5095.415ms（含超时预算实测约 1.84s 内返回 `kTimeout` 空文本），单例含清理均 ≤10s；既有回归 `voice_panel`、`user_settings_store`、`stale_focus`、`sensitive_unready`、`tsf_segment_commit`（264.226ms）、`candidate_layout_wrap_narrow`、`candidate_window_render_click`、`candidate_click_version`、`shortcuts`、`ai_actions`（3175.613ms）、`ai_routing`（4709.295ms）、`ai_commit`（3434.251ms）全过，`PREPARE compiled_profile_base` 7919.485ms 单列。之后 `SymbolScopeAllowed` 对 `E_FAIL/VT_EMPTY` 无显式范围作用域回退的改动又单跑了 7 个相关例（含 `symbol_panel_*`、`sensitive_unready`、`voice_panel`、`voice_stream`、`voice_cleanup`），209 checks 0 failures。最终锁定桌面期间复跑中 `voice_stream`（685.478ms）与 `voice_cleanup`（5465.939ms）仍全过，但 `ai_actions`/`ai_commit` 的「foreground host ready」及依赖前台/剪贴板的 2 项各失败（桌面当时为 `LockApp`），故**不拿锁屏批次报整批通过**；解锁后需在最终代码/测试提交上重跑完整原生回归并折叠日志。
- **WorkerChecks（真实 `autoime_voice.exe --capture` 走真实 Paraformer/SenseVoice/FunASR 模型，脚本逐个测墙钟，每子用例 ≤10s）**：8/8 通过且全部 ≤10s：
  - `stream_preheat_full_pipeline` 1772.6ms：真实 Paraformer 在采集中产出中间稿（`partial_seq=104`，样本部分稿 `明`），离线整句定稿 `明天上午9点在会议室讨论项目进度。`，`device_held=0`、`recording=0`。
  - `funasr_hotwords_live_worker` 7127.8ms：真实 FunASR+热词 `--capture` 产出 `脚本语言AutoLang负责自动化测试。`（预热加载 3188ms、解码约 1718ms）。
  - `old_package_enhanced_fallback` 4842.4ms：无 `funasr-nano`/`paraformer` 旧包在请求增强时回退标准结果，与标准 `--wav` 输出完全一致。
  - `corrupt_enhanced_model_fallback` 3929.4ms 与 `corrupt_standard_model_no_text` 156.4ms：增强损坏回退标准，标准损坏返回 `rc=3` 零正文（另加模型最小尺寸预检避免损坏小文件送入 onnxruntime 崩溃）。
  - `sim_30s_limit_and_release` 2255.9ms：31.5s 输入模拟音频精确在 30.0s（`samples=480000`）截断定稿并释放。
  - `preheat_cancel_release_500ms`：取消到录音/设备标志释放实测 **26.879ms**（≤500ms 门槛），进程 45.936ms 退出，零定稿文本。
  - `real_winmm_probe_and_cancel_no_leak` 418.4ms：本机真实 `waveInOpen` 16k 单声道探测 `rc=0`（仅开闭不采集），真实 `--capture` 在虚拟声卡上开录后立即取消，`released_ms` 约 114ms、退出码 `kQuiet(2)`、`device_held_end=0`。
- **双宿主物理键验收（staged DLL + 每用户 HKCU CLSID 临时覆盖，Program Files 未改且哈希复核未变）**：
  - WinForms **已通过**：25 checks 0 failures，真实物理键完成选区听写替换（录音/预览期选区原文不动、定稿才上屏）、`F4` 零请求打开、`7` 单次整理请求且抓包请求体无 audio、`Enter` 回填语音预览不上屏、`F2` 恢复原稿再 Enter 选区一次替换、额外 Enter 不重复写、第二次听写 `503` 失败后 Enter 回原离线稿再 Enter 单次上屏、录音中切换前台关闭语音会话且零写入并恢复宿主前台；`NATIVE_CASE WinForms = 7087.904ms`、`NATIVE_TOTAL = 7573.743ms`（均 ≤10s），HKCU 覆盖清理为 True。日志见 `docs/plans/evidence/027/winforms-host-acceptance.log`。
  - Notepad 腿曾因测试 scratch 文件 `Set-Content` 写入 UTF-8 BOM 触发原「starts empty」检查（已改为无 BOM `WriteAllText`），随后再跑遇到外部窗口抢前台，之后工作站进入 `LockApp` 锁屏界面（当前前台 `Windows 默认锁屏界面`）。**Plan 保持 `status: executing`，T-04 不勾选，不报 `execution_done`**。解锁后步骤：保留 prepared 环境时直接 `run-plan027.ps1 -Phase Notepad`（若环境已清理则 `Prepare` → `WinForms` → `Notepad` → `WorkerChecks` → `Cleanup`），重跑完整原生 16 例，折叠 Notepad 日志并更新 `evidence/027/manifest.json`，再进入 `review`。
- **无语音基础包独立构建**：`build-novoice`（`-DAUTOIME_VOICE_ROOT=`）编译链接 `autoime_ime.dll` 通过（26 个步骤增量链接通过，未引入语音 SDK/模型依赖）。
- **会话测试时间汇总**（模型对照基准属独立基准车道，不占日常原生用例 10s 名额）：原生 16 例 tests 17.642s、prelock 含 PREPARE 墙钟约 26.4s；WorkerChecks tests/children 合计约 30.4s（各子例 0.13–7.13s），整段编排脚本墙钟约 25.3–47.0s；无语音构建 5.283s；模型矩阵顺序运行总墙钟 918.277s（三配置 40 冷进程 + 20×4 暖重复 + 40 流式子进程，全部单列）。

stage: work | plan_id: PLAN-027 | plan_revision: r2 | outcome: executing_blocked_external | task_ids: T-01 T-02 T-03 done; T-04 code/native/worker/WinForms passed, Notepad host leg pending unlock | acceptance_ids: AC-01 AC-02 work-evidenced; AC-03 partial (WinForms+native pass, Notepad pending) | blocker: workstation LockApp foreground (`Windows 默认锁屏界面`), physical-key host tests cannot run on secure lock desktop | resume: run Notepad host phase + unlocked full native regression on final commit, fold logs, then set execution_done and run final review.

### R1 前置独立静态审查与修复（work，2026-12-24；内部静态审查 `b16b510`，0 代码改动于审查阶段）

独立只读子代理（explore，agent-1）对 `b16b510` 做 `review_scope: internal` 静态审查（明确非最终复审），报 F-01–F-05 阻断代码/测试契约缺陷与 F-06/F-07 测试预言机强化建议；全部在本工作会话内核实并修复如下（本修复前的后台解锁执行器已在修复前停止，避免用旧代码触发 Notepad）：

- **F-01（测试环境泄漏致 Notepad 会开真实麦克风）**：原脚本在 `Start-Process notepad.exe` 之后才在 `Test-VoiceCleanupHost` 内设置 `$env:AUTOIME_VOICE_SIM_WAV`，Notepad 进程环境快照不含注入变量。修复：`host-acceptance.ps1` 在顶层作用域、任何宿主/窗口启动前设置 `AUTOIME_VOICE_SIM_WAV` 与 `AUTOIME_VOICE_SIM_STEP_MS`，并在外层 `finally` 恢复原环境；worker `Channel` 新增尾部字段 `sim_active`（不改前部偏移，大小 8768→8772，驱动同步）并在 stderr `voice_metrics` 输出，所有 sim 用例断言 `sim_active==1`、真实 WinMM 用例断言 `sim_active==0`。
- **F-02（`kVoicePreview` 输入快照可被 Tab/点击/粘贴改字）**：`AiPanel` 拒绝 `HitInput` 切换并拒绝 `InsertText`/`Backspace`（来源为 `kVoicePreview`），`CTextService::AiKey` 拒绝语音来源 `Tab` 切换与 `Ctrl+V` 粘贴且不进入 `RouteAiImeKey`（`RouteAiImeKey` 亦兜底拒绝）；`VK_TAB` 与 `HitInput` 仍被消费不透传宿主。原生 `voice_cleanup` 新增 Tab、`ActivateHit(HitInput)`、直接编辑与模拟 `Ctrl+V` 后 `input()` 快照不变且 `focus_input()==false`、随后 `7` 仍触发整理的区分性断言。
- **F-03（拼音组合存在时语音 Preview `F4` 误取 `kCandidate`）**：`OpenAi` 组合分支改为 `if (composition_ && !from_voice_preview)`，语音 Preview 来源优先；在既有 `ai_actions` 尾部追加真实引擎组合态下开语音预览、`F4` 来源为 `kVoicePreview` 且文本为转写稿、`Esc` 返回语音预览的回归（待解锁随整批原生实跑）。
- **F-04（超长 `AUTOIME_VOICE_SIM_WAV` 路径回退开真麦 + 采样率未校验）**：只要环境变量非空（`sim_n > 0`）即锁定模拟模式；路径超长装不下探测缓冲、WAV 不可读或采样率非 16kHz 一律在 `UnmapViewOfFile` 后 `ExitProcess(kInvalid)`，绝不打开 `waveIn`；提前 detach 预热加载线程且其 lambda 不捕获 `channel` 指针。新增 WorkerCheck `sim_overlong_path_never_opens_mic` 实测通过。
- **F-05（模型文件尺寸预检过松/流式模型无预检导致损坏文件可崩溃）**：改为 `FileExactSizeW` 精确字节数匹配 T-01 冻结体积（SenseVoice model/tokens、FunASR 3 个 onnx + tokenizer 三件、Paraformer encoder/decoder/tokens 共 11 项）；Paraformer 在进入 `LiveStreamWorker` 前与 `OnlineStreamSession::Create` 内双重预检，损坏流式文件直接跳过预览、不启动流式线程；增强离线 `DecodeWithHolder` 返回 `kModel` 时额外用全新 SenseVoice holder 重试一次。新增 WorkerCheck `corrupt_paraformer_skipped_offline_ok` 实测通过。
- **F-06/F-07（测试预言机强化）**：`AiPanel` 新增 `has_diff_display()`/`diff_display()` getter，`voice_cleanup` 断言差异块真实挂载到 `PollAi` 预览且含整理稿、另断言 `ShowResult` 清空旧 diff 缓存；主机 tidy 断言请求体含 `$VoiceExpectedText` 且不含注入的热词哨兵 `ZXHOSTHOT99` 与 `audio`，Round 1 直接提交整理稿到编辑器核对一次替换，Round 2 走失败后 `F2` 恢复再提交；`--probe-device` 如实输出 `opened`/`closed`（不再硬编码 `closed:true`），`real_winmm_probe_and_cancel_no_leak` 收紧为要求 `probe_rc==0`、`opened/closed` 真、`recording_seen`、`cancel_at_ms`/`released_ms` 非空、`sim_active==0`；其他脚本修正：热词消毒补拒单引号并超长 CSV 只截尾词不整列丢弃、`SaveUserSettings` 与 Load 同步校验 `voice_hotword_terms` 字符集、`--wav --json` 返回实际 `final_status` 而非恒 0、`run-plan027` 清理进程表补 `autoime_voice.exe`、`Prepare` 删旧 `Root` 前先按旧 `state.json` 清理遗留自有进程、Notepad 未进 `try` 的焦点/镜像早退路径补本计划 scratch 记事本清理。
- **修复后实测（锁屏下无前台测试 + WorkerChecks）**：Debug 全目标重编通过；`voice_stream`（677.562ms）、`voice_cleanup`（4491.342ms）与 `voice_panel`、`user_settings_store`、`stale_focus`、`sensitive_unready`、`shortcuts` 共 7 例 204 checks 0 failures（7 例 selected/executed 7、0 skipped）；`WorkerChecks` 扩至 **10 例全部通过且单例均 ≤10s**：`stream_preheat_full_pipeline` 1563.6ms、`funasr_hotwords_live_worker` 5715.7ms、`old_package_enhanced_fallback` 2837.9ms、`corrupt_enhanced_model_fallback` 1764.1ms、`corrupt_standard_model_no_text` 134.5ms、`sim_30s_limit_and_release` 2049.1ms、`preheat_cancel_release_500ms` 134.7ms、`sim_overlong_path_never_opens_mic` 113.5ms、`corrupt_paraformer_skipped_offline_ok` 1288.3ms、`real_winmm_probe_and_cancel_no_leak` 402.4ms（真实 WinMM 严格断言下取消释放仍通过）。`Program Files` DLL 哈希复核未变、HKCU CLSID 覆盖已清理。
- **剩余门禁**：WinForms 与 Notepad 双宿主物理键腿都必须在最终修复二进制上、桌面解锁后重跑（旧 WinForms 通过日志属于修复前代码，仅作历史参考不作最终验收），以及解锁后的完整 16 例原生回归（含 `ai_actions` F-03 新块）。桌面当前仍为 `LockApp`。
- **断点恢复契约（已就绪的后台解锁执行器）**：后台运行中的 `D:/autostack/plan-artifacts/plan-027/auto-input/after-unlock-run.ps1`（v2）每 20s 只读检查前台进程非 `LockApp` 且标题非「锁屏界面」，稳定解锁后自动串行执行：`Cleanup` → 编译占用门控 `Prepare`（使用本提交对应的 `build-debug` 二进制）→ `WinForms` → `Notepad`（各失败一次非锁屏瞬态重试，第 1/2 次日志分别保留为 `v2-host-*-1.log`/`-2.log`）→ `WorkerChecks` → 编译占用门控后完整 16 例原生回归（`v2-native-regression.log`）→ `Cleanup`（核对 Program Files 未变与 HKCU CLSID 清理），并写 `after-unlock-result.json`（含各阶段退出码与通过日志路径）。若会话恢复时该文件已生成且 `winforms_exit`/`notepad_exit`/`worker_checks_exit`/`native_exit`/`cleanup_exit` 全为 0：只需将对应通过日志折叠进 `docs/plans/evidence/027/` 并更新 `manifest.json`（回填各二进制/脚本/数据文件 SHA-256 与原生逐例实测 `CASE ... ms=...`），勾选 T-04、`current_step: 4/4`、记录 `stage: work` `status: execution_done` 回执（`code_commit` 指产品/测试代码提交，`test_evidence_commit` 指含本折叠证据提交），即可启动 `review_scope: final` 独立最终复审（不复跑已冻结且代码未变的用例，按 review 技能抽查即可）；若其中任一项非 0 或仍为锁屏，按 Plan 保持 `executing` 处理失败项或继续等待真实解锁，禁止伪报通过。

### 解锁后最终实测与 `execution_done` 交付（work，2026-12-24）

桌面于 12:30 解锁；前一次 v2 包装脚本因 PowerShell `*>` 捕获管道被常驻孙进程句柄持有而卡在 Prepare 之后（已终止包装器、保留后台状态，并在 `run-plan027.ps1` 头部注释说明改用直达文件重定向调用）。随后改用 Python 顺序编排器 `run-post-fix-suite.py` 以 OS 文件句柄直接重定向各子进程，在编译占用门控后串行重编、重备并跑完全部测试；测试期间无本计划代码修改，最终产品/测试/脚本提交即 `code_commit`（`f68695d` 之后仅有文档/证据提交，代码文件逐字节未变，已由 `git diff` 校验）。

**计数更正**：前文中间笔记 informal 写作「16 例」的同一原生筛选列表，实际含 **14 个唯一用例名**（`SUMMARY cases: 73` 是静态注册表大小）。本次结果为 **选中 14 / 执行 14 / 选中内跳过 0 / 未选 59**；总断言 `checks: 689`、`failures: 0`；逐例 `CASE` 耗时合计 17181.476ms，`PREPARE compiled_profile_base` 7798.836ms 作为显式前置准备单列、不计入任何用例 10s 上限。所有 14 个选中用例（含既有回归）例内耗时均 ≤10s。

| 测试模块 / 实际范围 | 结果与执行/排除数 | 准备/构建 | 发现/占用等待 | 测试执行 | 清理 | 总墙钟与身份 |
|---|---|---|---|---|---|---|
| Debug 增量构建（`autoime_ime`、`autoime_fixture`、`autoime_engine`、`autoime_deploy`、`autoime_voice`、`autoime_voice_trial`） | 构建成功 rc=0（全目标，无链接失败） | 2665.4ms（构建本体） | 编译占用等待 5098.3ms | — | 随套件清理 | 同上（Debug Ninja/MSVC 19.43） |
| 显式 `Prepare`（模型逐文件 SHA-256 核验、语音增强子目录组装、隔离 profile 部署、owner/aaid/受控提供方启动、HostAccept.dll 预编） | PASS rc=0 | 19019.5ms | 占用等待 5157.9ms（两轮零编译后启动） | 未在产品测试体内编译（`HostAccept.dll` 在 Prepare 一次性预编并锁 SHA-256） | 由 cleanup_post 收尾 | 19019.5ms |
| `autoime_fixture.exe` 14 个选中例（新增 `voice_stream`、`voice_cleanup` + 12 个回归例，含 `ai_actions` F-03 组合态整理） | 14/14 执行、0 跳过选中项、689 checks、0 failures；全部单例 ≤10s | `PREPARE compiled_profile_base` 7798.836ms（单列） | 发现/前置筛选用例检查含于 runner（未单独拆分计时，如实标记未单列）；占用等待 5036.2ms | 17181.476ms 例内合计（进程总墙钟 25021.0ms） | 进程内 RAII/`ScopeExit` 清理（进程 wall 差值含启动退出） | 25021.0ms；`fixture_exe_sha256=8a4aab8199101720a979a4c0864f3f995852a2e0f791319a875b99b4d830fe7b` |
| 真实 worker `WorkerChecks`（10 个注入 WAV/边界子用例，逐个测墙钟） | 10/10 pass、0 skip、全部 `within_10s=true` | 复用已构建 `autoime_voice.exe`（未在测试体内构建） | 每子用例进程启动含在子用例墙钟内；前置编排占用等待 5273.9ms | 各子例墙钟见下表（合计约 18427.6ms） | 驱动 finally 解除映射关句柄；owner 由 cleanup_post 清理 | 编排阶段墙钟 18818.9ms；`voice_worker_sha256=9dd0d1adef9a1e73ecffe09ea4e9103d8d42bc0a31086b6f68a11567472fbb12` |
| WinForms 真实物理键宿主（staged HKCU 覆盖） | 25 checks 0 failures；`NATIVE_CASE` 与 `NATIVE_TOTAL` 均 ≤10s | 复用预编二进制与预编 `HostAccept.dll` | 占用等待 4885.7ms；`HOST_PHASE` 外层墙钟含子 `pwsh` 冷启动 | `NATIVE_CASE` 7010.785ms、`NATIVE_TOTAL` 7564.039ms | 脚本内 `finally` 移除 HKCU 覆盖=True，日志确认 removed=True | 外层阶段墙钟 8487.4ms；DLL `53cd14f379964698…` 与构建产物一致 |
| Notepad 真实物理键宿主（staged HKCU 覆盖、`--multiInst` 独立 scratch） | 28 checks 0 failures；`NATIVE_CASE` 与 `NATIVE_TOTAL` 均 ≤10s | 同上（复用预编） | 占用等待 24294.5ms（本轮含一次约 24s 占用门控等待） | `NATIVE_CASE` 7870.088ms、`NATIVE_TOTAL` 8363.789ms | `finally` 移除 HKCU 覆盖=True，未触碰用户既有 Notepad 文件 | 外层阶段墙钟 9372.3ms |
| 最终 `Cleanup` | `program_files_unchanged:true`、`hkcu_clsid_absent:true` | — | 无编译等待 | — | 670.0ms | 最终 cleanup_post rc=0 |

**新增用例逐例时间与门槛（含 setup 与清理）**：

| 新用例 | 行为与预言机摘要 | Profile | 实测耗时（原生例内 / Worker 子例墙钟） | 结果与 ≤10s 门 |
|---|---|---|---|---|
| `voice_stream` | 片段序号/会话/定稿门禁、空闲缓存 TTL≤30s 与单实例策略、模拟时钟 30s/心跳边界、热词消毒上限与单双引号拒绝、设置默认与持久化、语音面板模拟子进程流式预览不入 `text()`、取消/重开/三类子进程失败回退 | Debug native | 696.616ms（原生例内） | Pass，≤10s |
| `voice_cleanup` | 六动作网格不变与整理按钮几何不重叠、`Tab`/`HitInput`/`Ctrl+V` 非空剪贴板哨兵均不能改定稿快照、请求体仅定稿正文（无热词/部分稿/音频）、差异 getter 与绘制、回填与 F2、单次写入防重复、Esc/503/无助手回语音预览、切焦丢弃迟到结果、预算超时 `kTimeout` | Debug native | 4296.767ms（原生例内） | Pass，≤10s |
| Worker 10 子用例（脚本车道逐个测墙钟） | 真实 Paraformer 流式+离线定稿、FunASR 热词与热词即时擦除、旧包/损坏增强/损坏 Paraformer 回退、损坏标准模型零正文、30s 精确截断、预热取消 ≤500ms、超长 sim 路径绝不开真麦、真实 WinMM 开闭与立即取消释放 | Debug `autoime_voice.exe` | stream_preheat_full_pipeline 1595.1ms, funasr_hotwords_live_worker 7636.1ms, old_package_enhanced_fallback 3155.3ms, corrupt_enhanced_model_fallback 1996.1ms, corrupt_standard_model_no_text 139.1ms, sim_30s_limit_and_release 1825.8ms, preheat_cancel_release_500ms 143.9ms, sim_overlong_path_never_opens_mic 133.9ms, corrupt_paraformer_skipped_offline_ok 1413.6ms, real_winmm_probe_and_cancel_no_leak 388.7ms | 10/10 Pass，全部 ≤10s |

**AC-01–AC-03 work 自有验收结论**：
- AC-01（V-01 同源模型比较与冻结门槛）：三配置可复跑对照与冷热启动/预热/暖解码已按冻结门槛判定；增强 FunASR 术语收益净增 0pp 未过 ≥20pp 门槛，不推荐增强默认，保留 SenseVoice 标准默认（默认 0）。
- AC-02（V-02 本机流式预览与可恢复整句）：流式片段带会话/序号且经 seqlock 与 `FragmentGate` 去重防乱序/跨会话/关窗覆盖；流式预览只进 `partial_preview()`，定稿后才入 `text()`；停录先释放 `waveIn` 再离线整句解码，结束后无设备占用、无常驻 worker 进程、无原始音频落盘或外发；30s 上限、取消、模型损坏、进程退出与切焦释放均实测通过；旧包与损坏增强自动回退标准。
- AC-03（V-03 可选整理、恢复原稿与确认）：整理完全由用户选择（`F4` 打开零请求、`7` 或「整理(7)」显式触发），只发已展示定稿快照（非空剪贴板 Ctrl+V/Tab/点击/输入均不可改快照）；展示整理稿+差异，`F2` 恢复原转写（组合态亦验证），Enter 回填语音预览不直写编辑器，用户再次确认才单次上屏（不重复写入）；无助手/503/超时可继续离线确认上屏；有拼音组合时仍取 `kVoicePreview` 并可在回填后保持组合不预写。原生与记事本、WinForms 双宿主物理键证据全部实测通过（28 checks、25 checks 全 0 失败）。真实人声麦克风主观听写按 §10 单列未验（本机采集设备为 ToDesk 虚拟声卡，未录制用户环境音）。

复跑命令（前置显式准备与 Debug 构建）：`prepare.ps1 -Directory <assets> -Enhanced` → `cmake -S windows/ime -B <build> -DAUTOIME_VOICE_ROOT=<assets>` → `autoime_fixture.exe <14 个筛选名>`（`windows/ime/tests/run-plan027.ps1` 分 `Prepare`/`WinForms`/`Notepad`/`WorkerChecks`/`Cleanup` 阶段，调用时用直达文件重定向而不要用 PowerShell `*>` 管道包裹）。折叠证据见 [`docs/plans/evidence/027/manifest.json`](../evidence/027/manifest.json)（`files` 内各文件 SHA-256 已核对；`reviewed_commit` 与 `review_landing_commit` 按惯例在 final review/merge 阶段最小 JSON 回填，不重跑归约器）。

stage: work | plan_id: PLAN-027 | plan_revision: r2 | status: execution_done | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 58cc8a25b691b02b7e559eba6c2203e07bc47867 | code_commit: f68695dfdba787a282a97a65759fc47e83d71111 | test_evidence_commit: d93798162ed5024cbe45c01733da1bac4bb9736d | task_ids: T-01–T-04 done (current_step=4/4) | acceptance_ids: AC-01 AC-02 AC-03 (work-owned evidenced; final review pending) | unverified_scope: 1 item in evidence/027/manifest.json (user real-mic speech not recorded; ToDesk virtual audio) | code_identity: all product/test/script files unchanged since code_commit (diff verified) | next: review (独立 review_scope: final 最终复审) | next_responsible_role: review

stage: review | plan_id: PLAN-027 | plan_revision: r2 | review_scope: final | outcome: pass | reviewed_commit: a5b4e54f5b1fc73d857d8e2f7a3833943a607ee4 | code_commit: f68695dfdba787a282a97a65759fc47e83d71111 | test_evidence_commit: d93798162ed5024cbe45c01733da1bac4bb9736d | base_commit: 58cc8a25b691b02b7e559eba6c2203e07bc47867 | reviewer: 独立只读 explore 子代理 agent-2（全新独立上下文，未参与实现或 agent-1 内部审查）+ 主会话只读身份核对；严格只读复审，代码/测试自实测起未变，动态证据为冻结提交实测日志 | task_ids: T-01–T-04 verified | acceptance_ids: AC-01 AC-02 AC-03 pass | sd_ids: SD-01 SD-02 verified (voice-panel.md sha256 a375d28a…、ai-assistant.md sha256 b9c5554c…) | findings: 0 blocking（非阻断观察 N-1–N-5 已在 Review 与后续 Report 记录处置；reviewed code 与 canonical spec 在复审后不改动） | unverified_scope: 1 item in evidence/027/manifest.json (user real-mic speech not recorded; ToDesk virtual audio; allowed by V-02/§10) | review: [../reviews/027-windows-voice-hotwords-and-streaming.md](../../reviews/027-windows-voice-hotwords-and-streaming.md) | folded_evidence: [manifest.json](../evidence/027/manifest.json) | next: merge | next_responsible_role: merge

stage: merge | plan_id: PLAN-027 | plan_revision: r2 | checkpoint: prepared, landed, canonical_verified | outcome: pass | reviewed_commit: a5b4e54f5b1fc73d857d8e2f7a3833943a607ee4 | review_landing_commit: 97aa02fe9a3359890eb4871a294334aea5c1ced2 | code_commit: f68695dfdba787a282a97a65759fc47e83d71111 | test_evidence_commit: d93798162ed5024cbe45c01733da1bac4bb9736d | tree: main 主检出直接交付（无独立 worktree 分支合并/rebase；review_landing 为 reviewed_commit 的 documentation-only 后代） | canonical_targets: docs/specs/autoime/voice-panel.md sha256=a375d28a847633a1e3555ecd49022e21834e0ac125fea324f6c110980eacd67f, docs/specs/autoime/ai-assistant.md sha256=b9c5554c14e223a2690093226df1c5c539fe734380d7e1b0f8f98588bc4186be 均与复审冻结一致 | manifest_backfill: identities.reviewed_commit 与 review_landing_commit 最小 JSON 回填（其余证据文件 blob 不变） | next: archive commit & guarded cleanup

stage: merge | plan_id: PLAN-027 | plan_revision: r2 | checkpoint: archived | outcome: pass | archive_commit: f7c6755adbc26d8bf7be97d6bac3bb1f97599564 | commit_message: docs(plan-027): publish report, update status, and archive delivered plan | archive_path: docs/plans/archived/027-windows-voice-hotwords-and-streaming.md | links: 归档 Plan、Report、Review、ROADMAP、设计与 evidence 相对链接程序校验 0 失效；其余 10 个证据文件 blob 与 manifest files 哈希一致
stage: merge | plan_id: PLAN-027 | plan_revision: r2 | checkpoint: cleaned | outcome: pass | worktree: main 主检出保留（无独立 worktree/分支可删，wt-guard 不适用） | scratch_deleted: 仅删除本计划自有 D:/autostack/plan-artifacts/plan-027/auto-input/（716 个文件、7127409828 逻辑字节，事前核验 realpath 非软链接且子树 0 个 reparse/junction，删除后目录不存在） | sibling_unrelated_preserved: plan-027/auto-forge 未触碰且 mtime 前后一致（目录保留） | temp_cleaned: 本计划独特前缀 autoime-voice-settings-*/legacy-* 临时 ini 清理 0 个（测试内已 DeleteFile，多数为 0） | policy.json: 本计划未在 .retention/policy.json 登记自有 scope（self_owned_hits=0），未改动该文件且 JSON 可解析 | leftover_test_owners: 清理前发现 2 个由本计划 build-debug 启动的测试 autoime_engine owner 并精确按其 ExecutablePath 停止回收（其隔离临时 profile 亦回收），用户 Program Files owner 未动 | env_final: HKCU CLSID 覆盖不存在，Program Files autoime_ime.dll SHA-256 与基线一致（085B69BA…EB9A9），用户原安装 owner 未动；工作区仅保留用户原有未提交 DEBTS.md（未纳入本计划任何提交） | next: done

## 10. 待澄清事项

T-01 负责人确认许可样本、可用设备和内存预算。T-02 核定可分发的模型组合，T-04 在 F4 可用后联验。缺实机或外部接口时保留未验状态，模拟测试单列。
