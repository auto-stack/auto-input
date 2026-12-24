# AutoInput 已知债务与风险

## AUTOIME-FORGET-SIMPLIFIED-RANK-CHECK

共享引擎夹具的忘记学习排序断言。状态 open。由 PLAN-015 的基线对照发现。

- **复现**　Windows x64 Debug 夹具，使用锁定的随包 librime 和隔离档案，执行 `autoime_fixture.exe remote_engine_session`。在 `sd` 的学习标志消失后，断言首选为「是的」失败。PLAN-015 开工基线 `82970ee` 和视觉改版都出现该断言失败。
- **PLAN-019 复验**　从 `7b343ab` 构建的原版夹具和原版 Owner 在隔离档案仍复现同一断言：忘记后的 `sd` 首选为「是」，预期为「是的」。原版夹具配 PLAN-019 Owner 亦复现，故不据此改变检索交付的拼音排序。
- **关闭条件**　采集相同冷档中学习前和忘记后的 `sd` 排序，明确首选是否是合同。保留精确忘记、其他读音学习和系统候选仍可用的断言，再使同一夹具稳定通过。

## AUTOIME-OWNER-INTEGRITY

共享所有者完整性边界。状态 open。

[PLAN-078](archived/078-autoime-windows-daily-use-closeout.md) 交付的管道 DACL 修复使普通权限（Medium/Low IL）的同用户进程可连接由提升权限宿主以 High IL 启动的共享所有者；kDeploy 会让该 High IL 进程解析调用方指定的 Rime YAML，形成 Medium→High 的同用户信任跨越（未证明可利用，需 librime 解析缺陷）。
**Owner**：用户/后续计划（AutoInput 引擎启动路径）。
**Closure**：所有者以 Medium 令牌启动，或启动时主动降低 IL 并给管道 Medium 完整性标签，使 Medium→High 路径消失；在此之前保持 open。

## AUTOIME-MODE-FEEDBACK

Windows 原生输入指示器、模式切换和菜单焦点。2026-11-27 起用户反馈，原生指示器和 Shift 短提示已关闭。 [PLAN-006](archived/006-windows-native-tsf-input-indicator.md) 承接。

