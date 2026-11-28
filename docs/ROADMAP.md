# AutoInput 路线

2026-11-28 更新。AutoInput 先补齐 Windows x64 日用体验和安装版验收。当前已具备离线拼音、简拼与混输、横排候选、跨应用学习和个人短语 CLI。最靠前的缺口是可达的设置入口和中英文反馈，其次是收词、分段造词和个人数据管理。 [日用能力盘点](design/05-auto-input-windows.md#8-日用能力盘点)

## 已有计划与验收顺序

| 顺序 | 计划与状态 | 交付门槛 |
|---|---|---|
| 先固定 Windows 基线 | [PLAN-002](plans/002-windows-programmer-mode-and-shift-feedback.md) 执行中 | 用同一份包与实际加载文件核对上下文标点、CUAS 宿主 Shift、中文选词与普通标点。交付托盘或语言栏上可找到的设置入口、默认关闭的程序员模式、「中 / 英」图标与短提示。 |
| 接上快速收词 | [PLAN-003](plans/003-personal-chinese-lexicon-and-tray-quick-add.md) 草案 | 词库与读音事务可先验证，托盘动作复用 002。一次粘贴保存「奥司他韦」，全拼、简拼、混输均召回，重启后仍有效。 |
| 完善输入内纠错 | [PLAN-076](plans/076-auto-input-segment-selection-learning.md) 草案 | 逐段选字、回到后缀候选、整词一次上屏和学习。忘记指定词与读音的个人学习时，保留系统词和其他读音。 |
| 让个人短语可图形维护 | [PLAN-074](plans/074-auto-input-av-phrase-ui.md) 草案 | 复用已交付 CLI 的业务与部署事务，从 Windows 开始菜单打开可搜索、编辑和导入导出的短语管理器。个人中文词库与英文术语界面后续沿各自的数据接口接入。 |
| 并行推进核心与宿主 | [PLAN-001](plans/001-windows-ace-av-librime-probe.md) 与 [AutoOS PLAN-080](../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md) 草案 | PLAN-001 验证 Windows x64 下 ACE AV 通过薄 C API 调用真实 librime。AutoOS 先用现有 C++ 共享引擎打通桌面直连。两路各自验收，之后再计划替换 Windows 所有者。 |

版本验证缺口和共享所有者权限问题沿[债务台账](plans/DEBTS.md)跟踪。宿主回归与 002 的交付同跑，跨版本仍可复现且需要单独修复的故障再立项。


## 快速收词

### AUTOIME-QUICK-ADD-PHRASE

Windows 首版从托盘右键菜单进入。用户粘贴完整词条并保存，只有读音有歧义时才需要确认。验收用「奥司他韦」只保存一次，分别以全拼、简拼和全简混输召回，重开输入法后复验。 [PLAN-003 个人中文词库与托盘快速收词](plans/003-personal-chinese-lexicon-and-tray-quick-add.md)

## 待立项功能

下列条目给出建议顺序和首版范围，取号在正式立项时完成。

| 优先级 | 建议计划 | 首版验收 |
|---|---|---|
| 下一批 | **基础设置与中文输出切换**。复用 002 的入口和配置存储，提供简繁、全半角、中文或英文标点，保持不同设置各自的含义。 | 用户能找到并切换设置，重开后保留。简繁用「汉字／漢字」，字宽用指定的英数符号回放。两档程序员模式及 `5.4` 仍按约定工作。 |
| 下一批 | **个人数据备份与恢复**。先做离线导出、预览和恢复，覆盖配置、显式短语、英文术语与自动学习，003 的自然拼音词随其数据格式接入。保留现有短语 TSV 入口。 | 从含个人学习的档案导出，在全新档案里恢复并核对候选和学习状态。验证坏档拒收、同码保留、重复恢复和回滚。部署中间文件由目标环境重新生成。 |
| 随后 | **双拼方案**。冻结一个具体布局和码表，默认继续使用全拼。 | 已学词与主动收录词在切换方案后仍可召回，各自的默认快捷键、符号和英文直输通过回放。 |
| 随后 | **可配置模糊音**。首批支持少量高频音对，例如 `z/zh`、`n/l`、`en/eng`，默认关闭，逐项设置。 | 打开指定音对后补充召回。只开一项时其他音对保持原样，关闭时现有拼音质量用例通过。 |
| 随后 | **候选窗易用性与无障碍**。先覆盖键盘浏览、字号、系统高对比及读屏，再按实测需要提供方向或主题选择。 | 不抢焦点。高亮、读出的候选与实际选中项一致，缩放和窄窗口下可完整操作。 |
| 随后 | **笔画查字与符号检索**。复用可锁定的离线反查资源和现有 `/` 入口，保留程序员路径中的字面斜杠。 | 用户能找到读音未知的固定测试字、一个特殊标点和一个数学符号，常规拼音及 `auto/shell` 通过回归。 |
| 按需要 | **常用词和组句质量**。沿 PLAN-073 的词表与回放补人名、地名、现代术语和中英混输短句。 | 同一词表、冷档案和学习档案分别比较召回与选词次数。可选语言模型在有质量及延迟证据后进入计划。 |

文本文件批量收词留给管理器的后续扩展，先预览词条，再确认需要人工选择的读音。语音、手写、云同步及扩充五笔等输入方案按实际需求另议。

## 跨平台后续

Windows 共用所有者迁移以 PLAN-001 的真实 FFI 证据和 AutoOS PLAN-080 的直连证据为前提。Linux 先选一个目标桌面和输入法框架做系统首发，KDE 路径评估 Fcitx 5，GNOME 路径评估 IBus。macOS 的 InputMethodKit、签名和安装独立验收。各平台复用拼音、编辑及词库恢复语料，由对应宿主验证候选、焦点和快捷键。AutoOS 发行装配在 AutoOS 仓立项。 [共用核心与平台接入设计](design/auto-input-native-integration.md) · [早期跨平台设计](design/cross-platform-input.md)

## 历史验收

早期验收记录链接到 AutoOS，后续归档的验收记录也可在本仓查阅。

- [PLAN-069](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/069-autoime-windows-x64-tsf-preview.md)
- [PLAN-070](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/070-autoime-windows-daily-use.md)
- [PLAN-071](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/071-autoime-windows-offline-installer.md)
- [PLAN-072](plans/archived/072-autoime-ace-phrase-manager.md)
- [PLAN-073](plans/archived/073-autoime-pinyin-quality.md)
- [PLAN-078](plans/archived/078-autoime-windows-daily-use-closeout.md)
