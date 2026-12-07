---
plan_id: PLAN-019
status: archived
feature_name: Windows 离线符号面板（F4）
author: [Codex]
created_at: 2026-12-02
updated_at: 2026-12-07
plan_revision: 3
current_step: 6
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/input-preferences.md]
new_spec_components: [docs/specs/autoime/symbol-panel.md]
touched_goals: []
---

# PLAN-019 Windows 离线符号面板（F4）

## 0. 变更摘要

采用与 F2 表情面板同源的独立非激活界面实现离线符号面板（**r3**）：候选时按裸 `F4` 或点击候选窗顶部工具栏 `Ω` 图标展开，空闲时按 `Ctrl+Shift+F4` 或语言栏右键「插入符号…」打开，支持 5 个分类页签与实时离线名称/分类检索。`r2` 的右键 6 项菜单 + 候选页检索在 2026-12-07 实机预跑中因 `WM_KEYDOWN` 触发经典 Edit 失效而关闭，按用户决定废弃该 UX；笔画查字面板仍归 [PLAN-020](../020-windows-offline-stroke-panel.md)。

## 1. 目标

在离线 Windows 11 x64 环境下，经 `F4` 符号面板快速浏览或搜索找到「、」（`dunhao`）、「∫」（`jifen`）及 Rime `symbols.yaml` 201 个官方分类符号并一次准确上屏。支持与 `F2` 表情面板原位互切、`Esc` 收起恢复原拼音候选，并保持编辑焦点不丢失；敏感/密码/只读/禁用上下文拒绝打开，程序员模式字面 `/` 与 `auto/shell` 保持原样，不写入学习库。

## 2. 架构方案

复用 `CandidateWindow` 非激活弹窗、工具栏与 `EmojiPanel` 交互模式新增 `autoime::SymbolPanel`：内置 5 分类离线符号目录（`shared/resources/symbol_catalog.inc`），并在非空查询时通过共享引擎 `OfflineLookupCache`（`LookupKind::kSymbol`）融合官方 `symbols.yaml` 分类结果，不调用拼音键路或写入用户学习库。

## 3. 技术栈

TSF/Win32、C++ 共享引擎与候选窗、librime 1.13.1、锁定 Rime YAML、Inno 安装器、PowerShell 与 Windows 夹具。

## 4. 需求分析与背景调查

