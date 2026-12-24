# AutoInput Windows 日用基线（PLAN-078）

AutoInput Windows x64 在「日用」阶段的用户可见行为基线：候选窗形态、两个（或
更多）宿主并行时的共享引擎与学习、版本交接、离线交付与迁移前提。拼音召回与
质量口径见 [pinyin-quality.md](pinyin-quality.md)，个人短语/术语的数据与事务
合同见 [phrase-management.md](phrase-management.md)，架构决策见
[Design 07](../../design/07-auto-input-shared-engine.md)。图形管理、分段造词、
云同步、Linux 前端不属于本规范。

## 1. 候选窗

- 顶部工具栏下方是预编辑行。候选按引擎标签从左到右排列，标签、顺序和页内序号来自引擎。
- 默认候选窗采用淡蓝底（`#E7EEF8`）、2 px 蓝边（`#2663E8`）和 5 px 圆角半径。
  预编辑和候选正文为 18 px，编号为 14 px（以 96 DPI 为基准）。当前候选使用方形蓝底与白色正文。
  局部分词保留已确定前缀、待选片段与其余预编辑的颜色层级。
- 语音、分词、忘记学习、表情与符号依次固定在顶部工具栏右侧。不可用的操作弱化显示并忽略点击。
  点麦克风或按 F1 打开[离线语音](voice-panel.md)，空闲时默认用 Ctrl+Shift+F1。分词使用 F2。
  点笑脸或在候选窗内按 F3，在同一窗口内把候选行切换为[表情网格](emoji-panel.md)；
  点 `Ω` 或在候选窗内按 F5，在同一窗口内切换为[离线符号面板](symbol-panel.md)，两者支持原位互切。
  工具栏另设 `AI` 按钮与 `F4` 助手位：候选态裸 `F4` 或 `Ctrl+Shift+F4`（含语言/按键 sink 的 preserved key）打开
  [AI 助手](ai-assistant.md)的非激活预览；无候选且无助手面板时裸 `F4` 归宿主，空闲与选区用 `Ctrl+Shift+F4`。
  F1 语音、F2 分词、F3 表情、F5 符号与 `emoji_shortcut` 自定义优先级不变。
- 测量、绘制、高亮与点击命中使用同一批矩形。超长候选在其点击区域内以省略号收尾，
  职责不同的区域与留白使用各自的点击规则。
- 工作区过窄时同页换行。光标贴近屏幕边缘时窗口限制在工作区内，表情态优先缩短网格并支持滚动。
  每显示器 DPI 缩放字体与度量。
- 输入指示器：切换器列表与任务栏徽标都显示 AutoInput 的橙色图标。要求**两级注册**：机器级 `HKLM\...\CTF\TIP\<clsid>\LanguageProfile\0x0804\<profile>`（激活/枚举/切换器，InstallServer 经 regsvr32 写入）与**每用户** `HKCU\Software\Microsoft\CTF\TIP\<clsid>\LanguageProfile\0x0804\<profile>`（`Description/IconFile/IconIndex/Enable`，任务栏徽标读这一份；缺了它徽标退回语言名“简体”，切换器仍正常）。`enable-user-list.ps1` 以安装用户身份写每用户项，`disable-user-list.ps1` 删除；`IconFile` 指向随包 `autoime.ico`（缺失时回退 DLL）。
- 中文组合交互：数字键与鼠标选中同一项；数字在**可见中文候选页**上总是按标签选中该项（即使引擎会把数字并入大写表码，如 `SQ`+`1` 不得变成 `SQ1`）；数字/鼠标选择按页内索引提交；页版本不符或
  索引越界的点击一律忽略（不提交、不学习）。弹出窗从不取得前台激活，点击
  预编辑行、留白与页外不改变焦点或正文。
- 自查：`autoime_fixture` 的 `candidate_layout_*`、`candidate_window_render_click`
  （真实窗口渲染像素 + 真实点击映射），以及 `run-t05` 之后的宿主走查。

### 1.1 英文候选（PLAN-014）

在输入设置打开「英文候选」后，英文模式继续由宿主逐键上屏。
光标旁已有完整可辨认的字母前缀时，候选窗可显示离线前缀补全和个人词组。查询匹配
2 至 32 个 ASCII 字母，当前词左右以文档边界或空白分隔。词组完整短码优先，随后按
字母序给出单词补全。系统单词支持小写、全大写和首字母大写，个人词组保留保存时的原文。

