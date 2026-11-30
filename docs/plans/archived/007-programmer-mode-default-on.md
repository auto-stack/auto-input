---
plan_id: PLAN-007
status: archived
feature_name: AutoInput 程序员模式默认开启
author: [Codex]
created_at: 2026-11-30
updated_at: 2026-11-30
plan_revision: 1
current_step: 3
total_steps: 3
supersedes_spec_components: [docs/specs/autoime/input-preferences.md]
new_spec_components: []
touched_goals: []
---

# PLAN-007 AutoInput 程序员模式默认开启

## 0. 变更摘要

Windows 输入设置缺省为简体、半角、中文标点、程序员模式开启。已有显式设置继续按保存值读取。

## 1. 目标

全新档案和缺少程序员模式字段的旧档案默认勾选程序员模式。已有档案主动关掉该选项时，重开后仍保持关闭。其他三项沿现有缺省与用户选择。

## 2. 架构方案

设置窗、共享所有者和 TSF 缓存沿现有 `LoadUserSettings` 路径读取缺省。修订共同的数据模型，无需写入或迁移用户文件。保持程序员模式覆盖指定符号、其他标点沿中文预设的优先级。

## 3. 技术栈

Windows x64、C++17、现有设置夹具和 PowerShell 回放。按本仓独立 clone 的 `main` 约定执行。证据置于 `D:/autostack/plan-artifacts/plan-007-auto-input/`。

## 4. 需求分析与背景调查

用户确认四项期望缺省值。基线 `d105b3f`。已安装版 0.3.9.0 对隔离且不存在的设置文件执行 `--settings-get`，四项均为 0。截图及本机用户配置显示程序员模式已有显式保存。此前 PLAN-002/004 的旧缺省由本案更新。 [设置读取](../../../windows/ime/user_settings.cpp) · [现行设置规范](../../specs/autoime/input-preferences.md)

## 5. 详细设计

`programmer_mode` 缺省 1。缺文件、缺字段及按现有解析规则回退到缺省的字段使用新值。现存显式 0/1、设置版本、generation 与保存逻辑保持兼容。

### 规范增量

| delta_id | 操作 | 规范目标 | 变化 | 验收 |
|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/input-preferences.md` | 程序员模式缺省由关改为开，注明显式关闭继续有效。 | AC-01、AC-02 |

## 6. 测试设计

在现有 `user_settings_store`、`settings_owner_pipe` 和 `run-plan004.ps1` 验证缺文件、缺键、显式关闭与重读。普通标点回放明确关闭程序员模式，安装版验收使用隔离设置。

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | 设置模型、CLI 和所有者路径的无文件缺省均为 0/0/0/1，读操作不生成设置文件。 |
| AC-02 | work | 不完整旧档案补齐缺省。显式关闭可保存、重读，普通中文和程序员标点回归通过。 |
| AC-03 | review | 复核模型到设置窗的真实读取路径、两种旧档案与 SD-01。 |

## 8. 执行步骤

有任务面板时登记以下任务。

- [x] T-01 修改共同缺省与测试
  - owner_stage=work。更新 `UserSettings`，使缺省与明确关闭有反例覆盖。AC-01、AC-02。
- [x] T-02 回放并同步规范
  - owner_stage=work。构建后运行 `windows/ime/test.cmd` 与 `windows/ime/tests/run-plan004.ps1`，记录实测与规范调整。AC-01、AC-02。
- [x] T-03 独立复核
  - owner_stage=review。复核冻结变更、现有配置兼容和缺省证据。AC-03。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-007 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–03 | acceptance: AC-01–03

stage: work | repository: auto-input | plan_id: PLAN-007 | plan_revision: 1 | outcome: pass | next: review T-03 | tasks: T-01–02 | acceptance: AC-01–02

Windows Release 构建退出 0。隔离的无文件 CLI 回读 `traditional=0, full_width=0, ascii_punct=0, programmer_mode=1, generation=0`，读后文件仍不存在。隔离夹具通过 49 例、3910 断言，`run-plan004.ps1` 通过 42 项，覆盖缺键和显式关闭。验收脚本现在指定隔离设置文件。证据目录 `D:/autostack/plan-artifacts/plan-007-auto-input/`，`fixture.log` SHA-256 `8F0B17210A0F9048C97972FB0AB5EA9E30E5A4FB83F9C843035107D977459234`，`settings.log` SHA-256 `A0CFB948E6CE852F31FDA1FEA3ABB1C5A6E17964B594B97BD99C87480BA24EE2`。

随 [PLAN-006 v0.3.11](../006-windows-native-tsf-input-indicator.md#9-复审记录) 一起打包安装。已安装 CLI 在无设置文件的独立档案回读 `0/0/0/1`，前后均未生成设置文件；从 WinForms 的原生模式菜单进入另一隔离档案的设置窗，简体、半角、中文标点和程序员模式四项真实控件已勾选。证据见 PLAN-006 的 `fresh-installed-defaults-0311.log` 和 `native-checks-0311.log`。

stage: review | review_scope: final | reviewer_limit: 同一 Codex 会话按冻结代码和已安装二进制重做缺省反例，无第二审查员 | plan_id: PLAN-007 | plan_revision: 1 | outcome: pass | reviewed_commit: 532f609383b19e74c3a30b756f7b59f951a1d2c3 | implementation_commit: d533c7047501b21d68ab400ab84b0762bd3a21b2 | base_commit: d105b3f | branch: main | acceptance_results: AC-01–03 pass | next: merge

- 对安装路径 `C:/Program Files/AutoIME/autoime_engine.exe --settings-get` 以三个独立输入复验。无文件 `0/0/0/1/0`，缺字段 `1/1/1/1/9`，显式关闭 `1/1/1/0/9`，均未创建或改写设置文件。各输入 61.0208、36.2089、23.7785 毫秒，含准备与记录的耗时 209.4676 毫秒，退出 0。
- 从 `UserSettings` 缺省、`LoadUserSettings`、所有者读回追踪到设置窗单选和复选控件。复用同散列安装版的实际 WinForms 控件值 `1,0,1,0,1,0,1`，及 `user_settings_store` 62.964 毫秒、`settings_owner_pipe` 1268.490 毫秒、`programmer_mode_punctuation` 0.002 毫秒和现有 `run-plan004.ps1` 42/42 的原始回放。没有新增独立日常脚本。SD-01 的现行规范 SHA-256 `0B1327E0CD0BC83DFAA55C192B5B9FD7CD4B06384F89E3B55B739EDCB699149B`。

stage: merge | plan_id: PLAN-007 | plan_revision: 1 | completion_kind: delivered | delivery_commit: d533c7047501b21d68ab400ab84b0762bd3a21b2 | checkpoint: archived | archive: docs/plans/archived/007-programmer-mode-default-on.md

交付提交已在 `main` 祖先链中。复核后的默认值规范已在 `main`，内容散列见复核记录。本仓复用产品主检出，未建立计划 worktree。旧 `plan-007-auto-input` 证据目录未见保留注册表记录，原始文件暂存待对账。

## 10. 待澄清事项

交付与归档完成。历史未注册原始证据目录待对账。
