---
plan_id: PLAN-020
status: executing
feature_name: Windows 离线笔画查字面板
author: [Codex]
created_at: 2026-12-03
updated_at: 2026-12-26
plan_revision: 1
current_step: 0
total_steps: 5
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md]
new_spec_components: [docs/specs/autoime/stroke-panel.md]
touched_goals: []
---

# PLAN-020 Windows 离线笔画查字面板

## 0. 变更摘要

从 PLAN-019 r1 拆出尚未验收的笔画查字。不发布旧候选窗检索页；改为类似 F2 表情选择器的专用面板，离线找字并在原光标处确认上屏。

## 1. 目标

不记字母码的用户也能用鼠标点选「横、竖、撇、点/捺、折」，在专用面板查看笔画序列和候选字；熟悉键位的用户可用键盘完成同一操作。以 `szszh` 查到并确认「凹」为固定样例。Windows 11 x64，沿用现有数据根、TSF 注册、安装器 AppId、锁定离线资源及学习格式。不是新输入方案、不增加全局热键，不改变 F2、正进行的拼音、斜杠、符号检索及表情的原行为。

## 2. 架构方案

语言栏具有独立的「笔画查字…」动作，仅中文空闲且可验证的可编辑光标可打开。复用表情面板的非激活弹窗、DPI、布局与宿主锚点模式，笔画面板拥有独立工具、序列、结果与键路。独立是交互状态和用户界面要求，不要求另建 HWND。查询由共享 Owner 使用包内笔画数据，提交在宿主原锚点一次完成。以 PLAN-019 r2 落地版本为实施基线，不依赖其未验收原型。

## 3. 技术栈

Windows 11 x64、TSF/Win32、C++ 候选窗口及共享 Owner、现有锁定 librime/Rime 资源、仓内 C++ 夹具和 PowerShell 宿主验收。

## 4. 需求分析与背景调查

- 2026-12-03 用户明确要求像 F2 一样的独立面板，并选择先交付符号检索。本计划先登记和设计，不随 PLAN-019 的 goal 自动执行或发布。
- 主检出基线 `7b343aba8005f824a06442424bbd3faef72080ce` 的[表情 Spec](../specs/autoime/emoji-panel.md)区分专用搜索、区块焦点和结果，且非激活保持编辑器焦点；[EmojiPanel](../../windows/ime/emoji_panel.h) 与 [CandidateWindow](../../windows/ime/candidate_window.h) 是可比照的实现，不更改表情自身交互。
- [PLAN-019](archived/019-windows-offline-stroke-and-symbol-lookup.md) 的历史 T-02 `b13178aefcc9139388db0671f7d9048965463c5c` 证明锁定字码 `szszh` 按原表顺序给出「冋、册、凹」，键表为 `h/s/p/n/z`。当时的宿主页没有可点击笔画键，真机曾出现失效，未通过离线验收。只移植已验证的资源处理或原编辑目标守卫，不继承原型的 UI，也不复用旧安装日志作为本计划通过证据。

## 5. 详细设计

- 入口：模式菜单为单独的「笔画查字…」，不经「插入符号…」数字选项。中文在组合、英文直输、密码/PIN、只读、禁用或锚点不可验证时，入口不打开且热键仍属原路径。
- 面板分为标题/简短说明、五个带文字与键位的可点笔画按钮、当前笔画序列和删除/清空控件、五字一页的候选区与翻页。默认焦点在输入区；`h/s/p/n/z` 直接录入，Backspace 删除，Delete 清空，Tab 在控件区间移动焦点，方向键移动区内焦点或候选，PgUp/PgDn 翻页，Enter 依面板焦点激活控件或确认候选，Esc 取消。鼠标与键盘更新同一状态。应清楚显示当前焦点和高亮，按钮不以颜色作为唯一辨识手段。不会把键串送进正文或拼音。
- 使用锁定 `stroke` 整码，按源表顺序去重，最多 64 笔，每页五项，保留 UTF-16 编码序列；空、非法、未命中和资源不可用各显示明确说明，不使用陈旧候选。禁止联网回退。
- 每次发布绑定编辑器窗口、TSF 上下文、焦点代次、光标锚点和快照版本；点击按钮和候选不激活面板，过期按压、Esc、失焦、改选区、切模式、查询重绘不允许写入失效目标。仅有效确认一次写入完整字符，不写入学习库。T-01 明确控件图与首个真机按键证据；同意面板方向并不等于老原型可验收。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | docs/specs/autoime/stroke-panel.md | 新增笔画面板独立入口、控件、查询、键路、焦点与提交规则 | 新特性按实际宿主复验 | AC-01、AC-02、AC-03 |
| SD-02 | modify | docs/specs/autoime/windows-daily-use.md | 链接笔画面板并区分符号检索和表情的行为 | 各入口无重叠 | AC-03 |