单击候选可确认。键盘用 Ctrl+Shift+Insert 进入选词，再用左右键浏览、PageUp 或 PageDown 翻页、Enter 或候选
数字键确认、Esc 取消。候选可见期间，进入选词前普通键仍由宿主处理，包括空格、数字、
Tab、Enter 和箭头。所有者不可用或当前文本不可验证时关闭候选，原文留在宿主。
密码、禁用和只读编辑范围只保留宿主行为。

确认绑定当前编辑上下文、光标和候选版本，并在替换时复核目标前缀字面文本。
切焦、改选区、切模式或旧页点击不产生替换。英文候选专用查询与中文拼音和现有英文
别名准入独立。设置及数据合同见 [input-preferences.md](input-preferences.md) 和
[phrase-management.md](phrase-management.md)。

### 1.2 离线符号面板（PLAN-019 r3）

中文/英文可编辑目标上可通过工具栏 `Ω`、候选态裸 `F5`、空闲 `Ctrl+Shift+F5` 或语言栏右键菜单「插入符号…」打开[离线符号面板](symbol-panel.md)。
密码/PIN、只读或禁用的目标不打开；无候选且无面板时裸 `F5` 交给宿主。

- 内置「常用」「标点」「数学」「序号」「图形」五类符号，支持名称/拼音离线检索（如 `dunhao` → `、`、`jifen` → `∫`）及共享引擎 `symbols.yaml` 201 个官方分类词条融合去重。
- 支持当前候选行高亮与 `1`–`6` 直接选词、`PgUp`/`PgDn`/`,`/`.`/`-`/`=`/方向键切行与移动、`Tab`/`Shift+Tab`、`Backspace`/`Delete`、`Ctrl+V`、`Space`/`Enter`/单击提交与 `Esc` 取消。
- 查找使用所有者的随包资源只读索引，不写入学习库；候选窗始终保持非激活状态，切焦、移动光标或切换模式使面板失效。

## 2. 多宿主、共享引擎与学习

- 同一 Windows 用户只有一个可写词库所有者：`autoime_engine.exe`（每用户一个，
  互斥单实例）。TSF DLL 不加载 `librime`、不打开用户目录，只经本机命名管道
  转发会话操作与提交。
- 所有者按**用户数据根**区分：默认 `%LOCALAPPDATA%\AutoIME\rime` 使用无后缀
  实例；其它数据根（环境覆盖、`--user-data-dir`、隔离测试目录）使用
  `profile-<路径哈希>` 实例，拥有独立管道/互斥与独立词库。不同档案之间不共享
  学习；部署工具也按同一规则寻找对应所有者。
- 每个宿主/编辑上下文持有独立会话；组合、页码与页版本互不串扰。组合期间别的
  宿主输入不改变本窗口的预编辑与候选。
- 用户确认（确认候选并成功写入正文）写入 `%LOCALAPPDATA%\AutoIME\rime` 的同一
  用户词库；同一用户的其它已打开宿主在**下一次组合**读到更新。补充词
  （`autoime_words`）与普通词同一学习域。
- 取消（Esc/宿主终止）不写入；宿主正文写入失败时客户端调用 `Forget` 撤销刚学到的
  条目：编码为空时所有者复用该会话最近一次组合/确认的编码并翻页查找候选，会话
  从未上报编码时放弃并记录；失败不产生第二次学习。所有者重启后学习保留。
- 所有者不可用（未启动、崩溃、重部署）时按键透明直通，不删除文档内容；重新
  可用后下一次组合重新接入并重建会话，绝不退化为第二个词库所有者。

## 2.1 桌面入口与个人数据（PLAN-003/PLAN-004/PLAN-006）

- Windows 任务栏的输入指示器使用 TSF 档案提供的 AutoInput 品牌图标，以及由
  `GUID_LBI_INPUTMODE` 提供的「中／英」模式图标。Windows 11 25H2 中只启用一种输入法时，
  系统收起用于切换输入法的品牌图标，仍显示模式图标。
