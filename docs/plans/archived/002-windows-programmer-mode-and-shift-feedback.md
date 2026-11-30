---
plan_id: PLAN-002
status: archived
feature_name: AutoInput Windows 程序员模式与中英文切换反馈
author: [Codex]
created_at: 2026-11-27
updated_at: 2026-11-30
plan_revision: 3
current_step: 7
total_steps: 7
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: []
touched_goals: []
---

# PLAN-002 AutoInput Windows 程序员模式与中英文切换反馈

## 0. 变更摘要

在 Windows x64 的 AutoInput 语言栏菜单增加一个「程序员模式」勾选项。开启后，中文模式使用明确列出的 ASCII 标点规则。中文模式默认也处理英文串内的连接符和数字后的小数点，其余标点继续按预设处理。单击 Shift 成功切换中英文时，独立的「中 / 英」状态图标随之刷新，并短时显示结果。 [上下文标点反馈](../DEBTS.md#autoime-contextual-punctuation) · [程序员标点反馈](../DEBTS.md#autoime-programmer-punctuation) · [模式反馈](../DEBTS.md#autoime-mode-feedback)

## 1. 目标

- 从实际安装版打开 AutoInput 语言栏菜单，查看并切换勾选状态。新装及缺少该设置的旧用户默认开启，已有显式关闭保留（PLAN-007）。改动按用户持久保存，在两个已打开的文本宿主和重开后都生效。
- 在中文模式下按开关分别验证空闲斜杠、下划线、三类括号和双连字符。两档均验证英文原样组合与小数点。单击 Shift 的中英文模式与设置值相互独立。
- AutoInput 品牌图标继续标识当前输入法，另有明确的「中 / 英」状态。单击 Shift 成功切换时只出现一次短提示，提示自动消失且不抢焦点。

首期范围为 Windows 11 x64 的现有 C++ TSF 与共享引擎路径。Linux 配置方式在本案只作接口边界参考。ACE AV 迁移、AutoOS 桌面直连、图形短语管理器与设置页分别有自己的交付范围，本案可独立开始。

## 2. 架构方案

```text
TSF 语言栏菜单 → 读取/保存本用户的布尔设置 → 中文标点策略 → 现有编辑提交路径
拼音组合 → 共享引擎判断原始输入与候选覆盖 → 英文原样组合
中文空闲 → TSF 读取光标前一字符 → 小数点交给宿主
单击 Shift → 引擎确认模式已改变 → 当前宿主的状态图标与短提示
```

菜单和托盘入口共用同一个设置读取、写入和回读逻辑。按键路由识别焦点、敏感输入、组合状态和快捷键，标点策略只处理符合条件的中文按键。图标和短提示取自当前焦点会话的实际模式。Windows 前端负责状态的显示及生命周期。

## 3. 技术栈

Windows 11 x64、C++17、TSF、Win32、当前 librime 1.13.1 和 `autoime_pinyin`。沿现有构建、注册和离线包路径。实施和独立复审顺序使用 `D:/autostack/auto-input` 独立 clone 的 `main`。原始证据存 `D:/autostack/plan-artifacts/plan-002-auto-input/`。测试用合成文本和隔离的配置、词库，实机安装验收记录实际 DLL、引擎、资源与 Windows 版本。

## 4. 需求分析与背景调查

用户于 2026-11-27 要求把默认关闭的程序员模式和单击 Shift 的状态反馈合在 PLAN-002，先交语言栏开关与标点，再交状态反馈。修订 1 基于 AutoInput `330eef8258dc99d6abcbdf336175320cdc46f27a`（0.3.3）。PLAN-001 和 AutoOS PLAN-080 均非前置。

同日补充的 `auto-shell` 和 `5.4` 要求中文模式本身支持这两类输入。修订 2 将默认上下文标点提前为可独立实施的 T-07，基线为 `752918fef611a1d4c8ee69dcdfccf49e7aad2f6a`。隔离 librime 1.13.1 回放中，`auto` 有「啊」「阿」等候选，预览为「啊uto」，选中范围只覆盖开头 `a`。原引擎接收 `-` 后原始输入仍为 `auto`，继续按键再按 Enter 得到 `autoshell`。独立回放中 `5` 由宿主处理，随后 Rime 将 `.` 留在预编辑，直到 `4` 到来才提交 `.4`，未复现实际宿主中的 `5。4`。

| 来源 | 已观察事实 |
|---|---|
| [语言栏按钮](../../../windows/ime/lang_bar_item.h)与[实现](../../../windows/ime/lang_bar_item.cpp) | 当前为普通点击按钮，`InitMenu`、`OnMenuSelect` 尚未实现，提示字样按模式变化但 `GetIcon` 复制品牌图标。 |
| [TSF 文本服务](../../../windows/ime/textservice.cpp) | 现有激活路径尝试注册语言栏项。代码记有 Windows 11 宿主可能返回 `E_FAIL`。模式切换和组合清理均有现成入口。 |
| [KeyRouter](../../../windows/ime/key_router.cpp)与[拼音质量规范](../../specs/autoime/pinyin-quality.md#shift-符号与按键所有权) | 未移位数字由宿主接收，中文空闲标点交给引擎，Shift 组合键已有防误切断言。现行普通中文规则包括 `Shift+-` 提交「——」。 |
| [当前 Rime 方案](../../../shared/resources/autoime_pinyin.schema.yaml) | 标点导入 `symbols` 预设，方案含 `/` 开头的符号识别入口。数字小数点需要结合宿主已接收文本判断。 |
| [Windows 日用规范](../../specs/autoime/windows-daily-use.md) | 已定义产品品牌图标、候选版本、敏感范围、独立会话和共享所有者，作为模式切换和符号候选的兼容基线。 |

## 5. 详细设计

### Windows 菜单与设置边界

在支持的 Windows 宿主优先注册 TSF 菜单按钮，或为现有按钮使用支持下拉的菜单样式。Windows 绘制菜单，AutoInput 在 `InitMenu` 用 `ITfMenu::AddMenuItem` 提供「程序员模式」及已保存的勾选状态，`OnMenuSelect` 处理用户选择。Windows SDK 的 `TF_LBMENUF_CHECKED` 提供勾选标记。品牌图标及其原有中英文点击入口在选定样式下单独验证。一个勾选项可通过系统菜单完成，不需要独立设置窗口。若将来要从 Windows 的输入法选项打开完整设置页，`ITfFnConfigure` 可提供调用入口，配置界面由 AutoInput 提供。 [TSF 语言栏菜单](https://learn.microsoft.com/en-us/windows/win32/tsf/language-bar) · [语言栏样式](https://learn.microsoft.com/en-us/windows/win32/tsf/tf-lbi-style--constants) · [ITfFnConfigure](https://learn.microsoft.com/en-us/windows/win32/api/ctffunc/nn-ctffunc-itffnconfigure)

使用 PLAN-006 已验收的原生模式右键菜单，兼容托盘通过已有开关显式启用。设置窗和两个菜单入口都经共享所有者持久化同一设置。 [Windows 通知区域接口](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyiconw)

勾选值按当前用户保存，缺省开启。普通用户可切换，读写不触碰词库或方案部署。保存成功后回读并更新菜单。失败时保持此前有效值。已打开的其他宿主在下一次安全输入边界读取最新值，已有组合先按原策略结束或取消。切换设置不改变某个窗口当前的中英文状态。测试使用隔离设置或测试用户。

未来 Linux 端可把同一布尔设置暴露给 Fcitx 5 的 addon 配置描述，由 `fcitx5-configtool` 显示。IBus 有框架设置工具，输入法引擎可声明自己的 setup 程序，由该程序显示引擎专用选项。两条路径都复用同一个设置含义，由 Linux 适配计划分别交付。 [Fcitx 5 配置工具](https://github.com/fcitx/fcitx5-configtool) · [Fcitx 5 addon 配置描述](https://github.com/fcitx/fcitx5/blob/master/src/modules/dbus/dbusmodule.cpp) · [IBus 引擎设置入口](https://github.com/ibus/ibus/blob/main/setup/main.py)

### 中文模式默认上下文标点

字母输入继续由拼音组合处理。按 `-`、`/`、`.` 时，共享引擎检查当前组合。光标位于纯 ASCII 字母串末尾、组合未改写，且候选预览保留未转换的尾串，或没有候选且预览等于原串，才切入英文原样组合。完整拼音、简拼和明确的英文别名候选继续沿用 Rime。组合中按下连接符时进行判定，短暂的候选缺失不会使普通字母键提前切换。该规则识别可保守确定的原样输入，对拼音与英文重合的串保留拼音优先。

英文原样组合显示实际按键字符，Enter 一次提交原串，无词库学习。Backspace 删除连接符后可恢复拼音候选。Esc、切焦和销毁会话清理临时状态。当前会话的「中 / 英」模式保持为中文，走现有共享引擎预编辑与提交接口。

中文空闲时，TSF 对未移位的 `.` 读取当前折叠光标前紧邻的一个字符。ASCII 数字之后把按键交还宿主，立即输入 `.`，支持手敲与已在正文中的数字。活动组合或非折叠选区、上下文不可读、数字不在当前光标之前时，仍走相应的现有路由。敏感字段和快捷键优先按宿主规则处理。

### 程序员标点规则

| 中文模式下的输入 | 开启规则 | 关闭对照 |
|---|---|---|
| `/`、`Shift+-` | 在空闲文本输入中直接提交 ASCII `/`、`_` | 按现有普通中文斜杠与破折号行为 |
| 方括号、花括号、尖括号的实际按键 | 直接提交 `[`、`]`、`{`、`}`、`<`、`>` | 保留对应的「」、『』、《》等现有中文符号行为 |
| `--` | 可以直接保留字面量，显式选词可以得到「——」。连续输入 `--help` 保留完整字面量，单个 `-` 可正常使用 | 按同一旧包的既有结果回放 |

以键盘布局产生的字符判断括号与标点。

直接提交字符、显式选词及未完成拼音组合的交接，沿现有 TSF 编辑、撤销与候选版本边界。原生菜单「插入符号…」提供独立符号入口，普通 `/` 仍按当前档位输入，并确定活动组合中的提交/取消规则。T-03 给 `--` 提供可用键盘或鼠标选择的候选，覆盖 Backspace、Esc、继续输入和切焦。候选已过期或编辑目标切换时拒绝旧选择。保留原有英文模式、敏感字段、输入法禁用及 Ctrl/Alt/Win/AltGr 的按键归属。

### 中英文图标与短提示

AutoInput 品牌图标与「中 / 英」分别表达输入法身份和当前模式。切焦后从实际会话状态刷新「中 / 英」，显示状态变化和提示使用同一次已确认的模式结果。TSF 可见时通过 `ITfSource` 的状态订阅和 `ITfLangBarItemSink::OnUpdate` 通知语言栏。品牌和状态由 PLAN-006 已验收的 Windows 原生输入指示器呈现。 [TSF 语言栏更新机制](https://learn.microsoft.com/en-us/windows/win32/tsf/language-bar) · [OnUpdate](https://learn.microsoft.com/en-us/windows/win32/api/ctfutb/nf-ctfutb-itflangbaritemsink-onupdate)

只有一次有效的 Shift 单击切换成功时，才显示一次短提示，默认约一秒后自动隐藏。用不激活编辑宿主的提示层呈现该状态，测浅/深背景与不同 DPI。切焦、输入法停用、引擎不可用或敏感上下文时，撤下已过时的提示。窗口切焦只刷新状态。Shift 组合、自动重复、切换失败或过期状态都不产生本次提示。提示不记录文本内容、不抢焦点，也不遮挡候选交互。

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/pinyin-quality.md` | 两档共有英文原样组合和小数点规则，开启档增加 ASCII 标点和双连字符候选 | 固定候选覆盖、光标上下文、字符和按键归属 | AC-02/03/07 |
| SD-02 | modify | `docs/specs/autoime/windows-daily-use.md` | 在品牌图标约定上增加独立模式状态、单击提示以及可持久的菜单入口 | 固定设置可达、状态同步和生命周期 | AC-01/04/05 |

该案完善现有 Windows 日用输入目标，无新增目标 ID。台账问题在对应验收通过后关闭。

## 6. 测试设计

自动回放消费已构建产物，使用锁定词库与隔离数据。实际验收确认 DLL 与共享引擎身份，使用记事本与 WinForms TSF 文本框。新增单例含准备、子进程与清理不超过 10 秒。现有 `windows/ime/test.cmd`、`key_router_test.cpp` 和 `host-acceptance.ps1` 提供入口。T-07 已添加夹具与 WinForms 用例，安装版结果在 T-05 记录。

| 用例 | 行为与入口 | 区分错误实现的判据 | AC |
|---|---|---|---|
| V-01 可达和持久性 | Windows 11 实开语言栏菜单及需要时的托盘回退，干净/旧用户、开关后切窗重开 | 新档案缺省勾选，显式关闭后菜单、两个宿主和重开读回一致。写入失败不会显示新状态，普通用户完成操作 | AC-01 |
| V-02 开关标点对照 | 同一真实宿主分别关闭与开启，输入路径、`a/b`、`user_name`、六个括号，覆盖既定符号入口 | 关闭逐项匹配旧包基线。开启逐字上屏 ASCII，有差异的旧规则与显式符号入口均可观察 | AC-02 |
| V-03 数字上下文 | 中文模式两档输入 `5.4`、`12.34`，另做普通中文句末、移动光标以及从数字窗切到另一窗口 | 小数串正文逐字匹配，按点即见 `.`。旧窗口或旧光标位置的数字不会触发小数点 | AC-07 |
| V-04 双连字符 | 真实候选交互，分别输入单个普通连字符、字面量 `--`、`--help`、显式选「——」，覆盖取消和迟到点击 | 正文准确且只写一次。取消组合或点击旧页后无旧候选写入，无跨窗口串写 | AC-03 |
| V-05 真切换反馈 | 两个宿主分别单击 Shift 两次并在两窗口间切换，连续输入用于核验模式 | 每次有效切换恰好一次短提示，实际输入、独立图标与提示一致，提示约一秒后自动消失，品牌图标照常显示，焦点和候选交互不受提示影响 | AC-04 |
| V-06 反例与回归 | Shift 加符号/快捷键、自动重复、敏感字段、AltGr、引擎断开和焦点失效，结合夹具和真机 | 不误切、不显示陈旧或重复提示。语料中的候选数字选词和未移位普通数字仍走各自路径 | AC-05 |
| V-07 英文原样组合 | 中文模式两档逐键输入 `auto-shell`、`auto/shell` 和 `auto.at`，按 Enter。另做删除连接符、Esc、切焦和 `nihao` + `1` | 连接符立刻显示，原串提交一次。取消无提交。删除连接符可恢复候选，`nihao` 仍能选出「你好」 | AC-07 |

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 证明安装版语言栏开关可达。传统语言栏不可见的目标宿主用已验证的托盘菜单。新装和缺省配置默认开，显式关闭按用户持久生效。 |
| AC-02 | work | V-02 证明开启档直接提交指定 ASCII，关闭档逐项保持旧中文规则，显式符号入口有可复现操作。 |
| AC-03 | work | V-04 证明程序员模式下字面量连字符和「——」可选候选，且取消和重复或过期回调不会二次上屏。 |
| AC-04 | work | V-05 在两个真实 Windows 宿主证明独立「中 / 英」图标及短提示和已确认模式吻合，提示自动消失并保持编辑焦点。 |
| AC-05 | work | V-06 验证既有 Shift 组合与输入所有权，安装版回归证据包含包与注册 DLL 身份和实际宿主结果。 |
| AC-06 | review | 独立按冻结提交复核两个模式、默认上下文规则、失败对照和真机可达性，确认 SD-01/02 与实测相符。 |
| AC-07 | work | V-03 和 V-07 证明中英文状态保持中文时，英文原样组合可见且只提交一次，数字后的小数点本次按键立即可见。反例通过，安装版以真实宿主核验。 |

## 8. 执行步骤

实现前在可用的任务面板登记任务 ID。T-07 可独立先做，其余设置和状态提示按 T-01–06 顺序推进。

- [x] T-07 实现中文模式默认上下文标点
  - owner_stage=work。共享引擎保留英文原样组合，TSF 在当前数字后放行小数点。使用隔离夹具回放 V-03、V-07，安装版补验收于 T-05。AC-07。

- [x] T-01 核对语言栏与标点基线
  - owner_stage=work。在目标 Windows 11 用最小菜单试验核实语言栏及托盘入口，并记录旧包标点结果，记录 `/` 符号入口、活动组合处理和 `--` 选词路径。AC-01–03。
- [x] T-02 实现原生菜单勾选
  - owner_stage=work。依赖 T-01。在语言栏及需要时的托盘提供同一勾选项，完成用户设置持久化与失败回读。V-01，AC-01。
- [x] T-03 实现程序员标点
  - owner_stage=work。依赖 T-02。接入按键路由和编辑提交，覆盖 V-02–04。AC-02/03。
- [x] T-04 实现模式图标与短提示
  - owner_stage=work。依赖 T-03。以实际模式刷新「中 / 英」状态，确保 Shift 单击的提示次数、焦点和清理。V-05、V-06，AC-04/05。
- [x] T-05 固定安装版验收证据
  - owner_stage=work。依赖 T-02–04、T-07。提交冻结构建、实际装入的 DLL/引擎身份、宿主结果及 SD-01/02 草案。AC-01–05、AC-07。
- [x] T-06 独立复核 Windows 交付
  - owner_stage=review。依赖 T-05。在同一 clone 核验冻结提交与真实宿主证据，复核规范增量。AC-06。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-002 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–06 | acceptance: AC-01–06

stage: work | repository: auto-input | plan_id: PLAN-002 | plan_revision: 3 | outcome: partial | next: work T-01 | tasks: T-07 | acceptance: AC-07

2026-11-27 在独立 clone 的 `main` 完成 T-07，使用共享引擎现有协议与 librime 1.13.1，无需迁移用户数据。原始证据位于 `D:/autostack/plan-artifacts/plan-002-auto-input/contextual-punctuation/`。

| 验证 | 结果与证据 |
|---|---|
| `windows/ime/build.cmd -DCMAKE_BUILD_TYPE=Debug` | 退出 0。TSF DLL SHA-256 `AE587095C05C0CFE63A2211A5AF8E82D420D7F761028060E913A083237559DEE`，共享引擎 `D31ED761B3A3BA3744C27F0C40DDBB98BE3CF7FD4BA5340538BD0977E52240E4`。 |
| `windows/ime/test.cmd` | 退出 0，30 例、478 断言，隐私审计通过。通过共享引擎回放 `auto-shell`、`auto/shell`、`auto.at`，验证 Backspace、Esc、`an` 保留拼音及 `nihao` 数字选词。KeyRouter 夹具覆盖数字、小数点和过期焦点。证据 `fixture.log`，SHA-256 `F2C559CDAC5E397692CE06681FF1F9AA292A5622F0063B7D228F1A8B6120E37C`。 |
| `rime_shared_probe.exe` 和 `rime_probe.exe --cases shared/tests/pinyin-quality.json` | 共享引擎 689 个检查通过，拼音语料 61/61 通过。证据 `shared.log`（`580CF7837560A470468955314AE0F83A0EB860F4F94AB62B067CB03D4E2D0D52`）和 `pinyin.log`（`C348C051B4A3DE67120CCA3C2D6346DDBCA94EA6D8FFCDD132961396512BC5DA`）。 |
| `host-acceptance.ps1 -SkipNotepad` | 退出 2，已安装 DLL 与本次构建哈希不同。WinForms 用例已编写，真实宿主的光标读取、即时小数点及正文提交留在 T-05。证据 `host.log`，SHA-256 `F8B1BD99A07E22E63003E9F2235784687CA438C887E8566387986F514EEAC62C`。 |

### 0.3.4 本机交付记录

2026-11-27 构建 Windows x64 Release（静态 CRT）离线包。包为 `D:/autostack/plan-artifacts/plan-002-auto-input/v0.3.4/AutoInput-0.3.4-Setup-x64.exe`，9,458,711 字节，SHA-256 `6ED550D68EE9176D1782AE761FA737AE7D4BD1BAD4CA3F2BCE622458367F039F`。随包 DLL 版本 `0.3.4.0`，SHA-256 `5BD46B7CE9C95DD7710433AEE0457FA0497E98B633246FA2D278A28109E15259`，共享引擎 SHA-256 `478DD05526E7015A3224F6FD00C979E1D45F7B770A6796F5A107649ED670A232`。

- `run-t07.ps1` 中 24 项通过。三处安装后文件比对因本机仍安装 v0.3.2 而失败。已通过包哈希、随包材料、模拟安装目录部署和升级保留词条。证据 `package-acceptance.log`。
- v0.3.2 WinForms 旧版对照。中文模式能选「你好」并按分号键得到「；」。`auto-shell`、`5.`、`5.4`、`12.34` 未得到期望文本。证据 `baseline-winforms.log`。记事本空白测试文档已验证可通过 UI Automation 读取正文。打开文件会复用用户已打开的记事本进程，故安装版测试需从全新的记事本进程启动，使其继承隔离词库目录。
- 管理员安装请求返回 Windows「操作已被用户取消」。待完成 UAC 授权后，比对实际安装 DLL 与共享引擎，再跑记事本和 WinForms 的 AC-07。
- 托盘反馈归 T-01。本机日志记录 `ITfLangBarItemMgr::AddItem` 返回 `0x80004005`，当前实现没有独立通知区域图标。验证时区分独立图标与系统输入指示器。

stage: work | plan_id: PLAN-002 | plan_revision: 3 | outcome: reconciliation | next: T-02/T-03/T-04

以 PLAN-004 的持久设置、PLAN-006 的原生双图标与保焦点菜单、PLAN-007 已确认的默认开启共同作为新基线。v0.3.11 已通过 Windows 小数点和英文原样组合回归。新档案默认开启取代修订 1 的默认关闭，保留旧档显式关闭。剩余交付为菜单勾选、独立符号入口及 `--` 候选、有效单击 Shift 的短提示。

### 0.3.14 本机验收

2026-11-30 构建并安装 Windows x64 静态 CRT 离线包。`verify_registered.exe` 确认注册和启用 `0.3.14.0`。安装包 SHA-256 `781C2964860007CE350A6F00893DF8FD00A2A4CD4B084707455C7BA3DE613DB9`，注册 TSF DLL `8D7B242A159151AF01AE4E076AD4DEE9423E00B2D5F7D7432A3A977E6E742B3D`，共享引擎 `EBE7386B695A6A52B447AC933864A72499BC76F293A35465CB029483A90CE604`。原始证据见 `D:/autostack/plan-artifacts/plan-002-auto-input/`。

| 验收 | 结果 |
|---|---|
| 安装包 `package-acceptance-0314.log` | 27/27。包、安装组件、离线词库、升级保留以及共享引擎版本核对通过。 |
| WinForms `native-0314-Menu-WinForms.log` | 12/12，进程 3.848 s。原生菜单默认勾选，关/开各写入一次，保留其他设置与文本框焦点。 |
| WinForms `native-0314-Dash-WinForms.log` | 13/13，进程 4.647 s。`-` 和 `--` 立即可见，`2` 精确替换为「——」，`--help` 直接输入，Esc 取消，菜单可另选「√」。 |
| WinForms `native-0314-re-Hint-WinForms.log` | 11/11，进程 5.671 s。两个切换提示匹配图标，保留焦点，自动隐藏，Shift 组合键无提示。 |
| WinForms `native-0314-re-Context{On,Off}-WinForms.log` | 每档 15/15，进程分别 6.680 s 和 6.505 s。原样提交 `auto-shell`、`auto/shell`、`auto.at`、`5.4`、`12.34`，两处小数点即时可见，正常选词和中文句号通过。 |
| 记事本 `native-0314-activated-Hint-Notepad.log` | 14/14，进程 5.604 s。新版进程复验短提示、图标一致、焦点、自动消失和组合键保护。 |
| 记事本 `native-0314-activated-Dash-Notepad.log` | 16/16，进程 5.592 s。字面量、选择替换、`--help`、取消和单独符号入口通过。 |
| 记事本 `native-0314-activated-ContextOn-Notepad.log`、`native-0314-re-ContextOff-Notepad.log` | 每档 18/18，进程 8.236 s 和 7.673 s。两档都通过上下文标点和普通中文。关闭档经过共享所有者重启仍有效。 |
| `fixture-0314-pinned.log` | 15 个定向用例 360 项断言通过，包含标点预设、真实 Rime 中文标点、设置写入失败保留、Shift 组合与 CUAS、敏感字段、失焦、候选页版本与窗口点击。源码隐私审计通过。 |

0.3.13 在 WinForms 首次实测发现 CUAS 的 TSF 提交和控件正文更新时机不同。0.3.14 在原线程、原前台标准 Edit 用同一控件验证并更新光标前的连字符，其他文本布局继续经 TSF 编辑。0.3.14 初次 WinForms Hint 重验遇到另一个窗口取焦，焦点守卫未再发键。单独重测通过。

记事本早期试跑复用安装前的进程，磁盘 DLL 已升级而进程仍加载旧 DLL。验收脚本检查进程启动时间并在发送按键前确认专用标签、前台和原焦点。重开记事本后实载核对通过。首次关闭档检查遭到抢焦，脚本停止发送，随后单独重验通过。夹具第一次未指定 `AUTOIME_RIME_DLL`，所有者查找失败。显式绑定随包 DLL 后定向夹具通过。

stage: review | repository: auto-input | plan_id: PLAN-002 | plan_revision: 3 | review_scope: final | outcome: pass | reviewed_commit: 2fbc1aa47d395669062c5210d910cf8fb27affad | product_commit: 09ffaa2f16b947bee62d3e7245136983db4e1f1e | reviewer_limit: 同一会话用冻结提交和原始证据重新核对 | acceptance: AC-01–07 pass | next: merge

代码复核确认原生和兼容托盘的勾选共用单属性写入。候选替换核对当前上下文、光标与连续两个字面连字符，候选版本守卫拒绝过期点击。中英文短提示在共享引擎确认切换后显示，禁止激活窗口，失焦和禁用时清理。双宿主日志共 132 项通过，每次进程低于 10 秒。安装包日志 SHA-256 `3F345BB57E142397754E95B51D4EF86A292421E803FEA4F37EB7C1D5320E8737`，定向夹具日志 `6E4EA0D7D53B45C7C4DECB7494E20188E7835611955C3EF3ABA6B1AA8A54566D`。规范增量已写入日用、标点质量和输入设置三个现有规范。

stage: merge | repository: auto-input | plan_id: PLAN-002 | plan_revision: 3 | completion_kind: delivered | checkpoint: archived | delivery_commit: 2fbc1aa47d395669062c5210d910cf8fb27affad | review_commit: f5a4303b7613ce9d61ccfea018c284605d88dcd2 | archive: docs/plans/archived/002-windows-programmer-mode-and-shift-feedback.md

交付与复核都在独立仓主检出完成。原始 scope `plan-002-auto-input` 未在保留策略登记，文件留待对账。

### 2026-11-30 候选句点翻页补修

`nihao` 翻到高亮项只覆盖首音节的候选页后，再按 `.` 会被英文原样组合误接管。补修在已有候选页上沿用 Rime 的句点翻页绑定。回归用同一真实引擎分别按 `.` 和 `PageDown`，比对页号、末页标记、候选、高亮、预编辑和提交预览，确认到达末页后再次按键仍保留组合。规范见[拼音召回与候选质量](../../specs/autoime/pinyin-quality.md#shift-符号与按键所有权)。

| 验证 | 结果 |
|---|---|
| 基线 `ba9db4e` 加回归夹具，Debug | 构建 8.903 s。`english_punctuation_real_engine` 退出 5，208 项断言失败，场景 4.581 s，进程 4.685 s。正常 `PageDown` 对照仍可翻页。 |
| 补修 `ce1ad13`，Debug | 增量构建 4.618 s。真实引擎标点与翻页夹具，以及 `punctuation`、`contextual_decimal_point`、`programmer_mode_punctuation`、`engine_declined_punctuation` 合计 5 例、3,245 项断言通过。真实引擎场景 7.751 s，进程 7.820 s。 |

测试使用独立用户目录和随包 librime 1.13.1，SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`。补修日志 SHA-256 `BAEF1CBEB3DD6C2EEF6D45BF80875875452F20624D14B720D8571777945F4663`。测试工作树的 Git 树与已提交补修完全一致，通过 reparse point 检查后移除。此次交付范围为源码、回归夹具及规范，安装包沿用原归档验收记录。

stage: follow-up | repository: auto-input | plan_id: PLAN-002 | outcome: pass | code_commit: ce1ad13fb484e885529018f3e2a46fc27dd85794 | checkpoint: archived

## 10. 待澄清事项

实施、复核和归档完成。
