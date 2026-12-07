---
plan_id: PLAN-013
status: drafting
disposition: deferred
feature_name: Windows 候选窗键盘与无障碍
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 0
total_steps: 5
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/input-preferences.md]
new_spec_components: []
touched_goals: []
---

# PLAN-013 Windows 候选窗键盘与无障碍

**计划状态：已延后。** 2026-12-01 用户决定暂缓候选窗无障碍相关工作。

## 0. 变更摘要

完善候选窗的键盘浏览、字号、系统对比主题和讲述人输出。视觉高亮、读屏候选与最终上屏基于同一页候选状态。

## 1. 目标

在 Windows 11 安装版的记事本和 WinForms 中，用户可保持编辑焦点，用键盘浏览、翻页、确认或取消，并听见当前选中项。提供默认与大字号，支持在高 DPI 和窄工作区组合使用。候选窗方向和自定义主题留在产品路线。

## 2. 架构方案

TSF 宿主仍拥有输入焦点，候选窗继续使用引擎快照绘制和命中。T-01 先验证适合两个宿主的 Windows 可访问性入口，确认高亮变化、翻页、关闭与快照失效的事件边界。字号、绘制与命中区域由同一次布局计算供给。

## 3. 技术栈

Windows TSF、Win32 候选绘制与系统颜色、Windows 可访问性事件、讲述人、仓内 C++ 夹具与 PowerShell 宿主脚本。

## 4. 需求分析与背景调查

- 建档基线 `55c14f0`。 [Windows 日用规范](../specs/autoime/windows-daily-use.md) · [现有分段交互](../specs/autoime/segment-selection-learning.md)
- [候选窗口](../../windows/ime/candidate_window.cpp) 已使用 `SWP_NOACTIVATE`、`MA_NOACTIVATE`，当前字体按 DPI 缩放，绘制使用固定调色板。[布局](../../windows/ime/candidate_layout.cpp) 与 [夹具](../../windows/ime/tests/key_router_test.cpp) 已有窄宽度、DPI、绘制和版本命中检查。本次从这些入口验证。
- 首版读屏验收采用 Windows 讲述人。本轮授权覆盖 AutoInput 建档。可与前序计划并行调研，涉及设置或候选功能的改动须按意图重放已合入变更。


- 用户通过 `/goal 完成计划013` 授权实施、独立复审、计划范围内修复、合入与归档。
- 实施基线 `d2a29bdff4f899bb30aee92c925892654283670a`。主检出仅有建档文档；实施树 `D:/autostack/.wt/input-013/auto-input`，分支 `codex/plan-013-dev`。本计划无需修改 AutoLang。

## 5. 详细设计

浏览、翻页、确认和取消沿用当前候选键路，由 T-01 记录现有按键和必要调整。无障碍事件使用当前页候选文本、选中状态和页版本。组合取消、焦点离开或候选页关闭后事件和动作失效，过期动作遵循现有版本守卫。验证非候选文本、密码框和编辑焦点边界。

大字号从输入设置保存，旧档缺项用现行字号。高对比状态采用系统配色，切换后下一次绘制使用当时的系统颜色。扩大字体、改变 DPI 或工作区时，重算行布局、定位和命中。支持的窄区域应仍能浏览与选中全部候选，必要时允许分行或截短可视文字并保留完整读出。现有分段按钮和忘记操作保持其现有身份、焦点和提交语义。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | docs/specs/autoime/windows-daily-use.md | 高亮、读屏和提交同源，事件和动作随候选失效 | 支持只用键盘及听觉确认候选 | AC-01–03 |
| SD-02 | modify | docs/specs/autoime/input-preferences.md | 字号档位、旧档默认及应用边界 | 字号可保存、可复测 | AC-02 |

## 6. 测试设计

| 用例 | AC | 工作入口 | 可观察结果 |
|---|---|---|---|
| V-01 | AC-01、AC-03 | 安装版记事本和 WinForms 配合讲述人，单页和翻页后分别选择 | 记录按键、页/高亮、实际读出和最终文本，四者对应。一路取消产生零提交。重新进入组合时只读当前候选 |
| V-02 | AC-02 | `autoime_fixture.exe` 的 `candidate_layout_wrap_narrow`、`candidate_metrics_dpi`、`candidate_window_render_click` 延伸检查及实机设置 | 默认与大号在 100% / 200% DPI 和一处冻结窄工作区可浏览，点击与高亮一致。开启、切换和退出系统对比主题均匹配系统配色 |
| V-03 | AC-03 | `candidate_click_version`、`candidate_digit_selection`、分段 TSF 夹具和安装版宿主 | 已翻页或已取消的动作不会上屏。候选窗没有获得焦点。两个宿主的正常组合和分段通过，另用 WinForms 密码字段验证输入直通且无候选公告 |

