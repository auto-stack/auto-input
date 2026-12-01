---
plan_id: PLAN-015
status: archived
completion_kind: delivered
feature_name: Windows 候选窗视觉优化
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 4
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md]
new_spec_components: []
touched_goals: []
---

# PLAN-015 Windows 候选窗视觉优化

## 0. 变更摘要

调整 Windows 候选窗的默认视觉层级和间距，让高亮候选更容易辨认，并区分预编辑、编号与底部操作。

## 1. 目标

候选从左到右易于扫视，编号与候选正文清楚对应。外框与预编辑行退为辅助层级。底部「分词」仍容易发现，「忘记学习」采用次要样式。首版聚焦默认样式；皮肤编辑、可调字号、系统对比主题和读屏按各自的计划排期。

## 2. 架构方案

沿用 Win32 候选窗及共享布局矩形。边框、字号比例、留白和动作样式由绘制与布局协同调整。候选身份、页版本和操作入口继续由现有数据提供。方案在 100% 和 200% DPI、普通宽度和现有窄宽换行条件下核对。

## 3. 技术栈

Win32、GDI、C++ 布局和仓内 `autoime_fixture`。实机视觉验证使用 Windows 11 的普通编辑宿主。

## 4. 需求分析与背景调查

- 2026-12-01 用户要求将候选窗美化独立立项。本轮授权覆盖 AutoInput 计划起草。基线 `d2a29bdff4f899bb30aee92c925892654283670a`。
- 用户截图展示了预编辑 `ni jue de`、高亮「你觉得」、其余横排候选及底部「分词」「忘记学习」。粗亮蓝外框与高亮填充颜色接近，两个操作在视觉上与候选竞争。截图用于固定改版前的主要状态，仓内验收用合成词表和隔离档案复现。
- `CandidateWindow::Paint` 与 `ComputeCandidateLayout` 分别承担绘制与几何。布局结果同时用于高亮、按钮绘制与点击命中。现有夹具有真实窗口像素与点击映射断言。 [候选窗](../../../windows/ime/candidate_window.cpp) · [候选布局](../../../windows/ime/candidate_layout.cpp) · [夹具](../../../windows/ime/tests/key_router_test.cpp)
- PLAN-014 与本计划可能触及同一窗口。可先设计样式，进入实施时核对 PLAN-014 的窗口改动，按已合入意图整合。可访问性及大字号按已延后的 PLAN-013 管理。
- 用户授权继续完成计划，包括执行、复审、合入、归档和清理。截至开工，PLAN-014 已归档。实现基于 main 提交 `82970eebc133fd59c91feabee845967156a723a1`，沿用其英文候选和显式选词。

## 5. 详细设计

- 用较轻的外框和更克制的背景降低外沿权重。高亮填充集中在当前候选，预编辑、编号和候选正文形成清晰的字号与留白层级。保留分段预编辑中已确认和正在选择部分的视觉区分。
- 页脚与候选行留出间距。沿用「分词」「取消分词」以及「忘记学习」的显示条件、命中和动作规则。候选或页脚换行时在当前工作区内保持可读和可点击。
- 使用共享布局度量渲染图形与命中区域。复用现有不激活窗口、键盘数字选词及页版本保护。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | [Windows 日用规范](../../specs/autoime/windows-daily-use.md) | 用复审确认后的默认视觉参数、候选与页脚层级更新现行颜色和布局条款 | 同步实际样式与布局约束 | AC-01、AC-02 |

## 6. 测试设计

以下验证待执行。T-01 先从当前代码生成基线，固定窗口、DPI、工作区和合成输入。

