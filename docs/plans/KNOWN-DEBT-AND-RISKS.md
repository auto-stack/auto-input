# AutoInput 已知债务与风险

## AUTOIME-OWNER-INTEGRITY

共享所有者完整性边界。状态 open。

[PLAN-078](archived/078-autoime-windows-daily-use-closeout.md) 交付的管道 DACL 修复使普通权限（Medium/Low IL）的同用户进程可连接由提升权限宿主以 High IL 启动的共享所有者；kDeploy 会让该 High IL 进程解析调用方指定的 Rime YAML，形成 Medium→High 的同用户信任跨越（未证明可利用，需 librime 解析缺陷）。
**Owner**：用户/后续计划（AutoInput 引擎启动路径）。
**Closure**：所有者以 Medium 令牌启动，或启动时主动降低 IL 并给管道 Medium 完整性标签，使 Medium→High 路径消失；在此之前保持 open。

## AUTOIME-MODE-FEEDBACK

Windows 单击 Shift 切换中英文的反馈。2026-11-27 用户反馈，状态 open。

- **当前表现**　模式已切换，任务栏通知区域只看到 AutoInput 标识，缺少独立的「中 / 英」状态图标。切换时也没有类似 Caps Lock 的短时提示。源码中的语言栏按钮会按模式返回不同提示文字，`GetIcon` 始终复制同一个图标。 [语言栏实现](../../windows/ime/lang_bar_item.cpp)
- **期望行为**　保留 AutoInput 品牌图标，在 Windows 通知区域单独显示当前「中 / 英」状态。单击 Shift 成功切换后短时显示新模式，提示不抢编辑焦点。
- **验收**　用实际安装版在两个 Windows 文本窗口分别验证「中 → 英」和「英 → 中」。状态图标及短提示与目标窗口的实际输入行为一致，切换焦点后显示当前目标的模式。`Shift` 与其他键组成快捷键或输入符号时不误切，也不弹提示。 [现有 Shift 切换与按键约定](../design/05-auto-input-windows.md)

## AUTOIME-PROGRAMMER-PUNCTUATION

中文模式下的程序员常用标点默认值。2026-11-27 用户反馈，状态 open。

- **当前表现**　用户输入 `/` 时默认得到「、」，按 `Shift+-` 得到「——」。连续键入 `5.4` 会得到 `5。4`，需切到英文模式才能直接输入 ASCII 小数点。现行拼音质量规范也把 `Shift+-` 提交「——」作为真实引擎断言。 [现行标点规范](../specs/autoime/pinyin-quality.md#shift-符号与按键所有权)
- **期望行为**　中文模式默认使用 ASCII 斜杠 `/` 和下划线 `_`，分别由 `/` 与 `Shift+-` 输入，便于输入路径、除法、标识符。连续输入两个普通连字符 `--` 时提供「——」作为可选候选，允许保留字面量 `--`。中文模式下输入数字后按 `.`，直接上屏 ASCII 小数点 `.`，可继续输入小数位。
- **验收**　在已安装的 AutoInput 中文模式下直接核对 `/`、`_` 的上屏字符，并确认路径或算式里的斜杠、标识符里的下划线可连续输入。`Shift+-` 不切换中英文，单个 `-` 仍可输入，`--` 可按字面量提交也可选择「——」。全程保持中文模式，分别键入 `5.4` 和 `12.34`，核对正文与键入字符一致。另用普通中文句末输入作对照。实施时核对现有 `/` 开头的符号入口，并更新对应标点断言。 [当前方案符号入口](../../shared/resources/autoime_pinyin.schema.yaml)
