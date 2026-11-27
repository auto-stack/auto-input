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

- **使用场景**　遇到「奥司他韦」这类经常要输入的词，希望能当场加入当前用户的候选。现有 `autoime-config phrases add --code aositawei --text "奥司他韦"` 会保存精确触发码并走短语部署事务。已用本机安装版在预建隔离档案验证添加成功及列表回读。输入设定的完整码即可查找该候选，简拼等其他拼写需要单独定义。 [短语命令与语义](specs/autoime/phrase-management.md#命令合同)
- **建议入口**　在 AutoInput 语言栏或托盘菜单加入「添加到个人短语…」，打开小窗，填写词条和可编辑的输入码。能安全读取选区时，只在用户明确触发时带入选中文字。无选区时直接录入。中文读音尤其是多音字由用户确认，保存前显示实际触发码。快捷键可等菜单流程验证后再加。 [图形短语管理器草案](plans/074-auto-input-av-phrase-ui.md)
- **写入与反馈**　复用现有个人短语事务。只有部署与新会话召回校验通过后才显示「已加入」。冲突、忙或失败保留草稿并提示原因。完整短语管理器负责查看、改码和删除。若要像内置中文词一样按正常音节在全拼、简拼、混输中参与排序，另行设计读音及个人词库语义。 [部署事务](specs/autoime/phrase-management.md#部署事务) · [自然拼音学习相关草案](plans/076-auto-input-segment-selection-learning.md)
- **验收**　用「奥司他韦」及 `aositawei` 验证从选区带入或手动填写、保存、另一文本窗口新组合召回，以及删除后个人短语条目消失。已有自然候选仍按引擎规则出现。覆盖同码不同文字、重复保存、部署失败和取消。密码等敏感字段不带入正文。

## 历史验收

早期验收记录链接到 AutoOS，后续归档的验收记录也可在本仓查阅。

- [PLAN-069](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/069-autoime-windows-x64-tsf-preview.md)
- [PLAN-070](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/070-autoime-windows-daily-use.md)
- [PLAN-071](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/071-autoime-windows-offline-installer.md)
- [PLAN-072](plans/archived/072-autoime-ace-phrase-manager.md)
- [PLAN-073](plans/archived/073-autoime-pinyin-quality.md)
- [PLAN-078](plans/archived/078-autoime-windows-daily-use-closeout.md)
