# AutoInput 智能输入与快查设计

2026-12-24 · [PLAN-024](../reports/024-rime-grammar-and-long-sentences.md) 已交付可选语法模型与长句评测，PLAN-026 已交付 [F4 助手](../reports/026-windows-autoai-assistant.md)（Windows 开发版）。神经重排已由 PLAN-025 评测交付基础设施（默认关闭，两端均不建议启用），语音增强与定稿整理由 PLAN-027 评测交付可选能力并保持标准 SenseVoice 默认与流式预览默认关闭（见[语音交付报告](../reports/027-windows-voice-hotwords-and-streaming.md)）；AutoLookup 快查仍未完成交付，进度见[产品路线](../ROADMAP.md#智能输入与快查)。现有行为见[日用规范](../specs/autoime/windows-daily-use.md)、[离线语音规范](../specs/autoime/voice-panel.md)和[长句规范](../specs/autoime/sentence-models.md)。

## 1. 产品分工

普通拼音、长句候选和默认听写在本机完成。用户明确要求改写或提问时调用 AutoAI。词典、知识库和网页的检索交给 AutoLookup。三者可以独立缺席，未装模型、未启动 AutoOS、断网或未配置 AutoAI 时，基础输入照常工作。

| 用户想做什么 | 谁处理 | 用户能看到什么 |
|---|---|---|
| 连续输入自然长句 | Rime 词库和可选 Octagram 语法模型 | 多种分词和整句组合，仍可按 F2 局部选字 |
| 在中文讨论中输入常用工程名（规划中） | [程序员词汇设计](10-programming-vocabulary.md)中的本地个人词典 | 输入 `auto` 可主动选择学过的 `auto-lang` 或 `auto-os`，无需识别当前工程 |
| 根据上下文选择同音字词 | 本地小型神经模型 | 已有完整候选的优先级调整，必要时额外显示一条预测 |
| 说话转文字 | 独立的本地语音进程 | F1 听写、停止、预览，可选择保留原文或整理 |
| 纠错、精简、润色、翻译、续写、提问 | F4 面板通过 AutoAI 选择本地或已允许的远程模型 | 显示输入范围、处理位置和备选结果，用户决定是否采用 |
| 查词、查资料、询问最新事实 | AutoLookup 按用户选择的来源查找，按需由 AutoAI 解释 | 原始条目、出处和可回访的定位，区分检索结果与模型回答 |

例如输入 `gongshi`，在「计算面积要用」之后倾向「公式」，在「拟录用名单正在」之后倾向「公示」。「成立一家」后输入 `gongsi` 得到「公司」可作异码对照。候选池中没有「公式」时，重排无法补回它，应先观察组句召回，再单独评估生成式预测。「我觉的我们因该从新考虑」涉及改字，交给用户主动选择的纠错动作，保留原文供对照。

## 2. 当前实现与可复用边界

- [Windows 共享引擎](07-auto-input-shared-engine.md)集中持有 librime 会话和学习库。[Linux 设计](08-auto-input-linux.md)记录 Nix 版 librime 1.16.1 带 Octagram。PLAN-024 已实测：Windows [打包清单](../../windows/installer/bundle-manifest.json)锁定的 librime 1.13.1 `rime.dll` 与 Nix 1.16.1 的 `librime.so` 都内嵌 `octagram` 模块且默认模块表已包含它（Windows `default,lua,octagram,predict`，Linux `default,lua,octagram`），默认即注册 `grammar` 组件并在未设 `grammar/language` 时让 `Poet` 走 BeamSearch（`db_` 空）。Octagram 在 `Poet` 内部用 `entry->text` 汉字查询，位于 `simplifier` 之前：朙月系词库内部是繁体文本，因此匹配本仓内部候选字形的模型是 `wanxiang-lts-zh-hant`（简体 `zh-hans` 模型适合内部简体的万象词库）。真实模型加载、分数改变及部署回退的验收结果见[可选语法模型规范](../specs/autoime/sentence-models.md)。
- [当前方案](../../shared/resources/autoime_pinyin.schema.yaml)使用 `autoime_words`、个人词、技术词表和分词过滤器，尚未配置专用 `.gram`。`max_code_length: 32` 与每页 5 项是配置现状。先观察实际键路和不同长度的行为，避免把码长设置误解为可输入汉字数。[引擎接口](../../windows/ime/rime_engine.h)已有页版本和 `CandidateCoversInput`，没有现成的跨页整句候选集合。
- [PLAN-023](../plans/archived/023-windows-offline-voice.md) 已交付 Windows 开发版。按次启动、16 kHz 单声道、最长 30 秒、停录后加载 SenseVoice INT8。中文样音约 2.31–2.68 秒，包含启动与解码，不能用作实时速度或准确率结论。真实麦克风、安装版记事本和 WinForms 尚待实测。
- [AutoAI 服务](../../../auto-ai/crates/auto-ai-daemon/src/server.rs)（`f1cac46`）支持 `POST /v1/chat/completions`、模型列表、并发和用量管理。请求遵循其 `CompletionRequest`。已有 [Ollama](../../../auto-ai/crates/auto-ai-daemon/src/provider/ollama.rs) 和远程提供方。当前路由表未提供独立音频转写与网页检索接口。PLAN-026 实测补充：非空 `model_chain` 走 `is_explicit_chain` 分支，完全绕过 TierRouter 与 `preferred_provider` 且只在链内回退，因此单候选 `model_chain` 可硬性锁定单一提供方；`/v1/models` 只返回 `provider/model/metadata` 而不返回 `base_url`，所以「本地限定」必须额外核对 aaid `.at` 配置中该 provider 的 loopback `base_url` 与 `kind`；`model_meta` 在未声明 `context_window` 的模型上可缺省，不能作为路由判据。
- [AutoLookup 路线](../../../auto-lookup/docs/roadmap.md)（`dbae980`）和 [AutoOS PLAN-087](../../../auto-os/docs/plans/087-system-quick-lookup-featurepack.md)（`8822483`）描述了应用选区、共用快查面板与授权链路。两仓计划仍为草案。独立安装的 AutoInput 不能假定服务存在。

## 3. 长句与候选

**先生成，再评分。** 第一轮在隔离副本中给原方案加可选语法模型。保持词库、个人短语、简繁、简拼、分段编辑和旧学习记录。随后让共享引擎以只读方式提供较宽的候选池，记录原生索引、覆盖范围、来源、原排序和版本。过滤局部候选和已经确定的前缀，保护显式短码、可信词典命中、英文标识符和个人指定词。仅在有多个完整候选时试验重排。

PLAN-024 已交付可复用的候选池观测办法：`rime_probe --quality-cases shared/tests/long-sentences.json --quality-phase sentence`（在构建戳匹配的隔离档副本上用本地 `RimeEngine` 只读运行，不写学习库）逐例输出 `first`、`top5`、`text_rank`（目标文字名次）、`rank`（覆盖完整输入的目标名次，`CandidateCoversInput` 本地页判定）、`pool_count`、`snapshot_version`（首屏快照版本）和 `pool`（最多前 20 个覆盖完整输入的候选，每项含 `rank`、`text`、`comment`），以及 `scan_pages` 页扫描上限、`status`（`found`/`absent`/`not_scanned`/`skipped`）与 `ms`/`working_set_mb`/`peak_working_set_mb`。重排消费方须把 `text_rank` 与 `rank` 分开使用（英文别名/表候选覆盖判定与词表不同），并注意 `pool` 默认只列前 20 条、`scan_pages` 限制扫描范围；远程客户端适配器的 `CandidateCoversInput` 不开放，因此池观测入口走本地只读适配器。完整回放编排见 `windows/ime/tests/run-plan024.ps1`（边界/回放入口）与 `windows/ime/tests/run-plan024-ab.ps1`（A0/A1/B 对照、回退、升级与指标门）。

**显示与提交必须一致。** 逐键计算仅允许在已量过的时间预算内用本地结果。较慢推理放到后台，沿用原始即时结果。用户已看到或正在操作的页不原地调换数字键，晚到的建议使用独立位置。点击、数字键、空格、翻页、分词和忘记都映射回同一个原生候选。新增预测需核对拼音约束并去重，单列展示，禁止冒用其他候选的学习身份。

**重排评测先固定候选范围。** 现有 [`PrintSentencePool`](../../windows/probe/quality_cases.cpp#L507) 在找到覆盖完整输入的目标后扫完该页即停，翻页后清空测试组合。PLAN-025 已保留它复核历史指标，另按固定宽度和页数取候选，取完再与标准答案对照。分别统计池内可重排、池内仅一个完整候选、扫描到底仍缺词及触及上限未查明的情况。

**上下文只属于当前编辑会话。** 优先用本会话已确认的有限文本，在本机内存中保留。切换文档、焦点、输入法或进入敏感字段时清空。新上下文与已有跨应用个人词频分开。密码、PIN、禁用和无法验证的上下文拒绝采集与外发。

## 4. F4 助手与文本事务

Windows 候选工具栏采用 F1 语音、F2 分词、F3 表情、F4 AI（工具栏 `AI` 按钮）、F5 符号。PLAN-026 在 Windows 开发版实现 F4 助手：候选态裸 `F4` 或 `Ctrl+Shift+F4` 打开非激活助手，空闲或仅有选区用 `Ctrl+Shift+F4`（preserved key 同步接入）。空闲裸 `F4` 在无候选、无面板时保持宿主行为，保留旧表情快捷键优先级。快查（PLAN-028）复用 `RimeEngine::ReadCompleteCandidate` 只读候选取值与 `AiJobCenter` 动作接口，不另占 F4。语音整理（PLAN-027）复用语音预览回填接口：助手结果先回到语音 Preview，用户在语音预览确认上屏，语音预览内 `F2` 恢复原转写。面板内位置切换快捷键为 `Ctrl+L`（远程须先在设置中许可）。行为规范见[AI 助手规范](../specs/autoime/ai-assistant.md)。

| 触发时的状态 | 默认输入 | 接受结果的效果 |
|---|---|---|
| F1 已有最终转写 | 当前转写文字 | 先回到语音预览，用户再确认上屏，原稿可恢复 |
| 拼音候选可见 | 当前高亮且覆盖完整输入的候选 | 显示原句和修改稿，选择修改稿时一次写入，局部分词先完成选字 |
| 普通编辑器已有选区 | 明确显示的选区内容 | 原选区依然有效时才可确认替换 |
| 无输入或用户选择提问 | 用户在面板内独立编辑的问题 | 默认仅显示，提供复制或明确插入，Esc 放弃 |

PLAN-026 已由共享引擎所有者按会话、快照版本和当前高亮项只读核实完整覆盖（`kReadAiCandidate` + `kCapabilityAiCandidateRead`，协议号仍为 3），F4 改写与后续快查共用。现有 [`kSelectCompleteCandidate`](../../windows/engine/engine_server.cpp#L829) 会实际选词，不能用于预览。无法核实时保留原组合，停用本次候选取值。此能力可独立于神经重排交付。

打开面板不自动发请求。用户选择动作后，后台按任务调用 AutoAI，支持取消、超时和明确的重试。回答、纠错、翻译分别约束输出，保留数字、代码、地址、变量和专有名词，突出显示差异。结果按纯文本展示，禁止执行返回内容。快查与普通提问分开，实时事实必须经有来源的检索。

每次请求绑定会话、焦点代次、原选区或组合、候选版本、输入修订和请求 ID。只接受当前请求，在写入编辑会话中重新验证目标。用户切焦、改选区、继续输入、关闭面板或取消后，旧回包失效。确认只执行一次。选择原词走原有学习，AI 改写、回答和检索结果不自动写进学习库。不能用先选词再覆盖正文的方式提交改写。

## 5. 语音升级

[现有语音进程](../../windows/voice/main.cpp)继续负责采集与识别。先拆分设备启动、模型加载、首字、停录至定稿、内存峰值等指标，再决定预热时机和空闲释放策略。允许短时复用模型，录音设备只在明确录音期间持有。流式文字只作预览，最终稿、整理稿和编辑器正文互相独立。

优先比较 SenseVoice 与支持热词的 FunASR Nano。用本地白名单词如 AutoLang、AutoInput、LLVM 和 Cargo 测试中英混说，区分术语召回和错误替换。Paraformer 用于验证流式字幕，Qwen3-ASR 0.6B / 1.7B 作为进一步对照。按需安装并校验模型，保留轻量基线。用户选择整理时仅向 AutoAI 交付预览中确认的转写文字，音频和个人词表留在本机。其他应用出现复用需求后再评估公共语音服务。

## 6. 数据边界与快查

- AutoInput 负责编辑目标、入口和提交。后台进程负责模型工作与服务请求。按键回调不等待网络、模型加载、整句推理或服务冷启。普通按键不触发云端补全。
- AutoAI 负责模型路由、凭据和用量。默认本地处理，远程动作需明确启用并提示实际发送范围。`preferred_provider` 只调整优先级。纯本地模式需限定 `model_chain`、核对实际推理端点及其本地处理能力，关闭跨边界回退。无法保证时提示不可用。禁止把整页正文、历史键流、全库或录音附到请求中。诊断只记状态、耗时与计数。
- AutoLookup 负责词典、知识库、网页来源及可复用面板。AutoOS 负责系统发现、授权与联合验证。AutoInput 只交付显式查询文字，快查入口默认只读，不隐式插入或学习。授权或来源缺失时保留原编辑状态，不把未命中的本地查询转发给云端。知识库、网页和引用式 AI 解释按实际能力逐项启用，标明来源、版本或链接。模型自身回答不标成检索证据。
- 模型与运行库按版本、摘要、许可、体积和回退方式独立登记。基础包无需下载它们。升级保持 TSF 注册 GUID、安装器 AppId、Rime 方案、档案根、词频和备份兼容。模型、缓存、用户语料和原始录音不入库。

## 7. 验证与上线依据

冻结同组授权或合成样本、自然拼音方案、资源哈希、引擎版本、硬件和隔离空档／学习档。PLAN-025 在同一构建运行 A（沿用 A1 默认关闭配置）、B（仅语法模型）、C（仅神经重排）、D（两者叠加）。分别比较 C 对 A、D 对 B，另看 D 对 C 的语法增益与内存成本。比较相同输入和上下文，单独记录候选池召回、首选和前五命中、原本正确被改错的比例、纠正次数、按键往返 p50/p95 和内存。误改率以原本首选正确的样本为分母。保留错例与分组计数，明确区分「没有生成」「生成了但排错」「同音且上下文不足」。

沿用[拼音质量](../specs/autoime/pinyin-quality.md)和[分词学习](../specs/autoime/segment-selection-learning.md)的强制断言，不因平均分提高放松。项目术语、单字学习、简拼、局部选字、程序员模式与旧档是保护项。先冻结评测门槛再看结果。若收益不足、误改或延迟超预算，保持原默认并记录取舍。不得以其他项目的公开成绩替代本仓回放。

PLAN-024 执行补充两条方法纪律并已在仓内固化：其一，因为 Octagram 在简繁 filter 之前读取候选内部汉字，选模型变体（`zh-hans`/`zh-hant`）必须匹配词库内部字形；其二，模型变体或参数选型必须在独立选型集上按预先声明的规则完成（本仓用 `shared/tests/grammar-selection.json`），冻结验收集 `shared/tests/long-sentences.json` 只对选定配置做一次正式验收，不在验收集上反复试参挑最优。

**PLAN-024 已验证范围（2026-12-23）**：可选语法包采用 `grammar-model.json` 大小 + magic + SHA-256 锁定与 `deployment.cpp` 持久启停/回退，模型不入 git 与安装包。Windows 1.13.1 关闭态（A1）与原版 A0 池零差异；B（`zh-hant`）在主评测 17 例首选/前五 12→13（净 +1/+1），误改 0/12，保护零新增失败，`ls-disable-option` 确认次数 8→1（全 39 例确认总和 64→57）；B 在无外部编译突发批次 3/3 轮 §7 P95 ≤5.292ms（并发编译批次曾出现单轮 10.493ms 尖峰，如实保留）。故 Windows 对已安装并核验模型的用户建议可选启用；Linux 1.16.1 同模型在 Nix 词库基线上首选/前五净增为 0 且 `VmRSS` +221MB，保持默认关闭且不建议启用。产品出厂默认两端均不设 `language`。具体门槛与原始身份见[可选语法模型规范](../specs/autoime/sentence-models.md)。

**PLAN-026 已验证范围（2026-12-23，已交付）**：F4 助手在 Windows 开发版实现候选裸 `F4`、选区/空闲 `Ctrl+Shift+F4` 与工具栏 `AI` 按钮，六动作预览、Enter 单次写入（候选 `FinalizeComposition` + `ClearComposition`，不选词不学习）、Esc 还原、只读问答剪贴板复制与 `Ctrl+Enter` 显式插入、语音 Preview 回填与 `F2` 恢复均通过原生 `ai_actions`（253 checks）、`ai_routing`（56 checks）、`ai_commit`（63 checks，单进程墙钟 4.11/4.25/4.20s）以及无焦点接缝的真实物理键 WinForms（23 checks，`NATIVE_CASE` 6697.138ms / `NATIVE_TOTAL` 7823.632ms）与记事本（26 checks，`NATIVE_CASE` 6666.598ms / `NATIVE_TOTAL` 7248.034ms）验收。本地路由经显式单候选 `model_chain` 加 `/v1/models` 与 `.at` loopback `base_url` 核验，本地 503 时远端请求为 0。本机无 `.gram` 模型，`ls-disable-option` 语法核验启用态按 V-01 单列未验（默认关闭态真实共享所有者核验通过）。详见[AI 助手规范](../specs/autoime/ai-assistant.md)、[PLAN-026 交付报告](../reports/026-windows-autoai-assistant.md)与[最终复审](../reviews/026-windows-autoai-assistant.md)。


**PLAN-025 已验证范围（2026-12-24，已交付）**：在 `ccb02a2` 交付默认关闭的神经重排基础设施（`pool_width=20`、`max_scan=200` 跨页只读池，锚定/保护分类与按身份选择，模型锁定 `25m`，`margin=0.0`），Windows 与 Linux 均通过身份选词、学习/忘记/磁盘补偿、预测零学习、五模式回退与延迟/内存预算核验（Windows 正式批 P95 全 ≤8.937ms，池均值 WS 增量约 +80MB；Linux UDS P95 ≤0.668ms、`VmRSS` +77.65MB）。但冻结 `long-sentences` 主集首选/前五相对 A/B 净增均为 0，无上文 `gongshi` 还存在「公式→公室」误改首选风险，故**两端均保持出厂默认关闭且不建议启用**。停顿生成预测（CT2 INT8）离线同码去重后增量 0 且有同音错词样例，未集成默认链路、未链接 CT2。详见[交付报告](../reports/025-local-neural-candidate-ranking.md)、[SD-01 规范增量](../specs/autoime/sentence-models.md)、[SD-02 规范增量](../specs/autoime/segment-selection-learning.md)与[最终复审](../reviews/025-local-neural-candidate-ranking.md)。

**PLAN-027 已验证范围（2026-12-24，已交付）**：在 Windows 开发版交付可选语音热词/增强离线适配、Paraformer 流式中间预览与基于 PLAN-026 回填接口的语音定稿整理。同源 20 样音对照按事先冻结门槛判定：FunASR Nano 启用热词相对关闭热词术语召回净增 **0pp**（88.89% 对 88.89%，标准 SenseVoice 为 77.78%），未达 ≥20pp 门，故 **标准 SenseVoice 保持出厂默认**（`voice_enhanced_offline=0`、`voice_hotwords_enabled=0`）；热词作为本地白名单（≤8 词、单词 ≤64 UTF-8 字节、CSV ≤511B、拒引号控制符）可选开启且读取即擦除。Paraformer 流式首预览模拟音频位置 p50=700ms、p95=1450ms（超 1200ms 门），峰值 WS 约 382MB，预览只进 `partial_preview` 不进 `text()`，**`voice_stream_preview` 默认 0**；停录先关闭 `waveIn` 再离线整句定稿，预热取消到设备释放实测 **27.5ms**，每次听写进程退出即释放全部模型内存、无音频落盘或外发。语音 Preview `F4` 零请求打开（含拼音组合存在时优先语音来源），`7`/「整理(7)」仅发送不可改写的定稿快照，展示整理稿与差异，`F2` 恢复原稿，回填后用户确认一次才上屏；无助手/503/超时/Esc 可回原语音预览继续离线确认上屏。原生选 14 执 14（689 checks 0 失败）及物理键 WinForms/记事本双宿主（25/28 checks）全过且单例 ≤10s。真人麦克风主观听写因本机仅 ToDesk 虚拟声卡且边界不擅自采集用户环境音，按 V-02/§10 单列未验；可选模型与 tokenizer 不入基础包。详见[交付报告](../reports/027-windows-voice-hotwords-and-streaming.md)、[SD-01 语音规范](../specs/autoime/voice-panel.md)、[SD-02 助手规范](../specs/autoime/ai-assistant.md)与[最终复审](../reviews/027-windows-voice-hotwords-and-streaming.md)。

## 8. 开源参考与选择理由

下列为 2026-12-13 调研记录。体积与能力来自项目资料，执行时重新固定模型和许可。

| 项目 | 可借鉴的做法 | 对 AutoInput 的选择 |
|---|---|---|
| [万象拼音](https://github.com/amzxyz/rime-wanxiang/blob/wanxiang/docs/doc/intro.md) · [语法数据](https://github.com/amzxyz/rime-wanxiang-data) | 多级 n-gram 改善连续输入和分词 | 优先试用语法资源，验证无调、简拼和混输，保留现有方案 |
| [水杉 chinese-ime-lm](https://github.com/metasequoiaime/chinese-ime-lm) · [模型说明](https://msime.app/model/) | 4M / 25M 整句模型约 4.5 / 25.5 MB，另有 8M / 25M 逐键 ORT 模型约 8.2 / 30.8 MB | 优先比较后两种，核验词表、运行库和前文缓存。保护可信命中 |
| [librime-ai-predict](https://github.com/openbankai/librime-ai-predict) | CTranslate2 本地 INT8 结合上下文与拼音，停顿后异步给出预测，示例模型约 204 MiB | 借鉴去重、异步刷新和首选保护。Windows 适配另验 |
| [AI-Rime](https://github.com/BaiZhiXin/AI-Rime) | Lua 与外部服务配合，支持纠错、翻译、对话 | 使用本仓进程通信和候选刷新，避免临时明文和模拟按键 |
| [AIME](https://github.com/zoolapp/aime) | 对候选或选区主动执行翻译、润色，用户选择结果 | 统一到 F4 预览，明确本地或远程处理位置 |
| [CyIME](https://github.com/Cyletix/CyIME) | SenseVoice 整句、Paraformer 流式、可选模型包 | 分别验证首字速度和最终文本，保留离线轻量版 |
| [sherpa-onnx 离线接口](https://github.com/k2-fsa/sherpa-onnx/blob/master/sherpa-onnx/c-api/docs/offline-asr.dox) · [Qwen3-ASR](https://github.com/QwenLM/Qwen3-ASR) | FunASR Nano 热词、提示和其他流式／离线模型 | 核对当前锁定 SDK 与具体模型包，按实测决定是否升级 |
