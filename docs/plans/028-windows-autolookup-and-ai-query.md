---
plan_id: PLAN-028
status: drafting
feature_name: Windows AutoLookup 快查与有来源的 AI 查询
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-13
plan_revision: 1
current_step: 0
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/ai-assistant.md]
new_spec_components: [docs/specs/autoime/quick-lookup.md]
touched_goals: []
---

# PLAN-028 Windows AutoLookup 快查与有来源的 AI 查询

## 0. 变更摘要

实现 AutoInput 一侧的显式查词和资料查询，让选区、完整候选或用户输入的问题进入有出处的查询流程。

## 1. 目标

从普通编辑器查询英文词、生僻字或古文释义，查看来源并返回原位置。授权来源就绪后可查知识库、网页和带引用的 AI 解释。

## 2. 架构方案

AutoInput 控制入口、文本取值、焦点和取消。AutoLookup 提供共享面板与查询服务，AutoOS 处理发现、启动和授权。AutoAI 负责基于证据的解释。独立 Windows 与系统托管均需验证。

## 3. 技术栈

Windows TSF 只读编辑会话、现有宿主进程、AutoLookup quick-lookup FeaturePack、AutoOS 服务发现与按应用授权、AutoAI。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§4、§6](../design/09-intelligent-input.md) · 优先级 P1。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[AutoLookup PLAN-001](../../../auto-lookup/docs/plans/001-offline-english-chinese-and-classical-lookup.md) 和 [AutoOS PLAN-087](../../../auto-os/docs/plans/087-system-quick-lookup-featurepack.md) 均为草案。本计划拟承接 087 T-04 的 AutoInput 端改动，与 087 复用同一份宿主验证证据，系统装配和联合验收由 087 负责。按[快查设计](../../../auto-lookup/docs/design/auto-lookup.md)复核最终发布接口。知识库、网页和 AI 快查依赖[来源路线](../../../auto-lookup/docs/roadmap.md)后续阶段。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 选区直达快捷键与 087 T-01 共同冻结，避免与 F1–F5 冲突。显式动作只读当前获准选区。F4 查询动作也可传入用户确认的完整候选或手输问题。空选区直达不发送正文。禁止扫描整页、文件路径或跨应用历史。
2. 先协商接口和来源权限。草案 `quick-lookup.fpack/1` 包含 `capabilities` 和 `lookup`，单次单来源、请求 ID、最多 512 UTF-8 字节、结果最多 10 项。`en-zh` 和 `zh-reference` 先行，错误与未命中分开。真实来源未发布时仅做契约测试。关闭快查返回原有效焦点，用户另行切窗时不抢焦点。
3. 知识库需复核访问范围和文档定位。网页仅显式联网后查询。AI 解释只处理用户准许的文本和所选证据，显示引用与可访问原文，缺证据时明确提示。普通问答由 [PLAN-026](archived/026-windows-autoai-assistant.md) 负责。快查只读，可复制，若用户另选插入则走助手的独立确认事务。

### 规范增量

- SD-01 `docs/specs/autoime/windows-daily-use.md` 新增选区直达入口、失效与焦点返还，保留预编辑、候选和学习。对应 AC-01、AC-02。
- SD-02 `docs/specs/autoime/quick-lookup.md` 新增本仓消费边界、来源选择、授权、状态和引用验证。服务格式由 AutoLookup 维护。对应 AC-01、AC-02、AC-03。
- SD-03 `docs/specs/autoime/ai-assistant.md` 在 [PLAN-026](archived/026-windows-autoai-assistant.md) 上新增显式快查动作，区分无来源回答、已检索证据和带引用解释。对应 AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

拟增 `autoime_fixture.exe lookup_selection lookup_contract lookup_stale`，复跑 `autoime_fixture.exe sensitive_unready stale_focus tsf_segment_commit`。使用 087 的固定服务包、真实记事本和 Reader 消费端做联合验证。模拟源和真实来源分别记结果。

- V-01（AC-01）断网查询同一英文词、补充平面的生僻汉字与收录古文，核对 AutoInput、Reader、查询 API 的条目标识、出处与版本。分别验证 AutoOS 桌面运行与未运行。
- V-02（AC-02）空白、512/513 字节、无权限、版本不符、超时、重复按键、密码、焦点改变、服务中断、旧结果后到。观察请求数、查询正文范围、编辑器原文、预编辑、词频与焦点。
- V-03（AC-03）测试授权库条目可回访、撤权后失效、网页未授权零请求、结果缺出处和引用失配。无命中不能自动转云端。用真实可用来源核对引用。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）仅获准的显式动作携带最小文字。断网离线词条、出处和数据版本与同源消费方一致。
- AC-02（work，V-02）正常关闭返回原有效编辑器，不抢新焦点。查询无隐式写入或学习，受限目标零调用，错误与未命中可区分。
- AC-03（work，V-03）F4 可按真实授权能力选择来源，AI 解释有可核对依据，引用失效可见。离线与在线分阶段验收，未就绪来源不计通过。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [ ] T-01 核对 AutoLookup 001 及 AutoOS 087 契约、快捷键与责任分工，在 `windows/ime/tests/` 建立可控响应与边界样例。AC-01、AC-02。
- [ ] T-02 依赖 T-01 与已交付的 001、087 所需发现授权接口。实现 `windows/ime/textservice.cpp` 只读取值与 `windows/engine/` 启动桥，接通共享面板。AC-01、AC-02。
- [ ] T-03 依赖 T-02。配合 087 T-04 在独立 Windows 和系统环境联合回放，记录离线验收及宿主焦点，更新日用与快查规范。AC-01、AC-02。
- [ ] T-04 依赖 T-03、[PLAN-026](archived/026-windows-autoai-assistant.md) 和各来源实际交付。按来源接通 F4 查询、知识库、网页与 AI 解释，核对引用、撤权和复制／插入边界。AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-028 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

## 10. 待澄清事项

T-01 负责人同 087 对齐正式接口、快捷键与独立安装授权。T-02、T-04 各自等待相应上游能力，禁止以测试替身声明真实交付。跨仓服务改动由所属仓独立立项。