| 用例 | AC / 工作入口 | 观察点与预期 |
|---|---|---|
| V-01 视觉样张 | AC-01、AC-03 · T-01/T-02 宿主截图 | 在同宿主、同合成档案生成前后对照。覆盖 `ni jue de` 的五候选及双操作、无页脚、分段局部三态。高亮候选易识别，编号、预编辑和两个操作清楚可读。 |
| V-02 绘制与命中 | AC-02、AC-03 · T-02 `autoime_fixture.exe candidate_window_render_click candidate_metrics_dpi candidate_layout_wrap_narrow candidate_click_version` | 100% / 200% DPI 以及长候选窄宽换行下，绘制和实际命中对应同一项。候选和按钮不重叠，可见标签完整落在点击矩形内。旧页点击零提交。 |
| V-03 编辑交互 | AC-02、AC-03 · T-02 双宿主、`autoime_fixture.exe candidate_digit_selection tsf_segment_commit` | 复验鼠标与数字同项提交、分词与取消分词、精确忘记学习，以及操作后原编辑控件保持焦点。 |

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | 同场景改版前后截图对照通过。当前候选视觉优先，预编辑、编号和页脚可区分。V-01。 |
| AC-02 | work | 高 DPI、窄宽换行和长候选下绘制与命中一致。候选提交、分词、忘记学习与编辑焦点沿用现有契约。V-02、V-03。 |
| AC-03 | review | 独立复看对照截图与冻结夹具，复放候选提交、页脚操作和过期点击，验证规范增量。 |
| AC-04 | merge | 受影响回归通过，规范合入并归档，完成工作树安全清理。 |

## 8. 执行步骤

实施前若提供原生 TODO 面板，登记下列任务 ID。

- [x] T-01 冻结视觉样张与窗口状态
  - owner_stage: work。复现截图构图和上述三种状态，记录改版前截图、工作区、候选和命中基线。确认与 PLAN-014 的实施顺序。对应 AC-01、AC-02。
- [x] T-02 调整默认视觉并复测候选操作
  - owner_stage: work。依赖 T-01。在候选绘制和布局中落地视觉层级，执行 V-01 至 V-03。保存对照截图与可重放的编辑验证。对应 AC-01、AC-02。
- [x] T-03 独立复审视觉与交互
  - owner_stage: review。依赖 T-02。对照冻结提交、截图和夹具复放，验证规范增量。对应 AC-03。
- [x] T-04 合入、归档与清理
  - owner_stage: merge。依赖 T-03。完成受影响检查、规范合入、归档与工作树安全清理。对应 AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-015 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-04

本轮完成基线代码及现有夹具的静态核对。拟用工作树 `D:/autostack/.wt/input-015/auto-input`，分支 `codex/plan-015-dev`。产品与视觉验证待实施。

stage: goal | plan_id: PLAN-015 | plan_revision: r1 | round: 1 | from: drafting | to: work | status: executing | worktree: D:/autostack/.wt/input-015/auto-input | commit: 82970eebc133fd59c91feabee845967156a723a1 | next: T-01

stage: work | plan_id: PLAN-015 | plan_revision: r1 | checkpoint: baseline-captured | task: T-01 | base_commit: 82970eebc133fd59c91feabee845967156a723a1 | next: T-02

- 用普通 Win32 EDIT 作为拥有者，通过生产 `CandidateWindow` 的 `WM_PRINTCLIENT` 捕获原生绘制。固定五项「你觉得、你觉、拟具、窘居、你」、编号 1–5、首项高亮、预编辑 `ni jue de`，比较双操作、无页脚和局部「你 jue de」三个状态。旧版双操作画面 SHA-256：192 DPI 8A5546F1EF02E349A7BD2612B77B6094E91C5A07C2735A40FFE83F83D9CDE6D4，96 DPI 3C7211FC08962437F490FE4FB47AD866647E34BA89769FCDEDAB8561A0129131。
- 单显示器，实际 192 DPI 工作区 (0,0)–(3840,2464)。同一工作区运行 DPI-unaware 进程，窗口按 96 DPI 逻辑坐标绘制，逻辑工作区 (0,0)–(1920,1232)。旧版三态 192 DPI 尺寸为 732×204、732×148、562×204，96 DPI 为 366×102、366×74、281×102，均单行。捕获分别 0.110 和 0.092 秒。首次编译因 Windows 命令行目录尾部斜杠被 MSVC 解释为未闭合引号，改为在已验证暂存目录生成对象后构建成功。
- 以原有候选矩形、页版本、分词和忘记学习回调作为交互基线。首轮新样式原生夹具 146/148 项，两个反例都在右边缘。GDI 在无笔轮廓下给右边留下额外空列，读取 96 与 192 DPI 原生像素得到相同证据，已调整圆角填充的绘制范围，待再次回放。