## 6. 测试设计

| ID | AC | 宿主/入口与观测结果 |
|---|---|---|
| V-01 | AC-01 | 在 WinForms 观察标题、五笔画按钮、序列、候选和可见焦点；鼠标点竖折竖折横与键盘输入 `szszh` 得到同序候选；鼠标及键盘分别只插入一个 U+51F9；未确认前正文为空。含 Delete、Backspace 和翻页。 |
| V-02 | AC-02 | C++ 查询、绘制命中、按键 preview/apply 和版本夹具，覆盖空/非法/未命中/资源不可用、`szszh`、实际分页码、非 BMP 字符、先按后失效/切焦/改选区、密码/PIN、只读、重复确认、不同 DPI 和工作区边缘。独立档对照 Rime 学习记录，只有原拼音控制可增加；检查点击不转移宿主焦点。新用例由 T-02 编写并接入。 |
| V-03 | AC-03 | 最新离线安装包锁定资源和实载文件核对；隔离 WinForms 与现代记事本实际断网重放 V-01 与 Esc/失焦反例，记录 Unicode、提交数及编辑目标；复验普通拼音、F2、显式符号检索和两档斜杠回归。在只读专用探针内另证实不可打开。 |

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | 用户不必进入普通候选页或记键码，能经专用入口看清控件；V-01 两种输入方式均找到并仅确认一次「凹」。 |
| AC-02 | work | V-02 可复验数据、画面、焦点、版本及无学习副作用；无效动作零写入。 |
| AC-03 | review | 实际离线通过 V-03 两宿主；独立复审对提交与失效反例和回归进行重放，审定规范。 |
| AC-04 | merge | 按复审版本合入，核验规范、归档并清理专用分支/工作树。 |

## 8. 执行步骤

开工前在当前工具登记任务 ID（若提供任务面板）。

- [ ] T-01 确定控件、键路及真机可行性
  - owner_stage: work。依赖 PLAN-019 r2 落地；基于 `emoji_panel.h`、`candidate_window.h`、`lang_bar_item.cpp` 与 `textservice.cpp`，把布局、焦点顺序、按键归属和 WinForms 初始查询真机证据写回 §9。若明确复现不能交互，先有界区分绘制、激活与路由。对应 V-01、AC-01。
- [ ] T-02 实现专用面板和查询提交
  - owner_stage: work。依赖 T-01。接入离线 Owner、键盘/点击和同锚点提交；新增 V-02 夹具及 SD-01/02，跑受影响的候选、表情和键路 fixture。对应 AC-01、AC-02。
- [ ] T-03 安装及双宿主离线验收
  - owner_stage: work。由仓内 Inno 脚本构建，按 V-03 核对资源和安装身份，串行隔离宿主，断网只在得到当次协作窗口后操作。对应 AC-01–AC-03。
- [ ] T-04 独立复审
  - owner_stage: review。审查当前修订、确切 commit、规范与 V-03；重放有效确认和失效反例。对应 AC-03。
- [ ] T-05 合入、规范核验与归档
  - owner_stage: merge。以 T-04 的确切复审版本为准，执行 AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-020 | plan_revision: r1 | outcome: pass | next: work（待 PLAN-019 r2 交付及本计划单独启动） | task_ids: T-01–T-05 | acceptance_ids: AC-01–AC-04