以上为待执行。T-01 冻结讲述人入口与可验证的最小工作区边界，T-02 补充相邻夹具。实机保留讲述人实际输出或现场记录，证据包括系统及包版本，使用合成输入。

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | 两宿主均能用键盘浏览和提交，讲述人的读出与高亮和实际文本一致 |
| AC-02 | work | 字号保存和旧档回落、两 DPI、窄工作区、系统对比主题按 V-02 通过 |
| AC-03 | review | 两真实宿主复核焦点、翻页后动作与取消。确认旧快照失效且正常分段与密码输入通过 |
| AC-04 | merge | 合入规范增量及受影响回归并归档 |

## 8. 执行步骤

若当前环境提供 TODO 面板，开工前登记本节任务 ID。

- [ ] T-01 确认可访问性入口及宿主行为
  - owner_stage: work。验证两个宿主的讲述人播报、焦点与版本事件，冻结可重放输入、主题和工作区条件。对应 AC-01–03。
- [ ] T-02 接入朗读、字号和对比主题
  - owner_stage: work。依赖 T-01，复用候选状态和布局，补 V-01–03 所需的变化及反例。对应 AC-01–03、SD-01、SD-02。
- [ ] T-03 走查双宿主安装版
  - owner_stage: work。依赖 T-02。记录讲述人、键盘、焦点及可视结果，与安装包身份对应。对应 AC-01–03。
- [ ] T-04 独立复审候选状态和焦点
  - owner_stage: review。复放翻页、取消、高 DPI 和分段交互。对应 AC-03。
- [ ] T-05 合入规范与受影响回归
  - owner_stage: merge。使用复审构建确认生效边界并归档。对应 AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-013 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-05 | acceptance_ids: AC-01–AC-04

拟用实施工作树 `D:/autostack/.wt/input-013/auto-input`，分支 `codex/plan-013-dev`。开工时核对实际路径、提交与依赖。当前记录为建档交接，后续由工作阶段验证并提交复审。

stage: work | plan_id: PLAN-013 | plan_revision: r1 | outcome: blocked | worktree_path: D:/autostack/.wt/input-013/auto-input | branch: codex/plan-013-dev | base_commit: d2a29bdff4f899bb30aee92c925892654283670a | code_commit: d2a29bdff4f899bb30aee92c925892654283670a | task_ids: T-01 | next_responsible_role: user

- 基线 Debug 构建通过，耗时 7.809 秒。基线候选窗夹具执行 6 例、120 项，失败 0，夹具用时 66.370 毫秒。范围为横排、窄宽换行、页版本拒绝、DPI、数字选词和绘制与点击。未新增仓内用例。
- Microsoft 的 IME 讲述人约定使用 IME_Candidate_Window、菜单开闭与候选选中事件。已编译合成候选的本地探针，准备用讲述人语音回顾观察实际播报，同时记录宿主前台和编辑控件焦点。启动讲述人时，用户通过 Escape 停止 Computer Use。两宿主读出、版本事件、主题及工作区边界均待验证。产品代码尚未修改。

stage: goal | plan_id: PLAN-013 | plan_revision: r1 | round: 1 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-013/auto-input | commit: d2a29bdff4f899bb30aee92c925892654283670a | next: user

stage: goal | plan_id: PLAN-013 | plan_revision: r1 | round: 2 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-013/auto-input | commit: d2a29bdff4f899bb30aee92c925892654283670a | next: user

stage: goal | plan_id: PLAN-013 | plan_revision: r1 | round: 3 | from: work | to: work | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-013/auto-input | commit: d2a29bdff4f899bb30aee92c925892654283670a | next: user

stage: defer | plan_id: PLAN-013 | plan_revision: r1 | outcome: deferred | cleanup: verified | branch_tip: d2a29bdff4f899bb30aee92c925892654283670a | next: re-schedule

- 2026-12-01 按用户要求延后。确认工作树无未提交源码和独有提交，只有忽略的 Debug 构建产物。wt-guard 通过后移除工作树、开发分支和空组目录，清理与复核耗时 0.929 秒。保留原任务及未验收状态。

## 10. 待澄清事项

待用户重新排期后，从 T-01 恢复。届时按最新主线重建实施工作树，再验证两个宿主的讲述人播报、编辑焦点、候选事件及最小布局条件。
