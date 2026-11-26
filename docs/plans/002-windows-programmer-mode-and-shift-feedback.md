---
plan_id: PLAN-002
status: drafting
feature_name: AutoInput Windows 程序员模式与中英文切换反馈
author: [Codex]
created_at: 2026-11-27
updated_at: 2026-11-27
plan_revision: 1
current_step: 0
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: []
touched_goals: []
---

# PLAN-002 AutoInput Windows 程序员模式与中英文切换反馈

## 0. 变更摘要

在 Windows x64 的 AutoInput 语言栏菜单增加一个默认关闭的「程序员模式」勾选项。开启后，中文模式使用明确列出的 ASCII 标点规则。关闭后，仍使用当前普通中文规则。单击 Shift 成功切换中英文时，独立的「中 / 英」状态图标随之刷新，并短时显示结果。 [程序员标点反馈](KNOWN-DEBT-AND-RISKS.md#autoime-programmer-punctuation) · [模式反馈](KNOWN-DEBT-AND-RISKS.md#autoime-mode-feedback)

## 1. 目标

- 从实际安装版打开 AutoInput 语言栏菜单，查看并切换勾选状态。新装及缺少该设置的旧用户默认关闭。改动按用户持久保存，在两个已打开的文本宿主和重开后都生效。
- 在中文模式下按开关分别验证斜杠、下划线、三类括号、小数点和双连字符。单击 Shift 的中英文模式与设置值相互独立。
- AutoInput 品牌图标继续标识当前输入法，另有明确的「中 / 英」状态。单击 Shift 成功切换时只出现一次短提示，提示自动消失且不抢焦点。

首期范围为 Windows 11 x64 的现有 C++ TSF 与共享引擎路径。Linux 配置方式在本案只作接口边界参考。ACE AV 迁移、AutoOS 桌面直连、图形短语管理器与设置页分别有自己的交付范围，本案可独立开始。

## 2. 架构方案

```text
TSF 语言栏菜单 → 读取/保存本用户的布尔设置 → 中文标点策略 → 现有编辑提交路径
单击 Shift → 引擎确认模式已改变 → 当前宿主的状态图标与短提示
```

菜单和托盘入口共用同一个设置读取、写入和回读逻辑。按键路由识别焦点、敏感输入、组合状态和快捷键，标点策略只处理符合条件的中文按键。图标和短提示取自当前焦点会话的实际模式。Windows 前端负责状态的显示及生命周期。

## 3. 技术栈

Windows 11 x64、C++17、TSF、Win32、当前 librime 1.13.1 和 `autoime_pinyin`。沿现有构建、注册和离线包路径。实施和独立复审顺序使用 `D:/autostack/auto-input` 独立 clone 的 `main`。原始证据存 `D:/autostack/plan-artifacts/plan-002-auto-input/`。测试用合成文本和隔离的配置、词库，实机安装验收记录实际 DLL、引擎、资源与 Windows 版本。

## 4. 需求分析与背景调查

用户于 2026-11-27 要求把默认关闭的程序员模式和单击 Shift 的状态反馈合在 PLAN-002，先交语言栏开关与标点，再交状态反馈。本轮提交计划草案。AutoInput 观察基线为 `330eef8258dc99d6abcbdf336175320cdc46f27a`（0.3.3），实施重新绑定实际基线。PLAN-001 和 AutoOS PLAN-080 均非前置。

| 来源 | 已观察事实 |
|---|---|
| [语言栏按钮](../../windows/ime/lang_bar_item.h)与[实现](../../windows/ime/lang_bar_item.cpp) | 当前为普通点击按钮，`InitMenu`、`OnMenuSelect` 尚未实现，提示字样按模式变化但 `GetIcon` 复制品牌图标。 |
| [TSF 文本服务](../../windows/ime/textservice.cpp) | 现有激活路径尝试注册语言栏项。代码记有 Windows 11 宿主可能返回 `E_FAIL`。模式切换和组合清理均有现成入口。 |
| [KeyRouter](../../windows/ime/key_router.cpp)与[拼音质量规范](../specs/autoime/pinyin-quality.md#shift-符号与按键所有权) | 未移位数字由宿主接收，中文空闲标点交给引擎，Shift 组合键已有防误切断言。现行普通中文规则包括 `Shift+-` 提交「——」。 |
| [当前 Rime 方案](../../shared/resources/autoime_pinyin.schema.yaml) | 标点导入 `symbols` 预设，方案含 `/` 开头的符号识别入口。数字小数点需要结合宿主已接收文本判断。 |
| [Windows 日用规范](../specs/autoime/windows-daily-use.md) | 已定义产品品牌图标、候选版本、敏感范围、独立会话和共享所有者，作为模式切换和符号候选的兼容基线。 |

## 5. 详细设计

### Windows 菜单与设置边界

在支持的 Windows 宿主优先注册 TSF 菜单按钮，或为现有按钮使用支持下拉的菜单样式。Windows 绘制菜单，AutoInput 在 `InitMenu` 用 `ITfMenu::AddMenuItem` 提供「程序员模式」及已保存的勾选状态，`OnMenuSelect` 处理用户选择。Windows SDK 的 `TF_LBMENUF_CHECKED` 提供勾选标记。品牌图标及其原有中英文点击入口在选定样式下单独验证。一个勾选项可通过系统菜单完成，不需要独立设置窗口。若将来要从 Windows 的输入法选项打开完整设置页，`ITfFnConfigure` 可提供调用入口，配置界面由 AutoInput 提供。 [TSF 语言栏菜单](https://learn.microsoft.com/en-us/windows/win32/tsf/language-bar) · [语言栏样式](https://learn.microsoft.com/en-us/windows/win32/tsf/tf-lbi-style--constants) · [ITfFnConfigure](https://learn.microsoft.com/en-us/windows/win32/api/ctffunc/nn-ctffunc-itffnconfigure)

T-01 在实际 Windows 11 x64 桌面验证菜单能打开、能勾选，而不只检查注册返回值。传统语言栏不呈现的宿主，通过 AutoInput 通知区域图标的菜单提供同一个勾选项。采用单一每用户桌面会话图标，避免每个 TSF 宿主各留一个。该回退仍是一个菜单，无需建设置页。安装验证时说明 Windows 把通知图标收进溢出菜单时的实际查找方式。 [Windows 通知区域接口](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyiconw)

勾选值按当前用户保存，缺省关闭。普通用户可切换，读写不触碰词库或方案部署。保存成功后回读并更新菜单。失败时保持此前有效值。已打开的其他宿主在下一次安全输入边界读取最新值，已有组合先按原策略结束或取消。切换设置不改变某个窗口当前的中英文状态。测试使用隔离设置或测试用户。

未来 Linux 端可把同一布尔设置暴露给 Fcitx 5 的 addon 配置描述，由 `fcitx5-configtool` 显示。IBus 有框架设置工具，输入法引擎可声明自己的 setup 程序，由该程序显示引擎专用选项。两条路径都复用同一个设置含义，由 Linux 适配计划分别交付。 [Fcitx 5 配置工具](https://github.com/fcitx/fcitx5-configtool) · [Fcitx 5 addon 配置描述](https://github.com/fcitx/fcitx5/blob/master/src/modules/dbus/dbusmodule.cpp) · [IBus 引擎设置入口](https://github.com/ibus/ibus/blob/main/setup/main.py)

### 程序员标点规则

| 中文模式下的输入 | 开启规则 | 关闭对照 |
|---|---|---|
| `/`、`Shift+-` | 在空闲文本输入中直接提交 ASCII `/`、`_` | 按现有普通中文斜杠与破折号行为 |
| 方括号、花括号、尖括号的实际按键 | 直接提交 `[`、`]`、`{`、`}`、`<`、`>` | 保留对应的「」、『』、《》等现有中文符号行为 |
| 数字后键入 `.` | 提交 ASCII 小数点，`5.4`、`12.34` 可连续输入。普通中文句末按现有规则处理 | 按同一旧包的既有结果回放 |
| `--` | 可以直接保留字面量，显式选词可以得到「——」。连续输入 `--help` 保留完整字面量，单个 `-` 可正常使用 | 按同一旧包的既有结果回放 |

以键盘布局产生的字符判断括号与标点。小数点以当前编辑目标和光标前紧邻数字为判据，通过实际编辑上下文验证。切焦、移动光标或更换选区后，前一窗口或旧位置的数字不能触发新位置的小数点。上下文不可读时回退普通标点规则。

直接提交字符、显式选词及未完成拼音组合的交接，沿现有 TSF 编辑、撤销与候选版本边界。T-01 固定一条实测可达的 `/` 符号入口，与单键直接提交明确区分，并确定活动组合中的提交/取消规则。T-03 给 `--` 提供可用键盘或鼠标选择的候选，覆盖 Backspace、Esc、继续输入和切焦。候选已过期或编辑目标切换时拒绝旧选择。保留原有英文模式、敏感字段、输入法禁用及 Ctrl/Alt/Win/AltGr 的按键归属。

### 中英文图标与短提示

AutoInput 品牌图标与「中 / 英」分别表达输入法身份和当前模式。切焦后从实际会话状态刷新「中 / 英」，显示状态变化和提示使用同一次已确认的模式结果。TSF 可见时通过 `ITfSource` 的状态订阅和 `ITfLangBarItemSink::OnUpdate` 通知语言栏。Windows 11 普通托盘通过一个状态图标显示「中 / 英」，具体呈现由 T-01 试验确定。 [TSF 语言栏更新机制](https://learn.microsoft.com/en-us/windows/win32/tsf/language-bar) · [OnUpdate](https://learn.microsoft.com/en-us/windows/win32/api/ctfutb/nf-ctfutb-itflangbaritemsink-onupdate)

只有一次有效的 Shift 单击切换成功时，才显示一次短提示，默认约一秒后自动隐藏。用不激活编辑宿主的提示层呈现该状态，测浅/深背景与不同 DPI。切焦、输入法停用、引擎不可用或敏感上下文时，撤下已过时的提示。窗口切焦只刷新状态。Shift 组合、自动重复、切换失败或过期状态都不产生本次提示。提示不记录文本内容、不抢焦点，也不遮挡候选交互。

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/pinyin-quality.md` | 将现有默认标点保留为关闭档，增加开启档的 ASCII、数字小数点和双连字符候选合同 | 为回放提供两套明确的字符、焦点和按键判据 | AC-02/03 |
| SD-02 | modify | `docs/specs/autoime/windows-daily-use.md` | 在品牌图标约定上增加独立模式状态、单击提示以及可持久的菜单入口 | 固定设置可达、状态同步和生命周期 | AC-01/04/05 |

该案完善现有 Windows 日用输入目标，无新增目标 ID。台账问题在对应验收通过后关闭。

## 6. 测试设计

以下为计划用例，尚未运行。用同一锁定词库和当前安装版先采集关闭档基线；实际验收时确认注册路径和新 DLL 身份，使用真实记事本与 WinForms TSF 文本框。构建和装包独立准备，自动回放消费已构建产物。新增单例含准备、子进程与清理不超过 10 秒；人工宿主走查独立计时。现有 `windows/ime/test.cmd`、`key_router_test.cpp` 和 `host-acceptance.ps1` 是可复用入口，T-02–04 提供新增断言。

| 用例 | 行为与入口 | 区分错误实现的判据 | AC |
|---|---|---|---|
| V-01 可达和持久性 | Windows 11 实开语言栏菜单及需要时的托盘回退，干净/旧用户、开关后切窗重开 | 缺省未勾，选择一次后菜单、两个宿主和重开读回一致。写入失败不会显示新状态，普通用户完成操作 | AC-01 |
| V-02 开关标点对照 | 同一真实宿主分别关闭与开启，输入路径、`a/b`、`user_name`、六个括号，覆盖既定符号入口 | 关闭逐项匹配旧包基线。开启逐字上屏 ASCII，有差异的旧规则与显式符号入口均可观察 | AC-02 |
| V-03 数字上下文 | 中文模式输入 `5.4`、`12.34`，另做普通中文句末、移动光标以及从数字窗切到另一窗口 | 小数串正文逐字匹配。旧窗口或旧光标位置的数字不会令新位置输出小数点 | AC-03 |
| V-04 双连字符 | 真实候选交互，分别输入单个普通连字符、字面量 `--`、`--help`、显式选「——」，覆盖取消和迟到点击 | 正文准确且只写一次。取消组合或点击旧页后无旧候选写入，无跨窗口串写 | AC-03 |
| V-05 真切换反馈 | 两个宿主分别单击 Shift 两次并在两窗口间切换，连续输入用于核验模式 | 每次有效切换恰好一次短提示，实际输入、独立图标与提示一致，提示约一秒后自动消失，品牌图标照常显示，焦点和候选交互不受提示影响 | AC-04 |
| V-06 反例与回归 | Shift 加符号/快捷键、自动重复、敏感字段、AltGr、引擎断开和焦点失效，结合夹具和真机 | 不误切、不显示陈旧或重复提示。语料中的候选数字选词和未移位普通数字仍走各自路径 | AC-05 |

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 证明安装版语言栏开关可达。传统语言栏不可见的目标宿主用已验证的托盘菜单。新装和缺省配置默认关，开关按用户持久生效。 |
| AC-02 | work | V-02 证明开启档直接提交指定 ASCII，关闭档逐项保持旧中文规则，显式符号入口有可复现操作。 |
| AC-03 | work | V-03、V-04 证明同一输入目标的小数点、字面量连字符和「——」可选候选，且取消和重复/过期回调不会二次上屏。 |
| AC-04 | work | V-05 在两个真实 Windows 宿主证明独立「中 / 英」图标及短提示和已确认模式吻合，提示自动消失并保持编辑焦点。 |
| AC-05 | work | V-06 验证既有 Shift 组合与输入所有权，安装版回归证据包含包与注册 DLL 身份和实际宿主结果。 |
| AC-06 | review | 独立按冻结提交复核两个模式、失败对照和真机可达性，确认 SD-01/02 与实测相符。 |

## 8. 执行步骤

实现前在可用的任务面板登记任务 ID，先执行 T-01。T-02 和 T-03 完成设置与标点，再进入 T-04 状态图标与短提示。

- [ ] T-01 核对语言栏与标点基线
  - owner_stage=work。在目标 Windows 11 用最小菜单试验核实语言栏及托盘入口，并记录旧包标点结果，记录 `/` 符号入口、活动组合处理和 `--` 选词路径。AC-01–03。
- [ ] T-02 实现默认关闭的菜单
  - owner_stage=work。依赖 T-01。在语言栏及需要时的托盘提供同一勾选项，完成用户设置持久化与失败回读。V-01，AC-01。
- [ ] T-03 实现程序员标点
  - owner_stage=work。依赖 T-02。接入按键路由和编辑提交，覆盖 V-02–04。AC-02/03。
- [ ] T-04 实现模式图标与短提示
  - owner_stage=work。依赖 T-03。以实际模式刷新「中 / 英」状态，确保 Shift 单击的提示次数、焦点和清理。V-05、V-06，AC-04/05。
- [ ] T-05 固定安装版验收证据
  - owner_stage=work。依赖 T-02–04。提交冻结构建、实际装入的 DLL/引擎身份、宿主结果及 SD-01/02 草案。AC-01–05。
- [ ] T-06 独立复核 Windows 交付
  - owner_stage=review。依赖 T-05。在同一 clone 核验冻结提交与真实宿主证据，复核规范增量。AC-06。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-002 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–06 | acceptance: AC-01–06

计划阶段完成契约和文档链接检查。产品实现与实机验收待执行。

## 10. 待澄清事项

T-01 记录目标 Windows 11 版本实际呈现的菜单形态、通知区入口及组合编辑能提供的上下文。先完成既有能力试验，再固定 `/` 符号入口与 `--` 的具体选词操作。
