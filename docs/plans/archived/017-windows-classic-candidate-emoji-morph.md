---
plan_id: PLAN-017
status: archived
completion_kind: delivered
feature_name: Windows 经典候选窗与表情原位展开
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 6
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/emoji-panel.md, docs/specs/autoime/segment-selection-learning.md]
new_spec_components: []
touched_goals: []
---

# PLAN-017 Windows 经典候选窗与表情原位展开

## 0. 变更摘要

恢复用户截图所示的经典淡蓝候选窗、蓝描边和方形高亮。分词、忘记学习和表情图标移到同一窗顶部。打开表情时复用该窗、固定上部，原候选行的位置直接接表情网格，三个页签在底部。

## 1. 目标

- 普通态与表情态共用一个非激活 Win32 窗口、同一宽度、同一工具栏和输入行。固定左、上、右边缘，表情态向下展开，贴近工作区下沿时优先缩短滚动网格。
- 单击笑脸或候选窗内按 F2 切换。F1 同现有分词按钮和分词键位。Esc 或再次 F2 收起，回到原拼音、页码与高亮。
- 表情搜索沿用输入行的位置。展开时先保留拼音，开始键入时显示临时查询，取消后恢复拼音。底部依次为收藏、表情符号、颜文字，默认收藏。
- 保留 016 的数据、收藏、Unicode 提交和受保护的编辑上下文校验。当前设置里的组合快捷键继续允许从空闲态唤出。候选窗外的裸 F1、F2 留给宿主。

## 2. 架构方案

`CandidateWindow` 持有一个 HWND 并绘制共享外框、顶部图标和输入行。`EmojiPanel` 成为该窗的内容视图，负责搜索状态、表情网格和底部标签。TSF 前端继续保有组合、版本和目标编辑范围。正文提交沿现有完整候选和文本写入路径。

## 3. 技术栈

复用 Win32、TSF、GDI、现有 DirectWrite 表情绘制和 C++17。使用现有工作区裁切及 DPI 度量。离线表情索引和持久化格式沿用 PLAN-016。

## 4. 需求分析与背景调查

- 用户确认第一张与第三张为实施参考，并授权登记计划和重做界面。实现位于本仓 Windows 前端。仅供中间比较的展开初稿不登记。
- 基线为 main `fbb3dc7`。现有 [TSF 前端](../../../windows/ime/textservice.cpp) 先隐藏候选窗再展示 [表情窗](../../../windows/ime/emoji_panel.cpp)，导致顶部和输入位置改变。候选当前几何见 [候选布局](../../../windows/ime/candidate_layout.cpp)。
- 当前规范为 [Windows 日用基线](../../specs/autoime/windows-daily-use.md)、[表情面板](../../specs/autoime/emoji-panel.md) 与 [分词和学习](../../specs/autoime/segment-selection-learning.md)。

## 5. 详细设计

### 确认的两张实施图

普通输入。顶部是工具栏和拼音，下方为编号候选。

![普通候选，经典蓝边及顶部图标](../evidence/017/classic-candidate.png)

表情展开。沿用原外框上部，网格紧接输入行，底部三页。

![同窗向下展开，表情网格与底部标签](../evidence/017/emoji-expanded.png)

### 行为和几何

- 浅蓝底、蓝色外框、小圆角，当前候选使用方形实蓝底与白字。工具栏右侧固定分词、忘记学习和笑脸位置。不可用的图标弱化并拒绝点击，两个模式中各图标位置一致。
- 文本行使用同一个矩形呈现拼音或临时表情查询。两种状态使用同一个焦点绑定。点击、键盘和滚动命中由当前模式的矩形决定，跨模式的旧按压无效。
- 保留 Esc 取消、局部分词保护、整段候选加表情的原提交合同。中文组合期间的裸 F1 触发现有分词动作，表情态中不改变原组合。F2 只在有 AutoInput 候选或表情已打开时处理。无候选时组合快捷键仍按 016 偏好工作。
- 正常展开保持 x、y、宽度和共享区高度。工作区不足时限制高度并滚动内容。确实放不下输入与底部页签时用最小必要位移，退出后恢复原候选窗位置。

