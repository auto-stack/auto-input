# AutoInput 已知债务与风险

## AUTOIME-OWNER-INTEGRITY

共享所有者完整性边界。状态 open。

[PLAN-078](archived/078-autoime-windows-daily-use-closeout.md) 交付的管道 DACL 修复使普通权限（Medium/Low IL）的同用户进程可连接由提升权限宿主以 High IL 启动的共享所有者；kDeploy 会让该 High IL 进程解析调用方指定的 Rime YAML，形成 Medium→High 的同用户信任跨越（未证明可利用，需 librime 解析缺陷）。
**Owner**：用户/后续计划（AutoInput 引擎启动路径）。
**Closure**：所有者以 Medium 令牌启动，或启动时主动降低 IL 并给管道 Medium 完整性标签，使 Medium→High 路径消失；在此之前保持 open。

## AUTOIME-MODE-FEEDBACK

Windows 单击 Shift 切换中英文的反馈。2026-11-27 用户反馈，状态 open。由 [PLAN-002](002-windows-programmer-mode-and-shift-feedback.md) 承接。

- **当前表现**　模式已切换，任务栏通知区域只看到 AutoInput 标识，缺少独立的「中 / 英」状态图标。切换时也没有类似 Caps Lock 的短时提示。源码中的语言栏按钮会按模式返回不同提示文字，`GetIcon` 始终复制同一个图标。 [语言栏实现](../../windows/ime/lang_bar_item.cpp)
- **期望行为**　保留 AutoInput 品牌图标，在 Windows 通知区域单独显示当前「中 / 英」状态。单击 Shift 成功切换后短时显示新模式，提示不抢编辑焦点。
- **验收**　用实际安装版在两个 Windows 文本窗口分别验证「中 → 英」和「英 → 中」。状态图标及短提示与目标窗口的实际输入行为一致，切换焦点后显示当前目标的模式。`Shift` 与其他键组成快捷键或输入符号时不误切，也不弹提示。 [现有 Shift 切换与按键约定](../design/05-auto-input-windows.md)

## AUTOIME-PROGRAMMER-PUNCTUATION

中文模式下的程序员标点预设与设置入口。2026-11-27 用户反馈，状态 open。由 [PLAN-002](002-windows-programmer-mode-and-shift-feedback.md) 承接。

- **当前表现**　用户输入 `/` 默认得到「、」，按 `Shift+-` 得到「——」，键入 `5.4` 得到 `5。4`。方括号、花括号和尖括号对应的符号入口会提供「」、『』或《》等中文标点。 [现行标点规范](../specs/autoime/pinyin-quality.md#shift-符号与按键所有权) · [当前方案](../../shared/resources/autoime_pinyin.schema.yaml)
- **程序员模式**　新增一个可见的设置开关。开启后，中文模式使用下表规则。关闭后，恢复现有的普通中文标点行为。新装和缺省配置默认关闭。

| 开启时的输入 | 期望行为 |
|---|---|
| `/`、`Shift+-` | 分别直接上屏 ASCII `/`、`_`。 |
| 数字后按 `.` | 直接上屏 ASCII 小数点，可继续输入小数位，例如 `5.4`、`12.34`。 |
| 方括号、花括号、尖括号对应按键 | 直接上屏按键产生的 ASCII 字符 `[`、`]`、`{`、`}`、`<`、`>`。 |
| 连续输入 `--` | 可原样提交 `--`，也可选择「——」作为候选。 |

- **设置入口**　当前只交付词条、短语与部署的 `autoime-config` 命令行。语言栏按钮可点击切换中英文，配置菜单尚未接入。可先为程序员模式提供一个能找到的菜单勾选项。该设置按用户保存，独立于 Shift 的中英文切换。图形短语管理器仍是草案。 [现有命令](../../manager/README.md#commands) · [语言栏实现](../../windows/ime/lang_bar_item.cpp) · [图形管理器草案](074-auto-input-av-phrase-ui.md)
- **验收**　在已安装的 AutoInput 中保持中文模式，打开开关后回放路径、除法、带下划线的标识符、三类括号、`5.4`、`12.34` 和 `--` 的两个提交分支。关闭后按现有普通中文规则复验同一组按键。切换窗口和重开宿主后读回同一开关状态。`Shift+-` 仍按组合键处理。实施时核对现有 `/` 开头的符号入口，并按模式更新标点断言。

## AUTOIME-QUICK-ADD-PHRASE

个人术语的快速收词入口。2026-11-27 用户反馈，状态 open。

- **使用场景**　遇到「奥司他韦」这类经常要输入的词，希望能当场加入当前用户的候选。现有 `autoime-config phrases add --code aositawei --text "奥司他韦"` 会保存精确触发码并走短语部署事务。已用本机安装版在预建隔离档案验证添加成功及列表回读。输入设定的完整码即可查找该候选，简拼等其他拼写需要单独定义。 [短语命令与语义](../specs/autoime/phrase-management.md#命令合同)
- **建议入口**　在 AutoInput 语言栏或托盘菜单加入「添加到个人短语…」，打开小窗，填写词条和可编辑的输入码。能安全读取选区时，只在用户明确触发时带入选中文字。无选区时直接录入。中文读音尤其是多音字由用户确认，保存前显示实际触发码。快捷键可等菜单流程验证后再加。 [图形短语管理器草案](074-auto-input-av-phrase-ui.md)
- **写入与反馈**　复用现有个人短语事务。只有部署与新会话召回校验通过后才显示「已加入」。冲突、忙或失败保留草稿并提示原因。完整短语管理器负责查看、改码和删除。若要像内置中文词一样按正常音节在全拼、简拼、混输中参与排序，另行设计读音及个人词库语义。 [部署事务](../specs/autoime/phrase-management.md#部署事务) · [自然拼音学习相关草案](076-auto-input-segment-selection-learning.md)
- **验收**　用「奥司他韦」及 `aositawei` 验证从选区带入或手动填写、保存、另一文本窗口新组合召回，以及删除后个人短语条目消失。已有自然候选仍按引擎规则出现。覆盖同码不同文字、重复保存、部署失败和取消。密码等敏感字段不带入正文。
