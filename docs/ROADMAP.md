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

个人中文词库的快速收词入口。2026-11-27 用户反馈，待立项。

- **使用场景**　用户已经在文档里看到「奥司他韦」一类术语。逐字查候选耗时且容易选错。收词以粘贴或带入的完整文本为准。
- **首版入口**　右键 Windows 右下角的 AutoInput 托盘图标，从菜单打开「添加到个人词库…」。复用 PLAN-002 设计的 AutoInput 托盘入口。小窗默认聚焦「词条」，用户可以直接粘贴。用户主动从当前选区打开时，可以带入选中文字供确认。无选区或宿主无法读取时仍可粘贴或手填。敏感字段及后台剪贴板内容不自动带入。 [托盘菜单设计](plans/002-windows-programmer-mode-and-shift-feedback.md#windows-菜单与设置边界) · [图形管理器草案](plans/074-auto-input-av-phrase-ui.md)
- **读音与召回**　同一词条只保存文字和标准拼音音节，例如「奥司他韦」的 `ao si ta wei`。读音明确时直接保存，有歧义时让用户确认读音。全拼、简拼和全简混输由现有拼音规则派生，例词用 `aositawei`、`astw` 和 `asitw` 都能召回。`asitw` 对应 `a + si + t + w`。用本机 librime 1.13.1 和隔离资源做过验证，将该测试词以一条标准拼音记录加到术语词表副本，三个输入都是首选。个人词库的排序仍按同码候选竞争验收。 [自然拼音规范](specs/autoime/pinyin-quality.md) · [现有拼音方案](../shared/resources/autoime_pinyin.schema.yaml)
- **保存**　个人中文词库提供正式写入、删除和持久化入口，沿用现有事务的备份、部署、候选校验和失败回滚思路。新会话验证通过后显示「已加入」，失败时保留词条和待确认读音。现有显式短语命令可为 `aositawei` 登记精确触发码。它仍用于自定义短码；快速收词通过自然拼音词库让同一读音覆盖多种拼写。 [显式短语规范](specs/autoime/phrase-management.md) · [自然拼音学习相关草案](plans/076-auto-input-segment-selection-learning.md)
- **后续入口**　如果经常从文本文件收多条词，可在管理器提供「打开文本文件…」，先预览词条，再确认需要人工选择的读音。 [管理器导入草案](plans/074-auto-input-av-phrase-ui.md)
- **验收**　从真实 Windows 托盘菜单打开小窗，粘贴「奥司他韦」并保存一次。在另一文本窗口分别用 `aositawei`、`astw` 和 `asitw` 召回并选择同一词条，重开引擎后仍可召回。另测从选区打开、多音字读音确认、同码其他词、删除、重复保存、部署失败与取消。

## 历史验收

早期验收记录链接到 AutoOS，后续归档的验收记录也可在本仓查阅。

- [PLAN-069](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/069-autoime-windows-x64-tsf-preview.md)
- [PLAN-070](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/070-autoime-windows-daily-use.md)
- [PLAN-071](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/071-autoime-windows-offline-installer.md)
- [PLAN-072](plans/archived/072-autoime-ace-phrase-manager.md)
- [PLAN-073](plans/archived/073-autoime-pinyin-quality.md)
- [PLAN-078](plans/archived/078-autoime-windows-daily-use-closeout.md)
