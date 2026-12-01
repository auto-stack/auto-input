---
plan_id: PLAN-016
status: archived
completion_kind: delivered
feature_name: Windows 表情面板与独立候选工具栏
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 6
total_steps: 7
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/segment-selection-learning.md, docs/specs/autoime/input-preferences.md]
new_spec_components: [docs/specs/autoime/emoji-panel.md]
touched_goals: []
---

# PLAN-016 Windows 表情面板与独立候选工具栏

## 0. 变更摘要

在 AutoInput Windows 版增加离线 Emoji 和颜文字选择器，并把候选窗的操作移至独立浮动工具栏。选择器和候选界面采用同一套蓝灰配色、圆角、图标和焦点反馈。候选工具栏的笑脸按钮与快捷键打开同一个面板。

## 1. 目标

- 用户在 AutoInput 的中文或英文模式下通过快捷键打开「表情」。候选窗可见时也可以点工具栏的笑脸打开。
- 面板仅有「收藏」「Emoji」「颜文字」三页，默认打开收藏。用户可离线搜索、浏览、收藏并将两类表情作为文本上屏。
- 候选卡保留预编辑、候选及编号。工具栏是有独立外框、独立布局和点击区域的小浮条，默认贴在候选卡右下方，中间保留可见空隙。分词和忘记学习改用图标。
- 首版目标是独立安装的 Windows 11 x64 AutoInput。图片和 GIF、聊天联想与媒体交接由 [AutoOS 表情包 FeaturePack 设计](../../../../auto-os/docs/design/09-sticker-featurepack.md) 跟踪。候选窗通用无障碍随 [PLAN-013](../013-windows-candidate-accessibility.md) 延后。

## 2. 架构方案

| 现有所有者 | 本计划的职责 |
|---|---|
| TSF 前端与键路 | 接收两种入口，持有弹窗打开时的编辑上下文、焦点代次和选区。使用已有 edit session 写入文本，串起中文合成与表情选中。 |
| 原生候选界面 | 保留候选布局、编号、高亮和点击行为。独立工具条从同一快照读取操作可用性，按当前版本核对指针动作。表情选择器作为独立于候选网格的界面，可共享尺寸、图标样式和锚点计算。 |
| 已有每用户引擎所有者 | 管理同档案的可写收藏和快捷键偏好，沿用隔离、序列化与失败回退。Emoji 和颜文字索引来自随包只读资源。 |

候选与工具栏可以在同一非激活宿主内画为分离表面，也可以用独立窗口。实际选择由 T-01 的焦点、命中和布局探针决定。常规按键沿现有路径传递，快捷键仅由活动 AutoInput 编辑上下文接收。

## 3. 技术栈