- **旧版表现**　任务栏通知区域只看到 AutoInput 标识，缺少独立的「中／英」状态图标。切换时也没有类似 Caps Lock 的短时提示。旧语言栏按钮会按模式返回不同提示文字，图标始终相同。 [当前原生实现](../../windows/ime/lang_bar_item.cpp)
- **现象**　0.3.8 的品牌图标出现在普通应用通知区溢出菜单中，切换文字是灰色提示。用户右键打开该菜单时观察到系统「输入法已禁用」的 ×。菜单会尝试激活独立引擎窗口，右键瞬间的焦点和禁用提示仍需同步取证。 [应用托盘实现](../../windows/engine/engine_ui.cpp)
- **安装版（2026-11-30）**　v0.3.11 已在 Windows 11 25H2 26200.9974 的记事本与 WinForms 验证双图标、Shift 和点击切换、原生右键菜单及焦点。系统在只启用一种输入法时收起用于切换输入法的品牌图标，仍显示模式。v0.3.12 重验通过并归档。v0.3.14 在 WinForms 和记事本通过短提示切换、自动隐藏与焦点验收。 [PLAN-006 证据](archived/006-windows-native-tsf-input-indicator.md#9-复审记录)
- **关闭条件**　用实际安装版在两个普通 Windows 文本窗口检查系统品牌与「中／英」两项。Shift 或点击模式图标各切换一次，图标与实际输入一致。原生右键菜单可进入设置和收词，打开与取消期间保持文本焦点，无虚假禁用 ×。密码和宿主真实禁用行为保持。 [PLAN-006 验收](archived/006-windows-native-tsf-input-indicator.md#7-验收标准)

## AUTOIME-PROGRAMMER-PUNCTUATION

中文模式下的程序员标点预设与设置入口。2026-11-27 用户反馈，状态已关闭。由 [PLAN-002](archived/002-windows-programmer-mode-and-shift-feedback.md) 承接。

- **旧版表现**　用户输入 `/` 默认得到「、」，按 `Shift+-` 得到「——」。方括号、花括号和尖括号对应的符号入口会提供「」、『』或《》等中文标点。 [现行标点规范](../specs/autoime/pinyin-quality.md#shift-符号与按键所有权) · [当前方案](../../shared/resources/autoime_pinyin.schema.yaml)
- **程序员模式**　开启后，中文模式使用下表规则。关闭后，使用普通中文标点行为和默认上下文规则。[PLAN-007](archived/007-programmer-mode-default-on.md) 将新档案与缺项档案的默认值改为开启，保留已有的显式关闭。

| 开启时的输入 | 期望行为 |
|---|---|
| `/`、`Shift+-` | 分别直接上屏 ASCII `/`、`_`。 |
| 方括号、花括号、尖括号对应按键 | 直接上屏按键产生的 ASCII 字符 `[`、`]`、`{`、`}`、`<`、`>`。 |
| 连续输入 `--` | 可原样提交 `--`，也可选择「——」作为候选。 |

- **0.3.14 安装版**　原生「中／英」右键菜单的「程序员模式」与设置窗共用持久项。WinForms 已验证默认勾选、显式关闭再开启、同一光标处 `--` 可选「——」和菜单「插入符号…」。记事本与 WinForms 的显式候选、符号入口与 Shift 短提示均通过。 [设置规范](../specs/autoime/input-preferences.md#4-标点优先级)
- **验收**　在已安装的 AutoInput 中保持中文模式，打开开关后回放路径、除法、带下划线的标识符、三类括号和 `--` 的两个提交分支。关闭后按普通中文规则复验。切换窗口和重开宿主后读回同一开关状态。`Shift+-` 仍按组合键处理。实施时核对现有 `/` 开头的符号入口，并按模式更新标点断言。

## AUTOIME-CONTEXTUAL-PUNCTUATION

中文模式输入英文字面量及小数。2026-11-27 用户反馈，状态已关闭。由 [PLAN-002 T-07](archived/002-windows-programmer-mode-and-shift-feedback.md#8-执行步骤) 承接。

- **复现**　中文模式键入 `auto-shell`，连字符不显示，按 Enter 得到 `autoshell`。用户也观察到 `5.4` 变为 `5。4`。空词库实测 `auto` 已有只覆盖前缀 `a` 的「啊」「阿」候选。
- **当前证据**　2026-11-28 本机注册并启用 v0.3.4.0，DLL 和共享引擎与当前本机构建一致。两者哈希均与此前归档的同版本安装包不同。隔离夹具通过，当前版本的实际宿主结果仍需与包和实载文件绑定。 [日用能力盘点](../design/05-auto-input-windows.md#8-日用能力盘点)
- **补测（2026-11-30）**　v0.3.10 的 WinForms 普通文本框仍把小数点转换为中文句号。v0.3.11 在标准 Win32 Edit 无法通过 TSF 取得光标前一字符时读取当前控件中的该字符，重新验收 `5.`、`5.4` 与 `12.34` 通过。密码框继续直通。 [PLAN-006 证据](archived/006-windows-native-tsf-input-indicator.md#9-复审记录)
- **0.3.14 补测**　WinForms 和记事本在两档均通过三种英文原样组合、两个即时小数点及中文选词和句号。
- **关闭条件**　已安装版本在中文模式且程序员模式关闭时能原样输入 `auto-shell`、`auto/shell`、`auto.at`、`5.4` 和 `12.34`，开档复验一致。用中文选词、普通标点、取消、切焦和移动光标做反例。

## AUTOIME-SINGLE-LETTER-RANKING

2026-12-01 由 [PLAN-011](archived/011-single-letter-candidate-ranking.md) 完成取证和修复。

- **`a` 首选「的」**　已修复。旧译码器会把合法 `de → 的` 误写成 `a → 的` 学习项。主词表与补充词现在共用同一拼音译码器；候选过滤按读音和来源排除这条旧记录。升级隔离旧档后 `a` 首选「啊」，合法 `de → 的` 和用户显式 `a → 的` 均可用。
- **`s` 首选「时」**　已完成归因对照。空档首选「是」；日用副本采集时「时」第 2，仅撤掉同读音下与它竞争的学习权重即可在隔离档复现「时」首选并正常提交。有效 `shi → 時` 学习继续参与排序，报告当时的精确权重未获得。
- **规范**　[单键候选与个人学习](../specs/autoime/pinyin-quality.md#单键候选与个人学习plan-011)。


## AUTOIME-GRAMMAR-PROBE-EVIDENCE

2026-12-23 登记，状态 open。[PLAN-024 复审 N3/N4](../reviews/024-rime-grammar-and-long-sentences.md) 的非阻断项。024 正式矩阵使用三轮实测，边界逐项核验通过。

- **复现**　在预备隔离档上检查 `run-plan024-ab.ps1` 的 `-LatencyRuns 0` 分支，所有者内存写零，未指定 `-ExistingRunDir` 时仍可能标为 `fresh-full-run`。两个编排脚本未检查副本清理超时。Windows 边界与 Linux LSB 的部分退格、提交和残留字段只输出日志。远程 `grammar_state()` 也只返回默认值，目前仅本地部署器消费。
- **关闭条件**　调试结果显式标为未测且无法通过交付检查，清理超时可检出。用反例验证边界不变量失效会令回放失败。远程语法状态明确不可用或与所有者一致，不能据默认值判定加载成功。
- **关联计划**　[PLAN-024 交付报告 §5](../reports/024-rime-grammar-and-long-sentences.md) · [PLAN-025](archived/025-local-neural-candidate-ranking.md) 复用回放时核实原始字段，独立跟踪工具加固。

## AUTOIME-PACKAGING-PAYLOAD

出包用的随包引擎与共享数据来源。2026-11-29 登记，状态 open（环境前提）。

- **事实**　本机已卸载小狼毫，`C:\Program Files\Rime\weasel-0.17.4\data` 为空（仅剩 `rime.dll`、`WeaselServer.exe`、`WinSparkle.dll`）。`windows/installer/build.cmd` 会先清空 `stage/`，因此在没有该数据目录时打包会中途失败，并同时删掉测试依赖的 `stage/rime`。
- **本次恢复**　`D:/autostack/plan-artifacts/plan-079/weasel-payload` 留有完整的 15 个锁定文件，逐个 SHA-256 与 `bundle-manifest.json` 一致；出包时以 `AUTOIME_WEASEL_ROOT=<该目录>` 覆盖来源即可。该目录属于 plan-079 的证据范围，归档清理时会被删除。
- **关闭条件**　重新安装小狼毫 0.17.4（或从官方发布包 `weasel-0.17.4.0-installer.exe`，SHA-256 `CF509534A8F5F8AF9C98ED7CBB8F135439F145A8CBE7E50EDE42BB5B5AB45C29` 核实后解包）恢复 `data/`，或把该载荷复制到一个稳定、不随计划归档删除的本地目录并在 `windows/installer/README.md` 记录路径。

## AUTOIME-QUICKADD-LIVE-SESSION

快速收词重部署后，已有宿主的会话恢复。2026-11-30 由 PLAN-006 实测登记。v0.3.12 安装验收和复核均已完成，状态关闭。 [PLAN-008](archived/008-windows-quick-add-session-recovery.md)

- **复现**　在 v0.3.11 的 WinForms 文本框里，用原生模式菜单保存「奥司他韦」。收词窗口确认成功。关闭窗口后在原文本框立即输入全拼，原会话没有恢复组合。隔离档案保存一条，另开 WinForms 已用 `astw` 和 `asitw` 召回。另开宿主的一次全拼验收输入 `aositawei` 后按 `1` 只得到 `1`，引擎回放有全拼召回。需核对宿主的首键、组合与候选提交。 [PLAN-006 证据](archived/006-windows-native-tsf-input-indicator.md#9-复审记录)
- **关闭条件**　设置不变时，收词或删除成功重部署后，原文本框下一次按键即用新会话正常组字。真实宿主可用全拼、简拼和混合拼音召回；隔离测试覆盖焦点返回、首键和中英模式保留。 [日用基线](../specs/autoime/windows-daily-use.md)
- **修复验收**　WinForms 一次保存，原文本框首键出现候选，三种拼法均提交「奥司他韦」。另开 WinForms 后三种拼法仍可提交。 [PLAN-008 实机结果](archived/008-windows-quick-add-session-recovery.md#9-复审记录)

## AUTOIME-PROFILE-EXTERNAL-WRITES

档案恢复与并行管理写入的互斥边界。2026-11-30 由 PLAN-005 登记，2026-12-01 在 PLAN-012 关闭。 [PLAN-012 验收](archived/012-profile-restore-write-coordination.md#9-复审记录)

- **复现**　早期术语 CLI 在进入档案事务前改写源文件，短语 CLI 把请求暂存在可能被交换的目录。旧管理器对正在交换的档案返回 I/O 错误，对待核验档案的幂等添加曾提前返回成功。
- **关闭证据**　短语和术语共用档案入口，源快照检查、发布、读回和失败恢复均在锁内。隔离复测证实两种恢复路径返回同档忙码 7、旧确认返回 5、另一档可召回独立提交，失败后原档源哈希一致并可重试。

## AUTOIME-TSF-VERSION-RESOURCE

TSF DLL 的固定版本资源。2026-11-30 由 PLAN-005 安装版走查登记，状态 open。

- **事实**　0.3.9 包内 `autoime_ime.dll` 的 StringFileInfo（`FileVersion`/
  `ProductVersion`）为 `0.3.9.0`，文件哈希与安装包一致；但 `autoime.rc` 的
  `FILEVERSION`/`PRODUCTVERSION` 数值仍是 `0,3,8,0`，`verify_registered.exe`
  读取固定字段显示 `version=0.3.8.0`。
- **影响**　只影响版本显示与依赖固定版本字段的检查；DLL 行为、包哈希、引擎与
  档案身份均已按 0.3.9 核对。为保持本次已验收的安装包/安装版哈希一致，未在
  归档前重建包。
- **关闭条件**　把 `windows/ime/autoime.rc` 的 `FILEVERSION`/`PRODUCTVERSION`
  改为 `0,3,9,0`（或下一版本号），重建 DLL 与安装包，`verify_registered`
  返回对应版本，并重新走查安装版入口。

## AUTOIME-PROFILE-INSTALLED-V05

PLAN-005 的安装版验收门。2026-11-30 登记，**同日管理员安装后关闭**。

- **事实**　0.3.9 离线包已构建并通过包内容、payload、部署与候选检查；本机安装版
  仍是 0.3.8（引擎 `D9630642…`）。`run-t07.ps1` 因此有 3 项“安装版文件与包一致”
  失败（24/27）。当前会话账户 `VISUS\zhaop` 不在 Administrators 组，两次
  `Start-Process -Verb RunAs` 均返回 `The operation was canceled by the user`。
- **包身份**　`windows/installer/dist/AutoInput-Setup-x64.exe`，SHA-256
  `6EB529CC1E69FE24EC2ABDC4E6ADE5CDD7C5D8AA0C94F542D3970C4B56939812`，
  9,386,658 字节；引擎 `0075E170…B7E443`、DLL `1D690993…6CA888`。
- **关闭证据（2026-11-30）**　管理员安装该包后 `run-t07.ps1` 27/27；安装版 DLL
  `1D690993…6CA888`、引擎 `0075E170…B7E443`、部署工具 `B2F86857…52209`，与包一致。
  设置窗口真实文件对话框完成备份（6,197 字节）、预览与恢复；恢复后设置/个人词/
  学习回读正确，旧档快照可预览。PLAN-005 已归档。TSF 固定版本字段的残留另见
  [AUTOIME-TSF-VERSION-RESOURCE](#autoime-tsf-version-resource)。
- **关闭条件**　管理员安装该包并批准 UAC；`run-t07.ps1` 27/27；在设置窗口完成
  备份→预览→恢复并核对安装版 DLL/引擎哈希与两个真实宿主。完成后勾选 PLAN-005
  T-05/T-06 并归档。

## AUTOIME-DESKTOP-ENTRY-ACCEPTANCE

安装版桌面入口与个人数据的真机验收。2026-11-29 由 [PLAN-003](archived/003-personal-chinese-lexicon-and-tray-quick-add.md)
与 [PLAN-004](archived/004-windows-input-preferences.md) 的 NOT_RUN 项登记；**2026-11-29 已在安装版上完成并关闭**。

- **当前证据**　词库、事务、读音判定、设置存取与两条窗口链都有自动化证据（夹具 49 例/3904 断言、`run-plan003.ps1` 27 检查、`run-plan004.ps1` 40 检查、语料 61/61 与 13/13），窗口交互由真实窗口驱动记录。这两份计划里「在**实际安装版**里从语言栏下拉菜单或通知区域图标打开」的项在会话内未执行：需要 UAC 安装本构建并在桌面会话手工操作，用户选择不在此会话安装。
- **待验面**　(A) Windows 11 现有宿主是否呈现 TSF 下拉菜单（`ITfLangBarItemMgr::AddItem` 在部分宿主仍返回 `0x80004005`，[见 AUTOIME-MODE-FEEDBACK](#autoime-mode-feedback)），不呈现时由每用户通知区域图标兜底，并说明图标被收进溢出区时的查找方式。(B) 从两个真实宿主分别收词一次，三种拼写在另一窗口上屏，重开所有者后仍可召回。(C) 设置页改动在两个已打开宿主的下一次输入生效，正在编辑的组合按原设置完成。(D) 记录包、DLL、所有者与资源身份。
- **关闭证据（2026-11-29；2026-11-30 在交付构建 0.3.8 上复核）**　0.3.8：安装包 `E8612CA9…D3A6`、DLL `1B099B83…9459A`、引擎 `D9630642…78C10`、`rime.dll` `2D8F1BC3…9C45B`、TSF `registered=1 enabled=1 version=0.3.8.0`（0.3.5 的首轮证据保留在归档计划 §9）。(A) 本机语言栏仍报 `hr=0x80004005`，由通知区域图标承担，图标在溢出区时需先点「显示隐藏的图标」；(B) 托盘收词一次后三种拼写在两个真实宿主上屏，结束并重开所有者后仍召回，另一档案为 0 条；(C) 双宿主下组合中保存，活动组合沿旧配置完成、下一轮与空闲宿主读新值，保存不改变中英文状态；(D) 身份即上面四项哈希与版本。
- **残留（2026-11-30 用户反馈）**　图标落在托盘溢出区，普通用户找不到入口。已加首次运行气泡提示（0.3.8 修复路径后生效）并写入 [输入法规范 §4](../specs/autoime/personal-chinese-lexicon.md#4-入口)；根治仍取决于语言栏项（`AddItem` 返回 `0x80004005`）或用户手动固定。
- **关闭条件**　已完成；后续升级若改动入口或身份记录方式，按本节重新走查。

## AUTOIME-LINUX-PERSONAL-TERMS-SIDETABLE

Linux Nix `librime 1.16.1` 全新档案下个人词与用户术语侧表模板编译/加载失败。状态 open（环境兼容边界，非神经专属）。

- **复现**　在 WSL2 `Ubuntu-22.04` 的 Nix `librime 1.16.1` 环境对全新隔离档案执行四组（A/B/C/D，其中 A 未开神经与语法）部署/回放，四组均一致出现 `autoime_personal` 与 `autoime_user_terms` 侧表模板占位行的 `table.cc invalid metadata` / `failed to compile` 及 `Error loading table`。主用户学习库 `autoime_user.userdb` 学习计数（冷 -1、学习后 1/3/2）正常可验。
- **影响与已验边界**　A 组基线亦同样报错，故 A/B/C/D 组间差分对照成立；但这两个侧表词条自身的 Linux 召回未验证。Windows 侧 `librime 1.13.1` 与个人词/术语宿主链路未出现该错误，FCitx5/神经重排结论不依赖这两个侧表。
- **关闭条件**　核对侧表 dict YAML 模板与 Nix `librime 1.16.1` 的编译元数据兼容性并修复模板/部署生成；在全新隔离 Linux 档案中确认两表编译与加载零错误，并以正向词条命中测试验证 `autoime_personal` 与 `autoime_user_terms` 召回，且不改变既有保护分类行为。
- **关联计划**　[PLAN-025 交付报告](../reports/025-local-neural-candidate-ranking.md) · [PLAN-025 归档计划](archived/025-local-neural-candidate-ranking.md) · [长句与语法规范 SD-01](../specs/autoime/sentence-models.md)