stage: work | plan_id: PLAN-015 | plan_revision: r1 | outcome: execution_done | task: T-02 | code_commit: 3cb2c2771f6465116693c12d1010376de16caa9b | base_commit: 82970eebc133fd59c91feabee845967156a723a1 | next: T-03

- AC-01/V-01：同一 Win32 EDIT 拥有者、同一合成页和相同工作区捕获最终三态。近白底和蓝灰边框降低外沿权重，当前候选深蓝底高亮。预编辑、编号和页脚为 14 px，正文 18 px。主动分词有独立浅蓝底，「忘记学习」是次要文字操作。96 DPI：双操作 359×103、无页脚 359×69、局部 269×103；192 DPI 严格双倍。最终双操作图 SHA-256：96 DPI F272FE835805FD41F6182D708C1F437CEEDE64CD909D42072B2958C5A8144935，192 DPI 1A7823F32A8CEB79C0C3680F6F6CB6A24B59065FEB97BBC2B4808D4684C2AFCC。固定样张编译 4.627 秒，六张截图捕获 0.702 秒，转换 PNG 未单独计时。
- AC-02/V-02：120、240 像素窄宽等比例验收长候选、两项底部操作各自换行、标签所在矩形和行间留白。真实 `WM_PRINTCLIENT` 验证左右边框、主体背景、高亮填充和页脚颜色。实发鼠标消息检查候选、底部操作和过期页版本。
- 冻结 Debug 夹具 9 例、234 项断言，全部通过。显式编译档案准备 8.228 秒，夹具运行 3.623 秒，外层 11.907 秒。新增断言所在用例 `candidate_layout_wrap_narrow` 0.000037 秒、`candidate_metrics_dpi` 0.000012 秒、`candidate_window_render_click` 0.023620 秒。相关 `tsf_segment_commit` 0.956 秒、`segment_learning_reopen` 1.789 秒、`english_owner_candidates` 0.855 秒。首次 Debug 构建 7.404 秒，修复右边后增量 1.854 秒。
- 额外 `remote_engine_session` 在 `sd` 忘记后断言首选为「是的」失败。用 `git archive` 导出开工基线并以相同锁定资料重新构建，在相同断言失败，基线单例 8.226 秒，改版单例 7.455 秒。学习标志消失与精确读音隔离已用双宿主和 `segment_learning_reopen` 验证。该既有夹具的排序差异登在 `AUTOIME-FORGET-SIMPLIFIED-RANK-CHECK`，保留原断言。
- AC-02/V-03：最终试装 v0.3.16，包 SHA-256 FDCFA3160EFC08E9365194A4561866C9097C2D52A307E17A7D90DE688A27B090，已安装 DLL 3BE0CD260B8F3ABE68085FFF17530CA6DD5C54C72396699FA7BB7A361E5B0C2B。构建 4.757 秒，打包 29.348 秒，安装注册退出 0，无需重启。沿用已安装并核对身份的 PLAN-014 管理器、引擎、部署程序与锁定 Rime 资料。
- WinForms 23/23 项，单例 2.801 秒、脚本 3.334 秒、外层 3.765 秒，档案首次部署与所有者准备 8.081 秒。Notepad 27/27 项，单例 3.588 秒、脚本 3.942 秒、外层 4.420 秒，档案首次准备 6.771 秒。两种宿主核对实载映像，`nihao` 鼠标与数字同样提交「你好」，`shide` 分词/取消、未提交的后缀和一次「是的」提交均可观察。选择学习项时有次要按钮，点击后按钮消失、正文保持，系统候选继续可用。首次 Notepad 跨进程直接发 `WM_PRINTCLIENT` 底部像素未读取，改为 `PrintWindow(PW_CLIENTONLY)` 后重放通过。冻结回放脚本 SHA-256 BEA8E7A535DE549A9E037EBAADC39F2DDB34E59385ADD11A42D9165BBAFDE391。

stage: goal | plan_id: PLAN-015 | plan_revision: r1 | round: 1 | from: work | to: review | status: execution_done | outcome: pass | commit: 3cb2c2771f6465116693c12d1010376de16caa9b | next: T-03

