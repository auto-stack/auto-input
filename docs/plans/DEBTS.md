# AutoInput 已知债务与风险

## AUTOIME-OWNER-INTEGRITY

共享所有者完整性边界。状态 open。

[PLAN-078](archived/078-autoime-windows-daily-use-closeout.md) 交付的管道 DACL 修复使普通权限（Medium/Low IL）的同用户进程可连接由提升权限宿主以 High IL 启动的共享所有者；kDeploy 会让该 High IL 进程解析调用方指定的 Rime YAML，形成 Medium→High 的同用户信任跨越（未证明可利用，需 librime 解析缺陷）。
**Owner**：用户/后续计划（AutoInput 引擎启动路径）。
**Closure**：所有者以 Medium 令牌启动，或启动时主动降低 IL 并给管道 Medium 完整性标签，使 Medium→High 路径消失；在此之前保持 open。

## AUTOIME-MODE-FEEDBACK

Windows 原生输入指示器、模式切换和菜单焦点。2026-11-27 起用户反馈，原生指示器范围已关闭，Shift 短提示由 PLAN-002 验收。 [PLAN-006](archived/006-windows-native-tsf-input-indicator.md) 承接。

- **旧版表现**　任务栏通知区域只看到 AutoInput 标识，缺少独立的「中／英」状态图标。切换时也没有类似 Caps Lock 的短时提示。旧语言栏按钮会按模式返回不同提示文字，图标始终相同。 [当前原生实现](../../windows/ime/lang_bar_item.cpp)
- **现象**　0.3.8 的品牌图标出现在普通应用通知区溢出菜单中，切换文字是灰色提示。用户右键打开该菜单时观察到系统「输入法已禁用」的 ×。菜单会尝试激活独立引擎窗口，右键瞬间的焦点和禁用提示仍需同步取证。 [应用托盘实现](../../windows/engine/engine_ui.cpp)
- **安装版（2026-11-30）**　v0.3.11 已在 Windows 11 25H2 26200.9974 的记事本与 WinForms 验证双图标、Shift 和点击切换、原生右键菜单及焦点。系统在只启用一种输入法时收起用于切换输入法的品牌图标，仍显示模式。v0.3.12 重验通过并归档。 [PLAN-006 证据](archived/006-windows-native-tsf-input-indicator.md#9-复审记录)
- **关闭条件**　用实际安装版在两个普通 Windows 文本窗口检查系统品牌与「中／英」两项。Shift 或点击模式图标各切换一次，图标与实际输入一致。原生右键菜单可进入设置和收词，打开与取消期间保持文本焦点，无虚假禁用 ×。密码和宿主真实禁用行为保持。 [PLAN-006 验收](archived/006-windows-native-tsf-input-indicator.md#7-验收标准)

## AUTOIME-PROGRAMMER-PUNCTUATION

中文模式下的程序员标点预设与设置入口。2026-11-27 用户反馈，状态 open。由 [PLAN-002](002-windows-programmer-mode-and-shift-feedback.md) 承接。

- **当前表现**　用户输入 `/` 默认得到「、」，按 `Shift+-` 得到「——」。方括号、花括号和尖括号对应的符号入口会提供「」、『』或《》等中文标点。 [现行标点规范](../specs/autoime/pinyin-quality.md#shift-符号与按键所有权) · [当前方案](../../shared/resources/autoime_pinyin.schema.yaml)
- **程序员模式**　开启后，中文模式使用下表规则。关闭后，使用普通中文标点行为和默认上下文规则。[PLAN-007](archived/007-programmer-mode-default-on.md) 将新档案与缺项档案的默认值改为开启，保留已有的显式关闭。

| 开启时的输入 | 期望行为 |
|---|---|
| `/`、`Shift+-` | 分别直接上屏 ASCII `/`、`_`。 |
| 方括号、花括号、尖括号对应按键 | 直接上屏按键产生的 ASCII 字符 `[`、`]`、`{`、`}`、`<`、`>`。 |
| 连续输入 `--` | 可原样提交 `--`，也可选择「——」作为候选。 |

- **入口口径（2026-11-29）**　交付的入口是「输入设置」窗口里的持久勾选项（随 PLAN-004 的配置保存）；[PLAN-002](002-windows-programmer-mode-and-shift-feedback.md) 原文要求语言栏菜单里的 `TF_LBMENUF_CHECKED` 项，两者的差异由 PLAN-002 T-02/T-03 收口时统一到本入口，或按 PLAN-002 的合同补菜单项。
- **设置入口（2026-11-29 部分交付）**　[PLAN-003](archived/003-personal-chinese-lexicon-and-tray-quick-add.md) 与 [PLAN-004](archived/004-windows-input-preferences.md) 已交付语言栏下拉菜单、每用户通知区域图标与「输入设置」窗口，程序员模式作为其中的持久勾选项（默认关）随同一份配置保存。空闲中文下路由直接交宿主输出 ASCII 的实际集合是 `/ ? - _ [ ] { } \ | < >`（含 `Shift+-` 的 `_`），由夹具 `programmer_mode_punctuation` 与 `settings_owner_pipe` 固定。仍未交付：`--` 的显式「——」候选与 `/` 符号入口在开启档下的可达性——开启程序员模式时 `/` 与 `-` 由宿主直接插入，这两个入口按设计不可达，已在 [input-preferences.md §4](../specs/autoime/input-preferences.md#4-标点优先级) 写明为例外；如要恢复，需在 PLAN-002 T-03 定义替代触发（例如输入 `/` 后再接一个字符才进符号候选）。历史状态：当前只交付词条、短语与部署的 `autoime-config` 命令行。该设置按用户保存，独立于 Shift 的中英文切换。图形短语管理器仍是草案。 [现有命令](../../manager/README.md#commands) · [语言栏实现](../../windows/ime/lang_bar_item.cpp) · [图形管理器草案](074-auto-input-av-phrase-ui.md)
- **验收**　在已安装的 AutoInput 中保持中文模式，打开开关后回放路径、除法、带下划线的标识符、三类括号和 `--` 的两个提交分支。关闭后按普通中文规则复验。切换窗口和重开宿主后读回同一开关状态。`Shift+-` 仍按组合键处理。实施时核对现有 `/` 开头的符号入口，并按模式更新标点断言。

## AUTOIME-CONTEXTUAL-PUNCTUATION

中文模式输入英文字面量及小数。2026-11-27 用户反馈，状态 open。由 [PLAN-002 T-07](002-windows-programmer-mode-and-shift-feedback.md#8-执行步骤) 承接。

- **复现**　中文模式键入 `auto-shell`，连字符不显示，按 Enter 得到 `autoshell`。用户也观察到 `5.4` 变为 `5。4`。空词库实测 `auto` 已有只覆盖前缀 `a` 的「啊」「阿」候选。
- **当前证据**　2026-11-28 本机注册并启用 v0.3.4.0，DLL 和共享引擎与当前本机构建一致。两者哈希均与此前归档的同版本安装包不同。隔离夹具通过，当前版本的实际宿主结果仍需与包和实载文件绑定。 [日用能力盘点](../design/05-auto-input-windows.md#8-日用能力盘点)
- **补测（2026-11-30）**　v0.3.10 的 WinForms 普通文本框仍把小数点转换为中文句号。v0.3.11 在标准 Win32 Edit 无法通过 TSF 取得光标前一字符时读取当前控件中的该字符，重新验收 `5.`、`5.4` 与 `12.34` 通过。密码框继续直通。 [PLAN-006 证据](archived/006-windows-native-tsf-input-indicator.md#9-复审记录)
- **关闭条件**　已安装版本在中文模式且程序员模式关闭时能原样输入 `auto-shell`、`auto/shell`、`auto.at`、`5.4` 和 `12.34`，开档复验一致。用中文选词、普通标点、取消、切焦和移动光标做反例。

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

档案恢复与并行管理写入的互斥边界。2026-11-30 由 PLAN-005 复审登记，状态 open。

- **事实**　恢复在目标用户数据根上持有每用户互斥量并替换整档；`autoime-config
  phrases`/`terms` 的写事务只持有部署锁，不取得该档案互斥量。恢复进行中的一次
  `phrases add` 可能写入即将改名为 `.restore-old` 的目录，命令报成功但恢复完成后
  该写入随旧档删除。
- **影响**　仅并发的手工命令与恢复；正常桌面输入仍由所有者单写者串行。恢复窗口
  约数秒。
- **关闭条件**　让 `autoime_deploy phrases apply`/术语写事务取得同一档案互斥量，
  恢复期间返回 `7` 忙；或把管理器写操作转发给所有者，由所有者排队。补充并发
  用例（恢复中执行 `phrases add`，断言二者不交叉且至少一方明确忙）。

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
