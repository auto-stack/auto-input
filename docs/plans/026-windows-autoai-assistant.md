---
plan_id: PLAN-026
status: drafting
feature_name: Windows F4 助手与 AutoAI 文本处理
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-23
plan_revision: 2
current_step: 0
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/input-preferences.md]
new_spec_components: [docs/specs/autoime/ai-assistant.md]
touched_goals: []
---

# PLAN-026 Windows F4 助手与 AutoAI 文本处理

## 0. 变更摘要

为 Windows 候选窗增加 F4 助手。用户主动选择纠错、精简、润色、翻译、续写或自由提问，结果先预览。

## 1. 目标

让用户在光标处对照原稿和建议、选择复制或采用。普通拼音、F1 听写与表情不依赖 AutoAI。F1 转写整理与有出处的检索分别由后续计划消费本入口。

## 2. 架构方案

TSF 持有不可跨线程使用的编辑目标，非激活面板保存本轮文本与状态。后台适配器通过 AutoAI 的规范请求访问本地或经允许的远程服务，只返回纯文本和状态。

## 3. 技术栈

Windows x64、TSF、原生候选窗、C++17、既有 IPC、aaid 的 CompletionRequest 与可控测试服务。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§4、§6](../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[候选窗与键位](../specs/autoime/windows-daily-use.md)当前 F1 语音、F2 分词、F3 表情、F5 符号。`windows/ime/textservice.cpp` 提供 OpenPanel、OnPreservedKey、选区校验与 SubmitEmoji，后者的拼音追加语义不适用于替换。核对 [AutoAI 服务路由](../../../auto-ai/crates/auto-ai-daemon/src/server.rs)与 [Ollama 提供方](../../../auto-ai/crates/auto-ai-daemon/src/provider/ollama.rs)，当前无专用语音或网页搜索入口。

[PLAN-024 交付报告 §1](../reports/024-rime-grammar-and-long-sentences.md) 的 `sentence` 观测使用本地引擎。[`CandidateCoversInput`](../../windows/ime/rime_engine.cpp#L1684) 在远程适配器固定返回 false，[`kSelectCompleteCandidate`](../../windows/engine/engine_server.cpp#L829) 成功时会选词。F4 需要由共享所有者在选词前提供只读判定，可独立于 [PLAN-025](025-local-neural-candidate-ranking.md) 实现。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 候选态 F4／工具栏按钮，空闲和选区拟用 Ctrl+Shift+F4。空闲裸 F4 留给宿主。打开不发送。完整候选、选区、空白提问和后续语音预览按设计 §4 取值，面板内提问使用独立的本地拼音会话，不挤占原拼音或递归调用助手。局部组合提示先完成选字。
   - 取候选时由所有者按会话、快照版本和当前高亮候选身份只读返回原文与完整覆盖判定。执行动作前复核，禁止以试选再撤销、文字相同或页内序号推断完整性。旧端不支持、候选过期或覆盖不明时保留组合，禁止发送该候选。独立选区、手输问题及语音定稿仍各按自身条件处理。后续 F4 快查复用此取值路径。
2. 默认限定本地，明确展示实际处理位置与输入文字。使用明确的 `model_chain` 并验证本地端点及处理边界。`preferred_provider` 不能保证不跨供应方回退。允许远程时仅发送本次用户选择的文本和动作指令。输入法不保存供应商密钥，模型返回内容仅供展示或确认写入。无服务、无授权、取消、超时均保留原稿。
3. 用请求 ID、代次、组合版本、选区及原文快照复核结果。Enter 接受一次，Esc 撤销。提问默认只读。改写不能先提交原候选再覆盖。当前高亮原词与改写稿的学习路径分开。为语音回填和快查保留动作接口。

### 规范增量

- SD-01 `docs/specs/autoime/windows-daily-use.md` 在 F1/F2/F3/F5 基础上新增 F4 及非激活预览，不改变空闲裸键和旧快捷键。对应 AC-01。
- SD-02 `docs/specs/autoime/input-preferences.md` 新增本地限定、远程许可和处理位置可见性，缺字段旧档默认关闭远程。对应 AC-02。
- SD-03 `docs/specs/autoime/ai-assistant.md` 新增动作范围、只读候选判定与旧端降级、只读问答、取消失效、明确替换与学习规则。对应 AC-01、AC-02、AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

拟增 `autoime_fixture.exe ai_actions ai_routing ai_commit`。复跑 `autoime_fixture.exe voice_panel user_settings_store stale_focus sensitive_unready tsf_segment_commit`。用两个可控提供方分别统计合成请求次数，至少一次经真实 aaid 到受控提供方。使用记事本、WinForms 和本仓 `windows/ime/tests/host-acceptance.ps1` 的隔离方法验证真实 TSF。

- V-01（AC-01）候选、选区及空问题分别打开，探测、长按、取消无多余请求。覆盖面板狭窄工作区、100% / 200% DPI、键盘与鼠标一致性。合成错句「我觉的我们因该从新考虑」和含 AutoLang、1.2.3、路径的句子对照各动作。在空白面板用拼音输入中文问题，验证原编辑器无预写、无递归。
  - 在真实共享所有者下，用 024 的 `ls-disable-option` 分别跑默认关闭和核验启用态，对照各自当前高亮原文。另测同形局部候选、F2 分段、翻页后旧版本和不支持判定的旧端。检查打开、取消前后页号、高亮、预编辑、正文与学习计数，核对被拒候选的服务调用为零。缺模型时单列启用态未验。
- V-02（AC-02）本地服务故障并配有远程备用时，远端计数仍为零。明确启用后核对最小请求，拒绝、未知端点、密码、PIN、只读和失效目标不外发。
- V-03（AC-03）连续发两次并让旧请求后返回。覆盖选区同长替换、切焦、组合变动、提交失败、重复 Enter、问答复制和 Esc，检查正文与词频。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）六类动作、目标选择、预览与键位可复现，原有 F1/F2/F3/F5 可用。只有核实完整的当前高亮候选可作候选输入，取值不选词、不学习。打开与普通输入不触发模型请求。
- AC-02（work，V-02）本地限定和显式远程的正负例通过。故障和未安装服务不阻塞输入，日志无正文与凭据。
- AC-03（work，V-03）当前目标确认仅一次，取消或过期写入零次。改写和回答不写学习，普通原词学习不变。真实双宿主验证通过。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [ ] T-01 冻结快捷键、编辑目标、AutoAI 请求样例与故障矩阵。核对 `core/protocol.h` 和 `windows/engine/` 只读判定与版本兼容，核实当前 aaid 在独立 Windows 的发现与可用路由。AC-01、AC-02。
- [ ] T-02 依赖 T-01。新增 `windows/engine/` 后台适配器和可控服务夹具，接通设置、取消及路由计数。AC-02。
- [ ] T-03 依赖 T-01/02。接通共享所有者的只读候选判定，扩展 `windows/ime/candidate_window.cpp`、`textservice.cpp` 和面板键路，完成预览、确认、恢复及回填接口。AC-01、AC-03。
- [ ] T-04 依赖 T-03。跑隔离回放与双宿主，复核旧设置、故障降级和协议，更新三份规范。AC-01 至 AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-026 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

stage: new | plan_id: PLAN-026 | plan_revision: r2 | outcome: pass | next: work（待单独启动） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-23 依据 `3e5ac97` 所含 024 交付报告 §1、§5 和共享引擎实现修订 §4–8，明确完整候选的只读取值与验证。尚未实施，不增加候选模型依赖。

## 10. 待澄清事项

T-01 负责人用实际守护进程冻结独立安装发现方式和超时预算。若无法验证仅本地路由，关闭相应动作并记录 AutoAI 依赖，禁止无提示切到远程。