沿用 Windows Win32、TSF、C++ 和本机引擎通信。候选卡继续复用现有绘制与度量。T-01 验证目标 Windows 字体和 Emoji 彩色绘制，包括组合字符。随包锁定 Unicode Emoji 序列表及 CLDR 简体中文、英文注释，记录实际版本、源文件、校验值和许可证。补一份带标签的内置颜文字表和少量中文口语与拼音别名。 [CLDR 名称与关键词](https://cldr.unicode.org/translation/characters/short-names-and-keywords)

## 4. 需求分析与背景调查

- 用户授权在本仓绘制同风格的两张 UI 参考图并登记实施计划。本轮产物是草案、界面图和路线索引。
- 2026-12-01 用户授权完成 PLAN-016，包含专用工作树内实施、验证、复审、合入及归档。工作树与分支按 §8 建立，主检出代码路径无未提交改动。两张用户要求保留的界面图属于设计输入。运行取证使用计划对应的外部目录。
- 取证基线为 main `623357f26555`。PLAN-015 日用规范和本轮第二张参考截图都说明分词、忘记学习仍为候选卡底部文字操作。第一张参考图用于观察页签、搜索和网格的交互结构。
- [候选窗](../../../windows/ime/candidate_window.cpp) 从快照读取分词可用状态和是否可忘记高亮项，[候选布局](../../../windows/ime/candidate_layout.cpp) 给绘制与点击共用几何。[键路](../../../windows/ime/key_router.cpp) 和 [TSF 前端](../../../windows/ime/textservice.cpp) 区分探测回调与真实按键，由后者在合法编辑会话写正文。
- [日用基线](../../specs/autoime/windows-daily-use.md) 定义候选编号、非激活、英文直输及原文范围校验。[精确学习规则](../../specs/autoime/segment-selection-learning.md) 限定忘记学习的目标。[输入设置](../../specs/autoime/input-preferences.md) 定义旧档缺项与设置兼容。
- T-01 在 WinForms 实测 `Alt + Shift + 空格` 和 `Alt + Shift + F8`，二者均未打开面板，同构建的笑脸入口可用。改用经 TSF PreserveKey 注册的 `Ctrl + Shift + F2`，WinForms 和记事本均实际打开。输入设置可改为 `Ctrl + Shift + F1` 或关闭热键，工具栏仍可进入。

## 5. 详细设计

### 5.1 两张实施参考图

#### 表情面板 · 默认收藏页

![AutoInput 表情面板，顶部收藏、Emoji、颜文字三页，搜索框与两组收藏](../evidence/016/emoji-panel.png)

#### 候选卡 · 独立图标工具栏

![AutoInput 候选卡与右下方有空隙的独立工具栏](../evidence/016/candidate-toolbar.png)

图稿以 GPT 内置图像生成工具绘制。表情图展示有收藏的档案，候选图展示三个动作同时可见的状态。文字、尺寸和动作规则以本节为准，图中的样例只用于布局。仓内 PNG 供比较交付截图。

### 5.2 共用视觉规格

| 部位 | 96 DPI 实施基准 |
|---|---|
| 表面和前景 | 近白 `#FAFCFF`，蓝灰描边 `#D9E3F1`，正文 `#182536`，辅助字 `#596B80`，主蓝 `#2865DC`，浅蓝 `#E8F0FF`。共用轻阴影、约 12 DIP 圆角及 1 DIP 边框，候选卡可用更紧凑的圆角。 |
| 候选卡 | 预编辑和编号约 14 DIP，候选正文约 18 DIP。保留引擎编号及顺序。当前候选高亮用蓝底白字，其余编号弱化。卡片内容到末行候选止，长条目延用换行和省略规则。 |
| 独立工具栏 | 默认距候选卡 8 DIP，右边缘对齐。可用区域不足时，整组避免覆盖编辑光标与彼此重叠，允许工具栏翻到卡片上方，两者保持间距。独立图标点击区至少 32 × 32 DIP，图标约 16–18 DIP。 |
| 表情面板 | 目标宽约 384 DIP，工作区较小时收窄并滚动网格。顶部标题与关闭，第二行三枚带图标页签，第三行搜索框，下方内容滚动。Emoji 以六列为常规布局，颜文字用较宽的文本格。键盘焦点使用可见蓝色轮廓。 |

缩放使用当前显示器 DPI。定位、绘制和命中使用同一几何。工具栏与候选卡之间的空隙不接收候选或动作点击。

### 5.3 工具栏与三页表情面板

- 工具栏从左到右为分段图标、橡皮擦、笑脸，笑脸固定在条的右端。有分词条件时显示分段图标，已经分词时高亮且悬停提示「取消分词」。当前高亮项有精确学习记录时显示橡皮擦，提示「忘记学习」。笑脸提示「表情」和当前快捷键。
- 每次打开默认进入「收藏」。空收藏提示去 Emoji 或颜文字页添加。已有收藏分为 Emoji 和颜文字两组。两类列表都通过单独的星标动作收藏或取消收藏，星标操作只改变收藏状态。鼠标有独立点击目标，键盘可用 Tab 到达。
- 打开后直接键入搜索。收藏页有查询时跨两类查找，切到分类页时只过滤该类。支持中文、拼音和英文关键词，用「笑哭」、`xiaoku`、`laugh` 给出明确的 😂 搜索验收。中文关键词至少可通过面板粘贴查询。Tab 在搜索、页签和内容间移动，组内方向键导航，Enter 插入高亮内容，Esc 关闭。搜索、浏览和取消期间保留正文与焦点。
- 浏览列表按数据的稳定顺序显示，搜索优先精确词名或别名，其次关键词或前缀。收藏按项的稳定标识存于当前档案，同一项至多出现一次。旧档缺项显示空收藏，读写失败保留上次有效设置。资源降级时不可渲染的 Emoji 至少有可辨认的名称或占位提示，提交仍采用完整序列。

### 5.4 与正文、候选和焦点的关系

| 场景 | 约定 |
|---|---|
| 待组合的中文候选 | 打开面板保留预编辑、候选页和当前高亮。Esc 关闭表情面板并返回同一候选。确认表情时，只有当当前高亮项能够完成整个组合，才按现有完成组合的语义将候选文本与表情一起写入，原候选按现有规则学习一次。局部分词或仍有未完成尾部时给出「请先完成选字」，返回原候选且本次正文零改动。 |
| 空闲或英文已直输 | 在当前编辑选区使用宿主文本插入语义。空选区时在光标处插入。英文补全候选或已输入的英文前缀保持现有原文及选中规则。 |
| 编辑范围已改变 | 切应用、切控件、切中英文、宿主终止组合、移动光标或改动选区时使旧面板与动作失效。提交前复核绑定，过期点击、重复回调、密码、只读、禁用编辑器都不会触发正文写入。 |
| Unicode | 以完整 UTF-16 序列交给宿主。对 `👍🏽`、`🇨🇳`、`👩‍💻` 与 `(＾▽＾)` 按宿主正文逐码元比较。 |

### 规范增量

| ID | 动作 | 目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/windows-daily-use.md` | 候选卡底部文字操作改为独立图标工具栏，加入布局、缩放、焦点及命中约束。 | 两张界面实施后更新日用基线。 | AC-01、AC-04 |
| SD-02 | modify | `docs/specs/autoime/segment-selection-learning.md` | 更新点击入口描述及表情打开期间的恢复和合并提交边界。 | 图标与临时面板延续现有选词和学习动作。 | AC-01、AC-03 |
| SD-03 | modify | `docs/specs/autoime/input-preferences.md` | 增加表情快捷键、禁用及旧档缺项规则。 | 设置决定当前档案入口。 | AC-02、AC-04 |
| SD-04 | add | `docs/specs/autoime/emoji-panel.md` | 增加三页、离线搜索、收藏、Unicode 文本及宿主范围合同。 | 固化新功能的实测行为。 | AC-01、AC-02、AC-03 |

## 6. 测试设计

以下产品验收均待实施。构建先用 `windows/ime/build.cmd`，现有夹具入口是 `windows/ime/test.cmd`。宿主回放在隔离档案执行，扩展 [host-acceptance.ps1](../../../windows/ime/tests/host-acceptance.ps1) 或等效探针。保留 100% 和 200% DPI 截图，以及焦点、正文和命中断言。

| 用例 | 对应验收 | 可观察结果 |
|---|---|---|
| V-01 视觉与命中，T-02 / T-05 | AC-01、AC-04 | 复现五候选、无个人词条、可分词和当前分词状态。100% / 200% DPI、窄工作区及屏幕边缘各测。候选卡与工具条有可见分隔，图标可独立点击，间隙零命中，旧版候选点击与数字选项对应。表情截图核对三页、空收藏、已收藏两类条目和清晰焦点。 |
| V-02 三页与数据，T-03 / T-04 | AC-02、AC-03 | 切中英文、快捷键或笑脸打开到收藏。断网能搜索「笑哭」及拼音和英文，颜文字可插入。收藏后重启仍存在，另一个隔离档案不读到，取消收藏后无残留。验证改键、关闭、旧档和写入失败，既有设置可继续读取。 |
| V-03 文本目标，T-04 / T-05 | AC-02、AC-03 | WinForms 和记事本各走有效提交和取消；四组样例按 UTF-16 比较完整正文。验证打开、收藏和 Esc 无正文副作用。中文完整候选加 Emoji 只提交一次、只学一次；局部分词返回原页，无部分写入。切焦、移光标、切模式、旧点击和重复回调下，源宿主与新宿主都无误写。密码、只读和禁用路径用原有宿主或夹具回放。 |
| V-04 日用回归，T-05 | AC-04 | 跑现有候选布局、真实点击和分词夹具，复测 `nh`、`--help`、`C:\src\main.cpp`、英文补全、分词与忘记学习。实测默认键在 Windows 语言切换开启和关闭时的路径，并记录浏览器文本框、Word 或 VS Code 的可用性。 |

## 7. 验收标准

| ID | owner_stage | 商定结果 |
|---|---|---|
| AC-01 | work | 两张图的界面层级可在安装版复现。工具栏是与候选卡分离的图标条，三页、搜索、网格和任务对应；视觉、命中和焦点按 V-01 提证。 |
| AC-02 | work | 双入口和两种输入模式可用。热键可配置，图标与热键等效；三页、键盘、鼠标、离线搜索及跨重启收藏通过 V-02。 |
| AC-03 | work | 同一宿主只收到一次正确的 Unicode 文本。Esc 复原候选，局部分词与过期动作正文零改动。双宿主和四组 UTF-16 正文通过 V-03。 |
| AC-04 | work | 当前候选、语言模式、命令、路径、分词和精确忘记学习行为按 V-01、V-04 回归通过。 |
| AC-05 | review | 独立复审同一工作树的冻结提交，复放 AC-01 至 AC-04 的关键正反例，确认图稿偏差及规范增量的实测依据。 |
| AC-06 | merge | 复审通过后归档计划，同步经复审的规范，保留两张图在可解析的仓内路径。归档移位时更新相对图片路径。 |

## 8. 执行步骤

有原生 TODO 工具时，开工前登记以下任务 ID。拟用工作树 `D:/autostack/.wt/input-016/auto-input`，分支 `codex/plan-016-dev`，开工时核对主线基线及实际路径。当前部署和宿主走查证据均待执行。

- [x] T-01 验证键位、焦点与字体
  - owner_stage: work。核对 `textservice.cpp`、`key_router.cpp` 和候选窗的布局与输入链。
  - 在真实宿主对默认组合键、Shift 松键、当前高亮整段的合并文本写入、工具条间隙命中及代表性组合 Emoji 渲染做有界探针。记录手段、宿主、结果、实际默认键和所选 UI 承载方式。锁定 Unicode、CLDR 和颜文字数据及随包路径。AC-01 至 AC-04。
- [x] T-02 独立候选工具栏
  - owner_stage: work。依赖 T-01。调整 `candidate_window.cpp`、`candidate_layout.cpp` 及相应接口，复用现有候选命中和分词/忘记回调，接入笑脸。按 V-01 准备图档和可运行布局/命中回放。AC-01、AC-04。
- [x] T-03 离线数据、收藏和偏好
  - owner_stage: work。依赖 T-01。添加随包的只读索引与必要的所有者接口，复用现有档案和设置事务。按 V-02 验证标签搜索、收藏的增删和隔离、坏档回退、启动读回及旧档可读。若扩展已有持久层，复验其备份和恢复。AC-02、AC-03。
- [x] T-04 表情面板和文本交接
  - owner_stage: work。依赖 T-01 至 T-03。实现三页、搜索、星标、鼠标键盘、快捷键与笑脸共用打开入口。沿用现有宿主绑定和一次编辑会话，在 V-02 / V-03 夹具或探针里补可执行入口。AC-01 至 AC-03。
- [x] T-05 安装版双宿主验证
  - owner_stage: work。依赖 T-02 至 T-04。按 V-01 至 V-04 在隔离档案运行，保留最终安装图与两张草稿的对照、宿主焦点和正文结果、涉及的源码及包版本。AC-01 至 AC-04。
- [x] T-06 独立复审
  - owner_stage: review。依赖 T-05。核对冻结提交、至少一次 Unicode 完整写入和一次旧目标拒绝，复核 SD-01 至 SD-04。AC-05。
- [ ] T-07 合入、沉淀和归档
  - owner_stage: merge。依赖同一修订通过复审。完成规范沉淀、设计图链接复验与计划归档。AC-06。

## 9. 复审记录

`stage: new | plan_id: PLAN-016 | plan_revision: r1 | outcome: pass | next: work/T-01 | tasks: T-01..T-07 | acceptance: AC-01..AC-06`

草案与界面图已静态核对。首个可执行任务为 T-01。新增产品用例在相应任务创建并取证。

- 首次 Debug 加载和编译通过后，定向夹具执行 8 例、189 个断言无失败，夹具合计 0.068 秒。新增目录与键盘例 `emoji_panel_catalog_keys` 0.049 秒，布局和命中变化在 `candidate_layout_wrap_narrow` 0.000021 秒、`candidate_metrics_dpi` 0.000008 秒、`candidate_window_render_click` 0.019 秒通过。两次初始失败分别是通用词 `laugh` 与 CLDR 同名排序，以及 32 DIP 图标点击区大于旧页脚。
- 试装 v0.3.17 后 DLL 与包内一致。沿用已验证的管理器和锁定的 15 个 librime 文件。Alt 组合未通过，转用 F2 后两个宿主均打开表情面板并保持焦点和正文。记事本实际提交 🇨🇳、👩‍💻 和颜文字成功。回放发现面板拦截 Shift+Tab 后，旧键路仍可将 Shift 松键当作中英文切换，导致收藏流程失败，已修正组合标记，待同安装身份回放。第一轮 F2 两宿主用例分别 2.252 / 4.808 秒，均因内部断言失败留待复验。

### 实施验收

- T-01、T-02。WinForms 与记事本使用同安装版本打开。Alt 组合在原生宿主失败，经验证定版为 Ctrl+Shift+F2。候选区域与右下图标条采用单个非激活窗的分离区域。真实渲染及点击夹具通过，100% 和 200% 的同源布局、32 DIP 按钮和间隙拒收通过。记事本 200% 运行图摘要，表情 `F8D1FB2A3E7A1AA01E4D8055403ADD5C46E1D97983BB25B0316AB4C95F9C63FD`，候选及工具栏 `98380F499B5BE054A0B143D40625E902E771125955B42BA19F91F7DBC7076E42`。
- T-03。Unicode Emoji 15.1 和 CLDR 46 锁定离线资源，共 3,773 个完全限定 Emoji 与 32 个内置颜文字。两份隔离设置分别收藏，交叉档案起始为空。WinForms 保存后重启宿主与所有者，改用 F1 成功，F2 让回宿主，取消收藏无正文写入。旧格式、新键和失败保留复用原有 `user_settings_store`。
- T-04、T-05。安装 v0.3.17 退出 0，无需重启。包 SHA-256 `1B9008EFF83CEB56FE7DB407130D03B6E3215A117B406D942EC51A5689A1644E`，已装 DLL `7B59F2F5243EC9D1B4D8AEE0614058176E6C5489A7DF96B7CBE1150CB884D981`，来源待合入分支的同一发布构建。WinForms 19/19、记事本 23/23。两者均以目标编辑器 UTF-16 验证肤色组合、国旗、ZWJ 和颜文字。真实「截图😂」整体写入，Esc 回原候选。额外保护回放 11/11，覆盖旧点击、只读、密码和局部分词。记事本先通过 21/21，增测遇到 UIA 前导空格和测试窗口取焦问题，最终通过唯一临时文件哨兵核对并归一化该界面前后标记。Edge 独立档案的本地网页 textarea 以 ROS 2 到达作为 AutoInput 激活对照，F2 后真实上屏 😂，宿主 HWND 焦点未变。当前系统只登记一个 AutoInput TSF 配置，未改动系统级语言切换偏好。
- Debug 定向回归准备与构建分开。候选绘制/命中、组合、快捷键、设置、英文候选、路径标点及学习共执行 20 例、649 断言，失败 0。夹具执行 3.730 秒，显式编译档案准备 7.895 秒，外层 11.664 秒。新目录/导航 `emoji_panel_catalog_keys` 0.050 秒，布局窄幅 0.000039 秒，缩放 0.000008 秒，窗口绘制命中 0.023 秒，真实引擎的完整/局部选择 0.507 秒。验证在工作树执行，正式包构建与部署单独取证。

| 新宿主用例 | 覆盖 | 用例时间 | 脚本总时长 |
|---|---|---:|---:|
| WinForms Core | 双入口、收藏、四种 Unicode、中文与英文 | 7.199 秒 | 8.203 秒 |
| Notepad Core | 同功能和独立窗口、真实文本读回 | 7.532 秒 | 8.162 秒 |
| WinForms Protection | 过期点击、只读、密码、局部选字 | 4.186 秒 | 4.533 秒 |
| WinForms Saved | 进程重开、F1 改键、删除收藏 | 3.763 秒 | 4.167 秒 |
| Edge 本地文本框 | Ctrl+Shift+F2、焦点和真实写入 | 1.636 秒 | 2.047 秒 |

`stage: work | plan_id: PLAN-016 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-016/auto-input | branch: codex/plan-016-dev | base_commit: 623357f26555d72d6dc321b1d15c7e90cc79c25a | code_commit: 5f97491b0d903bbba11c30736ccc3b1aaf9ae447 | dependency_revisions: librime 1.13.1 / Unicode Emoji 15.1 / CLDR 46 | task_ids: T-01..T-05 | blockers: none | next_responsible_role: review`

`stage: goal | plan_id: PLAN-016 | plan_revision: r1 | round: 1 | from: work | to: review | status: reviewed | outcome: pass | worktree: D:/autostack/.wt/input-016/auto-input | commit: 5f97491b0d903bbba11c30736ccc3b1aaf9ae447 | next: review`

### 复审验收

同一会话在冻结提交上重新核对代码、包身份、断言和规范。实际未使用单独评审会话。本次提交没有与 Plan 无关的差异。

| 工作验收 | 冻结证据 | 结论 |
|---|---|---|
| AC-01 | 实际饰面截图、`candidate_window_render_click` 测有点击区和真实 HRGN 空隙、窄窗口与缩放。 | pass |
| AC-02 | 有效配置的 WinForms、记事本与 Edge，以及仅鼠标入口的禁用热键对照。同档重开、变更 F1、删除收藏和隔离均已实测。 | pass |
| AC-03 | 核对版本、焦点、上下文和选区绑定。对照局部分词及过期点击，复验肤色、国旗、ZWJ 和颜文字实际写入。 | pass |
| AC-04 | 复用冻结 Debug 命令、标点规则、中文和英文候选、设置、候选一次提交及精确学习回归。 | pass |

复审 Debug 定向 6 例、139 断言，失败 0。实际执行 0.069 秒，外层 0.337 秒。目录及键盘样例 0.051 秒，窄布局 0.000054 秒，绘制点击 0.018 秒。隔离 WinForms 新增禁用对照运行 2.101 秒，脚本 3.052 秒，10/10。F1、F2 均保持关闭，点击笑脸仍在原焦点打开。没有新的运行时源码变化。

| 规范 | 冻结 SHA-256 |
|---|---|
| `docs/specs/autoime/emoji-panel.md` | `7B74B0D6CEE46341094C891947A44BE627B9F8827E15E82EC73755EA2BB7EA78` |
| `docs/specs/autoime/input-preferences.md` | `C534E0BB8F3E7824463BCF642099535134AFC24E72A00E57BC1D7D0026306FD5` |
| `docs/specs/autoime/segment-selection-learning.md` | `874C56D0E34D6418C7141032F8AED6618968E193296A01664D42161F51F016D3` |
| `docs/specs/autoime/windows-daily-use.md` | `6C739D9F3D0DF5EE550B8C5747DAAC14B51AFF74DF8AF0D08DB98EA3BD25FAEB` |

`stage: review | review_scope: final | reviewer_identity/limitations: same-session frozen review | plan_id: PLAN-016 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-016/auto-input | branch: codex/plan-016-dev | reviewed_commit: 5f97491b0d903bbba11c30736ccc3b1aaf9ae447 | base_commit: 623357f26555d72d6dc321b1d15c7e90cc79c25a | dependency_revisions: librime 1.13.1 / Unicode Emoji 15.1 / CLDR 46 | spec_inputs: SD-01..SD-04 above | acceptance_results: AC-01..AC-05 pass | pending_closeout_gates: package acceptance, ff-only, archive, guard and cleanup | findings: none | next: merge`

`stage: goal | plan_id: PLAN-016 | plan_revision: r1 | round: 2 | from: review | to: merge | status: reviewed | outcome: pass | worktree: D:/autostack/.wt/input-016/auto-input | commit: 5f97491b0d903bbba11c30736ccc3b1aaf9ae447 | next: merge`

### 合入与归档

- PLAN-016:r1 的合入检查基于冻结提交 `5f97491b0d903bbba11c30736ccc3b1aaf9ae447`。先等候并核查 AutoLang 其他测试活动，此处为 AutoInput 独立离线包的定向门槛。单线程 Debug 探针准备 17.418 秒。`pwsh -NoProfile -File windows/installer/run-t07.ps1 -Keep` 共 33/33，失败 0，脚本 24.0 秒、外层 24.257 秒。干净档部署 5.765 秒，包内冻结语料探针 11.698 秒。覆盖资源一致、原档短语与术语升级保留、实际安装的 DLL/引擎/部署工具与包内相同。
- 工作树 reparse point 检查通过。重新对齐 main 未变更复审 SHA。main 以 `git merge --ff-only codex/plan-016-dev` 前进到交付提交。四个 Canonical Spec 实际文件摘要与复审表一致。安装烟测 `verify_registered.exe` 退出 0，`registered=1 enabled=1 path_matches_expected=1 version=0.3.17.0`。
- 两张 GPT 设计图在 Git 中作为设计输入保留。表情图 SHA-256 `F933237C4EA218DA00A1C6C323317F47DCA5AD6A8BF6A36651BD8954C2F39292`，候选工具栏 `01FC2F6CE19D9E4261FC98CA0BE3E381DDCCE2377B3BFBECA36DB560390042DD`。运行时截图和日志摘要已并入本 Plan。

`stage: merge | plan_id: PLAN-016 | plan_revision: r1 | outcome: pass | checkpoint: prepared,landed,canonical_verified | delivery_commit: 5f97491b0d903bbba11c30736ccc3b1aaf9ae447 | next: archive and cleanup`

### 清理检查点

- 归档已提交为 `901238ab35a4c72ef1f31242d31b61d02a9edbdb`。对实际归档位置重验链接、三页及工具栏图稿引用、路线入口、状态和验收计数。两张计划设计图与归档同在 Git。
- 已核对交付提交为 main 的祖先。工作树的受管理登记、文件和分支已移除。测试输出汇总后，验过无 reparse point 的计划暂存区按登记移入回收站，共 477 个文件、107,003,793 字节。独立离线包临时目录亦已清理。
- 工作树路径 `D:/autostack/.wt/input-016/auto-input` 只剩空目录。Windows 报文件正在使用，诊断确认记事本 PID 26152 的工作目录仍指向它。该窗口含其他标签，等待用户保存并关闭。安装完成后的测试 PowerShell 持有的第二个句柄已释放。清理任务在空目录可删除后收口。实现、验收和归档记录均已提交。

`stage: merge | plan_id: PLAN-016 | plan_revision: r1 | outcome: blocked | checkpoint: archived,worktree-deregistered,evidence-cleaned | archive_commit: 901238ab35a4c72ef1f31242d31b61d02a9edbdb | blocker: Notepad 26152 holds the now-empty directory | next: remove empty directory after Notepad closes`

`stage: goal | plan_id: PLAN-016 | plan_revision: r1 | round: 3 | from: merge | to: merge | status: archived | outcome: blocked | worktree: D:/autostack/.wt/input-016/auto-input | commit: 5f97491b0d903bbba11c30736ccc3b1aaf9ae447 | next: user`

## 10. 待澄清事项

默认热键和非激活窗内分离区域的做法已记录在 §4。本计划按同版本包交付。仅剩记事本释放空目录后的清理，关闭条件见 §9。

<details>
<summary>GPT 图稿生成提示词</summary>

```text
Use case: ui-mockup. Create a high-fidelity raster reference for the original AutoInput Windows desktop “表情” popup. This design borrows the idea of search, tabs and an emoji grid from Windows Win+period, and uses an original compact AutoInput layout. Render a single straight-on interface at 2x on a plain light neutral background, visually centered and filling about 82% of a square-ish canvas. No surrounding app, device bezel, annotation, logos or watermark. Use the AutoInput visual system: almost white blue-tinted surface #FAFCFF, thin subtle blue-gray border #D9E3F1, compact 12px rounded corners, very light soft shadow, high-contrast ink #182536, secondary text #596B80, cobalt #2865DC and pale blue #E8F0FF. Flat vector-like line icons, crisp native desktop type, Segoe UI with Microsoft YaHei UI-like simplified Chinese. Design a roughly 384 DIP wide popup, compact and information-rich. Top row left shows exact title “表情”, right a small close icon. Next row has exactly three compact labeled tabs in the order “收藏”, “Emoji”, “颜文字”. Use a star, an outlined smile, and a small text-face icon, respectively. Highlight “收藏” with a light-blue filled pill. Next row is a single outlined search field with magnifier and the exact placeholder “搜索表情”. Its border uses alpha-subtle cobalt. Below, render the default populated favorites page. First small heading “Emoji”, then six equally spaced favorite emoji in a single grid row: 😂 😊 ❤️ 👍 🎉 🌙. Show a cobalt outline and small warm-gold star on the first tile to demonstrate focus and favorite. Then a modest separator, a small heading “颜文字”, and two spacious single-line text tiles displaying “(＾▽＾)” and “(｡•̀ᴗ-)✧” legibly. Tabs and section headings are the only labels apart from title and search. A cobalt fill is reserved for accent hints, generous enough click areas, little ornament, simple clean product screenshot. Exactly one panel, no GIF, no extra toolbar, no extra tab, no stock photos. Ensure the Chinese labels are verbatim and the focus outline is distinct.
```

```text
Use case: ui-mockup. Create a high-fidelity raster reference showing ONE original AutoInput Windows desktop candidate popup plus its physically separate floating icon toolbar. Landscape canvas, centered composition on a very pale solid gray background, no application window, no device, logo, annotation or watermark. Use the same AutoInput visual system as its emoji popup: almost white blue-tinted surface #FAFCFF, thin subtle blue-gray border #D9E3F1, compact 12px rounded corners, very light soft shadow, high-contrast ink #182536, secondary text #596B80, cobalt #2865DC and pale blue #E8F0FF. Native-looking desktop type, Segoe UI with Microsoft YaHei UI-like simplified Chinese. The candidate popup is a shallow horizontal card. At its upper left, understated roman preedit text exactly “jie tu”. On its second and last row, a single horizontal line of five numbered choices with accurate typography and spacing, exactly “1 截图”, “2 戒涂”, “3 接”, “4 借”, “5 解”. The first choice is a clearly cobalt filled rounded selection with white text, and numbers are a subtle secondary color in the other choices. The candidate card ends immediately after this row. Below this card on the right, leave a visible background gap around 10 DIP; separately float a small white rounded tool strip with its own hairline border, slight shadow and three evenly spaced icon-only buttons, left to right: an outlined split-rectangle segmentation icon, a secondary slanted eraser icon, and a cobalt outline smiling face in a pale blue square hit area. Add a subtle vertical separator before the smile if space allows. No written actions or letter labels inside or beside the toolbar. No extra buttons, no thick saturated frame, no line joining the two surfaces. Make the gap, right alignment, and distinct independent hit zones visually obvious. Use close-up product framing so that the pair fills most of the image width, with just enough empty margins. Complete both surfaces without crop. Exact string “jie tu” and exactly five candidates.
```

</details>