stage: review | review_scope: final | plan_id: PLAN-015 | plan_revision: r1 | outcome: pass | task: T-03 | worktree_path: D:/autostack/.wt/input-015/auto-input | branch: codex/plan-015-dev | reviewed_commit: 3cb2c2771f6465116693c12d1010376de16caa9b | base_commit: 82970eebc133fd59c91feabee845967156a723a1 | next: T-04

- 同一会话在冻结提交内另选语料重新取证，无单独复审人。核对前后两套图的边框像素和三种预编辑/页脚状态。96 DPI 边框从 2 px 变为 1 px，192 DPI 从 4 px 变为 2 px，左右对称；字体层级、主次操作、局部选字可辨。
- 另用 130 字长候选运行真实窗口渲染。96 DPI 得 1872×137、192 DPI 得 3744×274 的两行窗口，未越出工作区。长候选末尾显示省略号，第二行的点击提交页内索引 1，换页期间释放旧按压提交 0 次。两档准备 4.228 秒，合计绘制、截图与点击 0.336 秒；PNG 转换未计入此值。
- 两宿主用 `ros` → `ROS 2` 独立替换数字/点击输入样本，复验 `shide` 分词、取消、最终提交、忘记及焦点。脚本 SHA-256 B29827C1B9DE1306D67F77B5843DE91FFF3BCA164D6C4979622FD1F1C376057E；日志标签沿用原样本名，输入和正文断言已换样。WinForms 23/23，单例 3.573 秒、脚本 4.269 秒、外层 4.919 秒；Notepad 27/27，单例 4.090 秒、脚本 4.478 秒、外层 5.157 秒。复用同提交的 234 项原生断言及精确学习隔离证据。
- AC-01、AC-02、AC-03 通过。基线排序断言是已登记的宿主无关差异，独立忘记验证通过。SD-01 规范的冻结 SHA-256 为 978FF00CACA406457ABC1CF3547DCA2322C87CB848BF10891C22D25A75F5E0CD。无单独产品 Goal ID 需改；打包其他组件复用 PLAN-014 已核对身份的产物。AC-04 待安装包一致性检查、线性合入、规范回读、归档和清理。

stage: goal | plan_id: PLAN-015 | plan_revision: r1 | round: 2 | from: review | to: merge | status: reviewed | outcome: pass | commit: 3cb2c2771f6465116693c12d1010376de16caa9b | next: T-04

stage: merge | plan_id: PLAN-015 | plan_revision: r1 | checkpoint: canonical_verified | delivery_commit: 3cb2c2771f6465116693c12d1010376de16caa9b | next: archive and cleanup

- 合入前无竞争编译或测试进程。显式准备 Debug `rime_probe` 3.295 秒，`run-t07.ps1 -Keep` 33/33 项通过，脚本 33.3 秒、外层 33.669 秒。隔离档部署 8.479 秒，冻结候选回放 17.906 秒。升级保留短语及个人术语，安装三组件与包文件身份一致。
- 复审工作树路径和 reparse point 守门通过，rebase 未改变提交。main 以 `git merge --ff-only codex/plan-015-dev` 合入，Windows 日用规范摘要与复审一致，`git diff --check` 通过。主检出验证已安装 v0.3.16.0：registered=1、enabled=1、path_matches_expected=1，退出 0；DLL SHA-256 读回同包。

stage: merge | plan_id: PLAN-015 | plan_revision: r1 | outcome: pass | checkpoints: archived, cleaned | delivery_commit: 3cb2c2771f6465116693c12d1010376de16caa9b | archive_commit: a0a316d325bad05eb090c77671e92f2ff3fc9b6c | acceptance: AC-04 | task: T-04 | next: complete

- 已核对归档路径、路线条目和本地链接。临时 Git 工作树、已合入的开发分支和空目录组已移除。计划暂存范围通过所有权与 reparse point 核验，723 个文件、533,421,952 字节已送入回收站，留存注册表回读 `deleted-at-merge`。验收数据和引用摘要已折入本归档。

stage: goal | plan_id: PLAN-015 | plan_revision: r1 | round: 3 | from: merge | to: done | status: archived | outcome: pass | commit: 3cb2c2771f6465116693c12d1010376de16caa9b | next: complete

## 10. 待澄清事项

第 9 节已记录截图条件、设计参数和 PLAN-014 基线，当前无待澄清事项。