### 规范增量

| ID | 动作 | 目标 | 新规则 | 验收 |
|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/windows-daily-use.md` | 单一蓝框、顶部图标、原位切换和同源几何。 | AC-01、AC-02 |
| SD-02 | modify | `docs/specs/autoime/emoji-panel.md` | 共享输入行、底部页签、F2 和恢复合同。 | AC-02、AC-03 |
| SD-03 | modify | `docs/specs/autoime/segment-selection-learning.md` | F1 与既有分词动作等效。 | AC-03 |

## 6. 测试设计

| ID | 入口 | 预期 |
|---|---|---|
| V-01 | Debug 候选几何与原生渲染夹具 | 96/192 DPI 候选蓝框、顶部按钮、候选命中、窄幅和边缘；共窗切换前后的上部坐标相同。 |
| V-02 | Debug 原生表情窗夹具及 Windows 宿主探针 | 同一 HWND、宽度和原位顶部，F2 或图标展开、输入行中查词、底部页签、Esc/F2 回到原状态，旧点击不提交。 |
| V-03 | 键路和历史宿主/引擎用例 | F1 与分词行为一致，候选窗外 F1/F2 让回宿主，原有英文、命令及路径、收藏、完整 Unicode、局部和过期目标检查保持通过。 |

## 7. 验收标准

| ID | owner_stage | 可核对结果 |
|---|---|---|
| AC-01 | work | 两张确认稿的框体、顶部布局及表情内容层级可辨，100%/200% 布局和命中一致。 |
| AC-02 | work | 同窗切换在可用空间内保留左上、宽度和输入位置，取消后复现原候选。 |
| AC-03 | work | 裸 F1/F2 的上下文边界、现有组合快捷键、Unicode 和学习回归通过。 |
| AC-04 | review | 在冻结源码上复核图稿、焦点、切换、编辑结果与三份规范。 |
| AC-05 | merge | 经交付授权后合入并归档，确认两张设计图在实际归档地址可打开。 |

## 8. 执行步骤

有原生 TODO 时先登记任务。实施树 `D:/autostack/.wt/input-017/auto-input`，分支 `codex/plan-017-dev`。

- [x] T-01 共享框体和顶部工具栏
  - owner_stage: work。修改 `candidate_layout.*`、`candidate_window.*`，以 V-01 核对经典几何及命中。AC-01。
- [x] T-02 接入表情内容和原位切换
  - owner_stage: work。修改 `emoji_panel.*` 和 `textservice.cpp`，用 V-02 核对绑定和窗口身份。AC-02、AC-03。
- [x] T-03 键位、取消和边界
  - owner_stage: work。复用分词入口，处理作用域、重复和取消。V-03。AC-02、AC-03。
- [x] T-04 构建并运行范围回归
  - owner_stage: work。使用 `windows/ime/build.cmd` Debug 构建，执行现有与新增的定向夹具及可用隔离宿主验证。AC-01..AC-03。
- [x] T-05 复审
  - owner_stage: review。冻结代码和定向证据，核对规范。AC-04。
- [x] T-06 合入归档
  - owner_stage: merge。待交付授权及复审完成。AC-05。

## 9. 复审记录

`stage: new | plan_id: PLAN-017 | plan_revision: r1 | outcome: pass | next: work/T-01`

`stage: work | plan_id: PLAN-017 | plan_revision: r1 | outcome: pass | source: 5fcaecda12d1ac2fdf03e65290bfd32547a05706 | next: review/T-05`

### 冻结复审

同一会话重新核对冻结差异和断言，未使用独立评审会话。依赖为锁定的 librime 1.13.1 与现有 Unicode Emoji 15.1、CLDR 46 数据。规范只调整布局、表情切换和分词入口，没有新增规范文件或变更项目目标。

| 验收 | 证据 | 结论 |
|---|---|---|
| AC-01 | 重跑 `candidate_layout_wrap_narrow`、`candidate_metrics_dpi`、`candidate_window_render_click`，核对 96/192 DPI、实际框体、方形高亮、顶部命中。 | pass |
| AC-02 | `emoji_panel_catalog_keys` 核对 HWND、上边距、输入矩形和版本、Esc 与笑脸恢复、旧按压失效、工作区裁切。对照两张确认稿和实绘。 | pass |
| AC-03 | `tsf_segment_commit` 核对原生键路的 F1 分词、重复键和 F2 收起；`idle_keys`、`emoji_conversion`、`english_owner_candidates`、`programmer_mode_punctuation` 为对照。安装版真实宿主在 0.3.18 上再验。 | pass |
| AC-04 | 复核以上用例、现有组合快捷键、焦点、版本与写入边界及 SD-01..SD-03。 | pass |

Debug 定向复审 10 例、228 项检查，失败 0。词库准备 6.723 秒，执行合计 1.855 秒，外层 8.673 秒。扩充断言的 `emoji_panel_catalog_keys` 0.117 秒，`tsf_segment_commit` 0.667 秒，`candidate_window_render_click` 0.012 秒。复审未增加独立用例。AutoLang PLAN-101 正在执行编译准备，本次复审只重跑已构建的范围用例，复用实施阶段 20 例证据。

| 规范文件 | 冻结 SHA-256 |
|---|---|
| `docs/specs/autoime/windows-daily-use.md` | `D3BA546E620549BEC685DBC122E21ACF82A6B7EDA16C4F15D88FE248852D2F18` |
| `docs/specs/autoime/emoji-panel.md` | `519752C846F2D499F4705DB58A1C0E0FF9FEB1AA9C45A208D7C01725D51B9CE1` |
| `docs/specs/autoime/segment-selection-learning.md` | `0524DC425C05135832BCE4EAA22AEBE5574D1671E4BA01319C571AA98FDABC6C` |

`stage: review | review_scope: final | reviewer_identity/limitations: same-session frozen review | plan_id: PLAN-017 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-017/auto-input | branch: codex/plan-017-dev | reviewed_commit: 5fcaecda12d1ac2fdf03e65290bfd32547a05706 | base_commit: fbb3dc7a1e7934536beccfb9eb47b54d601bf565 | acceptance_results: AC-01..AC-04 pass | spec_inputs: SD-01..SD-03 above | findings: none | pending_closeout_gates: ff-only, canonical verification, archive and cleanup | next: merge`

### 合入与归档

`stage: merge | plan_id: PLAN-017 | plan_revision: r1 | checkpoint: prepared,landed,canonical_verified,archived | delivery_commit: 5fcaecda12d1ac2fdf03e65290bfd32547a05706 | next: cleanup and requested Windows deployment`

复审提交快进合入 main，三份规范的实际 SHA-256 与冻结复审相同。已核对归档状态、6 个任务标记、路线和两个确认稿的相对链接。图稿是用户确认的设计输入，随归档保留。实施工作树、临时分支和空组目录已移除。已核对计划暂存区所有权和 reparse point 检查结果，将 29 个文件（2,890,679 字节）的暂存区移入回收站。保留 Git 中的两张确认稿与部署所产安装包。

`stage: merge | plan_id: PLAN-017 | plan_revision: r1 | outcome: pass | checkpoint: prepared,landed,canonical_verified,archived,cleaned | delivery_commit: 5fcaecda12d1ac2fdf03e65290bfd32547a05706 | archive_commit: 0d8ea65 | next: Windows deployment verification below`

### Windows 0.3.18 安装

- 合入后以 `71e3d36` 显式构建发布包。C++ Release 构建 22.055 秒，Inno 打包 29.679 秒。管理器沿用已安装且通过来源身份校验的构建，引擎分发材料通过 15 项锁定哈希核验。
- 安装包 `windows/installer/dist/AutoInput-Setup-x64.exe` 为 34,513,082 字节，SHA-256 `464250A1628F55A74E694360788BF4138ACB91B76FB009F4383F82ABE18416A9`。安装日志记录成功、注册、词库部署和每用户登记均退出 0，无需重启。日志 SHA-256 `E7FB69A092D74FF7CA3A6DB0C3B2C705C0E8D87298EC5942BDFA119DEE92EC2B`。
- `verify_registered.exe` 退出 0，`registered=1 enabled=1 path_matches_expected=1 version=0.3.18.0`。已安装 TSF DLL 与构建的 SHA-256 一致，为 `45C05DA960538204E9DCA4D0AB0671B49D03149490CA15CEF9B4ED3CD6A6ACE2`。引擎文件与构建一致，SHA-256 为 `4DF152B8CC77787FB7C426FDAA228B61D9E7B3C42A134CDA8F6668AA113AB0CC`，隔离宿主连接报告 `autoime-engine 0.3.18/config1`。
- 安装版的 WinForms 和记事本都加载了新 DLL，注册、引擎和隔离档案正常。自动测试未收到桌面键盘事件，故安装版的 F2、焦点及实际提交端到端检查未完成。独立 WinForms 输入对照中 SendInput 返回 2，但文本长度为 0。直接从 TSF 键管理器探测成功定位已注册服务，仍未分发到中文按键入口。对隔离记事本追加桌面按键对照，也没有观察到响应。

| 安装后校验 | 准备 | 用例执行 / 外层墙钟 | 结果 |
|---|---:|---:|---|
| WinForms Core | 共用隔离档准备 9.376 秒 | 2.938 / 4.874 秒 | 新版激活，按键启动探针失败，表情断言未执行 |
| Notepad Core | 同上 | 1.449 / 2.141 秒 | 新 DLL、前台和测试文档验证通过，按键清空探针失败，表情断言未执行 |
| WinForms Protection | 同上 | 3.083 / 3.830 秒 | 新版激活，按键启动探针失败，保护断言未执行 |

## 10. 实施结果

- 实施提交 `5fcaecda12d1ac2fdf03e65290bfd32547a05706`，分支 `codex/plan-017-dev`。三份规范的增量随源码提交。
- Debug 构建退出码 0。20 个定向用例共 629 个检查，失败 0，单个用例最长 1.237 秒。隔离词库准备耗时 5.934 秒。覆盖 96/192 DPI 布局、实际绘制和命中、同一 HWND 展开及恢复、窗口边缘、保焦点、旧按压、F1 分词、F2 收起、收藏、Unicode、英文及程序员标点。实测切换时 125% 样例宽度都是 375 px，高度从 129 px 到 237 px。
- 裸 F2 打开和关闭的双向宿主探针已更新。安装版同构建校验退出码 2，本机注册的 0.3.17 与本次 Debug 构建哈希不同。安装版验收实测结果见 §9。

| 本地证据（`D:/autostack/plan-artifacts/plan-017/`） | SHA-256 |
|---|---|
| `debug-fixtures.txt` | `0AA6D3A8B9D76A1324E06C6A02AF84C3C67F57B8CC21874D6C1B1BA2300C1D65` |
| `candidate-native.png` | `0F500140103E51825086C1140725BA616602E525B11B422A11ADBA22FCB99420` |
| `emoji-native.png` | `2565AA752164E201E964C94A5CBDF1A5FADC411F38892A82471A09D5F159962C` |
| `host-preparation.txt` | `78C4BD84C575F9BD52B04D85D29E6C7CA0889F03A730A5300C655C7995075165` |
