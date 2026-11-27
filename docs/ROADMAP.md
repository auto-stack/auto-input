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
| AutoOS 080 | Windows 桌面直连现有 C++ 共享引擎 | [AutoOS 草案](../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md) |
| 后续 | Windows 共享所有者从 C++ 迁到 Auto | [设计草案](design/auto-input-native-integration.md) |
| 后续 | Linux / macOS 适配、AutoOS 发行装配、候选窗主题、可选语言模型 | 按需另立计划 |

074 复用管理器业务逻辑与部署事务。076 复用共享引擎的确认与撤销学习能力。ACE AV 探针和 Windows 桌面直连分别开工与验收，桌面沿用现有 C++ 引擎。两条路径完成后进入共享所有者替换。Linux 和 macOS 复用会话语义与回放用例，按目标桌面验证平台适配。 [共用核心与平台接入设计](design/auto-input-native-integration.md) · [早期跨平台设计](design/cross-platform-input.md)

已知缺陷、兼容问题和技术债见[债务台账](plans/DEBTS.md)。

## 待立项功能

### AUTOIME-QUICK-ADD-PHRASE

个人术语的快速收词入口。2026-11-27 用户反馈，待立项。

- **使用场景**　用户已经在文档里看到「奥司他韦」一类术语。逐字查候选耗时且容易选错。收词从已经确认的完整文本开始，文字顺序以粘贴或带入的文本为准。
- **首版入口**　右键 Windows 右下角的 AutoInput 托盘图标，从菜单打开「添加到个人短语…」。复用 PLAN-002 设计的 AutoInput 托盘入口。小窗默认聚焦「词条」，用户可以直接粘贴。用户主动从当前选区打开时，可以带入选中文字供确认。无选区或宿主无法读取时仍可粘贴或手动填写。敏感字段及后台剪贴板内容不自动带入。 [托盘菜单设计](plans/002-windows-programmer-mode-and-shift-feedback.md#windows-菜单与设置边界) · [图形短语管理器草案](plans/074-auto-input-av-phrase-ui.md)
- **确认输入码**　词条与输入码在同一小窗显示。能可靠给出全拼时可预填建议，例如「奥司他韦」建议 `aositawei`。用户可以改为 `ostw` 等个人短码。读音有歧义时让用户确认或手填。保存前展示将来要键入的完整触发码。现有命令 `autoime-config phrases add --code aositawei --text "奥司他韦"` 已在本机安装版的隔离档案验证添加和回读。 [短语命令与语义](specs/autoime/phrase-management.md#命令合同)
- **保存**　小窗复用现有个人短语事务。部署和新会话召回校验成功后显示「已加入」。失败时保留原词和输入码。完整短语管理器负责查看、改码和删除。简拼、全简混输和正常拼音排序属于后续个人中文词库能力。 [部署事务](specs/autoime/phrase-management.md#部署事务) · [自然拼音学习相关草案](plans/076-auto-input-segment-selection-learning.md)
- **后续入口**　如果经常要从文本文件收多条词，可在管理器提供「打开文本文件…」，先预览词条、补齐或确认输入码，再经已有批量短语事务导入。现有导入使用带输入码的 TSV。 [导入合同](specs/autoime/phrase-management.md#命令合同)
- **验收**　从实际的 Windows 托盘右键菜单打开小窗，粘贴「奥司他韦」后直接保存为 `aositawei`，在另一个文本窗口的新组合中召回。另测从所选文字打开、改为自定义短码、多音字提示、删除、重复保存、同码不同文字、部署失败和取消。验证完整词条原样保存，候选只按已确认的输入码召回该个人条目。

## 历史验收

早期验收记录链接到 AutoOS，后续归档的验收记录也可在本仓查阅。

- [PLAN-069](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/069-autoime-windows-x64-tsf-preview.md)
- [PLAN-070](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/070-autoime-windows-daily-use.md)
- [PLAN-071](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/071-autoime-windows-offline-installer.md)
- [PLAN-072](plans/archived/072-autoime-ace-phrase-manager.md)
- [PLAN-073](plans/archived/073-autoime-pinyin-quality.md)
- [PLAN-078](plans/archived/078-autoime-windows-daily-use-closeout.md)
