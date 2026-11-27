# AutoInput 路线

2026-11-25：AutoOS 完成 PLAN-078。Windows 日用版本作为 AutoInput 独立发展，AutoOS 后续可按需装配已验证的版本。

| 阶段 | 内容 | 状态 |
|---|---|---|
| 069–073 | Windows TSF 原型、离线包、ACE AV 短语管理、拼音质量 | AutoOS 已归档 |
| 078 | 中文首选、英文术语管理、横排候选、跨进程学习 | AutoOS 已归档 |
| 074 | 图形短语与术语管理 | [本仓草案](plans/074-auto-input-av-phrase-ui.md) |
| 076 | 分段选词与整词学习 | [本仓草案](plans/076-auto-input-segment-selection-learning.md) |
| 001 | Windows x64 下 ACE AV 调用真实 librime 与隔离词库回放 | [本仓草案](plans/001-windows-ace-av-librime-probe.md) |
| 002 | Windows 程序员模式、语言栏菜单与中英文反馈 | [本仓草案](plans/002-windows-programmer-mode-and-shift-feedback.md) |
| 003 | 个人中文词库与 Windows 托盘快速收词 | [本仓草案](plans/003-personal-chinese-lexicon-and-tray-quick-add.md) |
| AutoOS 080 | Windows 桌面直连现有 C++ 共享引擎 | [AutoOS 草案](../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md) |
| 后续 | Windows 共享所有者从 C++ 迁到 Auto | [设计草案](design/auto-input-native-integration.md) |
| 后续 | Linux / macOS 适配、AutoOS 发行装配、候选窗主题、可选语言模型 | 按需另立计划 |

074 复用管理器业务逻辑与部署事务。076 复用共享引擎的确认与撤销学习能力。ACE AV 探针和 Windows 桌面直连分别开工与验收，桌面沿用现有 C++ 引擎。两条路径完成后进入共享所有者替换。Linux 和 macOS 复用会话语义与回放用例，按目标桌面验证平台适配。 [共用核心与平台接入设计](design/auto-input-native-integration.md) · [早期跨平台设计](design/cross-platform-input.md)

已知缺陷、兼容问题和技术债见[债务台账](plans/DEBTS.md)。


## 快速收词

### AUTOIME-QUICK-ADD-PHRASE

Windows 首版从托盘右键菜单进入。用户粘贴完整词条并保存，只有读音有歧义时才需要确认。验收用「奥司他韦」只保存一次，分别以全拼、简拼和全简混输召回，重开输入法后复验。 [PLAN-003 个人中文词库与托盘快速收词](plans/003-personal-chinese-lexicon-and-tray-quick-add.md)

## 待立项功能

如需从文本文件批量收词，可在管理器提供「打开文本文件…」，先预览词条，再确认需要人工选择的读音。 [图形管理器草案](plans/074-auto-input-av-phrase-ui.md)

## 历史验收

早期验收记录链接到 AutoOS，后续归档的验收记录也可在本仓查阅。

- [PLAN-069](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/069-autoime-windows-x64-tsf-preview.md)
- [PLAN-070](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/070-autoime-windows-daily-use.md)
- [PLAN-071](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/071-autoime-windows-offline-installer.md)
- [PLAN-072](plans/archived/072-autoime-ace-phrase-manager.md)
- [PLAN-073](plans/archived/073-autoime-pinyin-quality.md)
- [PLAN-078](plans/archived/078-autoime-windows-daily-use-closeout.md)
