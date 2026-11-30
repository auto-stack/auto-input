---
plan_id: PLAN-008
status: drafting
feature_name: Windows 快速收词后原文本框恢复组字
author: [Codex]
created_at: 2026-11-30
updated_at: 2026-11-30
plan_revision: 1
current_step: 0
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/personal-chinese-lexicon.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: []
touched_goals: []
---

# PLAN-008 Windows 快速收词后原文本框恢复组字

## 0. 变更摘要

从任务栏原生菜单一次保存「奥司他韦」。关闭收词窗后，原 WinForms 文本框从第一个键开始正常组字，用 `aositawei`、`astw` 和 `asitw` 分别选中并提交同一条词。 [债务复现](DEBTS.md#autoime-quickadd-live-session)

## 1. 目标

修复运行中档案重部署后的共享引擎会话衔接。保留原文本、当前输入模式、输出设置、用户词库格式和安装身份。事务失败、重复保存和候选失效沿现行语义处理。词条界面以及新输入方案继续沿现行规范。

## 2. 架构方案

由共享所有者识别 librime 引擎代次和每个连接的逻辑会话。重部署后，用新的 librime 会话接续合法逻辑会话，在处理用户的首个键前恢复输入模式和设置。历史候选与提交凭据随旧会话失效。实际拼音候选及提交与部署成功状态分别验证。

## 3. 技术栈

Windows x64、现有 C++17 TSF 服务、管道所有者和锁定 librime。使用独立 `D:/autostack/auto-input` 主检出 `main`。开发验证用 Debug 及隔离档案，Windows 安装版用于实际 WinForms 复验。证据放 `D:/autostack/plan-artifacts/plan-008-auto-input/`。

## 4. 需求分析与背景调查

用户授权在 AutoInput 独立仓立项、修复，并用实际 WinForms 验收三种拼法。基线 `532f609383b19e74c3a30b756f7b59f951a1d2c3`。v0.3.11 的原生菜单会保存、重编译并核验词条。原 WinForms 文本框随后吞掉拼音键；另开宿主的简拼与混输通过，一次全拼上屏只得 `1`。

`PersonalAdd` 的 `Redeploy` 调用终结 librime 会话。`HandleConnection` 仍把连接记录里的旧 Rime ID 当作活会话；`kKey` 因而可能回报未消费且会话有效。收词窗直接走共享所有者，需覆盖和管道收词相同的维护代次。全拼另以真实宿主定位首键、候选和选择结果。 [所有者](../../windows/engine/engine_server.cpp) · [librime 封装](../../windows/ime/rime_engine.cpp) · [规范](../specs/autoime/personal-chinese-lexicon.md)

## 5. 详细设计

- 所有者在引擎锁内区分当前代次与已失效的会话，按逻辑会话身份绑定 Rime 会话。会话续接时清空旧候选与学习凭据，重应用已保存的输出设置并恢复中英文模式。只对清楚未处理的输入执行首键，连接失败及未知逻辑会话按原失败路径处理。
- 维护实际执行才使旧代次失效。重复操作与提前失败保留原会话。若回滚重部署，下一键接入恢复后的词库。用真实候选标签验证提交，避免把固定候选排序或夹具时序当成拼音规则。

### 规范增量

| delta_id | 操作 | 规范目标 | 变化 | 验收 |
|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/personal-chinese-lexicon.md` | 原文本框在保存关闭后从下一次输入即使用更新词库；一次保存的三种拼法可在真实宿主选中。 | AC-01、AC-02 |
| SD-02 | modify | `docs/specs/autoime/windows-daily-use.md` | 用逻辑会话续接引擎重部署，保留模式与已保存设置。 | AC-01、AC-03 |

## 6. 测试设计

用真实所有者和锁定 librime，在一个仍持有会话的连接上触发维护，验证该连接立即处理首键。第二个连接独立检查模式、旧候选和会话隔离。自动用例显式准备构建，单例耗时上限 10 秒。安装版 Windows 测试用原生菜单、实际 WinForms 文本框与隔离档案，记录保存前后同一 HWND，三次分别从头键入并提交，记录候选和结果。重开宿主另验数据持久化。

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | 原生收词菜单保存一次并关闭后，原 WinForms 文本框第一次键入 `a` 就恢复组字，正文与选区按宿主规则保留。 |
| AC-02 | work | 同一文本框分别键入 `aositawei`、`astw`、`asitw`，候选中观察到「奥司他韦」并正常提交，仅持久化一条记录。 |
| AC-03 | work | 回归覆盖引擎代次与连接隔离、过期候选、英文模式、显式关闭程序员模式，以及幂等或回滚后仍能输入。 |
| AC-04 | review | 复核冻结的代码、测试耗时、实机证据与两项规范增量。 |

## 8. 执行步骤

实施前在可用任务面板登记任务 ID。

- [ ] T-01 固定旧会话与全拼差异
  - owner_stage=work。核对 `HandleConnection`、`RimeEngine::FinalizeEngine`、收词窗调用及主机选词路径，记录已知与待确认的根因。AC-01、AC-02。
- [ ] T-02 修复所有者的会话接续
  - owner_stage=work。用真实所有者、引擎重部署与隔离连接验证首键、原模式、失效候选和幂等。AC-01、AC-03。
- [ ] T-03 打包并在原 WinForms 文本框验收
  - owner_stage=work。冻结安装身份，一次保存后在原文本框验证首键与三种拼法，重开复验。AC-01、AC-02。
- [ ] T-04 独立复核
  - owner_stage=review。核验 AC-01–03 的凭据及 SD-01–02。AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-008 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–04 | acceptance: AC-01–04

## 10. 待澄清事项

T-01 区分全拼选词失败与旧会话故障，保留实际候选页和首键证据。
