---
plan_id: PLAN-027
status: executing
feature_name: Windows 语音热词、流式预览与听写整理
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-24
plan_revision: 2
current_step: 0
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

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §4–§7](../design/09-intelligent-input.md) · 优先级 P1。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[PLAN-023](archived/023-windows-offline-voice.md) 与[语音规范](../specs/autoime/voice-panel.md)已实现 30 秒分段录音与预览，`windows/voice/main.cpp` 每次停录后建识别器。现有两次中文样音回放约 2.31 和 2.68 秒，含加载时间，真实麦克风体验待验。`windows/voice/prepare.ps1` 锁定 SDK 1.12.29，可见 FunASR Nano 的热词字段，效果与模型兼容待测。参考 [CyIME](https://github.com/Cyletix/CyIME) 和 [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx/blob/master/sherpa-onnx/c-api/docs/offline-asr.dox)。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 标准包保留 SenseVoice。增强包优先比较 FunASR Nano 启用和关闭热词的差异。流式试验采用 Paraformer。若仍有质量缺口，再评估 Qwen3-ASR 0.6B / 1.7B。逐包记录版本、大小、许可、摘要和最低硬件。只从本机允许的术语中选取有限热词，验证同音误替换。
2. 测冷启、可取消预热和受限空闲复用。只有显式录音时才持有麦克风。保留时限、心跳和退出清理。流式片段带序号与最终标志，乱序、关窗与过期会话不能覆盖定稿。中间结果永不直接上屏。
3. 文本整理依赖 [PLAN-026](archived/026-windows-autoai-assistant.md)。用户主动选择后仅发送已展示的最终转写。展示原稿、整理稿和差异，可恢复原稿，返回语音预览再由用户确认一次。无助手时保留原听写。

### T-01 实施冻结（work，2026-12-24）

在任何增强模型（FunASR Nano / Paraformer）运行前冻结现状、评测集与推荐门槛；冻结后不再据增强结果调参改线。

- **执行与基线身份**：按 §8 在 `D:/autostack/auto-input` 主检出 `main` 执行（无独立 worktree），基线提交 `58cc8a2`（用户既有 `docs/plans/DEBTS.md` 顶部两条未提交债务条目全程不碰、不纳入提交）。本计划自有暂存根 `D:/autostack/plan-artifacts/plan-027/auto-input/`（`plan-027/auto-forge` 为无关目录，不触碰）。T-01 未修改源码 SHA-256：`main.cpp=5d39916ea702eb51670cbc5849df8eec1a1ec81fc7119cb71069dbd113c56b78`、`channel.h=d183d9ef11927cdb1550d20c42a93a2babe2506f5c0208ba2e84234432bacf11`、`CMakeLists.txt=6e838eb9498412e7799d2c072bcad6d4e04ceab19d6564a3d437aedf952bc521`、`prepare.ps1=8479fba16e5b98d9d10a4a9ece455c617f565648a16a958f04352abc499805d4`、`trial.cpp=847df56df36e91c44ad1f86d03cfde69d949c81bff9cbfe8af98b37b1664a9c2`。
- **模型与运行库身份**（均在暂存 `assets/` 下载并核对，不入 git、不入基础包）：
  - 标准基线：sherpa-onnx SDK `v1.12.29`（`sherpa-onnx-v1.12.29-win-x64-shared-MD-Release-no-tts`，tar.bz2 SHA-256 `6bc7c3d341b7ab2e277720d044150ced6cd20cbd3bde061872db9cff6140bff1`）+ SenseVoice INT8 `2024-07-17`（tar.bz2 `7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e`，`model.int8.onnx` 239,233,841 B，SHA-256 见 `model-hashes.json` 并写入 `prepare.ps1` 锁定；上游 FunASR/SenseVoice 代码 MIT 许可，模型内 LICENSE 指向 FunASR 许可页，发布可选包前须补齐随包完整 MIT LICENSE 文本）。
  - 增强离线对照：Fun-ASR-Nano-2512 ONNX INT8 `2025-12-30`（tar.bz2 SHA-256 `eb43d7ccc2e86b243f6a03b7df361033dda66db9523d1a92bf6aca2b50c9476b`，`encoder_adaptor.int8.onnx` 238,277,200 B + `llm.int8.onnx` 600,339,316 B + `embedding.int8.onnx` 155,583,106 B + `Qwen3-0.6B` tokenizer 三件 15,912,336 B，模型推理文件合计约 994.2 MB；上游 Fun-ASR 权重 Apache-2.0，ONNX 导出脚本仓 MIT）。热词格式为逗号分隔字符串传入 `funasr_nano.hotwords`，`user_prompt` 默认 `"语音转写："`、`system_prompt` 默认 `"You are a helpful assistant."`、`itn=1`、`temperature=1e-6f`、`top_p=0.8f`、`seed=42`、`max_new_tokens=512`（C 结构体必须显式初始化这些非零默认值）。
  - 流式预览试验：streaming Paraformer bilingual zh-en INT8（`encoder.int8.onnx` 165,462,184 B + `decoder.int8.onnx` 71,664,561 B，`tokens.txt` 75,756 B，推理文件合计约 237.1 MB；模型卡 Apache-2.0，tar.bz2 SHA-256 `5462a1fce42693deae572af1e8c4687124b12aa85fe61ff4d3168bb5280e205f`）。最低硬件统一为 Windows x64、支持 AVX2 的 CPU（沿用 SenseVoice 同级 onnxruntime CPU 后端）、16 kHz 单声道采集、可用内存 ≥ 4 GB（增强离线空闲峰值预算见下）；模型版本、大小、许可、摘要均登记于本冻结与 `prepare.ps1`。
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
- SD-02 `docs/specs/autoime/ai-assistant.md` 在 [PLAN-026](archived/026-windows-autoai-assistant.md) 的动作接口上增加定稿整理回填。音频、流式中间稿、热词与个人词库不得外发。对应 AC-03。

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

- [ ] T-01 冻结 `windows/voice/main.cpp` 现状和有授权的评测集，补齐 PLAN-023 真实设备基线，制定质量与延迟门槛。AC-01。
- [ ] T-02 依赖 T-01。扩展 `windows/voice/prepare.ps1` 与识别适配，完成模型、热词、预热和释放对照。AC-01、AC-02。
- [ ] T-03 依赖 T-02。扩展 `windows/voice/channel.h`、`windows/ime/voice_panel.cpp` 与试用窗口，验证流式顺序、超时及旧包回退。AC-02。
- [ ] T-04 依赖 T-03 与 [PLAN-026](archived/026-windows-autoai-assistant.md) 的文本动作接口。接入定稿整理、恢复和确认，完成双宿主验收及规范。AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-027 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

stage: work | plan_id: PLAN-027 | plan_revision: r2 | outcome: executing | tree: D:/autostack/auto-input (main，按 §8 主检出执行) | base_commit: 58cc8a25b691b02b7e559eba6c2203e07bc47867 | task_ids: T-01 in_progress | note: 已冻结现状 SHA-256、模型包/许可/体积、20 项评测集（shared/tests/voice-eval.json + gen-voice-eval.ps1）、热词白名单边界与增强推荐质量/延迟/内存门槛（见 §5 T-01 实施冻结），先于任何增强模型运行提交。本机录音设备仅 1 个 ToDesk 虚拟声卡，真人麦克风听写按 §10 单列未验。

## 10. 待澄清事项

T-01 负责人确认许可样本、可用设备和内存预算。T-02 核定可分发的模型组合，T-04 在 F4 可用后联验。缺实机或外部接口时保留未验状态，模拟测试单列。