- 单击 Shift 与左键点击模式图标切换当前 TSF 会话。引擎确认后更新系统转换位与图标。
  有效单击 Shift 还显示约一秒的「中文」或「英文」提示，保留原文本焦点。
  Shift 组合键不产生提示，失焦、禁用或切走输入法时清除提示。
  右键菜单提供「输入设置…」和「添加到个人词库…」。浏览或取消菜单期间保留正常编辑框的
  键盘焦点及组合，选择命令后才打开并激活对话框。
- 所有者默认使用原生 TSF 入口。`AUTOIME_LEGACY_TRAY=1` 可为启动时的所有者启用每会话
  一个旧通知区域图标，供兼容验证。
- **窗口所有者**：两个窗口都由每用户 `autoime_engine.exe` 创建（它同时是词库与设置的
  唯一写者）。TSF 侧只转发 `kOpenUi`，不自己开窗、不直接写用户数据。
- **个人中文词库**：`autoime_personal.dict.yaml` 为个人数据，随安装模板投放，之后由
  收词事务独占写入；升级与重部署不覆盖。数据、读音与事务合同见
  [personal-chinese-lexicon.md](personal-chinese-lexicon.md)。
- **输入设置**：`%LOCALAPPDATA%\AutoIME\settings.ini` 为每用户配置，字段、缺省、
  生效边界与标点优先级见 [input-preferences.md](input-preferences.md)。旧档案缺字段
  取缺省，已有键保留。
- 升级保留两者与学习库；卸载默认保留，`--purge` 才删除。二者都进入备份范围
  （[PLAN-005](../../plans/archived/005-personal-data-backup-and-restore.md)）。

### 2.2 档案备份与恢复（PLAN-005）

- 单文件 `.aipb` 携带输入设置、显式短语、个人英文术语、个人中文词库和学习库；
  格式、上限、预览和退出码见 [profile-backup.md](profile-backup.md)。
- 恢复是整档替换：先在目标旁的暂存档案校验短语/术语/个人词条的真实召回，再写
  恢复日志、交换目录并重新部署。非空目标必须用预览摘要确认；旧档自动写成
  独立快照，可再次预览或恢复。
- 恢复期间所有者先结束 librime 并保持单写者锁，活动组合全部失效；宿主下一次
  组合重建会话并读取恢复后的档案。恢复失败（坏档、暂存校验、发布或核验失败）
  回到恢复前的完整档案，宿主仍可继续输入。
- 命令行与管理器使用同一业务服务；设置窗口提供「备份个人数据…」「预览备份…」
  「恢复备份…」。普通用户权限即可完成，备份内容不经过提升权限的所有者入口。
- 验收：`manager/tests/profile-backup.ps1` 覆盖分层导出、学习跨进程保留、确认绑定、
  旧档快照、重复恢复、坏档拒收、所有者协调及失败回滚；安装版由设置窗口完成
  一次备份、预览和恢复，并记录包、DLL、引擎与资源身份。

## 3. 版本交接与部署
- 客户端与所有者用协议版本握手；不匹配的客户端拒绝接入，不做部分兼容。
- 资源升级由所有者执行部署（内容哈希 + 上一可用版本回退）；运行中的第二个
  工具不得替换所有者已映射的文件，`autoime_deploy` 命中同用户目录所有者时
  转发重部署并报告 `via=owner`，不同用户目录才走进程内路径。
- librime 重部署终结原生会话。共享所有者按连接保留逻辑会话，下一次按键前绑定新代次，
  恢复该会话的中英模式并读取已保存的输出设置。新词库用于该键，旧候选与待确认提交失效。
