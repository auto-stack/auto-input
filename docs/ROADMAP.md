# AutoInput 路线

2026-12-24 更新。AutoInput 已具备离线拼音、简拼与混输、横排候选、跨应用学习、个人短语 CLI、应用托盘菜单、个人中文收词与简繁、字宽及标点设置。原生输入指示器和安装版验收已完成。 [日用能力盘点](design/05-auto-input-windows.md#8-日用能力盘点)

## 当前开发版

[PLAN-023 Windows 离线语音输入](plans/archived/023-windows-offline-voice.md) 使用可选本地模型。候选状态 F1 语音、F2 分词、F3 表情、F5 符号，空闲默认 Ctrl+Shift+F1 听写。下表中的旧快捷键保留各版本验收时的记录。真实设备与安装版待复验。

## 程序员词汇

按[程序员词汇设计](design/10-programming-vocabulary.md)先解决跨应用反复输入同一名称的问题，再解决陌生工程第一次输入的问题。第一阶段在 Windows x64 验证，下列两份 P0 均为草案。

| 阶段与优先级 | 交付项 | 依赖与完成条件 |
|---|---|---|
| 一 · P0 先做 | [PLAN-029 个人编程词汇学习与英文补全](plans/029-windows-programming-vocabulary.md) | 沿用 PLAN-014 的英文直输。主动开启后，从手输的完整名称学习，换应用输入 `auto` 能选 `auto-lang` 和 `auto-os`。能按原拼写提交、忘记、清空及恢复，敏感字段和粘贴不学习。 |
| 一 · P0 接续 | [PLAN-030 中文输入中的编程词汇候选](plans/030-windows-programming-candidates.md) | 待 029 交付后复用其个人词库和确认接口。中文已提交「这次先改」后直接输入 `auto`，键盘或点击都能补全工程名，原中文首选、简拼、选词、分段学习保持正常。 |
| 二 · P1 待立项 | 简写、近期使用与会话内排序 | 以第一阶段回放为对照，分别测 `al` 等首字母、近期加权和当前会话上下文。要求减少实际按键、没有新增的中文首选误改，切焦清除会话上下文。 |
| 三 · P2 待立项 | 工程符号与技术栈词典 | 先验证获准工作区的函数、类型和模块名，再比较 Rust、C、Web 等可选词典的增益。按首次命中和跨工程误报评估，多语言可共存，撤权或退出后移除工程专属建议。 |

**第一阶段完成条件**为两份 P0 在同一开发版、同一隔离档案上通过跨应用学习、双模式提交、重启、忘记及误学习对照。记录省下的按键和延迟，单独列出未验证的平台。两份计划按顺序修改同一输入路径，不依赖神经模型、AutoLookup、IDE 插件或工程扫描。PLAN-028 的后续工作如涉及同一候选窗、设置或协议，在独立 clone 的 `main` 上串行交付并复核基线。

## 智能输入与快查

[智能输入与快查设计](design/09-intelligent-input.md) 记录本地组句、神经候选、AutoAI 文本处理、离线语音升级与 AutoLookup 分工。现有 F1 语音继续可用，F4 AI 助手已由 PLAN-026 交付（Windows 开发版）。先比较原版、语法模型、神经重排和两者叠加的效果，再决定默认配置。远程处理只在用户主动选择并允许时使用。

| 计划 | 优先级 | 依赖与交付条件 |
|---|---|---|
| [PLAN-024 Rime 万象语法模型与长句组词](plans/archived/024-rime-grammar-and-long-sentences.md)（已交付归档） | P0 | 已冻结 39 长句 + 21 边界语料与候选池观测口径。语法模型可选、产品默认关闭：Windows 对已安装并核验模型用户建议可选启用（A/B 首选/前五净 +1/+1、误改 0），Linux 净增 0 且 RSS +221MB 不建议启用；模型不入包。见[交付报告](reports/024-rime-grammar-and-long-sentences.md)。 |
| [PLAN-025 本地神经候选重排与上下文预测](plans/archived/025-local-neural-candidate-ranking.md)（已交付归档） | P0 | 已交付默认关闭的本地神经重排基础设施（锁定 25m，池宽 20/扫描 200，身份/保护/学习绑定视图）。冻结主集首选/前五净增为 0，Windows 与 Linux 均不建议启用、保持默认关闭；模型/ORT 不入包。停顿预测离线结论不集成默认链路。见[交付报告](reports/025-local-neural-candidate-ranking.md)。 |
| [PLAN-026 Windows F4 助手与 AutoAI 文本处理](plans/archived/026-windows-autoai-assistant.md)（已交付归档） | P0 | 已交付 Windows 开发版 F4 助手：共享 owner 只读核实完整候选（协议保持 3 + 能力位），候选/选区/提问/语音预览四来源六动作非激活预览；默认本地单候选 `model_chain` + loopback 端点核验，远程须设置许可再显式切换；确认写入不学习、语音 Preview 回填可恢复；见[交付报告](reports/026-windows-autoai-assistant.md)。 |
| [PLAN-027 Windows 语音热词、流式预览与听写整理](plans/archived/027-windows-voice-hotwords-and-streaming.md)（已交付归档） | P1 | 已交付语音热词/增强离线可选适配、流式预览与 F4 定稿整理（Windows 开发版）。冻结门槛下热词相对无热词召回净增 0pp（均 88.89%，未达 ≥20pp 门），标准 SenseVoice 保持默认；流式首预览模拟位置 p95 1450ms 超 1200ms 门，流式预览能力交付但默认关闭、只作参考预览，定稿走离线整句。热词白名单消毒与热词/中间稿不外发、停录先释放设备再定稿、取消释放实测约 27.5ms、旧包与损坏模型回退；F4 整理仅发定稿快照、差异展示与 `F2` 恢复原稿、回填后用户确认一次且可失败离线回退。原生 14 选中例与物理键 WinForms/记事本双宿主全过且单例 ≤10s；真人麦克风主观听写按边界单列未验，模型不入基础包。见[交付报告](reports/027-windows-voice-hotwords-and-streaming.md)。 |
| [PLAN-028 Windows AutoLookup 快查与有来源的 AI 查询](plans/028-windows-autolookup-and-ai-query.md)（进行中部分交付：T-01 已完成） | P1 | T-01 契约/快捷键与责任分工核对及可控响应/边界样例（原生 `lookup_selection`/`lookup_contract`/`lookup_stale` 与 Python 契约样例全过，单例 ≤10s）已实测完成，Plan 保持 `executing`。T-02–T-04 仍阻塞于未交付的上游 AutoLookup 001 与 AutoOS 087 及未冻结的正式 Schema/快捷键/发现授权通道，禁止以测试替身声明真实交付。 |

以上 PLAN-024 与 PLAN-026 已交付归档（2026-12-23），PLAN-025 与 PLAN-027 已交付归档（2026-12-24），PLAN-028 未完成交付（T-01 消费端契约核对与可控/边界测试已于 2026-12-24 实测完成、Plan 保持 `executing`；T-02–T-04 依赖尚未交付的 AutoLookup 001 与 AutoOS 087 及尚未冻结的正式 Schema、快捷键与发现授权/传输契约）。长句基线与候选池观测已由 PLAN-024 冻结（供 PLAN-025 复用）；F4 文本动作、只读完整候选取值与语音定稿回填接口已由 PLAN-026 就绪，PLAN-027 已定稿整理落地于语音 Preview 回填接口（供 PLAN-028 显式动作继续复用）。涉及同一候选窗、协议或设置文件的改动按 main 顺序交付。

## 已交付计划与验收记录

| 顺序 | 计划与状态 | 交付门槛 |
|---|---|---|
| Windows 语音热词、流式预览与听写整理 | [PLAN-027](plans/archived/027-windows-voice-hotwords-and-streaming.md) 已交付归档（Windows 开发版） | 同源三配置对照与冻结门槛判定：增强热词净增 0pp 保持 SenseVoice 标准默认；Paraformer 流式预览可选默认关、只进 `partial_preview` 由 seqlock+会话序号门禁过滤，离线整句定稿才入 `text()`；停录先关 `waveIn` 再解码、预热取消释放 27.5ms、无音频落盘或外发、热词读取即擦除；F4 定稿整理 `7`/按钮显式触发、输入快照防篡改、整理+差异展示、回填与 `F2` 恢复、失败/无助手可离线确认一次。原生选 14 执 14（689 checks 0 失败）与物理键 WinForms（25 checks）/记事本（28 checks）全过且单例 ≤10s。真人麦克风主观听写未录制单列。见[交付报告](reports/027-windows-voice-hotwords-and-streaming.md)。 |
| Windows F4 助手与 AutoAI 文本处理 | [PLAN-026](plans/archived/026-windows-autoai-assistant.md) 已交付归档（Windows 开发版） | 共享 owner 只读完整候选判定（协议 3 不变 + 能力位，旧端零字节降级）；候选/选区/提问/语音预览四来源六动作预览，确认一次写入且改写与问答不学习；本地限定 + 显式单候选 `model_chain` 与远程许可双闸，本地故障远端零回退；原生 `ai_actions`/`ai_routing`/`ai_commit` 与物理键 WinForms/记事本双宿主全过，单用例 ≤10s。可选语法模型本身仍按 PLAN-024 默认关闭不入包，与本助手独立。见[交付报告](reports/026-windows-autoai-assistant.md)。 |
| Rime 万象语法模型与长句组词 | [PLAN-024](plans/archived/024-rime-grammar-and-long-sentences.md) 已交付归档（默认关闭） | 冻结 39+21 长句/边界语料与候选池观测接口；锁定 `wanxiang-lts-zh-hant` 模型清单（CC BY 4.0 覆盖待确认不入包），部署五态校验/持久启停/回退与升级学习保持全过；Windows 可选启用建议（默认关闭 A1=A0 零差异），Linux 净增 0 保持关闭。见[交付报告](reports/024-rime-grammar-and-long-sentences.md)。 |
| Linux Fcitx 5 插件与 Aunix 实机验收 | [PLAN-022](plans/archived/022-linux-fcitx5-addon-and-aunix-trial.md) 已归档 | 实现 Fcitx 5 插件 libautoinput.so、XKB 路由、纯矢量「中」/「A」状态图标与 nixosModules.autoinput；通过 5/5 CTest、Aunix check-config 与 VMware COSMIC Wayland 三宿主、跨窗口学习、密码直通及锁屏解锁验收。 |
| Linux 共享引擎与 Nix Flake | [PLAN-021](plans/archived/021-linux-shared-engine-and-nix-flake.md) 已归档 | 抽取零 Win32 核心库 core/；Linux UDS 单实例引擎 autoime-engine 与 autoime-deploy 通过 librime 1.16.1 全部语料、双进程学习探针、nix flake check 3/3 及 Windows 零回归。 |
| Windows 离线符号面板（F4） | [PLAN-019](plans/archived/019-windows-offline-stroke-and-symbol-lookup.md) 已归档 | v0.3.18 r3 安装版。F4 / Ctrl+Shift+F4 / 工具栏 Ω / 语言栏右键打开 5 分类 6 列网格符号面板，支持当前行 1–6 选词、PgUp/PgDn/,/. 切行与离线 symbols.yaml 融合搜索，不写学习库，已实机验收。 |
| Windows 英文候选 | [PLAN-014](plans/archived/014-windows-english-candidates-and-phrase-initials.md) 已归档 | v0.3.16 安装版。单词前缀和个人短语简写通过双宿主验收，英文直输、命令、路径和中文简拼通过回归。 |
| Windows 表情面板与独立候选工具栏 | [PLAN-016](plans/archived/016-windows-emoji-panel-and-candidate-toolbar.md) 已归档 | v0.3.17 安装版。离线 Emoji 与颜文字、收藏、快捷键和独立图标工具栏已通过双宿主。 |
| Windows 经典候选窗与表情原位展开 | [PLAN-017](plans/archived/017-windows-classic-candidate-emoji-morph.md) 已归档 | 经典蓝框、顶部工具栏、同窗表情展开，支持 F1 分词和 F2 切换。v0.3.18 安装与注册已核对，F2、焦点和实际提交的安装版端到端仍待补验。 |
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
| 基础设置 | [PLAN-004](plans/archived/004-windows-input-preferences.md) 已归档 | 简繁、字宽与标点可独立调整并持久化，跨进程生效；程序员模式与 `5.4` 通过回归。安装版 0.3.8 已走查（设置窗读回、双宿主边界、只读失败、旧档案保留）。 |
| 备份与恢复 | [PLAN-005](plans/archived/005-personal-data-backup-and-restore.md) 已归档 | 单文件 `.aipb` 已接入管理器与设置页：配置、同码短语、个人英文术语、自然拼音个人词与学习可整档恢复，旧档快照、确认绑定和失败回滚已通过 131 项隔离检查。安装版 0.3.9 的 `run-t07` 为 27/27，设置窗口备份、预览和恢复通过。 |
| 档案恢复与词库写入 | [PLAN-012](plans/archived/012-profile-restore-write-coordination.md) 已归档 | 短语与术语按档案串行、恢复复核旧确认、回滚后从新会话验收候选。 |
| Windows ACE AV 真库探针 | [PLAN-001](plans/archived/001-windows-ace-av-librime-probe.md) 已归档 | Windows x64 的 Auto 回放经 ACE AV 和 C provider 验证真实 librime 候选、提交、双会话隔离和重开学习。 |

共享所有者权限及忘记学习后的 `sd` 排序断言在[债务台账](plans/DEBTS.md)跟踪。历史 TSF 固定版本问题的 0.3.18 复验证据见 [PLAN-017 安装记录](plans/archived/017-windows-classic-candidate-emoji-morph.md#windows-0318-安装)。


## 已延后的计划

- [PLAN-013 Windows 候选窗键盘与无障碍](plans/013-windows-candidate-accessibility.md) 已延后。当前有探针记录，讲述人、大字号、系统高对比及双宿主验收待完成。

## 快速收词

### AUTOIME-QUICK-ADD-PHRASE

已交付（PLAN-003 归档）：语言栏下拉菜单与每用户通知区域图标提供「添加到个人词库…」，用户粘贴完整词条并保存，只有读音有歧义时才需要确认。验收用「奥司他韦」只保存一次，分别以全拼、简拼和全简混输召回，重开输入法后复验。合同见[个人中文词库规范](specs/autoime/personal-chinese-lexicon.md)，设置入口见[输入设置规范](specs/autoime/input-preferences.md)。

## 已立项待实施

- [PLAN-020 Windows 离线笔画查字面板](plans/020-windows-offline-stroke-panel.md) 已建档。采用类似 F2 表情选择器的专用界面，待符号检索交付后单独实施及验收。

## 待立项功能

- 个人词库管理器扩展。提供文本文件批量收词，先预览词条，再确认有歧义的读音。个人中文词库与英文术语的图形维护沿各自的数据接口接入。

手写、云同步及扩充五笔等输入方案按实际需求另议。

## 跨平台后续

Windows 继续使用已交付的 C++ 共享所有者。PLAN-001 已验证真实 FFI，[AutoOS PLAN-080 桌面直连](../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md) 仍是草案。直连验收后再推进 Auto 实现的所有者迁移。Linux 首发确定为 Aunix（NixOS 26.05 + COSMIC Wayland），采用 Fcitx 5 插件 + 跨平台 C++17 共享引擎 + Fcitx 5 原生 Wayland 候选窗，[PLAN-021](plans/archived/021-linux-shared-engine-and-nix-flake.md)（L1）与 [PLAN-022](plans/archived/022-linux-fcitx5-addon-and-aunix-trial.md)（L2）均已交付归档；见 [Linux 版详细设计](design/08-auto-input-linux.md)。macOS 的 InputMethodKit、签名和安装独立验收。各平台复用拼音、编辑及词库恢复语料，由对应宿主验证候选、焦点和快捷键。AutoOS 发行装配在 AutoOS 仓立项。 [共用核心与平台接入设计](design/auto-input-native-integration.md) · [早期跨平台设计](design/cross-platform-input.md)

## 历史验收

早期验收记录链接到 AutoOS，后续归档的验收记录也可在本仓查阅。

- [PLAN-069](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/069-autoime-windows-x64-tsf-preview.md)
- [PLAN-070](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/070-autoime-windows-daily-use.md)
- [PLAN-071](https://github.com/auto-stack/auto-os/blob/main/docs/plans/archived/071-autoime-windows-offline-installer.md)
- [PLAN-072](plans/archived/072-autoime-ace-phrase-manager.md)
- [PLAN-073](plans/archived/073-autoime-pinyin-quality.md)
- [PLAN-078](plans/archived/078-autoime-windows-daily-use-closeout.md)
