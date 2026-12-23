---
plan_id: PLAN-027
status: drafting
feature_name: Windows 语音热词、流式预览与听写整理
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-13
plan_revision: 1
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

## 10. 待澄清事项

T-01 负责人确认许可样本、可用设备和内存预算。T-02 核定可分发的模型组合，T-04 在 F4 可用后联验。缺实机或外部接口时保留未验状态，模拟测试单列。
