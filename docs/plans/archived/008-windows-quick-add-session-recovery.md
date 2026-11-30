---
plan_id: PLAN-008
status: archived
feature_name: Windows 快速收词后原文本框恢复组字
author: [Codex]
created_at: 2026-11-30
updated_at: 2026-11-30
plan_revision: 1
current_step: 4
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/personal-chinese-lexicon.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: []
touched_goals: []
---

# PLAN-008 Windows 快速收词后原文本框恢复组字

## 0. 变更摘要

从任务栏原生菜单一次保存「奥司他韦」。关闭收词窗后，原 WinForms 文本框从第一个键开始正常组字，用 `aositawei`、`astw` 和 `asitw` 分别选中并提交同一条词。 [债务复现](../DEBTS.md#autoime-quickadd-live-session)

## 1. 目标

修复运行中档案重部署后的共享引擎会话衔接。保留原文本、当前输入模式、输出设置、用户词库格式和安装身份。事务失败、重复保存和候选失效沿现行语义处理。词条界面以及新输入方案继续沿现行规范。

## 2. 架构方案

由共享所有者识别 librime 引擎代次和每个连接的逻辑会话。重部署后，用新的 librime 会话接续合法逻辑会话，在处理用户的首个键前恢复输入模式和设置。历史候选与提交凭据随旧会话失效。实际拼音候选及提交与部署成功状态分别验证。

## 3. 技术栈

Windows x64、现有 C++17 TSF 服务、管道所有者和锁定 librime。使用独立 `D:/autostack/auto-input` 主检出 `main`。开发验证用 Debug 及隔离档案，Windows 安装版用于实际 WinForms 复验。证据放 `D:/autostack/plan-artifacts/plan-008-auto-input/`。

## 4. 需求分析与背景调查

用户授权在 AutoInput 独立仓立项、修复，并用实际 WinForms 验收三种拼法。基线 `532f609383b19e74c3a30b756f7b59f951a1d2c3`。v0.3.11 的原生菜单会保存、重编译并核验词条。原 WinForms 文本框随后吞掉拼音键；另开宿主的简拼与混输通过，一次全拼上屏只得 `1`。

`PersonalAdd` 的 `Redeploy` 调用终结 librime 会话。`HandleConnection` 仍把连接记录里的旧 Rime ID 当作活会话；`kKey` 因而可能回报未消费且会话有效。收词窗直接走共享所有者，需覆盖和管道收词相同的维护代次。全拼另以真实宿主定位首键、候选和选择结果。 [所有者](../../../windows/engine/engine_server.cpp) · [librime 封装](../../../windows/ime/rime_engine.cpp) · [规范](../../specs/autoime/personal-chinese-lexicon.md)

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

- [x] T-01 固定旧会话与全拼差异
  - owner_stage=work。核对 `HandleConnection`、`RimeEngine::FinalizeEngine`、收词窗调用及主机选词路径，记录已知与待确认的根因。AC-01、AC-02。
- [x] T-02 修复所有者的会话接续
  - owner_stage=work。用真实所有者、引擎重部署与隔离连接验证首键、原模式、失效候选和幂等。AC-01、AC-03。
- [x] T-03 打包并在原 WinForms 文本框验收
  - owner_stage=work。冻结安装身份，一次保存后在原文本框验证首键与三种拼法，重开复验。AC-01、AC-02。
- [x] T-04 独立复核
  - owner_stage=review。核验 AC-01–03 的凭据及 SD-01–02。AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-008 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–04 | acceptance: AC-01–04

stage: work | plan_id: PLAN-008 | plan_revision: 1 | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 5e7400963f2f2247f67899138265574ef50ab1a9 | code_commit: 99d77b780158432eaa5156fa7c673fea2ab7a72c | dependency_revisions: windows/installer/bundle-manifest.json | tasks: T-01–03 | acceptance: AC-01–03 | next: review T-04

- **T-01/T-02**　旧所有者以连接里保存的原生 Rime ID 认定会话有效，重部署终结会话后仍会接受该 ID，实际不处理拼音。实现让所有者分配唯一逻辑 ID，且只有创建它的连接可操作。重部署推进代次；下一键在引擎锁内接续新会话、重应用设置并保留中英模式，旧候选、提交与学习凭据失效。没有实际维护的幂等操作不重置组合。独立 Debug 用例测了首键、三种拼法的候选及提交、已过期候选、第二连接的英文状态与幂等保存。修正了早期按连接从 1 取号造成反例同号的问题；设置回归最终通过。
- **T-03**　Windows 11 25H2 x64 安装 v0.3.12。用原生右键菜单在隔离档案一次保存 `奥司他韦 / ao si ta wei`，窗口确认全拼第 1 位，档案只新增 1 条。原 WinForms 文本框 HWND `46270898` 保留 `基线 ` 及其光标位置，首键 `a` 即打开中文候选。分别键入 `aositawei`、`astw`、`asitw` 后按候选 `1` 均实际提交「奥司他韦」。另开 WinForms 仍能分别提交三种拼法。此前 v0.3.11 单独记录的真机全拼失败未在本版复现。

| 验证范围 | 结果 | 准备及耗时 |
|---|---|---|
| Debug `autoime_fixture.exe personal_live_recovery settings_owner_pipe quickadd_window_save` | 3 例、251 项通过 | 显式 Debug 构建。三例分别 8.448475、2.064509、0.558123 秒，共 11.071107 秒。 |
| 安装版 `host-acceptance.ps1 -QuickAddRecovery -QuickAddProfile` | 原 WinForms 12/12 | 独立空档部署及启动所有者 5.6560503 秒。验收入口含退出 6.0959425 秒。三种拼法分别 0.809、0.467、0.459 秒。 |
| 安装版 `host-acceptance.ps1 -SavedTermProfile` | 另开 WinForms 8/8 | 使用上一步已保存的独立档案。入口含退出 6.1411498 秒。 |
| `windows/installer/run-t07.ps1` | 安装包 27/27 | 既有包验收入口 27.3237297 秒，校验运行中所有者和安装文件与包一致。 |

最初把冷档部署并入 WinForms 验收的两次脚本执行分别为 13.4265417 和 41.8955484 秒，功能均通过；最终入口改用显式准备好的空档及所有者。旧的另开宿主入口一次用时 10.4740751 秒，保留断言并缩短等待后重验通过。

产物与回放 `D:/autostack/plan-artifacts/plan-008-auto-input/`。安装包 SHA-256 `F4EBFFD79EC81B3F452556EE532AEB134E42EF969839F99D44D3AE3A7D9860EB`。安装 DLL `E0A5E6A39C99EA0E2BD017083B4685D35D6CB1BC5F1583CE7ED8E61EAB18E23E`、引擎 `E361CD19D038CD864EF6B082FE4D09280B5BB81627BEC68E5905B7E631B70AF9`。原文本框证据 `installed-quick-add-winforms-prepared.log` SHA-256 `35DE66121A0E9348B627EF4A2584978F742086DED426162C322ACFD954E4EA28`，重开 `installed-quick-add-reopen-final.log` SHA-256 `DE75C0FF4D0E8405910630352C48E19E5EFD91FB5BD21AD4243900151EA9D80C`。

stage: review | review_scope: final | reviewer_limit: 同一 Codex 会话从冻结源码、原始日志和安装文件重新核验 | plan_id: PLAN-008 | plan_revision: 1 | outcome: pass | reviewed_commit: fe8a2f73ac2f6affc6ba049d9dd1557da9b80532 | base_commit: 5e7400963f2f2247f67899138265574ef50ab1a9 | worktree_path: D:/autostack/auto-input | branch: main | acceptance_results: AC-01–04 pass | next: merge

复核了连接身份检查、失效代次、按首键恢复、幂等保存、旧候选拒绝和设置读回。证据实读匹配记录散列，复用 Debug 定向 3 例/251 项（11.071107 秒，新例 8.448475 秒）、同窗 12/12（6.0959425 秒）、重开 8/8（6.1411498 秒）、包验收 27/27（27.3237297 秒）。本轮重新核对三项安装散列并实际运行 `verify_registered.exe`，报告 `registered=1 enabled=1 version=0.3.12.0`。两项规范与冻结实现一致，`personal-chinese-lexicon.md` 散列 `35FA60648421670FC695AAB640537428E442022876641B1299504FAB08A61608`，`windows-daily-use.md` 散列 `36F4DD2B8FF22DFDE5B12F23130D16D96FF0123084CED0587381D8F6A0115CE0`。

stage: merge | plan_id: PLAN-008 | plan_revision: 1 | completion_kind: delivered | checkpoint: archived | delivery_commit: fe8a2f73ac2f6affc6ba049d9dd1557da9b80532 | archive: docs/plans/archived/008-windows-quick-add-session-recovery.md

交付提交在 `main` 的祖先链中，两项规范散列已复核。本仓使用产品主检出，无计划 worktree 需要清理。未注册的历史原始证据目录 `plan-008-auto-input` 待登记对账。

## 10. 待澄清事项

实施、复核与归档完成。