拟用 `D:/autostack/.wt/input-020/auto-input` 与 `codex/plan-020-dev`；开工时确认实际基线。不在本次修订中创建工作树或实现。PLAN-019 r1 原型保存在本地分支 `codex/plan-020-prototype`（`1ac7a5c5531abebc0a5ceafc5c1415163b2bd7d3`，父提交 `b13178aefcc9139388db0671f7d9048965463c5c`）；仅供提取实现和测试，不直接合入，也不作为本计划的验收证据。

2026-12-26 · stage: work · PLAN-020 r1 · T-01 设计与试验准备。用户授权继续未实现计划。PLAN-019 已交付，按独立仓 AGENTS.md 在唯一工作树 `D:/autostack/auto-input` 的 `main` 开发，调查基线 `4d39ac433b7460093f86c1af35ce50013f95b8f3`，保留原型分支。用户确定优先继续 020 和 028，030 仅暂存，未接入主分支。编排输出归 `D:/autostack/plan-artifacts/plan-020/auto-input/`。

控件从上到下为标题和关闭、序列和删除/清空、五个笔画键、五字结果、上页/页号/下页。Tab 循环序列 → 笔画 → 编辑 → 候选 → 翻页，方向键在组内移动，序列区按左右直接选字，回车确认。用独立面板覆盖非激活窗口整个客户区，不显示普通候选工具栏。受限工作区等比分栏，笔画名称与键位分行，序列过长显示尾部与总数，优先在光标下方、空间不足移至上方并夹在工作区内。Windows Owner 沿用 v3 离线查询，类型 3 为笔画，原型值 1 继续拒绝。V-01 要求先录 WinForms 实际按键、鼠标和提交证据，尚未通过。V-03 的安装及断网协作窗口另验。

本轮用户指定仅做隔离验证。安装和断网另约，不运行 T-03 的安装、断网步骤，不以暂存目录的结果代替 AC-03。锁定源 `windows/installer/stage/rime/` 的 `rime.dll` 与 `data/stroke.dict.yaml` 逐项 SHA-256 核对为 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B` 和 `0FE1C1C0673F3564F16DEB1F659A75F3AD6A43E5308165DCCFB63FD94864F631`，与随包清单相符。源表 111,480 行，最大 64 笔，一行含非法数字 6，按历史字码处理跳过。

隔离复验从仓根运行，预先构建 Debug 目标 `autoime_ime autoime_engine autoime_deploy autoime_fixture autoime_offline_lookup_fixture`，再执行 `pwsh -NoProfile -File windows/ime/tests/prepare-host-helper.ps1`。以 `pwsh -NoProfile -File windows/ime/tests/run-plan020.ps1 -Scope WinForms -Case StrokeKeys -OutDir <独立输出目录>` 验证 T-01，以单独输出目录运行 `-Scope Native`、`-Scope WinForms` 和 `-Scope Notepad` 核对 T-02。宿主只使用同构建暂存 DLL、隔离档案、临时文档，记事本启动独立进程，拒绝复用日常窗口。

2026-12-26 · 实现 `0d65568` 接入语言栏菜单、独立控件、只读离线查询和同锚点提交，配套 SD-01/02。`471bbd2` 的隔离编排 `compiled1` 功能通过，16 个原生用例共 689 个断言，覆盖绘制与命中、同页版本、模拟编辑器、真实词典与共享引擎、同档学习正反例。12:15:47 两次确认空闲后从 `7adc9df` 复测，`native2` 通过，笔画提交 3.148 s、独立学习对照 1.653 s，单例均符合门槛。WinForms 和独立记事本的实机键盘就绪均未通过，尚无从菜单开始的 V-01 证据。按用户安排，保留实现及隔离检查，不提前签收依赖该证据的 T-01/T-02。见[续作与隔离验证](../reports/windows-resume-20261226.md)。

stage: work | plan_id: PLAN-020 | plan_revision: r1 | outcome: host_blocked | status: executing | worktree_path: D:/autostack/auto-input | branch: main | task_ids: T-01 T-02 open, T-03 deferred | acceptance_ids: AC-01–04 pending | next: 核对双宿主真实逐键和点击证据，另约 T-03 安装及断网

## 10. 待澄清事项

T-01 确定面板控件图和狭窄工作区布局；面板设计与实际落地分开验收。当前未安排本计划的实机验收窗口。