- 用户原授权覆盖 PLAN-019 的独立工作树、实施、复审与合入清理；2026-12-03 明确选择先交付符号检索，笔画另立独立面板计划。只调整产品范围和对应的字例归属；原焦点、兼容、实装双宿主、离线和独立复审要求不变。用户此前授权更新安装、隔离专用窗口和有界断网回放；安排实际人机协作窗口后再断开外网。
- 主检出基线 `7b343aba8005f824a06442424bbd3faef72080ce`；[PLAN-018](018-windows-word-and-sentence-quality.md) 提供拼音和短句回归，用户要求程序员模式保留字面 `/` 与 `auto/shell`。
- [菜单](../../../windows/ime/lang_bar_item.cpp)、[候选提交](../../../windows/ime/textservice.cpp) 和[键路](../../../windows/ime/key_router.cpp)提供显式常用符号及斜杠基线；[日用规范](../../specs/autoime/windows-daily-use.md)与[输入偏好](../../specs/autoime/input-preferences.md#4-标点优先级)为当前约束。`b13178aefcc9139388db0671f7d9048965463c5c` 已实现 `symbols.yaml` 查询与旧 Owner 的兼容拒绝；实机输入范围错误的修复在工作树中，§9 记录安装和探针。`r1` 的双项安装、样例和旧入口结果不是 `r2` 通过证据。

## 5. 详细设计

- **入口与切换**：候选窗顶部工具栏提供 `Ω` 按钮（`符号（F4）`）；候选窗可见或任一面板已展开时，裸 `F4` 打开/收起符号面板（与 `F2` 表情面板支持原位直接互切）；无候选空闲时，`Ctrl+Shift+F4`（TSF `PreserveKey`）或语言栏右键菜单「插入符号…」直接打开符号面板；无候选且无面板时裸 `F4` 放行给宿主。密码/PIN、只读、键盘禁用或焦点上下文不可用时拒绝打开。
- **分类与检索**：底部 5 个页签为「常用」「标点」「数学」「序号」「图形」，默认打开「常用」，符号区采用整齐对齐的 6 列卡片网格与整行视口（无半截截断行）。高亮「当前候选行」并在每格左上角显示 `1`–`6` 候选号：支持 `PgUp`/`PgDn`、`,`/`.`、`-`/`=`、`↑`/`↓` 切换当前行、`1`–`6` 直接选词、`Space`/`Enter` 或左键单击提交、首次方向键立即移动；顶部输入行实时过滤内置目录并融合共享引擎 `symbols.yaml` 官方分类词条，`Backspace` 退格、`Delete` 清空、`Ctrl+V` 粘贴、`Tab`/`Shift+Tab` 切焦、`Esc` 取消。
- **文本提交与锚点守卫**：打开面板时绑定活动上下文、HWND 焦点代次和原选区锚点；组合中打开且选中完整候选项时，随候选一起提交并仅对候选学习；空闲提交直接写入原锚点一次，不写学习库；切焦、选区变化、切模式或终止组合自动清理面板且无正文副作用。
- **兼容与优先级**：保留程序员模式字面 `/`、`auto/shell` 与 `--` → `——` 候选；保留 `F1` 分词与 `F2` 表情原行为。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | docs/specs/autoime/symbol-panel.md | 记录 F4 符号面板入口、5 分类、离线检索与提交守卫 | 与表情面板规范同源可复验 | AC-01、AC-02、AC-04 |
| SD-02 | modify | docs/specs/autoime/windows-daily-use.md | 记录 F4 符号面板及与表情面板互切规则 | 日用入口准确 | AC-01、AC-02、AC-04 |
| SD-03 | modify | docs/specs/autoime/input-preferences.md | 记录独立符号面板与 Rime/程序员斜杠优先级 | 不能抢路径键 | AC-03、AC-04 |

## 6. 测试设计

| ID | AC | 工作入口与可观察结果 |
|---|---|---|
| V-01 | AC-01 | 核对 DLL、Owner 和安装包锁定资源。在隔离目录走真实菜单，六项可见、无笔画入口；经 6 或点击进入符号检索。`dunhao`、`jifen` 各确认一次，实际正文分别为单个 U+3001、U+222B；`sx` 分类保序分页。 |
| V-02 | AC-02 | 隔离档案对照确认、旧页鼠标、Esc、切焦、光标变化、密码/PIN、只读、禁用和资源不可用。仅有效确认写入原锚点，失效无提交，焦点和其他窗口正文不被改写；重启后学习条目不增，五个旧快捷项均可选。用候选窗口/范围/TSF 夹具覆盖不能安全注入的反例，并保留真实宿主反例。 |
| V-03 | AC-03 | `autoime_fixture.exe` 的 `programmer_mode_punctuation`、`idle_keys`、`candidate_click_version`、`emoji_panel_catalog_keys`，及 `host-acceptance.ps1` 两档。开启档空闲 `/` 直出且无检索、`auto/shell` 原样；关闭档 `/`、`/bd`、`/sx` 和普通拼音按 T-01；F1、F2 不串路。 |
| V-04 | AC-04 | 构建、安装并核对最新包；断网时在隔离 WinForms 和现代记事本串行执行 V-01、V-02 代表反例、V-03 两档及普通拼音/PLAN-018 短句 `配置容器镜像测试ROS 2接口`。实载模块、Unicode、提交数、焦点、原锚点、实际离线和可恢复联网分别记证。实际回放串行 STA，每例不超过 10.000 秒（含准备/清理）；另记操作者等待和网络准备，不以联网或直接 TSF 夹具冒充真实离线宿主成功。 |

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | V-01 两符号精确一次上屏；资源身份、菜单六项、无笔画入口和确切键路可复查。 |
| AC-02 | work | V-02 对照通过，失效零提交，焦点、学习隔离及原快捷项正常。 |
| AC-03 | work | V-03 两档通过，字面斜杠、路径、普通拼音及现有功能不回退。 |
| AC-04 | review | 独立复核当前精确 commit 与 V-04 两宿主证据；复放一个失效反例与两档斜杠，核对 SD-01/02。 |
| AC-05 | merge | 仅合入复审通过版本，核验主线规范/回归，更新路线、归档并安全清理。 |

## 8. 执行步骤

若当前工具提供任务面板，开工前登记任务 ID。

- [x] T-01 冻结符号资源及既有键路
  - owner_stage: work。沿用 `r1` 中未改变的锁定资源、只读查询机制和基线键路观察，详见 §9；这不豁免 `r2` 的 V-03/V-04。对应 AC-01–AC-03。
- [x] T-02 将交付查询限为符号
  - owner_stage: work。保留可恢复原型，收窄新增产品查询与夹具；兼容回退、资源、分类和 UTF-16 顺序/分页、隔离无学习通过夹具。实际菜单和上屏仍属 T-03/T-04。对应 AC-01。
- [x] T-03 实现 F4 符号面板、规范与定向夹具
  - owner_stage: work。依赖 T-01/02。实现 `SymbolPanel`、`symbol_catalog.inc`、工具栏 `Ω` 图标与 `F4`/`Ctrl+Shift+F4`/「插入符号…」入口，更新 SD-01–03，通过 10 组定向夹具与 4 项离线查询夹具。对应 AC-01–AC-03。
- [x] T-04 打包安装与实机体验验收
  - owner_stage: work。依赖 T-03。生成 r3 离线包，安装核对身份后完成实机 F4/Ctrl+Shift+F4/Ω/搜索/提交验收。对应 AC-01–AC-04。
- [x] T-05 独立复审
  - owner_stage: review。复核精确修订、实装包、证据和规范。对应 AC-04。
- [x] T-06 合入、核验主线与归档
  - owner_stage: merge。复审通过后合入、验证规范和受影响回归、更新路线并归档。对应 AC-05。

## 9. 复审记录

stage: merge | plan_id: PLAN-019 | plan_revision: r3 | task_ids: T-06 | acceptance_ids: AC-05 | outcome: pass

- 已以 `--ff-only` 合入 `main`（`cb2d92ac04f0078695feafd6d204e437e983218a`），归档至 `docs/plans/archived/019-windows-offline-stroke-and-symbol-lookup.md`，同步更新 `docs/ROADMAP.md` 与 `docs/design/05-auto-input-windows.md`，清理工作树 `D:/autostack/.wt/input-019/auto-input` 与分支 `codex/plan-019-dev`，并保留 `codex/plan-020-prototype`。

stage: review | plan_id: PLAN-019 | plan_revision: r3 | task_ids: T-05 | acceptance_ids: AC-04 | outcome: pass | commit: cb2d92ac04f0078695feafd6d204e437e983218a

- 核对 `windows/ime/` C++ 源码零 `r2` 残留（`ChoiceEditProc`/`LookupView`/`LookupKey`/`kSymbolMenu`/`kLookup`），将 `windows/ime/tests/host-acceptance.ps1` 中废弃的 `r2` 右键菜单测试基线恢复至 `7b343ab`，并对齐 `docs/specs/autoime/windows-daily-use.md` 与 `docs/specs/autoime/symbol-panel.md`；`git diff --check 7b343ab..HEAD` 无缺陷，零 C++ 改动，已验 `3c3cfe1` Release 产物有效。

stage: work | plan_id: PLAN-019 | plan_revision: r3 | task_ids: T-03,T-04 | acceptance_ids: AC-01–AC-04 | outcome: pass | commit: 3c3cfe1

- Release 构建（`windows\ime\build.cmd`，`MultiThreaded` 静态 CRT）：27/27 通过，0 错误。
- 10 组定向 `autoime_fixture.exe` 用例（`idle_keys`、`emoji_panel_catalog_keys`、`symbol_panel_catalog_keys`、`symbol_panel_window_render_click`、`candidate_click_version`、`candidate_window_render_click`、`candidate_layout_wrap_narrow`、`diagnostics_payload_free`、`programmer_mode_punctuation`、`tsf_segment_commit`）：64 用例、334 检查、0 失败（`296.319 ms`，`D:/autostack/plan-artifacts/plan-019/r3-release-focused.log`）。
- 4 项 `autoime_offline_lookup_fixture.exe` 模式（`installed`、`failures`、`wire`、`learning`）：4/4 PASS（`learning`: `fresh=0 ordinary_pinyin=1 after_lookup=1`，`D:/autostack/plan-artifacts/plan-019/r3-offline-lookup-fixture.log`）。
- 离线 Release 安装包（`D:/autostack/plan-artifacts/plan-019/r3-package-build.log`，15 项锁定引擎文件校验通过）：`AutoInput-Setup-x64.exe` SHA-256 `EC2E3656887C660D112CA7C061A22333FBE5C5736B1919F6F8BC5597288FA8CE`，`autoime_ime.dll` SHA-256 `085B69BABC2088835B7A0447B5CDC2AFDC09D79E272BFFE44DEE6D78A84EB9A9`，`autoime_engine.exe` SHA-256 `EC0CEA7787CFC0001769B924DEF254D339FD5F47220AB7A9EB6A05437383BBA3`。
- 用户已在 Windows 11 x64 完成原地升级安装（`D:/autostack/plan-artifacts/plan-019/install-r3-inno.log`：`enable-user-list.ps1` 退出 0、`verify_registered.exe` 退出 0、`Need to restart Windows? No`），实装 `C:\Program Files\AutoIME` DLL/Owner 哈希与安装包逐字节一致；用户实机验证 F4 符号面板、6 列整齐网格、首次方向键即时移动、当前候选行 `1`–`6` 选词及 `PgUp`/`PgDn`/`,`/`.` 切行均正常（「OK，现在新版的功能都能用了！」）。

- **2026-12-07 r2 实机预跑失败与 UX 改版决定**：用户安装 r2 后在交互桌面运行 `manual-lookup-smoke.ps1`（`Physical-ca0ea5b4597f40868d47ad8f7216438a`），`WINFORMS/Pinyin PASS`（`ROS 2`），但选 `6` 进入 `stage=2` 后无响应。`autoime-host.log` 第 84–87 行记录：`symbol lookup show stage=2 status=0 items=0 page=0` → `symbol lookup classic invalidation message=0x0100` → `symbol lookup close stage=2 reason=classic-keydown`。用户确认放弃「右键 6 项菜单 + 候选页检索」方案，改版为与 F2 表情面板同源的 **F4 专用离线符号面板**（`r3`），在 Windows 实现并验收后再切入 Linux 版。

stage: new | plan_id: PLAN-019 | plan_revision: r2 | outcome: pass | next: work/T-02,T-03 | task_ids: T-02–T-06 | acceptance_ids: AC-01–AC-05

用户确认先交付符号，笔画独立面板由 PLAN-020 承接。`r1` 的合同与历史回执完整快照：`D:/autostack/plan-artifacts/plan-019/PLAN-019-r1-contract-and-receipts.md`（SHA-256 `9C790CFEFF18112A55D66E87C7DDBE97BE5F79AB8AC8B86271F560FE0570FEBC`）。T-02 提交 `b13178aefcc9139388db0671f7d9048965463c5c` 加上同目录 `PLAN-019-r1-pending.patch`（SHA-256 `2C4180F0F0DC6ADA74BBC5E6233614A50ED2CDD8F0F65CFE7D013DB13E0CE7DB`）可恢复拆分前代码，反向 apply 检查已通过。`r1` 的实装、产品路径、规范和双项 fixture 判定为历史材料，不再是 `r2` 放行证据；下面的 `r1` 记录仅作回溯。

stage: new | plan_id: PLAN-019 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-06 | acceptance_ids: AC-01–AC-05

拟用实施工作树 `D:/autostack/.wt/input-019/auto-input`，分支 `codex/plan-019-dev`。开工核对实际基线、依赖和工作树，完成实施后进入复审。

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 1 | from: drafting | to: work | status: executing | outcome: pass | worktree: D:/autostack/.wt/input-019/auto-input | commit: 7b343aba8005f824a06442424bbd3faef72080ce | next: work/T-01

授权见 §4，实施、复审和合入依同一授权执行；本条仅为开工登记。

stage: work | plan_id: PLAN-019 | plan_revision: r1 | task_ids: T-01 | acceptance_ids: AC-01–AC-03 | outcome: design_frozen | commit: 7b343aba8005f824a06442424bbd3faef72080ce | next: work/T-02,T-03

已核对实装锁定资源和 DLL；资源结构样本 `baseline-resource-shape.json`：111,479 条合法笔画记录、104,117 个整码、最大长度 64，另有上游一条不受支持的 `6` 混码，不入索引。基线隔离 fixture 4 项、102 检查零失败；另按已安装二进制跑 WinForms 快捷符号与焦点（13 检查），WinForms 与记事本 ContextOn（外层 7.326 s / 8.567 s，均零失败）。实装 Owner 关闭程序员模式，空闲 `/` 的预览为「、」，`/bd` 为「、」，`/sx` 为「±」，均由 Rime 形成候选而非直接提交；`nihao` 预览「你好」。ContextOff 双宿主及 F1 实装回归留在 T-03/T-04；基线串行准备的记事本余留非测试页，守卫阻止了后续接管，不把未运行算作通过。键序、只读 Owner 和失效策略见 §5。原始证据：`D:/autostack/plan-artifacts/plan-019/baseline-*`。

stage: work | plan_id: PLAN-019 | plan_revision: r1 | task_ids: T-02,T-03 | acceptance_ids: AC-01–AC-03 | outcome: partial | next: work/T-03,T-04

T-02 已通过锁定资源、新旧 Owner 及资源故障夹具。四个隔离外层用例分别为 1.104、0.688、1.904、0.926 秒，均零失败；覆盖 201 个符号分类、精确笔画顺序、非 BMP 字符、分页、活跃会话不变、故障恢复及旧 Owner 拒绝扩展后继续拼音。T-03 代码已接入，Release 候选窗、程序员模式、空闲键、候选版本、表情方向回归合计 155 检查零失败，外层 0.262 秒。新增候选窗实矩形检查状态页、旧鼠标版本、无激活与五个常用项。SD-01/02 已在实施树补齐，未写入主线。

离线包已通过构建及 15 项资源哈希校验：SHA-256 `A742FC2F83D29E06E9C7CF74A7A4DFE8F7705A2C953F663F82FA9D03349C3D58`，待验 DLL `1D34E3D2755765407A53AD2B732B2CDD2B117B3C4FB93D541D1A321878BD2708`。用户已同意升级和断网回放；实装、双宿主、学习数据与回放耗时仍需实际验收。证据目录 `D:/autostack/plan-artifacts/plan-019/`。

stage: work | plan_id: PLAN-019 | plan_revision: r1 | task_ids: T-03,T-04 | acceptance_ids: AC-01–AC-04 | outcome: partial | next: work/T-03,T-04

首个离线包已安装：注册核验 `registered=1 enabled=1 path_matches_expected=1`，版本 `0.3.18.0`，安装后 DLL 与该包一致。新版 WinForms 串行预跑未通过 AutoIME `ros` → `ROS 2` 就绪探针，未执行新菜单或记事本用例；尚未断网。实装日志显示已连接隔离 Owner，但三次探针正文均为空。独立禁用输入法的 WinForms 探针在坐标命中 Chrome 时拒绝点击或注入，未能排除桌面前台问题。证据见 `install-verified-at.txt`、`Smoke-WinForms-Stroke*.log`、`probe-scratch-keys.ps1`。随后已修订代码：可重入调用后的候选版本复核、按键重复锁、先订阅再捕获锚点及同步写入前的权限、输入范围和光标复核。该修订已编译；5 项原生 fixture、155 检查零失败，需以新包重做实装验证。

stage: work | plan_id: PLAN-019 | plan_revision: r1 | outcome: blocked | worktree_path: D:/autostack/.wt/input-019/auto-input | branch: codex/plan-019-dev | base_commit: 7b343aba8005f824a06442424bbd3faef72080ce | code_commit: 未提交 | dependency_revisions: AutoLang c45ff2b569dc1002715c632e9695f461aeedab7b, librime 1.13.1 / Weasel 0.17.4 | task_ids: T-03,T-04 | evidence: 下列构建、夹具与双宿主诊断 | blockers: 真实桌面键盘投递尚未建立 | next_responsible_role: 用户协助确认专用窗口收键，随后实施继续

以下路径相对本计划证据目录 `D:/autostack/plan-artifacts/plan-019/`：

- 更新包（取代前包）SHA-256 `4D8FC905DB15F26BD703829FECD6BFFB9E4B01800AB91DFB2E342BC98BAD248E`。静默升级 `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS` 退出 0，四个安装后动作退出 0。`verify-guards.log`（`E87898F882B937ABF8C3D8F08FFC3C193E80A3D40F861FD9EBD262CD5A799742`）确认原生 DLL 版本 `0.3.18.0`，`registered=1 enabled=1 path_matches_expected=1`。实装 DLL `3F7739CB321E1C39B91ABE6C7B3A0F892ED3FB5C35E5A873265EC422A53E885D`，实装 Owner `AD1301B22B495495E0DB507A6DD702E258D63EBF38CC15DFF3BC0953DAB28FD4`，均与暂存文件一致。
- Release 原生定向 fixture 5 项、155 检查零失败，0.237 秒；`release-fixture-guards.log`（`139446BBEF99EABD1FE929DFC6D037C6886DD0F695DB8FA74B839A1FD254ACD3`）。完整 fixture（显式设置锁定 DLL、共享目录和仓内资源）63 项、4,956 检查，`remote_engine_session` 唯一失败：遗忘 `sd` 学习项后首选不是「是的」。`release-fixture-all-pinned.log`（`AD17CF2156BF4F39860BED4E35F2AC88237B5B9383B2DADB15067DA922608547`），退出 5，外层 80.767 秒；未改夹具 + 既有主检出 Owner 同一断言失败（`preplan-remote-session.log`，`47C75E843FE299A6445F36AC96E279806716D9DD320EB060394DE8AA534379A2`，外层 13.837 秒、退出 5）。属原有对照红灯，不算全量通过。
- `autoime_offline_lookup_fixture learning <实装模块目录> <实装资源目录> <全新档案>` 对照原始 Rime 学习库备份：0 条 → `nihao` 确认「你好」后 1 条 → 多类查询与干净重启后仍 1 条且完整记录不变，`ni hao \t你好\tc=1 d=1 t=1`。Release 外层 7.120 秒、退出 0（`release-learning-integrated.log`，`59E1BEBBCAF8F217938EFA034B21E83CC668B7DE4B610D49BBB4315B406D6094`）。注入同条目的额外学习作灵敏度对照，虽总数未变仍检测到计数 `c=2`。这证明查询层隔离，不替代 TSF 上屏或 V-02。
- 实装 WinForms 预跑校验了锁定资源与隔离 Owner，`ros` 就绪探针三次正文均空，未进入菜单；外层 3.960 秒，退出 1（`Smoke-WinForms-Stroke.log`，`B7F9A35AFCDE05978A6C1D5EDE20D7D1E6833D26E387BB5B499ABF1B83BE73B8`）。独立人工 WinForms 探针 110.14 秒到期，记录一次控件聚焦通知、零键事件；视觉可见性及是否实际输入未获确认（`manual-scratch.log`，`70A78BCB9971F551A22BE95B4C9BF7D12C9FA812AD096DAD5CA12821A1FC75F7`）。脚本已加强每次试输前的所属 HWND 与前台焦点检查，PowerShell 解析及 `git diff --check` 通过。
- 单跑实装记事本预跑：识别新进程 PID `23424`、专用标题、前台、唯一正文哨兵与编辑焦点；发出清空键后哨兵未清空，清理关闭键也未生效，安全保留该专用页，未进入菜单。`SmokeNotepad-Notepad-Stroke.log`（`4D1A49CB78008D46B0584FC5294C6267C9458C0CF8520CC5A4D31A800295E3B4`），14 检查、2 失败、外层 3.378 秒、退出 1。未触碰其他记事本文档，未改网络。以上属于前置诊断失败，不能据此判定检索功能的实机结果。

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 1 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: 7b343aba8005f824a06442424bbd3faef72080ce（基线，实施未提交） | next: user

stage: work | plan_id: PLAN-019 | plan_revision: r1 | task_ids: T-02,T-03,T-04 | outcome: partial | commit: b13178aefcc9139388db0671f7d9048965463c5c（仅 T-02） | next: 用户桌面启动联网预跑

- 二次人工探针采用进程内 TSF 激活，`HRESULT=0`，实际收到 4 个键事件并把 `ros1` 提交为 `ROS 2`，窗口在 4.42 秒自动关闭（`manual-scratch-local.log`，`7764A5D3421842D898A78846C5F1BD212768A22C75A39F9173A83A69C35D93FE`）。这证明专用 WinForms 可接收实体按键且新版拼音可提交，不证明新检索通过。随后自动 WinForms 预跑仍在三次空正文处失败，3.820 秒、退出 1；本次日志替代同名先前原始日志（当前 `Smoke-WinForms-Stroke.log`，`FE09FD8C615BAD41788EAD339346453E5E122C73CAA9E207B5D1370215D9B843`）。
- 更新包上的 `autoime_offline_lookup_fixture` 已补跑 `installed`、`failures`、`wire`（实装 Owner）、`legacy`（原主检出 Owner），外层 0.152、0.087、0.435、0.372 秒，均退出 0（`guards-final-lookup-summary.log`，`23DA1FA4E2B1C3382DFD2DFF9222C9DB21AF927BD7D72E25D82A780642ED1EC9`）。独立引擎单元提交于计划分支；TSF 接入、宿主脚本与规范变更仍在工作树。

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 2 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: b13178aefcc9139388db0671f7d9048965463c5c（T-02） | next: user

本轮尚未收到桌面启动器的回执；不重跑已确认失效的代理前台注入，不启动断网、复审或合入。

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 3 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: b13178aefcc9139388db0671f7d9048965463c5c（T-02） | next: user

连续三轮未取得交互桌面联网预跑的回执。保留实施树、安装版和测试证据；目标停在 T-03/T-04，不代表已验收或已合入。

stage: work | plan_id: PLAN-019 | plan_revision: r1 | task_ids: T-03,T-04 | outcome: partial | commit: b13178aefcc9139388db0671f7d9048965463c5c | next: 隔离自动收键诊断

用户已从 Windows 交互桌面启动 `desktop-smoke.cmd`。`Desktop-5d4a95937e784757ac49322c7f52b9d7/Smoke-WinForms-Stroke.log`（`F56AF81AAB1D794E792560650456DF7EAA996B30A02B7946116C01C7ACD8E8F6`）：实载候选 DLL 校验前的包身份、资源哈希与 TSF 激活检查正常；三个 `ros` 尝试正文均空，3.586 秒，9 检查 1 失败，退出 1。未跑到菜单或记事本。直接桌面启动未解决自动投递，旧的用户等待条件已解除，仍需定位驱动差异。独立 WinForms `Application.Run` 无 IME 控制探针首次匹配前台和焦点、第二个定时周期前丢失，安全地未注入；不能据此判断各 API 是否投递。

无 IME 的专用 WinForms `Application.Run` 对照 `diagnose-replay-keys-v7.log`（`2899D6DE0F8E862A29CEC80D849E5BBDEF4063525613A289ECE207E7D9014F76`）：匹配前台窗口及原生编辑焦点；`SendInput` 的虚拟键、扫描码和由后台线程提交的 170 ms 按键共 6 个带标记事件全部被低级观察器看到，观察到的后续钩子均返回 0，但无对应编辑框 KeyDown/KeyUp，正文仍空。`keybd_event` 与 `SendKeys` 也未投递；专用窗口定向的消息队列正对照出现 `DOWN Z`（不用于验收）。FilterKeys 已读取但未更改，启用位未置位。窗口探针 1.168 秒；进程退出 0 仅表示诊断完成。新建 `manual-lookup-smoke.cmd`，已验证 PowerShell 语法和 C# 绑定，不调用模拟输入，只手动验证联网专用 WinForms 上屏四项；无回执前不得宣称通过或断网。

stage: work | plan_id: PLAN-019 | plan_revision: r1 | task_ids: T-03,T-04 | outcome: needs_fix | commit: b13178aefcc9139388db0671f7d9048965463c5c（T-02） | next: 定位类别页退出并重跑联网预跑

- 联网实体操作 `Physical-f04814d633d54f0d84a600fcdaac069a/manual-lookup.log`（`743318DCDFBD2224D43083D04D79393432233B7A7FB48F060F9F4A7FBCCDD975`）仅通过 WinForms `ROS 2`（8.729 秒，TSF 激活 0）；用户报告下一项上屏「数字时钟」而不是「凹」。同 PID `20868` 的宿主日志记录：23:34:38 菜单前台与焦点仍在编辑器、渲染 7 项；23:34:41 渲染 0 候选的类别提示页；23:34:43 进入普通拼音组合；23:35:00–15 同样顺序重复。失败发生在类别提示页已打开之后，不是未打开任务栏菜单或数字未进入类别。未运行符号和记事本，不计入 V-04。
- 用户补充：看见 1–7 号候选菜单，但选 6 后未感知检索持续，仍是普通输入法状态。上述宿主日志证明发生布局而非已完成绘制或持续可见。
- 对同 SHA-256 的旧实装 DLL 与构建对象独立核对：`OnTestKeyDown` 可预判检索吃键，实际 `OnKeyDown` 再做 `SameSymbolTarget`，失败仍可把同一键放入普通路由；定时器、经典 Edit 消息和 TSF 编辑通知也可在期间使类别失效。证据不能判定首次关闭由哪个分支触发。当前工作树保留该键的预判所有权至匹配的应用或抬起，失效不回落拼音；增加不含正文、键码及查询的关闭原因和候选发布状态，宿主脚本区分真正检索和普通候选。
- 诊断 `DirectTSF-c66ec7d0f5714bde95b9d30efdafdc76/manual-lookup.log`：`TF_GetThreadMgr`/独立档案激活后，前台 GUID 符合，直接 `ITfKeystrokeMgr` 回调却连 `ros → ROS 2` 正控制都不吃键（Test/Apply 皆 0），未到类别。取消该控制后的诊断 `DirectTSF-1521ac2e43914701b9f1d2c0b9ad72d4/manual-lookup.log` 又因专用窗前台失去而安全中止。两者退出 1，均非产品验收或根因证据。
- 当前 Debug 构建 3.137 秒。显式提供 `AUTOIME_RIME_DLL`、`AUTOIME_RIME_SHARED_DATA_DIR` 和资源目录后，`emoji_panel_catalog_keys candidate_layout_wrap_narrow candidate_click_version candidate_window_render_click offline_lookup_candidate_window tsf_segment_commit` 六组、222 检查、零失败；准备档案 6.488 秒，六组合计 0.463 秒，其中含新增真实 TSF 回调顺序反例的组 0.362 秒，外层 6.989 秒，退出 0（`debug-lookup-claim-pinned.log`）。前两次缺少准备环境，外层 0.137/0.125 秒，退出 5；未执行 TSF 组。尚未验证实装客户键路。

- 当前 Release 准备 8.372 秒、打包 34.959 秒（另有 AutoLang 任务，非全量测试）。包 SHA-256 `ED5C3234AF5AECE96EF30665D79B8889F96542E0E6FDAAF139CC594334837DE5`。获用户确认 UAC 后静默升级退出 0，含等待 76.125 秒，实装核验 0.040 秒。实装 DLL `76B6D31226D9532ED70855C93728ACE5D16B2360A4D360B03F933048A5060F68`、Owner `D9833E7D7703501856C5B4049D04B53DA38761DAC8FF216A23AB6E29E403CFF1` 均匹配包，原注册路径、CLSID、档案启用均正确。含无正文的 TSF 范围错误码、经典编辑消息种类和失效原因诊断。
- `ClaimSmoke-33470bc01c85488a88f7ecdcd03144b3/Smoke-WinForms-Stroke.log`：已核对 DLL 和三项锁定资源；本地 TSF 档案激活成功，但合成 `ros` 三次均未到编辑框，未执行笔画路径（9 检查／1 失败，外层 4.359 秒，退出 1，未进入记事本）。未断网，不能将这次基线输入投递故障归因于检索。

- 新实装联网实体预跑 `Physical-2eb79be2c9ed4391bca1f60d6456806e/manual-lookup.log`：物理 `ros → ROS 2` 通过（5.715 秒），用户报告点「插入符号…」无反应。PID `62952` 宿主日志 254364–254375 三次确认语言栏返回同一上下文及键盘焦点，随后同步编辑回调返回 `S_FALSE`，关闭 stage 0，未发布七项菜单。因此当前缺陷在新加的选择保护，不能混同于旧版类别出现后退出；日志未区分状态、键盘隔离、TSF 选区和范围属性的子检查。未运行记事本，未断网。
- 局部核查：经典 Edit 已用原生选区作光标锚，却还要求折叠 TSF 选区；是否为当前拒绝原因有待取证。Windows 文档要求通过 `GetAppProperty(GUID_PROP_INPUTSCOPE)` 取得所有者输入范围，而新增 guard 使用 `GetProperty`。以独立探针记录两类属性和原始 HRESULT，不记录正文、查询或键码。初次探针无前台；第二次线程内存在焦点但 `ITfThreadMgr::GetFocus` 返回 `S_FALSE`（`Physical-ed41c8264fa04f93856028bb1588c883` / `Physical-e451a0c070b247018457135ab9b53665`，分别退出 1 和 2），未观察到真实专用编辑器上下文。准备了等待真实前台的 `inspect-lookup-guard.cmd`，不注入按键、不改变网络或安装。

- 用户运行只读探针，`Physical-144139dc38c04d11af1e1ef7cc27e954` 和 `Physical-45a0450ea8b941599b72c560bcf31ccd` 得到相同结果：空文本及清空后，真实前台窗有正常折叠 TSF 选区、无 `TF_SD_READONLY`、键盘 compartment 未设置；`GetProperty` 返回 `E_FAIL`，`GetAppProperty` 和 `GetValue` 均返回 `S_OK`、`VT_EMPTY`。据此仅修改 PLAN-019 的范围读取，保留必需选区、只读、键盘禁用、密码/PIN、原生光标及提交版本检查。未知属性错误、歧义和异常范围数据仍拒绝。
- Debug 构建 4.465 秒，`debug-owner-scope.log` 六组、222 个 fixture 检查、零失败（另有 TSF 组内 15 个保护断言）。档案准备 6.954 秒、六组合计 0.430 秒、外层 7.518 秒；测试通过包含 CUAS 可复现的旧 API 拒绝和新 API 空范围对照、明确密码/PIN、读锁不符与损坏数据，不算实装宿主验收。

- Release 构建 5.884 秒、离线包 26.783 秒（`release-owner-scope-package.log`）；包 SHA-256 `5812E06A2D39A212AEA6A16C85F60018FC12660FAAEC60CC69644DFADC35F3D0`。用户授权升级，`install-owner-scope-inno.log` 记录安装成功、注册及档案启用脚本退出 0、无需重启。外层 `Start-Process -Wait` 在 Inno 日志关闭和安装进程退出后仍等待，已取消该等待，不能用其计时或退出码当成功证据。独立实装检查 0.156 秒（`install-verified-owner-scope.log`）：DLL `9B20C0BD01D35E6C35DCCC328C5F3876BB18AA33410DBD05D9B2B7B223D3414F` 和 Owner `A8D8B6859B615BF2FDC0B2729E518B22EF3A912C56D586CEE58E5A0F09D0E0FB` 均与包匹配，注册路径、档案启用和版本 `0.3.18.0` 正常。联网预跑工具绑定新 SHA。

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 4 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: b13178aefcc9139388db0671f7d9048965463c5c（T-02，T-03 未提交） | next: user

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 5 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: b13178aefcc9139388db0671f7d9048965463c5c（T-02，T-03 未提交） | next: user

stage: goal | plan_id: PLAN-019 | plan_revision: r1 | round: 6 | from: work | to: work | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-019/auto-input | commit: b13178aefcc9139388db0671f7d9048965463c5c（T-02，T-03 未提交） | next: user

拆分前的原型另保存在本地分支 `codex/plan-020-prototype`（`1ac7a5c5531abebc0a5ceafc5c1415163b2bd7d3`），其 `windows/` 快照与拆分前工作树一致。PLAN-019 不合入此分支，归档清理时保留此恢复引用，供 PLAN-020 单独提取。

stage: work | plan_id: PLAN-019 | plan_revision: r2 | task_ids: T-02,T-03 | acceptance_ids: AC-01–AC-03 | outcome: partial | next: work/T-03,T-04

- 符号索引、资源故障与恢复、201 个官方分类及分页通过隔离夹具。Release 的原始管道从同一连接拒绝保留 kind 1 后，kind 2 的 `dunhao` 正常（外层 1.296 s）；已有旧 Owner 二进制（SHA-256 `4DF152B8CC77787FB7C426FDAA228B61D9E7B3C42A134CDA8F6668AA113AB0CC`）拒绝扩展并继续拼音（0.590 s）。两例准备档案分别 9.231 s / 7.770 s，单列、不计入夹具外层。启动时因找不到 DLL 的两次准备失败也保留，后以显式安装版 librime 路径重测。Release 学习对照重新打开档案，原始备份行数 `fresh=0 ordinary_pinyin=1 after_lookup=1`，行内容保持不变，外层 7.252 s。Debug 8 组定向夹具 261 检查零失败。机器有并行构建，均非实装/宿主耗时验收。原始日志：`D:/autostack/plan-artifacts/plan-019/` 下 `r2-final-*`、`r2-release-wire-*`、`r2-release-legacy-*`、`r2-release-learning-*`。
- 现代宿主新增读锁锚点对照：不依赖宿主必定发 `OnEndEdit`，菜单键和确认再比较当前选区；写入前原有复核保留。增量构建 3.063 s；当前未安装的 Release 候选包 SHA-256 `233464FDC2F576D2A5B0697BB46D31E4400E8391F146483C5DD18D29BBCD709F`、DLL `ED8B8DB3E26BEB24A861378F574827F1C9957C5E968BCBDD321FC4D18EF63250`、Owner `CAB2DD5B3FD394C1BC70EDAE5BA0D4578DF2F2EBBC3B318B3D3D8D874DE7B6AE`；`r2-revalidate-caret-package.log` 46.4385502 s、退出 0，15 项锁定引擎文件通过校验。管理器及桌面管理器复用与当前安装逐文件相同的制品，制品身份记录 `ace_rev/auto_lang=56aced261a7fb3ad0c47583be608ac41ceabf9ec`，不是计划开工时所列 AutoLang 源码 pin，未用当前 AutoLang 工作树重建；未改管理器、打包脚本或共享资源。未绑定最终复审提交。
- 上述 Release 产品构建的定向验证（`r2-release-focused-4cd9867a77f742fe9395935af14e6481.log`）：档案准备 6.774603 s、原生 0.330176 s、外层 7.1773056 s，8 组（`idle_keys`、`emoji_panel_catalog_keys`、`candidate_click_version`、`candidate_window_render_click`、`offline_lookup_candidate_window`、`diagnostics_payload_free`、`programmer_mode_punctuation`、`tsf_segment_commit`）、261 检查，零失败、退出 0。先前误用环境过滤器实际跑了全量（`r2-release-caret-893bcb00814549b4931e764e50d15d24.log`）：63 组、4,968 检查、原生 108.395066 s、外层 108.5770162 s、退出 5；唯一失败仍是 `remote_engine_session` 遗忘 `sd` 后首选「是」而非「是的」，与 §9 的旧对照一致，见 `AUTOIME-FORGET-SIMPLIFIED-RANK-CHECK`。它不是全量绿灯；以上均不替代实装宿主回放。
- 用户已响应可以协作，旧测试记事本已关闭。2026-12-03 04:47:11（UTC+08:00）进程复核仅剩日用 Owner PID 9772（会话 1，安装路径，档案 `%LOCALAPPDATA%/AutoIME/rime`），先前 PID 41032 已不在；实装仍为旧 r1，注册路径核对通过。当前安装器升级会按映像名强制停止所有同名 Owner，`NOCLOSEAPPLICATIONS` 不能阻止；未启安装器、未停任何现存 Owner、未断网。实装双宿主与 ≤10.000 s 回放均待验。

stage: work | plan_id: PLAN-019 | plan_revision: r2 | outcome: blocked | worktree_path: D:/autostack/.wt/input-019/auto-input | branch: codex/plan-019-dev | base_commit: 7b343aba8005f824a06442424bbd3faef72080ce | code_commit: 74a9d212dbf61be25fbdb1089fbff3d1d9320536 | dependency_revisions: librime 1.13.1 / Weasel 0.17.4; unchanged manager bundle AutoLang 56aced261a7fb3ad0c47583be608ac41ceabf9ec / AutoUI 3db70f9dbc6da47d44d9e340280e9d72ce7becaf | task_ids: T-03,T-04 | evidence: r2-candidate-74a9d21-* | blockers: 日用 Owner 未退出，当前安装器会按映像名强制停止 Owner | next_responsible_role: 用户提供安全在线升级窗口，实施重新核验

- 候选工作树已冻结且干净。于该精确提交执行 Release 增量构建核对（1.0639525 s，零待编译项）和重新打包（29.3977278 s，退出 0，15 项锁定文件通过）；**本次候选**安装包 SHA-256 `F26AD0588E337F2AF372F51F1C681D3B4347F4CA798EA034894DAEA4078CC36D`，DLL `ED8B8DB3E26BEB24A861378F574827F1C9957C5E968BCBDD321FC4D18EF63250`、Owner `CAB2DD5B3FD394C1BC70EDAE5BA0D4578DF2F2EBBC3B318B3D3D8D874DE7B6AE` 与前次相同。`r2-candidate-74a9d21-build-package.log` SHA-256 `CD2AD9FCF2D954BAEF31AE0257DF45509428A48D3BF71DED2702920598200F91`。现装管理器的两个启动器、身份、源码和 provider 共 10 个文件与候选暂存逐项等哈希（`r2-candidate-74a9d21-manager-byte-compare.log`）。历史 `c45ff2b…` 为 r1 开工源码记录，不冒充此包制品来源；本次不重建或更换管理器依赖。包未安装。
- 该提交的 Release fixture 再跑 8 个指定组：档案准备 7.107278 s，原生合计 0.315762 s，外层 7.4629541 s，261 检查、零失败、退出 0。`r2-candidate-74a9d21-focused.log` SHA-256 `C28EEC38190B6AFCE920EF2C524B0AA68EF15F6D085D6E848FD83C870F92943E`。全量 `sd` 既有失败记录仍保留，不因定向绿灯覆盖。
- 内部静态复核（非 T-05）后，自动预跑有界等待异步 Owner HELLO，在同一隔离目标读取原文、确认新六项菜单事件及 Esc 后复读；任一不符不再送键。不以 WinForms 无关 `ros` 探针阻断符号用例，拼音单独验收。`host-acceptance.ps1` SHA-256 `FD4F4BB59B497CA5C45D3A76A94EBD8718F93FFC775E81693FDD4B8025AA053E`；按该文件名绑定的 STA helper 准备 0.8634084 s，嵌入源 `611D3A9C39CA22E380051FF812CFE2EC42E39FC766FC7F778AF14E84F79AA0EB`，程序集 `53266F7E4C310EB0FCD212211E8D0A7F1F5869E1FDFDAD0C01137A1787EF1664`。`r2-preflight-mock.log` 8/8 合成流程通过（原生探针逻辑 61.4942 ms，外层 0.5118396 s，退出 0），涵盖错误目标、错误档案、菜单事件过期、三个文本复读阶段和 Esc 未投递。不是 GUI 或宿主通过。
- 人工记事本脚本只观察，启动门要求真实实装凭据；先证实原哨兵、隔离 HELLO 和映射，再要求实体打开菜单、逐项查看及 Esc；`-Jifen` 要求实体点击结果。PS7 和 Windows PowerShell 静态解析通过，SHA-256 `CEA1EAC53398C1411F374B2F4A956C3EA3AA03C96B5D9A1242B905CB05BE784D`；WinForms `manual-lookup-smoke.ps1` `7AF94E358E86BFBCD807231F244974C46280A31AE3C46C3FE375253833ABAFF1`；串行 `replay-installed.ps1` `96C25B59422E369561CFD14DF2F8216630A7C1A85326830F04FF9012C0099D68`。均未实际回放；未生成 `install-r2.json`，Full/Review 仍在连续断网及恢复取证未建立时拒绝运行。
- 2026-12-03 04:57:11（UTC+08:00）只读复核确认日用 Owner PID 9772 仍在，实装 DLL 与 Owner 仍为 r1；没有启动安装器、关闭日用进程或更改网络。等无现存 Owner 的升级窗口后先核对登记与实载身份，再做双宿主联网预跑。笔画原型分支保留、不合入。

stage: goal | plan_id: PLAN-019 | plan_revision: r2 | round: 7 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: 74a9d212dbf61be25fbdb1089fbff3d1d9320536 | next: user

- r2 WinForms 人工预跑辅助脚本补强（候选代码及安装包未变）：使用新 64 位 STA 进程；修改设置前先读回隔离 Owner/路径；非写入预探针后以该进程的激活事件建立每例日志基线，核对菜单 → 空查询 → 单项命中、正文稳定、同焦点及恰好一次确认；拼音要求零查询确认。`manual-lookup-smoke.ps1` 新 SHA-256 `6F33C39BFBC82E91CB9DC97A998B57C589CC76847B9ADD3BA746B4E86ECCA17F`。从实际 AST 提取校验函数，7 个正反例全部符合（无查询确认的拼音、有效顺序，以及多余/缺失确认、错误顺序、重开菜单）；合计 17.033 ms、外层 0.0668181 s、退出 0。`r2-winforms-receipt-mock.log` SHA-256 `9455A7494B1647A37AE67284F66B68AAA7E7DB67EFD7F1E6CD333A8FFA1704B2`。未打开 GUI，未实装，未获得真实宿主证据。
- 2026-12-03 04:58:16（UTC+08:00）复核仍只有日用 Owner PID 9772，实装哈希仍是 r1，同一安全升级前置条件未满足。

stage: goal | plan_id: PLAN-019 | plan_revision: r2 | round: 8 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-019/auto-input | commit: 74a9d212dbf61be25fbdb1089fbff3d1d9320536 | next: user

- 2026-12-03 05:01:53（UTC+08:00）第 3 轮只读复核：日用 Owner PID 9772 仍为相同会话、可执行文件、档案及启动时间；未见安装进程。候选工作树仍干净，提交和候选包 SHA-256 未变，实装 DLL/Owner 仍为 r1。没有扩大现有授权来关闭进程、注销或更改网络。

stage: goal | plan_id: PLAN-019 | plan_revision: r2 | round: 9 | from: work | to: work | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-019/auto-input | commit: 74a9d212dbf61be25fbdb1089fbff3d1d9320536 | next: user

## 10. 待澄清事项

- 无。`r2` 阻塞项已由 `r3`（F4 专用离线符号面板）取代并在 Windows 11 x64 实机安装验收通过，本计划已归档。