- 安装/升级在替换文件前停止运行中的所有者（`taskkill`，跳过其一次优雅 finalize，
  LevelDB 日志随后恢复），`restartreplace` 仅作回退；宿主在下一次组合重新拉起
  新版本所有者。所有者的命名管道在创建时显式授予当前用户 SID 完整访问，因此即使
  所有者由提升权限的宿主（如安装窗口的 TSF 激活）启动，普通权限的输入法也能连接；
  管道按“同一用户”授予访问，是明确的同用户信任边界（跨用户的完整性边界问题见
  [AUTOIME-OWNER-INTEGRITY](../../plans/DEBTS.md#autoime-owner-integrity)）。被宿主映射的锁定数据
  （`rime.dll`、`data\`）在版本相同时用 `onlyifdoesntexist` 跳过，不在升级时触发
  「文件占用」中止。
- 所有者空闲 10 分钟后先 finalize 用户库再退出，不长期占用可写词库。

## 4. 离线交付与身份

- 交付物：`AutoInput-Setup-x64.exe`（Inno Setup 6，机器级）+ 同名 `.sha256`。
  包内含 TSF DLL、引擎所有者、部署工具、管理器启动器与 Auto 源、方案与词表
  （含个人英文术语模板与个人中文词库模板）、锁定的 librime 1.13.1 与朙月/OpenCC/essay
  数据。
- 锁定清单：`windows/installer/bundle-manifest.json` 逐文件记 SHA-256；打包脚本
  不一致即失败、不产包。仓库内 `shared/resources/README.md` 与清单两处一致。
- 离线：安装、首次部署与日常输入全程不需要网络；安装时预部署词表，首次按键
  不等待编译。
- 升级保留 `%LOCALAPPDATA%\AutoIME\rime` 的 `custom_phrase.txt`、个人英文术语
  文件与学习库；卸载默认保留用户数据，`--purge` 才删除。
- 身份记录：安装包 SHA-256、`manager/identity.txt`（rustc/ACE rev/源码哈希）、
  引擎与资源版本（所有者 `Hello` 返回 `resources_version`）三者共同构成发布身份。

## 5. 验收基线

| 面 | 证据 |
|---|---|
| 候选窗 | `autoime_fixture` 的 5 个候选窗/布局用例（真实窗口渲染像素 + 点击映射 + 页版本反例） |
| 共享学习 | `rime_shared_probe` 17 项（双进程双向学习、组合隔离、所有者被杀/重启、单所有者守卫、P95 < 10 ms、无 `LOCK`） |
| 补充词学习 | `autoime_fixture` 的 `supplement_learning_shared_db`（确认写入、取消不写） |
| 英文准入与术语 | `shared/tests/en-admission.json`、`user-terms.json` + `run-t05.ps1` 整链 |
| 部署/回退/升级 | `windows/ime/tests/run-t04.ps1` |
| 个人词库与收词 | `windows/ime/tests/run-plan003.ps1`（读音、三种拼写、重开、负例、事务与失败）+ 夹具 `personal_*`、`engine_declined_punctuation` |
| 输入设置 | `windows/ime/tests/run-plan004.ps1`（缺省、旧档案、简繁/字宽/标点真实候选与上屏、跨进程、失败保留） |
| 桌面入口 | Windows 11 x64 安装版。记事本和 WinForms 验证原生两图标、Shift 和点击切换、右键焦点及组合；单输入法配置另验系统只显示模式的行为。 |
| 包 | `windows/installer/run-t07.ps1`（哈希、清单、模拟安装部署、升级保留） |
| 真实宿主 | 管理员安装后的记事本 + 浏览器双宿主走查（本计划 §10 记录执行条件） |

## 6. 迁移前提

`` 具备独立建仓条件（构建、数据、测试、发行均不依赖
AutoOS 桌面）；拆分边界、历史/许可、AutoOS 集成方式与 009/010 归属见
[独立建仓评估](../../design/strategy/auto-input-standalone-repo-assessment.md)。
建仓本身是用户决策，不在本规范内执行。

## 7. 显式选区快查（PLAN-028 / AutoOS PLAN-087）

- 显式 `Ctrl+Shift+L`（TSF preserved key）只读当前选区并打开共享 AutoLookup 快查面板；与 F1–F5 及既有候选键位无冲突。
- 密码、受限编辑、组合预编辑、空/全空白选区与 >512 UTF-8 字节输入本地拒绝，零网络/零 broker 交接；正文不写入命令行、环境变量或日志。
- 快查不改动正文、预编辑、候选与学习数据；关闭面板返回原有效顶层窗口，不抢用户已切换的新前台。完整消费契约见 [quick-lookup.md](quick-lookup.md)。
- T-03 实测（2026-12-24）：WinForms（含 `ES_PASSWORD`）与 Notepad 四宿主阶段 4/4 在 ≤10s 内通过（每例含宿主启停与清理），验证正文/预编辑/学习数据不变、突发 200ms 去重、空选区本地拒绝、Escape 焦点返还及关窗后同服务重开；与 Reader 跨宿主同源回放 5/5 通过。证据见 [T-03 记录](../../plans/evidence/028/t03-host-joint-verification.json)。
