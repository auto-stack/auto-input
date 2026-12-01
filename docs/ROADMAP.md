# AutoInput 路线

2026-11-30 更新。AutoInput 已具备离线拼音、简拼与混输、横排候选、跨应用学习、个人短语 CLI、应用托盘菜单、个人中文收词与简繁、字宽及标点设置。新版原生输入指示器和本机安装验收由 PLAN-006 承接。 [日用能力盘点](design/05-auto-input-windows.md#8-日用能力盘点)

## 已有计划与验收顺序

| 顺序 | 计划与状态 | 交付门槛 |
|---|---|---|
| Windows 英文候选 | [PLAN-014](plans/archived/014-windows-english-candidates-and-phrase-initials.md) 已归档 | v0.3.16 安装版。单词前缀和个人短语简写通过双宿主验收，英文直输、命令、路径和中文简拼通过回归。 |
| Windows 表情面板与独立候选工具栏 | [PLAN-016](plans/archived/016-windows-emoji-panel-and-candidate-toolbar.md) 已归档 | v0.3.17 安装版。离线 Emoji 与颜文字、收藏、快捷键和独立图标工具栏已通过双宿主。 |
| Windows 经典候选窗与表情原位展开 | [PLAN-017](plans/archived/017-windows-classic-candidate-emoji-morph.md) 已归档 | 经典蓝框、顶部工具栏、同窗表情展开，支持 F1 分词和 F2 切换。 |
| Windows 用词和组句质量 | [PLAN-018](plans/archived/018-windows-word-and-sentence-quality.md) 已归档 | 五处词条缺口进入前五，「配置容器镜像」一次确认；空档、学习档与安装版 WinForms、记事本均已验证。 |
| 候选窗视觉优化 | [PLAN-015](plans/archived/015-windows-candidate-window-visual-refresh.md) 已归档 | 默认样式对照、100% 与 200% 绘制命中、记事本与 WinForms 选词及页脚操作均已验收。 |
| Windows 标点与反馈基线 | [PLAN-002](plans/archived/002-windows-programmer-mode-and-shift-feedback.md) 已归档 | 0.3.14 安装版。原生菜单勾选、显式符号、`--` 候选、Shift 短提示与双档上下文标点已验收。 |
| 原生输入指示器 | [PLAN-006](plans/archived/006-windows-native-tsf-input-indicator.md) 已归档 | 0.3.12 同包重验 WinForms、记事本均通过，原生双图标、Shift、点击与右键保焦点已验证。 |
| 新档案默认值 | [PLAN-007](plans/archived/007-programmer-mode-default-on.md) 已归档 | 简体、半角、中文标点、程序员模式开启。显式关闭保留。 |
| 收词后继续输入 | [PLAN-008](plans/archived/008-windows-quick-add-session-recovery.md) 已归档 | v0.3.12 原 WinForms 文本框从首键恢复，同一条「奥司他韦」用全拼、简拼和混输提交，重开宿主复验通过。 |
| 接上快速收词 | [PLAN-003](plans/archived/003-personal-chinese-lexicon-and-tray-quick-add.md) 已归档 | 个人词库资源、读音判定、收词事务与托盘入口。一次粘贴保存「奥司他韦」，全拼、简拼、混输均召回，重启后仍有效。安装版 0.3.8 已从应用托盘菜单完成走查。 |
| 完善输入内纠错 | [PLAN-010](plans/archived/010-auto-input-segment-selection-learning.md) 已归档 | 0.3.15 已通过记事本和 Edge 实测。逐段选字、整词一次上屏和学习，按词及读音忘记个人贡献。见[分段选词规范](specs/autoime/segment-selection-learning.md)。 |
| 单键拼音候选 | [PLAN-011](plans/archived/011-single-letter-candidate-ranking.md) 已归档 | 修复 `a` 的错误学习；验证 `s` 的合法排序、显式短码与安装版的候选高亮和提交。 |
| 让个人短语可图形维护 | [PLAN-009](plans/archived/009-auto-input-av-phrase-ui.md) 已交付 | 复用已交付 CLI 的业务与部署事务，从 Windows 开始菜单打开可搜索、编辑和导入导出的短语管理器。个人中文词库与英文术语界面后续沿各自的数据接口接入。 |
| 下一批 · 基础设置 | [PLAN-004](plans/archived/004-windows-input-preferences.md) 已归档 | 简繁、字宽与标点可独立调整并持久化，跨进程生效；程序员模式与 `5.4` 通过回归。安装版 0.3.8 已走查（设置窗读回、双宿主边界、只读失败、旧档案保留）。 |
| 下一批 · 备份与恢复 | [PLAN-005](plans/archived/005-personal-data-backup-and-restore.md) 已归档 | 单文件 `.aipb` 已接入管理器与设置页：配置、同码短语、个人英文术语、自然拼音个人词与学习可整档恢复，旧档快照、确认绑定和失败回滚已通过 131 项隔离检查。安装版 0.3.9 已走查：`run-t07` 27/27，设置窗口备份→预览→恢复通过；TSF 固定版本字段残留见债务台账。 |
| 档案恢复与词库写入 | [PLAN-012](plans/archived/012-profile-restore-write-coordination.md) 已归档 | 短语与术语按档案串行、恢复复核旧确认、回滚后从新会话验收候选。 |
| 并行推进核心与宿主 | [PLAN-001](plans/archived/001-windows-ace-av-librime-probe.md) 已归档 · [AutoOS PLAN-080](../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md) 草案 | Windows x64 的 Auto 回放经 ACE AV 和 C provider 验证真实 librime 候选、提交、双会话隔离和重开学习。AutoOS 桌面直连沿现有 C++ 共享引擎独立验收。 |

版本验证缺口和共享所有者权限问题沿[债务台账](plans/DEBTS.md)跟踪。宿主回归与 002 的交付同跑，跨版本仍可复现且需要单独修复的故障再立项。


## 快速收词

### AUTOIME-QUICK-ADD-PHRASE

已交付（PLAN-003 归档）：语言栏下拉菜单与每用户通知区域图标提供「添加到个人词库…」，用户粘贴完整词条并保存，只有读音有歧义时才需要确认。验收用「奥司他韦」只保存一次，分别以全拼、简拼和全简混输召回，重开输入法后复验。合同见[个人中文词库规范](specs/autoime/personal-chinese-lexicon.md)，设置入口见[输入设置规范](specs/autoime/input-preferences.md)。

## 待立项功能

下列条目给出建议顺序和首版范围，取号在正式立项时完成。

| 优先级 | 建议计划 | 首版验收 |
|---|---|---|
| 随后 | **双拼方案**。冻结一个具体布局和码表，默认继续使用全拼。 | 已学词与主动收录词在切换方案后仍可召回，各自的默认快捷键、符号和英文直输通过回放。 |
| 随后 | **可配置模糊音**。首批支持少量高频音对，例如 `z/zh`、`n/l`、`en/eng`，默认关闭，逐项设置。 | 打开指定音对后补充召回。只开一项时其他音对保持原样，关闭时现有拼音质量用例通过。 |
| 随后 | **候选窗易用性与无障碍**。先覆盖键盘浏览、字号、系统高对比及读屏，再按实测需要提供方向或主题选择。 | 不抢焦点。高亮、读出的候选与实际选中项一致，缩放和窄窗口下可完整操作。 |
| 随后 | **笔画查字与符号检索**。复用可锁定的离线反查资源和现有 `/` 入口，保留程序员路径中的字面斜杠。 | 用户能找到读音未知的固定测试字、一个特殊标点和一个数学符号，常规拼音及 `auto/shell` 通过回归。 |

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
