---
plan_id: PLAN-025
status: archived
completion_kind: delivered
feature_name: 本地神经候选重排与上下文预测
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-24
plan_revision: 2
current_step: 4
total_steps: 4
depends_on: [PLAN-024]
supersedes_spec_components: [docs/specs/autoime/sentence-models.md, docs/specs/autoime/segment-selection-learning.md]
new_spec_components: []
touched_goals: []
---

# PLAN-025 本地神经候选重排与上下文预测

## 0. 变更摘要

比较本地小型 Transformer 对长句和同音词的帮助，并验证停顿后补充缺失候选的可行性。

## 1. 目标

根据当前会话上文区分「公式／公示」等同码候选，保留稳定的候选位置、个人词和分段输入。共享引擎先行，分别验证 Windows 与 Linux 的显示和提交。

## 2. 架构方案

所有者维护只读候选集合、覆盖范围与原生身份。可选本地推理工作线程或进程仅返回评分和建议。后台结果携带请求与版本信息，界面不得直接按显示索引调用原生选择。

## 3. 技术栈

C++17、Rime、ONNX Runtime／ORT，优先试水杉逐键 8M 和 25M。生成式预测另评估 CTranslate2 INT8。

## 4. 需求分析与背景调查

[路线与依赖](../../ROADMAP.md#智能输入与快查) · [智能输入设计 §3、§7、§8](../../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[PLAN-024 交付报告 §1、§3–5](../../reports/024-rime-grammar-and-long-sentences.md) 与[长句规范](../../specs/autoime/sentence-models.md)已满足基线依赖。Windows 冷档主集 17 例首选和前五均从 12 增至 13，唯一新增命中 `ls-disable-option`，39 例确认总数 64→57。`ls-meeting-plan` 两组均未命中，须先查目标是否在可重排范围。Linux 两项均为 13→13，VmRSS 增约 221 MB。两端出厂均关闭语法，Windows 已核验用户可选，Linux 不建议启用。

[探针](../../../windows/probe/quality_cases.cpp#L507)可在一次性本地会话观测完整候选。[引擎快照](../../../windows/ime/rime_engine.h)只有当前页，[`CandidateCoversInput`](../../../windows/ime/rime_engine.cpp#L1684) 仅本地可判定。沿用[分词合同](../../specs/autoime/segment-selection-learning.md)的前缀、提交与学习约束，与 [PLAN-026](026-windows-autoai-assistant.md) 共用所有者侧完整性判定，先交付的一方保留兼容接口。参考[水杉模型](https://github.com/metasequoiaime/chinese-ime-lm)和 [librime-ai-predict](https://github.com/openbankai/librime-ai-predict)。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. `sentence` 命中覆盖目标后扫完该页即停，`pool` 最多列 20 项，`pool_count` 仅计已扫范围。保留原探针复核历史。另在所有者侧按预先冻结的池宽、页限或末页取候选，采集与评分均不可见目标。只读枚举跨页，保持原页、高亮、版本和学习。记录原生位置、覆盖范围、来源、稳定选择标识和版本，映射点击、数字、空格、翻页和忘记。无法识别的来源排除。
2. 至少两个可移位的完整候选才重排。保护个人显式词、可信词典命中、单字、英文别名、标识符和分词局部态。只取本会话已确认的短上下文，切焦或撤销时作废。首帧未赶上的结果用独立建议位，当前数字键不变。
3. 原池缺词时再评估生成式预测，要求拼音一致、去重、单独标记并显式采用。评测和日志不记录真实键流。新旧协议不兼容时关闭增强，保持正常拼音。

### 规范增量

- SD-01 `docs/specs/autoime/sentence-models.md` 在已交付的语法基线上增加固定候选池、分平台对照、整句重排、上下文清理、独立预测与降级。对应 AC-01、AC-02、AC-03。
- SD-02 `docs/specs/autoime/segment-selection-learning.md` 原生选择扩展到重排视图，确认、补偿和忘记继续绑定同一原生词，新增预测无隐式学习。对应 AC-02。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

### 评测冻结（2026-12-23 进入 executing 时预登记，先于选型与 A/B/C/D 质量跑批）

固定硬件：Windows 主检 i5-13600KF（20 逻辑 CPU），推理只用 CPU（线程数 `intra_op_num_threads=1`，禁用 GPU 提供方），Linux 在 WSL2 Ubuntu-22.04 + Nix `librime 1.16.1` 同一 CPU 上运行。

- **模型清单**：`shared/resources/neural-model.json`（格式 `autoime-neural-model@1`）锁定水杉 `rerank-v2` 两档逐键模型：`8m`（`rerank-6x256.ort`，8220336 B，self_normalized=true）与 `25m`（`rerank-8x448.ort`，30834960 B，self_normalized=false），均附词表与 `model.json` 的字节数和 SHA-256；`margin_nats_per_char=0.0`（均值对数概率最大者胜，平分保持原相对次序，无额外门槛调参）。模型文件、ORT 运行库不入 git 和安装包，`redistribute_in_installer=false`。模型/清单摘要或尺寸不符即拒绝加载并记 `corrupt`/`missing`，绝不回退计作启用。
- **池参数**：`pool_width=20`（收集的完整覆盖候选上限），`max_scan=200`（原始菜单候选扫描上限，等价 40 页×5），只读 Lua 批查询每批 8 项。枚举停止原因 `exhausted`（菜单遍历到底）/ `pool_full`（覆盖池满 20）/ `scan_limit`（原始扫描达 200）。原 024 `sentence` 阶段（`pool` ≤20、`PrintSentencePool` 提前命中即停）保持不变，仅用于历史口径复核。
- **完整覆盖与身份**：`end_pos`（候选 `_end` 字节偏移）等于 `get_input` 原始串字节长度且输入非空、会话无分词局部态（`segment_local=false`、`segment_prefix_end==0`、无已锁 parts、无 literal 组合、非 `ascii_mode`）。每条候选记录 `abs_index`（0 起始全菜单绝对下标，同时作为原生选择索引）、`pool_index`、`text`（显示文本）、`genuine_text`、`reading`（规范音节空格分隔）、`genuine_type`、`outer_type`、`learned_count`、`end_pos` 与 `version`（首屏 `snapshot_version`）。来源无法识别（无解码 `reading`、`genuine_type` 不在 `sentence/phrase/user_phrase`、或 `table`/`user_table`/符号/标点等表来源）一律排除出可移位集。选择按 `version + abs_index + end_pos + text + genuine_text + reading` 复核后调用 `api_->select_candidate(abs_index)`（librime `Context::Select` 的全局菜单下标），禁止用界面显示下标调用页内选择。预测项不走原生 `select_candidate`。
- **保护与门控（预登记规则）**：
  - 整池保护（`protected_local`）：上述任一局部态/英文模式/空输入成立时跳过重排，返回原页。
  - 锚定项（不移动位置；2026-12-23 T-01 结构基线后、任何模型分数计算前修正并提交冻结）：`genuine_type` 以 `autoime_personal/` 开头（个人显式词库）、`autoime_terms/` 开头（项目可信术语源）、`learned_count >= 0`（存在原生个人学习贡献的词）、`table`/`user_table` 等表来源（含 `custom_phrase` 显式短码与 `autoime_en` 英文别名表）、无法识别来源（无规范 `reading` 或非 `sentence/phrase/user_phrase`）、单字（UTF-8 字数 <2）、含 ASCII 字母或数字的英文别名/标识符、音节数与字数不符项。理由（基于 A/B 纯结构诊断、尚未运行任何模型打分）：librime 1.13 主译码器普通同音词全部是 `phrase`（如「公式」与「公示」同为 `phrase`），若把所有 `phrase` 词首当可信词典保护会完全禁止同音词重排；真正可信/显式的保护对象是显式短码表、个人词库、项目术语、已有个人学习贡献及单字/英文标识符。普通 `phrase`/`sentence` 未学习且全音节匹配者允许在同码池内重排。
  - 可移位项（`movable`）：完整覆盖 + `genuine_type ∈ {sentence, phrase, user_phrase}` 且 `reading` 非空且 `reading` 音节数等于 `text` UTF-8 字数 + 字数 ≥2 + 无 ASCII 字母/数字 + 非上述任一锚定类别。
  - 首选信任门（`leader_trusted`）：原首选（菜单绝对下标 0 候选）非完整覆盖，或自身属于上述任一锚定/保护类别（即 `!leader.movable`）时，不重排（C 回到 A、D 回到 B 的原池顺序）。非信任首选且可移位候选数 ≥2 时才重排：仅把可移位项按分数降序排入原可移位位置，锚定项保持原池下标不动。后台请求因输入/翻页/切焦导致 `version` 改变一律作废丢弃；版本未变但 `job_ms`（入队至完成墙钟）超过首帧预算 `first_frame_budget_ms = 100` ms 时降级为独立建议位（`kSuggestionOnly`），不改当前显示键位。
- **目标缺失与分组**：目标只在收集与评分全部完成后比对。分组：`movable_in_pool`（在池内且可移位）、`protected_or_cannot_move`（在池内但目标自身锚定或整池不可重排）、`protected_single`（池内仅 0/1 个可移位候选）、`absent_exhausted`（未入池且枚举到 `exhausted` 末页；`text_rank` 按全部已扫原始候选文字名次单列，0 表示已扫范围文字也未出现）、`not_scanned_limit`（未入池但因 `pool_full`/`scan_limit` 提前停止，`not_scanned` 不算缺词）。另记 `pool_count`（收集到的完整覆盖数）、`raw_scanned`、`rerankable`（池实际发生重排且顺序改变）。
  - 实现口径精确注记（2026-12-23，与 SD-01 §4 一致）：代码中 `NeuralPool::rerankable()` 表示**重排资格**（`status==kOk && !leader_trusted && movable_count>=2`），实际顺序是否改变另由 `order_changed` 字段报告（上文 `rerankable` 括号解释对应资格而非 `order_changed`）。`target_group` 精确判定为：在池且 `movable_count<2` → `protected_single`；在池、`movable_count>=2` 且目标可移位 → `movable_in_pool`（是否实际触发还须 `rerankable==true`，本语料全部此类行 `rerankable` 均为 true）；在池、`movable_count>=2` 且目标不可移位 → `protected_or_cannot_move`；未入池按 `exhausted`/`pool_full`/`scan_limit` 分别归 `absent_exhausted`/`not_scanned_limit`。
- **T-02 选型集与预声明规则**：`shared/tests/grammar-selection.json`（25 主样本 + 5 保护）已实测主 25 样本在 Rime 1.13 菜单中的完整覆盖候选数 `pool_count` 全为 1（`rerankable=0`），纯菜单重排在其中无可重排对象，只作结构参照。因此预登记专用独立选型集 `shared/tests/neural-selection.json`（21 条带已提交 `context` 的同码 `context-homophone` 主样本，目标均已在 A 池完整覆盖池内且可移位，外加 1 单字 + 2 英文表别名共 3 条保护项；键流与目标字符串均与 `long-sentences.json` 零重叠，且刻意避开预留单列的 `gongshi` 上文组合）。在 A 池（不设 `language`）上对 `8m` 与 `25m` 比较（`margin=0.0`），并单列 `grammar-selection.json` 结构参照结果。选型规则字典序：保护样本保护失败数少者优先（保护样本 `view_first == native_first`）→ 主样本 `view_first == target`（视图首选命中）数高者优先 → 误改数（原生池首项文字正确、重排后视图首项变错者）少者优先 → 主样本视图前五 `view_rank<=5` 命中数高者优先 → 单池推理 `score_ms` p95 低者优先 → 模型文件小者优先。选定后把 `selected_model` 写回清单并单独提交锁定，随后只在冻结验收 `long-sentences.json` 上正式跑一次 A/B/C/D（不在验收集上调参）。
- **T-01 已查明的原池结构事实（选择/评分前记录）**：librime 1.13 对长句全句输入菜单只产生 1 个完整覆盖的 `sentence`（其余为前缀词短语），`long-sentences.json` 主 17 例 A 池与 B 池 `pool_count` 均为 1、`rerankable` 均为 0；其中 A 有 13 例目标文字 `text_rank=1` 已在首屏首选，4 例目标完整句不在 A 菜单中（`ls-container-build`/`ls-missing-rollback`/`ls-meeting-plan` 为遍历到底 `exhausted` 未出现，`ls-longer-chain` 为触及 200 原始扫描上限 `scan_limit` 未出现，按规则记 `not_scanned` 不计入已遍历到底缺词）。B 语法使 `ls-disable-option` 目标进入首选（`text_rank` 0→1），符合 024 结论。短同码 `gongshi` 有 20 个完整覆盖候选且可重排，因此同音词上下文收益主要在 `gongshi` 单列与 `neural-selection.json` 选型样本中体现，长句缺失词的补充另由停顿预测/生成式单列结论回答。
- **预算冻结（AC-03 判据，T-02 选型前依据硬件预测试冻结）**：
  - Windows §7 `rime_shared_probe` 预热 key→snapshot IPC 3 轮 ×200，每轮 p95 ≤10 ms（开启神经增强所有者与 C 配置均须满足，争用批次保留不删）。
  - Linux 所有者 UDS key→snapshot 往返（预热 n=200）3 轮每轮 p95 ≤15 ms；两端本地神经打分器单池（≤20 可移位项、含必要上文编码）推理超时硬预算 `timeout_ms=50`，后台建议端到端延迟（请求入队到可用结果）p95 ≤100 ms。
  - 内存增量预算（同口径对比 C−A 与 D−B）：Windows 共享所有者峰值工作集增量 ≤96 MB（8M 模型启用时）；Linux 进程 `VmRSS` 均值增量 ≤128 MB（8M 模型）。若选型锁定 25m，则对应放宽上限分别为 Windows ≤160 MB、Linux ≤192 MB（仍在本冻结表内按 `selected_model` 唯一对应取值）。预算先冻结后测量，超预算即不建议启用。
- **停顿预测边界**：默认关闭，仅在可选显式开启且协议有 `kCapabilityNeuralRank` 时运行；新协议能力位缺失一律不发送新 op、关闭增强并保持正常拼音。触发条件要求当前输入为纯 `[a-z']` 拼音、非敏感/局部态、停顿阈值 ≥300 ms、会话有已确认上文或输入 ≥12 字符；输出须 ≥2 个非标点汉字、去标点、与该输入规范拼音完全匹配（Lua `dictiter_lookup`/`useriter_lookup` 在码上命中该词；实施精确口径注记：改用更强且直接的 Lua `pinyin_match` 对真实只读 `composition:back()` 调 `script_translator` 核对 `cand._end` 与规范音节字母串完全相等且不含 `dictiter` 歧义，见 §9）、不在原生候选池内（去重后无新增则不出预测；去重集合精确为收集池 `pool_width=20` 内的 `text`/`genuine_text`，不扩展到 200 项原始扫描窗）。预测单独标记置于独立建议位（不占当前数字键、不替换首屏、不改原页），只能由用户显式采用；采用走 `FinalizeComposition` + `ClearComposition`（不 `SelectCandidate`、不 `ConfirmCommit` 学习），正文未落盘成功则不写入也不学习；切焦、撤销、继续输入或版本失效即作废。评测与日志不记录真实键流或上下文原文（冻结合成语料探针行只输出案例 `id` 与名次/计数指标）。生成式预测质量与延迟离线单列报告。

## 6. 测试设计

扩展 `windows/ime/tests/key_router_test.cpp`，拟新增 `autoime_fixture.exe neural_rank_identity neural_rank_stale`，复跑 `autoime_fixture.exe tsf_segment_commit candidate_click_version stale_focus`。复用 [024 对照脚本](../../../windows/ime/tests/run-plan024-ab.ps1)的隔离与身份校验，扩展 A/B/C/D 回放。Linux 单独运行 [`linux_grammar_probe`](../../../linux/tests/linux_grammar_probe.cpp) 并复跑 `ctest --test-dir <build> -R "linux_corpus_test|linux_uds_probe|linux_fcitx5" --output-on-failure`。

- V-01（AC-01）复用[冻结语料](../../../shared/tests/long-sentences.json)（39 例含 17 例主集，另有 21 例边界）。[语法选型集](../../../shared/tests/grammar-selection.json)只作选型参考。8M、25M 和参数在独立样本上按预定规则比较，锁定后再正式验收。另用已提交上文「计算面积要用／拟录用名单正在」后输入同码 `gongshi` 测「公式／公示」，配无上文及 `gongsi`「公司」异码对照，单列结果。
  - 每个平台在同一构建、词库及隔离冷档／学习档副本上新跑四组。A 沿用 A1 默认模块且不设 `grammar/language`，A0 只作历史参照。B 按[清单](../../../shared/resources/grammar-model.json)核验 `zh-hant` 和固定参数，Windows 查 `gram_db.cc` 加载日志，Linux 查模型映射和错误日志。C、D 分别在 A、B 上加相同重排器。记录二进制、资源、语料、模型摘要与加载证据。[024 摘要](../evidence/024/manifest.json)仅供核对。缺包或摘要不符时 B/D 标未验，禁止将回退计作启用。
  - 分开记录目标文字名次 `text_rank`、完整覆盖目标名次 `rank`、首屏版本与候选原生位置。按目标在池内可移动、无竞争或受保护、遍历到底仍缺失、受限未查明分组。`not_scanned` 不算缺词，`skipped` 走提交保护，错误行须查明重跑。核对同一键流换评测目标后原池不变。简拼、混输、同音词与预测分别报告。
- V-02（AC-02）设置第一与第三候选互换且存在同形不同来源，用鼠标、空格、数字逐一确认，比较正文、学习计数、忘记和失败补偿。切页、F2、失焦、延迟倒序和跨应用不得串会话。
- V-03（AC-01、AC-03）模型缺失、推理超时、资源损坏及预测与拼音不符时保留原页。重排关闭或故障时 C 回到 A、D 回到 B。Windows 用 `rime_shared_probe` 实测预热按键到快照 IPC 3 轮，每轮 200 次，报告每轮 p50/p95 和所有者工作集峰值，保留争用批次。`-LatencyRuns 0` 仅供调试。另测两端长串逐键、首帧、建议延迟、上下文清除、推理进程及整体内存。按[复审 N3/N4](../../reviews/024-rime-grammar-and-long-sentences.md)核对副本清理、退格重输、无自动提交、空格一次提交无残留与分词 Esc。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01、V-03）A/B/C/D 可复跑。分别比较 C 对 A、D 对 B，列出候选池召回、可重排比例、首选与前五得失、误改数／原先首选正确数、提交成功数与确认次数。复核 024 历史口径，首选看 `text_rank=1`，Windows 前五看完整覆盖名次，Linux 旧探针前五仅看文字名次。新回放两端均单列完整覆盖结果。Windows 39 例按原 `match` 或提交判据复验。冷档、学习档保护无新增失败，边界不变量保持。
- AC-02（work，V-02）所有可见选择准确绑定原始候选，提交一次且只学习应学的词。旧页、失效和新增预测不产生错误学习。
- AC-03（work，V-03）普通输入无网络请求，晚到建议不改变已显示的键位。逐平台逐配置判断，冷档主集首选净增、前五不降、保护通过且延迟和内存均达标才建议启用。Windows 合规批次 3 轮按键 p95 均 ≤10 ms，Linux 延迟和两端内存预算在评测前冻结。另报 D 对 C 的收益与总成本。证据不足或未达标保持原配置，生成式预测单列结论。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [x] T-01 复核 024 基线。扩展 `windows/ime/rime_engine.cpp`、`windows/probe/quality_cases.cpp`、`linux/engine/linux_rime_engine.cpp` 与 `linux_grammar_probe`，冻结候选身份、池宽、页限和保护项，先报告 A/B 中可重排的比例与缺词原因。AC-01。
- [x] T-02 依赖 T-01。在 `core/` 增加可选本地打分适配及上下文缓存，比较两档模型，记录 CPU、内存和无模型结果。AC-01、AC-03。
- [x] T-03 依赖 T-02。核对 `core/protocol.h`、Windows TSF 与 `linux/fcitx5/autoinput_fcitx5.cpp` 的映射、失效与学习，单独试验停顿预测。AC-02、AC-03。
- [x] T-04 依赖 T-03。跑四组对照和真实两端选择回归，分列 Windows 安装版记事本、WinForms 与探针证据，提交分平台启用结论和规范。AC-01 至 AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-025 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

stage: new | plan_id: PLAN-025 | plan_revision: r2 | outcome: pass | next: work（待单独启动） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-23 依据 `3e5ac97` 所含 024 交付报告 §1、§3–5、长句规范与探针实现修订 §1、§4–8。依赖已交付，尚未运行神经模型评测。

stage: work | plan_id: PLAN-025 | plan_revision: r2 | outcome: executing | base_commit: 324af9c8a9699768021e837b32a57079bb6e219d（以实际 git rev-parse 为准） | tree: D:/autostack/auto-input (main，按 §8 主检出执行；无独立 worktree；用户既有 DEBTS.md 未提交改动全程不碰不提交) | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-23 进入 `executing`。已核验 024 与 026 均归档交付（026 `ReadCompleteCandidate` 与 `kCapabilityAiCandidateRead` 接口只读复用，不冲突）；锁定外部模型清单 `neural-model.json`（模型文件与 ORT 运行库仅在 `D:/autostack/plan-artifacts/plan-025/work/` 外部暂存）并在 §5 预登记池宽、扫描上限、保护/门控、缺失分组、选型规则、延迟与内存预算及预测边界。选型与正式 A/B/C/D 尚未运行。

stage: work | plan_id: PLAN-025 | plan_revision: r2 | outcome: executing_progress | commits: d7eb81a（T-01 结构基线+独立选型集冻结）、1539958（`selected_model="25m"` 锁定）、369b0a7（主要实现代码与身份测试）、443c7be（池 IPC 增加 `observed`）、1cf75fb（池线协议 `obs_count` 读取顺序修复、预测池去重与撇号分隔修复） | task_ids: T-01–T-03 done, T-04 running | acceptance_ids: AC-01–AC-03 in progress

2026-12-23 进展记录（T-04 正式验收仍在运行，最终 `execution_done` 回执另附）：
- T-01 原池结构事实已在选模型前记录并提交 `d7eb81a`：Rime 1.13 对长句主 17 例只给 1 个完整覆盖候选（`pool_count=1`），A/B 主 17 均不可重排（`rerankable=0/17`），长句同码重排空间主要在短同码（如 `gongshi` 池内 20 个完整覆盖）。跨页只读 `pool` 探针枚举页/高亮/版本/正文 100% 保持（35/35 非跳过项）。
- T-02 在独立 `shared/tests/neural-selection.json` 上按预声明字典序比较：`25m` 视图首选 21/21（原生 15/21，净 +6、误改 0/15、保护失败 0、`score_ms` p95 11.431ms、均值工作集 97.588MB）；`8m` 视图首选 19/21（净 +4、误改 0/15、保护失败 0、p95 3.552ms、均值工作集 54.718MB）。`1539958` 锁定 `25m`；`InspectNeuralModel` 字符串键误匹配 bug 已修复并用对象切片解析在 `models` 内取 `"8m"`/`"25m"`，两平台实测返回 `kReady`。
- T-03 实现与身份测试（Windows `neural_rank_identity` 与 `neural_rank_stale` 连续 3 轮全过，单例含清理 3.6–5.1s，均 <10s）：同形不同源区分；1/3 互换视图下点击/空格/数字提交原词一次且学习计数仅被选原词 +1；忘记绑定同一原词；宿主拒绝写入不学习并清视图；首帧冷加载落 `kSuggestionOnly`、预热后 `kReady`；继续输入/翻页/F2/失焦/文档切焦/跨服务/乱序 supersede 均正确失效与隔离；旧端无能力位 6 个 op 本地 `kUnsupported` 且 0 新 IPC 字节；预测拼音不符/池内重复/停顿不足拒收，独立建议位 `F6` 采用一次且关闭 owner 后磁盘级 `LearnedCommitCount` 前后均为 -1（对照同组原生选词 -1→1 证明读回有效）。隐私源审计 `ImeLog` 无正文参数（同 `test.cmd` 的 findstr 规则）通过。
- 实施中发现并修复的 3 个真实产品/线协议 bug（均在正式验收前闭合，提交 `1cf75fb` 或更早）：
  1. 池线协议初次加入 `observed` 时 `ReadPoolReply` 在 `pool` 循环前读 `obs_count` 导致字段错位且远端枚举失败：已将 `obs_count` 移到 `pool` 循环后读取，并在 Windows `neural_rank_identity` 与 Linux `linux_neural_test` 各补 `observed.size()==raw_scanned` 及首项下标对齐断言；正式回放验证 `local_pool_equals_remote_pool_a=true`。
  2. `OfferNeuralPrediction` 提取 `preedit` 拼音时把合法音节分隔 `'` 当非法字符拒绝：已允许跳过 `'` 并补非空泛纯门控停顿测试（原负向测试曾因此空泛通过）。
  3. `IsPredictionDuplicate` 误把 200 项原始扫描窗 `observed` 纳入去重，导致超出前 20 池的合法新词也被判重：统一按冻结契约只在收集池 `pool_width=20` 内去重，并补纯函数断言。
  另有过程环境记录：实施后期本机前台窗口多次处于 Windows `LockApp`（锁屏）状态，导致依赖前台焦点的既有 `ai_actions`/`ai_commit`（在 `foreground host ready` 检查失败，非神经断言失败）与记事本/WinForms 物理键宿主暂不能运行；已记录并在后续检查桌面解锁状态补跑，绝不绕过锁屏安全边界。测试进程与 `layout` 文件锁曾因挂起重试产生孤儿测试 owner，已通过限定 `plan-025` 路径的清理脚本与带硬超时的 runner 清理（未触碰用户 Program Files 安装版 PID 16968）。

stage: review | plan_id: PLAN-025 | plan_revision: r2 | review_scope: internal | outcome: needs_fix | reviewed_commit: db1c197c1209ef2d58515216596f1a523f1dcda6（产品代码 1cf75fb） | reviewer: 独立 explore 子代理上下文（agent-9，只读静态与契约审查）+ 主会话跨页反例动态抽查 | task_ids: T-04 in progress | acceptance_ids: AC-01–AC-03 partial | next: work repair cycle 1（无头可修项），宿主物理测试仍受 LockApp 锁屏外部条件限制，不做 final pass

2026-12-23 Round 1 内部独立审查（review_scope: internal，禁止 final pass）：
- 独立审查者确认 SD-01 §8 全部已写数值与折叠证据 JSON 逐项吻合；确认 `kCapabilityNeuralRank` 六位能力门与 0 字节旧端降级、librime 全局 `Context::Select` 索引语义、池只读/目标盲、跨页双版本核对、乱序 supersede、锁序无死锁与主路径数字/空格/点击先 `MapSlot` 后失效均正确；主会话另以仓库外 scratch 小工具动态实测跨页 `abs_index=5`（`page_size=5`）在真实远端 owner 上精确提交目标词一次、篡改文本/非零下标过期版本/非完整覆盖下标拒绝且无提交（8/8 通过，墙钟 0.81s）。
- 审查提出 3 项阻塞发现与 8 项非阻塞改进项。主要真实缺陷：`F-01` 视图激活时 `ForgetNeuralSlot` 按整个池 `view_n`（可达 20）而非渲染行数 `native_display_count_` 判断槽位，在建议行下标处会误忘不可见的 `view[display_n]`；`F-02` `kReady` 重排视图激活时仍把 `jr.suggestion` 塞进建议槽，造成与视图首项重复的 `F6` 建议行；`N-01` 未修饰 Enter 在视图激活时失效视图后走原生 `ProcessKey` 提交原生高亮词而非视图高亮词，`'6'..'9'` 非映射数字未先失效视图；`N-02` 两端 `kNeuralRerankPoll` 只按 `job_id` 查询，未核对任务归属会话与 `source_version`；`N-03` Lua `pinyin_match` 忽略 `pm_code` 参数（传错拼音码仍可返回 true），且未清理缓存 translator 引用；`N-04` Fcitx5 视图选词失败未 `filterAndAccept` 会漏键给宿主、`kPassThrough` 清理缺失；`N-05` 选词身份守卫缺 `ascii_mode` 纵深检查且线协议未带 `has_leader`/`leader`；`N-06/N-07` 超时/上下文窗口/基线措辞不精确、`AdoptNeuralPrediction` 未校验已提供预测匹配与上下文 IPC 超限保护；`N-08` 跨服务非空泛断言、corrupt fault 接受 `kPending`、owner-lat 退出码门控与脚本失败退出码不足、派生摘要无仓内可重算脚本、`warm_key` 未进折叠 JSON。`F-03` 为跨页选词、非不动点空格排列与失败写入学习补偿缺乏区分性测试覆盖。

stage: work | plan_id: PLAN-025 | plan_revision: r2 | outcome: repair_cycle_1_applied_rerunning | commit: ccb02a2f4295babf5d6dadb838a1e15c9b9194e1 | review_round: 1 repair | task_ids: T-04 running | acceptance_ids: AC-01–AC-03

2026-12-23 Round 1 修复（`ccb02a2`）与初步验证：
- 代码修复全部闭合：`ForgetNeuralSlot` 以 `native_display_count_` 为视图行边界并优先匹配行 `display_n` 建议位，预测建议行忘记直接拒绝，所有目标身份在 `InvalidateNeuralView` 前拷贝（修复过程中还发现并修复了一处失效后解引用 `vi` 的指针生命周期问题）；`kReady` 应用视图时 `ClearSuggestionSlot`（Linux Fcitx5 同步清理陈旧建议）；`ProcessKey` 将未修饰 Enter 与空格并入同一 `MapSlot(highlight)` 身份选择分支，`view_digit` 限定为实际渲染槽位；两端服务端 `kNeuralRerankPoll` 改用 `PollForSession(job_id, session_key, expected_version)` 核对会话归属和任务 `source_version`（不匹配返回 `kStale` 且无视图）；Lua `pinyin_match` 强制 `pm_compact == input_compact`、限定 `code`/`text` 安全字符长度，保留紧凑查询对应 `cand._end == #input_compact`（经 `gong'shi` 正反例实测校准）；Fcitx5 视图失败也接受按键、`kPassThrough` 非释放键与 `ascii_mode` 切换清理视图；两端选词守卫加 `ascii_mode`；池线协议补齐 `has_leader`/`leader`；`NeuralContextStore::Append` 先按字节尾裁剪再算 UTF-8 码点，IPC 上下文长度上限 4096 字节；不可移位池在模型加载前直接 `kNotRerankable`；`AdoptNeuralPrediction` 校验已提供预测匹配与上下文追加成功标志。`timeout_ms` 非抢占语义与 Fcitx5 预测分支范围已在 SD-01/SD-02 如实写明。
- 测试强化（`ccb02a2` 同构建实测）：`neural_rank_identity` 连续两轮 0 失败（51 项含预算检查，6.42s / 6.08s），含冷首帧 `kSuggestionOnly` 建议位（poll_st=9）+ 预热 `kReady` 视图（且 `!neural_has_sug_`）、非不动点空格/数字/Enter/跨页视图点击精确身份提交、跨页 `abs_index>=page_size` 视图点击提交精确词、`page_no>0` 时选低全局下标、跨服务非空泛视图/上下文保留、宿主拒写后视图失效且磁盘补偿 0 学习；关闭测试 owner 后用本地只读 `LearnedCommitCount` 对干净克隆基线核对：点击目标与失败后重试目标磁盘计数各 `-1→1` 恰好一次、失败写入目标与两个未选邻居磁盘计数严格不变。`neural_rank_stale` 连续两轮 0 失败（65 项含预算检查，套件合计 `SUMMARY checks=116`，5.21s / 4.41s），新增 `gong'shi` 撇号拼音正例与错误 `pm_code` 反例、宿主拒写预测采用不写入不增上下文且后续 F6 不重写。Linux `linux_neural_test` 补 `PollForSession` 错会话/错版本、UDS 跨会话 `job_id` Poll 拒绝、4MB 上下文输入裁剪上限、页 2 全局下标选词、Linux `pinyin_match` 正反例，重建后 `ctest` 单测 6.36s 通过且精确 §6 正则 4/4 通过（102.67s）。六个非 UI 指定/相关回归（`tsf_segment_commit`、`candidate_click_version`、`stale_focus`、`segment_pipe_binding`、`grammar_pack_deployment_fallback`、`ai_routing`）同轮 0 失败（最大单例 7.787s）。隐私 findstr 规则通过。owner 故障与严格 owner-lat 退出码（30/30 `kReady`、e2e p95 ≤100ms）全过（owner-lat 墙钟 5.88s，e2e p95 18.823ms）。
- `run-plan025.ps1` 已为 `Replay`/`Boundary`/`Fallback`/`Latency` 加上写盘后的失败硬抛错门控，并把 `warm_key_p50_ms`/`warm_key_p95_ms` 纳入 `boundary.json`；新增入库归约脚本 `windows/ime/tests/reduce-plan025-evidence.py` 使派生紧凑摘要可由原始输入哈希确定性重算。正在 `ccb02a2` 上完整重跑 `Prepare → Replay → Fallback → Latency → Boundary → Commit` 正式链，完成后同步 SD-01 §8 数字并做 Round 2 聚焦复审。

2026-12-23 修复后正式验收重跑完成（产品 C++/Lua 与二进制均固定为 `ccb02a2`，产品目录 `core`、`windows/ime`（除 `tests/` 外）、`windows/engine`、`windows/probe`、`linux` 引擎与测试代码、`shared/resources` 自 `ccb02a2` 起零改动）：
- **Windows 正式结果**（`ab-025/plan025-identity.json` 及 `matrix.json`/`commit-matrix.json`/`boundary.json`/`fallback.json`/`latency-memory.json`，脚本 SHA-256 一致性已核对）：`Prepare`/`Replay`/`Fallback`/`Boundary`/`Commit` 全部硬门控退出码 0。024 历史复核仍完全一致（`hist_match=true`），采集不变量、远端=本地池、目标盲、冷/学习保护、零误改、C 对 A 与 D 对 B 主 17 净增 0（12→12、13→13）全部成立且与上轮一致。提交 `neural-commit` 逐例复制+探针+清理最大 **6.081s**（原生 `commit` 最大 4.167s）；`Boundary` 168 例最大 **2.3583s**、`all_clean=true`；回退五种模式与真实 owner 异步故障全过（owner 故障超时 2.563s / 坏模型 1.960s，`page_unchanged=1`）。
- **Windows 延迟三轮全部保留**：轮 1 外部负载尖峰 B3 P95 17.590 ms、C1 P95 18.873 ms（其余 688 项探针检查全过，原样保留于 `win-latency-contention-round.json`）；轮 2 第 1 批全 ≤7.238 ms、第 2 批 B2 10.492 ms 尖峰（保留于 `win-latency-round2-b2spike.json`）；**正式通过轮**（纯脚本门控判据修正提交 `d0d55e3` 执行，启动前连续 10s 全机重型编译器为 0，输出 `identity_head` 仍为 `ccb02a2`）两批 **24/24 轮 P95 全 ≤8.937 ms**（第 1 批最大 8.515 ms），退出码 0（`latency-ac03-gate.json` `lat_ok=true`）。正式通过轮所有者峰值增量 C−A −1.601 MB / D−B −0.516 MB；本地活跃打分池进程均值工作集增量 C−A +80.117 MB / D−B +80.477 MB；owner 异步正式轮预热 e2e P50/P95 38.303/42.720 ms（≤100 ms，30/30 `kReady`），冷首请求 1212.908 ms 落 `kSuggestionOnly`；上下文清空+追加 P95 6.046 ms；全程网络 TCP/UDP 采样为 0。SD-01 §8 已按最终 JSON 逐项同步。
- **Linux 在 `ccb02a2` 产品代码上复跑**：A/B/C/D、历史 legacy（主 17 13→13/13→13）、保护 0 回归、目标盲、五模式回退、UDS 延迟（A 所有者 P95 0.575/0.613/0.558 ms，神经开启 C 所有者 0.505/0.492/0.668 ms，≤15 ms）、`VmRSS` 增量（C−A +77.649 MB、D−B +77.646 MB，≤192 MB）、主档计数不变与零残留全过；`ctest` 精确 §6 正则 4/4 通过（102.67s）、`linux_neural_test|linux_core_test` 通过（`linux_neural_test` 6.36s）。Linux 探针与二进制 SHA-256 已记录于 `linux-linux-binary-sha256.txt`。
- **R2 测试断言收紧后最终两轮身份用例与回归/隐私**：独立 Round 2 复审通过后又按复审非阻塞建议收紧了测试 4b 的钉死断言（`cand_hid` 精确钉在 `MapSlot(dn)` 的视图项上，断言 `s_b >= 0 && s_a < s_b && h_b >= 0 && h_a == h_b`）与上下文清除后任务状态码检查（仅测试文件改动；已实测 `layout`/`win-probe-build` 四个正式产品/探针二进制 SHA-256 与 `plan025-identity.json` 完全一致，正式矩阵身份不受影响）。收紧后 `neural_rank_identity` 两轮 0 失败（每例 51 项检查，含清理与预算检查；`CASE` 6.603s / 6.472s），`neural_rank_stale` 两轮 0 失败（每例 65 项检查；`CASE` 5.498s / 5.829s），套件 `SUMMARY checks=116 failures=0`，均 <10s；钉死日志实测 `NEURAL_FORGET_SUG_ROW sug=2->-1 hidden=1->1 ok=1`。`tsf_segment_commit`（1.219s）、`candidate_click_version`（0.014ms）、`stale_focus`（0.028ms）、`grammar_pack_deployment_fallback`（0.812s）、`ai_routing`（4.886s）全过且 0 失败；既有非神经用例 `segment_pipe_binding` 全部 0 失败，本机外部并发自动化负载下两批 `CASE ms` 为 10.0409s 与 10.7322s，同一代码干净批次为 7.7865s——原始批次日志全部保留于折叠证据，如实披露负载波动，不改动既有用例。隐私 findstr 源审计 `PRIVACY_OK`（`final-privacy-audit.txt`）。折叠证据共 34 个文件（约 676.2 KiB），由入库脚本 `windows/ime/tests/reduce-plan025-evidence.py` 生成，`manifest.json` 记录全部原始 SHA-256、`byte_identical_to_source` 逐字核对通过、`unverified_scope` 与脚本身份（含 `win-latency-run-receipt.json`、三轮延迟快照、补充安静延迟日志与轮 1 尖峰原始 `shared.log` 以保证 `startup_ms`/检查数引文可追溯）。正式 review 的 `reviewed_commit` 在 `manifest.json` 中刻意留空（`""`），因当前仅完成内部范围复审、尚未授予 final pass。
stage: review | plan_id: PLAN-025 | plan_revision: r2 | review_scope: internal | outcome: pass | reviewed_commit: 980e9b4d7d31e84356e053c9f0391fbe393f5645（产品代码 ccb02a2）+ 后续仅测试断言收紧补丁（产品二进制哈希已实测不变） | reviewer: 独立 explore 子代理 agent-9 Round 2 聚焦复审 | task_ids: T-01–T-03 verified, T-04 partial（宿主物理测试与最终复审未做） | acceptance_ids: AC-01 已覆盖证据核验，AC-02/AC-03 已完成部分核验 | final_pass: NOT_GRANTED

2026-12-23 Round 2 独立聚焦内部复审：`F-01`–`F-03` 与 `N-01`–`N-08` 全部确认关闭；SD-01 §8 所有数值、三轮延迟保留数据、脚本/二进制哈希链与折叠文件引用逐项核对零误差。复审仅留两个非阻塞测试断言收紧建议（R2-1/R2-2），已当场收紧并以两轮全过测试验证。最终复审（`review_scope: final`）仍需在桌面解锁后补跑物理键 `run-plan025-host.ps1`（WinForms/Notepad）与前台 `ai_actions`/`ai_commit`，随后重新冻结证据与正式 Review。

stage: review | plan_id: PLAN-025 | plan_revision: r2 | review_scope: internal | outcome: pass (Round 2 内部修复范围；final pass 未授予) | reviewed_commit: ccb02a2f4295babf5d6dadb838a1e15c9b9194e1（产品 C++/Lua 代码；复审基线 980e9b4 + 测试断言收紧至 feef0b4，正式产品二进制哈希不变） | reviewer: 独立 explore 子代理 agent-9（Round 1 needs_fix、Round 2 聚焦复审 pass） | task_ids: T-01–T-03 verified, T-04 partial（宿主物理测试未完成） | acceptance_ids: AC-01–AC-03 已完成无头部分通过，最终全量门控未过 | review: [../reviews/025-local-neural-candidate-ranking.md](../../reviews/025-local-neural-candidate-ranking.md) | folded_evidence: [../evidence/025/manifest.json](../evidence/025/manifest.json) | next: 桌面解锁后补宿主物理测试并做 review_scope: final

2026-12-23 当前外部阻塞与状态（Plan 保持 `status: executing`，不伪报 `execution_done`/`reviewed`、不归档）：Windows 工作站前台持续为 `LockApp`（PID 7796）已超过 3 小时，锁屏安全桌面截获物理键输入，阻止了 T-04 明确要求的记事本与 WinForms 物理键宿主证据以及前台 `ai_actions`/`ai_commit` 重跑。代码、A/B/C/D、提交/边界/回退、三轮延迟保留与正式全过轮、Linux 四组与 UDS/内存/精确 ctest 正则、停顿预测离线评估、SD-01/SD-02 增量和两轮独立内部复审均已完成并提交（`manifest.json` `identities.reviewed_commit` 因尚无 final pass 刻意留空）。解锁后运行 `D:/autostack/plan-artifacts/plan-025/work/after-unlock-run.ps1` 即可一次性补跑宿主与前台用例，随后重折叠宿主日志、做 `review_scope: final` 独立复审并进入 `auto-plan-merge`。本计划自有暂存目录（排除无关 `auto-forge/`）与 WSL 构建/模型暂存已作为具名未解决持有登记于 `D:/autostack/plan-artifacts/.retention/policy.json`（scope key `auto-input-plan-025-lockapp-hold`）。

2026-12-23 解锁窗口与二次锁屏记录（Plan 仍 `status: executing`、T-04 未勾选，不提前报 `execution_done`）：

- 21:53–22:04 桌面曾短暂解锁（当时前台为 Chrome）。解锁窗口内既有前台用例已补跑全过：`CASE ai_actions ms=4406.859 failures=0`、`CASE ai_commit ms=4692.663 failures=0`、`SUMMARY checks=316 failures=0`（套件 `total_ms=9099.522`；原始日志 `work/final-ai-foreground.log`，已纳入归约脚本折叠清单）。
- 同一窗口用旧版 `run-plan025-host.ps1` 跑的 4 组宿主 smoke 未过（WinForms `failures=5`、Notepad `failures=1`，均 rc=1 且 `NATIVE_TOTAL` <10s，HKCU 与安装版保护全部正常）。逐项诊断定位为**测试脚本与宿主环境问题而非产品神经逻辑**（ON/OFF 结果完全一致）：① `Prepare` 只启动一个未设 `AUTOIME_NEURAL_ENABLE=1` 的 owner，而 `SyncNeuralJobConfigLocked` 读的是 **owner 进程自身环境变量**，导致 `neural=on` 组 owner 实际未配神经模型；② Notepad 未加 `--multiInst` 也未绑定新进程 PID，可能落入既有 Notepad 未激活标签页；③ 缺少 `host-acceptance.ps1` 的 `ros`→`ROS 2`（`autoime_en` 表专属）身份探针与候选窗出现有界轮询（固定 30–50ms 盲等过早空格/数字），且 `Force-Fg` 后未逐键复查前台导致按键落到外部窗口（日志中 `pid=21936` 出现非预期 `code=pass`）。同期机器另有多个外部桌面自动化并发运行（`plan-035` `desktop_mcp.py`/`auto-ui-tool.exe`、`plan-015` `auto-explorer` 等）争抢前台。
- **22:04:18 工作站再次锁屏**（新启动 `LogonUI.exe` PID 81692，22:07 核实前台窗口 `hwnd=4329984` 为 `LockApp`「Windows 默认锁屏界面」全屏 CoreWindow，`GetForegroundWindow()` 在锁屏切换中一度为 0）。遵守安全边界，锁屏期间不再发送任何物理键，不尝试绕过锁屏。
- 已提交强化版 `run-plan025-host.ps1`（`2d55d3d`，仅测试脚本改动，产品二进制与 C++/Lua 零改动、哈希实测不变）：每组宿主阶段用对应神经环境重启本计划隔离 owner 并设置客户端环境；`notepad.exe --multiInst` 按启动 PID + 唯一文件名匹配且只关闭该 PID；`ros`→`ROS 2` 激活探针 + 候选可见性轮询；逐键前台与焦点守卫（前台非目标窗口或为 LockApp/LogonUI 时拒发键并终止剩余输入）；`neural=on` 组额外核验 owner 已加载 `onnxruntime.dll`、`off` 组核验未加载；每组前 `Prepare` 全新隔离冷档。归约脚本补充折叠 `win-host-receipt.json`、`fixture-ai-foreground.log` 与 `review_landing_commit`。已启动只读解锁侦测后台任务（连续 3 次×5s 确认非 LockApp/无 LogonUI/输入桌面 Default 后才调用宿主编排器）。宿主四组全过后再刷新证据、写 `execution_done` 并交独立 `review_scope: final` 复审。

2026-12-24 外部输入注入过滤诊断（Plan 保持 `status: executing`、T-04 未勾选）：

- 00:33–00:38 与 02:58–02:59 两次桌面确认解锁（无 `LogonUI`、`OpenInputDesktop=Default`）时段重跑 `run-host-phases.ps1`（每组独立全新冷档与对应神经环境的隔离 owner）：WinForms 激活（`ActivateAutoInput=0`）和前台/焦点检查全 PASS（`Force-Fg`、`GetForegroundWindow()==form.Handle`、`GetFocus()==box.Handle` 逐键均成立，`unsafe_abort=false`），但字母键未进入编辑器或 TSF（宿主进程 `autoime.log` 仅见 `focus in`/`remote_ready`，基本无 `OnTestKeyDown`）。期间 `NATIVE_TOTAL` 因重试达 10.3–10.4s（超 10s 失败退出，绝不提交失败日志充数）。
- 控制实验逐项排除其他因素：① `SetCursorPos` 设置光标坐标成功，非持续 `BlockInput` 光标 API 锁；② 修饰键 `GetAsyncKeyState`/`GetKeyState` 全为 0（无 LWin/Ctrl 卡键）；③ 直接 `PostMessage(WM_KEYDOWN)` 只产生纯 ASCII（绕过 TSF 投递路径），不用于冒充物理键；④ 关键判据：纯 C# 调用 `SendInput` 相对鼠标移动 `+3px` 返回 **`n=1, err=0`**（系统接受注入流），但 `GetCursorPos` 坐标纹丝不动，与字母键在 `QS_KEY` 之前消失一致——符合外部 `WH_KEYBOARD_LL`/`WH_MOUSE_LL` 钩子过滤 `LLKHF_INJECTED` 合成事件并返回非零丢弃的特征（LL 钩子下 `CallNextHookEx` 是空桩返回 0，不代表下游钩子未拦截）。真人硬件键无 `LLKHF_INJECTED` 标志，所以同机其他应用窗口有正常中文 IME 上屏。
- 同时观察到外部桌面自动化并发活动：带 `UIAccess` 的系统搜索浮层 `SearchHost.exe`（`搜索`）曾持续占前台、对 `AttachThreadInput` 返回错误码 5（UIPI 拒绝），期间矩形还在外部操控下变化；当前进程列表仍有外部 `test_search_transfers.py`、`auto-explorer` `auto-ui-tool`、Codex CUA `codex-computer-use-swift.exe` 等运行。官方已验证脚本 `host-acceptance.ps1 -SkipNotepad -StagedInstallDir ...` 在同环境亦于 `self-host form is not the foreground window` 拒输失败，证明非本计划脚本独有问题。
- 本计划不绕过外部输入过滤或锁屏安全边界。`run-plan025-host.ps1` 已进一步移除全部非字符键的系统注入（删除 `Toggle-Ime` 的 `Win+Space`，激活重试改用纯 COM `ActivateAutoInput()`；Notepad 清屏改用已实测可用的 UIA `ValuePattern.SetValue('')`），现在仅打字字符本身经 `Safe-Tap` 注入。待外部输入过滤解除、桌面无人并发操控后重跑四组通过再进入 `execution_done` 与 `final` 复审。

2026-12-24 T-04 全量闭合与 `execution_done` 交接（`test_evidence_commit: cba4bff9915bb4a5091c14e6d1bc2eb3d407410f`，产品 C++/Lua 代码仍为 `ccb02a2f4295babf5d6dadb838a1e15c9b9194e1` 且正式二进制 SHA-256 实测未变）：

- **外部输入阻塞解除与宿主修复收口**：上午 10:12 验证外部 `LLKHF_INJECTED` 输入过滤已松开（`SendInput` 相对移动 ±3px 光标实际移动并复原），即时重跑宿主。期间定位并修复两个纯测试脚本问题（不动任何产品代码）：① 神经重排请求由候选窗 caret-follow 定时器 `PollNeural()` 驱动（`kRepositionMs=250`），原脚本打完 `gongshi` 仅泵 50–60ms 就提交/取消，定时器从未触发，补上每次 `gongshi` 按键前 `Pump 750` 后神经链路真实执行；② Notepad 的 UIA `TextPattern.GetText(-1)` 在组合期间包含内联拼音串（实测 Esc 前为 `[gong shi]`、Esc 后为 `[]` 且候选窗消失），Esc 断言基准改为清空后/打字前文本（语义更强：要求恢复至组合前原文且零残留候选窗）。宿主脚本仅对打字字符本身用 `keybd_event`，激活重试走纯 COM `ActivateAutoInput()`，Notepad 清屏走 UIA `ValuePattern.SetValue('')`（零 `Win`/`Ctrl`/`SendKeys` 注入）。
- **正式四组隔离宿主 smoke（2026-12-24 10:16–10:17 一次编排全过，退出码 0，`win-host-receipt.json` `ok=true`）**：每组前独立 `Prepare` 全新隔离冷档并部署（`deploy_ms` 分别 5557.3 / 6062.3 / 6413 / 5813.8 ms，纯准备不计测试用例时间），每组用对应神经环境重启本计划 staged 隔离 owner 并在 `finally` 停止，运行真实 `WinForms` 与 `notepad.exe --multiInst`（按启动 PID 与唯一文件名绑定）进程，加载同一 staged Debug `autoime_ime.dll`（SHA-256 `CD4393A68BBD85E2460BC6587DDF7A832D084B5364417033D13EB74F21B39DA3`；临时 HKCU CLSID 覆盖，测试后删除覆盖；Program Files 安装版 DLL 哈希 `085B69BA…EB9A9` 不变，安装版默认 owner 服务存活，当前 PID 17572；原 PID 16968 按 `--idle-exit-ms 600000` 正常空闲退出后于 09:47 重启）。结果：
  - WinForms `neural=on`：11 checks，`failures=0`，`NATIVE_CASE` **5557.337ms**、`NATIVE_TOTAL` **6448.880ms**（均 ≤10s），staged owner 已加载 `onnxruntime.dll=True`；外层 wrapper 墙钟以 `host-winforms-on.log` 末行 `[wrapper]` 为准（另一次干净通过轮约 7.1s）。断言覆盖 `ros→ROS 2` 专属身份探针、`nihao` 空格→`你好` 一次、`zcbh` 数字 1→`长句保护短语` 保护短语不变、上文种子提交中文后 `gongshi` 数字 3 提交一次中文候选、`gongshi` 候选窗鼠标点击（`CandidateMouse`）提交一次干净中文、Esc 恢复原文且候选窗关闭。
  - WinForms `neural=off`：11 checks，`failures=0`，`NATIVE_CASE` **5701.038ms**、`NATIVE_TOTAL` **6608.221ms**，owner `onnxruntime.dll` **未加载（loaded=False）**。
  - Notepad `neural=on`：8 checks，`failures=0`，`NATIVE_CASE` **4238.689ms**、`NATIVE_TOTAL` **5273.300ms**，owner `onnxruntime.dll=True`；覆盖 `ros`/`nihao`/`zcbh`/上文种子+`gongshi` 数字 1/Esc 恢复原文零残留候选。
  - Notepad `neural=off`：8 checks，`failures=0`，`NATIVE_CASE` **4220.078ms**、`NATIVE_TOTAL` **5270.659ms**，owner `onnxruntime.dll=False`。
  - 宿主脚本 SHA-256：`DAD83804A11328628555557DD721C735467E36506E27E884E10BAA73F37E59A9`（记于 `manifest.identities.host_smoke_script_sha256`）。测试结束后 HKCU CLSID 覆盖不存在、`%TEMP%` 下本计划 `autoime-host-user-*` 档案目录已删净（`Cleanup` 与每组 `Prepare` 自动清理）、无 `plan-025` 路径下测试 owner 进程残留。
- **前台既有用例补跑（21:53 解锁窗口）**：`CASE ai_actions ms=4406.859 failures=0`、`CASE ai_commit ms=4692.663 failures=0`、`SUMMARY checks=316 failures=0`（`total_ms=9099.522`），原始日志已逐字折叠为 `fixture-ai-foreground.log`。
- **折叠证据**：`docs/plans/evidence/025/` 共 **45 个数据文件**（37 个逐字副本 + 8 个派生摘要 = 45 个数据文件，另加 `manifest.json`）+ 根目录新增 `.gitattributes`（`docs/plans/evidence/025/** -text`），已程序核验全部 37 个逐字文件的 **git blob、工作副本与原始源文件 SHA-256 三者完全一致**（消除 Windows `core.autocrlf` 归一化导致的检出哈希漂移）。`identities` 记录 `final_code_commit=ccb02a2…`、`staged_host_ime_dll_sha256`、`fixture_exe_sha256`、`host_smoke_script_sha256` 与归约脚本自身 SHA-256。`reviewed_commit` 与 `review_landing_commit` 按 026 惯例在 final review 通过后的 merge/归档阶段回填（避免自引用哈希）。
- **明确未验范围（4 项，与 `manifest.json.unverified_scope` 一致）**：① Linux Fcitx5 真实桌面手工逐键 UI 与 `is_pred` 预测采用分支未动态执行（未接生产预测供给）；② Linux Nix librime 1.16.1 全新档案 `autoime_personal`/`autoime_user_terms` 侧表模板编译/加载错误四组一致存在，侧表词条自身 Linux 召回未验（主学习库计数已精确验证）；③ 离线预测批量初筛用 `pypinyin` 近似（引擎内精确核对已由 Lua `pinyin_match` 正反例覆盖）；④ 神经重排两端均保持默认关闭且不建议启用，启用态日常推广体验未做验证。宿主「安装版」口径：真实系统记事本进程与真实 WinForms 加载 staged 同构建 Debug DLL（HKCU 覆盖），未改写 Program Files 安装目录 DLL。
- **分平台启用结论（不变）**：Windows 与 Linux 均**不建议启用神经重排、保持出厂与用户配置默认关闭**（冻结主集首选净增 0；无上文 `gongshi` 存在把首选「公式」误改为「公室」的风险；延迟/内存预算虽达标但收益门未过）。模型与 ORT 不入 git 与安装包。生成式停顿预测不建议集成默认链路（同码去重后增量 0、存在同音错词风险、内存成本高）。
- **scratch 保留持有**：`D:/autostack/plan-artifacts/.retention/policy.json` 中 `auto-input-plan-025-lockapp-hold` 仍登记本计划自有 scratch 持有至 merge 收尾（排除无关 `auto-forge/`），将在 final review 通过并 merge 归档后做受保护清理并释放该持有项。

stage: work | plan_id: PLAN-025 | plan_revision: r2 | status: execution_done | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 324af9c8a9699768021e837b32a57079bb6e219d | code_commit: ccb02a2f4295babf5d6dadb838a1e15c9b9194e1（产品 C++/Lua；宿主与测试脚本至 test_evidence_commit cba4bff9915bb4a5091c14e6d1bc2eb3d407410f） | test_evidence_commit: cba4bff9915bb4a5091c14e6d1bc2eb3d407410f | task_ids: T-01–T-04 done (current_step=4/4) | acceptance_ids: AC-01 AC-02 AC-03 (work-owned evidenced; final review pending) | unverified_scope: 4 items in evidence/025/manifest.json (Linux Fcitx5 manual UI & is_pred, Linux personal side-table errors, offline pypinyin approximation, disabled-by-default no-promotion manual soak) | host_times: WinForms on 5557.337ms (TOTAL 6448.880ms, 11 checks) / off 5701.038ms (TOTAL 6608.221ms, 11 checks); Notepad on 4238.689ms (TOTAL 5273.300ms, 8 checks) / off 4220.078ms (TOTAL 5270.659ms, 8 checks), all 0 failures; ai_actions 4406.859ms & ai_commit 4692.663ms 0 failures | next: review (独立 review_scope: final 复审) | next_responsible_role: review

stage: review | plan_id: PLAN-025 | plan_revision: r2 | review_scope: final | outcome: pass | reviewed_commit: 9ecb88355e0ef49e553db5d806e895d80c6feead | code_commit: ccb02a2f4295babf5d6dadb838a1e15c9b9194e1（产品 C++/Lua；宿主/测试至 cba4bff） | base_commit: 324af9c8a9699768021e837b32a57079bb6e219d | reviewer: 独立只读审查者 agent-9 延续上下文（Round 1 needs_fix → Round 2 internal pass → final 独立复审 0 blocking）+ 主会话动态复跑（原生/双宿主/前台 ai_actions+ai_commit 全过，编译器占用 0） | task_ids: T-01–T-04 verified | acceptance_ids: AC-01 AC-02 AC-03 pass | findings: 0 blocking（非阻塞注记 N-1–N-5 已在 Review 最终章节记录处置） | unverified_scope: 4 items in evidence/025/manifest.json (Linux Fcitx5 manual UI & is_pred, Linux personal side-table template errors, offline pypinyin approximation, default-off no-promotion soak) | review: [../reviews/025-local-neural-candidate-ranking.md](../../reviews/025-local-neural-candidate-ranking.md) | folded_evidence: [../evidence/025/manifest.json](../evidence/025/manifest.json) | next: merge | next_responsible_role: merge

stage: merge | plan_id: PLAN-025 | plan_revision: r2 | checkpoint: prepared | outcome: pass | reviewed_commit: 9ecb88355e0ef49e553db5d806e895d80c6feead | review_landing_commit: 64dbe39ce78619ef37f30d48c817160d6fbc5e49 | code_commit: ccb02a2f4295babf5d6dadb838a1e15c9b9194e1 | tree: main 主检出直接交付（无独立分支合并/rebase 步骤，review_landing 为 reviewed_commit 的 documentation-only 后代） | canonical_targets: docs/specs/autoime/sentence-models.md, docs/specs/autoime/segment-selection-learning.md 已含已审增量 | next: land & archive on main
stage: merge | plan_id: PLAN-025 | plan_revision: r2 | checkpoint: landed, canonical_verified | outcome: pass | landing_base: 64dbe39ce78619ef37f30d48c817160d6fbc5e49（main HEAD，直接在其上归档落盘，无 worktree 分支合并） | reviewed_commit: 9ecb88355e0ef49e553db5d806e895d80c6feead 与 review_landing 均在 main 祖先链 | canonical_verified: SD-01 sentence-models.md sha256=b21d7a81119f8adb5431a5314dd111a7cccef45ef91a09c3832b53b1698e877b，SD-02 segment-selection-learning.md sha256=167b3b6533a8b7e74bc70bd8d5a90b539e47be25b62aeb55f559960ccdd2ef37 均为当前交付文件且增量在文 | supersedes_spec_components 全部就绪
stage: merge | plan_id: PLAN-025 | plan_revision: r2 | checkpoint: archived | outcome: pass | archive_commit: 166784437460b8bb60b4cda59b00feaf54c5f01f | commit_message: docs(plan-025): publish report, update status, and archive delivered plan | archive_path: docs/plans/archived/025-local-neural-candidate-ranking.md | archive_status: archived, completion_kind: delivered, current_step: 4, T-01–T-04 4/4 [x] | manifest_backfill: manifest.json identities.reviewed_commit=9ecb88355e0ef49e553db5d806e895d80c6feead 与 review_landing_commit=64dbe39ce78619ef37f30d48c817160d6fbc5e49 已最小 JSON 编辑回填（未重跑归约器，其余 45 文件 blob 未变） | links: 归档 Plan/报告/Review/ROADMAP/设计/026/DEBTS 相对链接程序校验 0 失效
stage: merge | plan_id: PLAN-025 | plan_revision: r2 | checkpoint: cleaned | outcome: pass | worktree: main 主检出保留（本计划无独立 worktree/分支可删，wt-guard 不适用） | scratch_deleted: Windows D:/autostack/plan-artifacts/plan-025/ 下仅删除自有子目录 work/、ab-025/、linux-ab/、host-025/、review-host-025/、host-diag-np/（无 reparse/junction，共 8568 文件 / 2664633223 逻辑字节），删除后父目录仅剩无关既存 auto-forge/（mtime 校验未变）；%TEMP% 删除 2 个无进程引用的 autoime-fixture-* 测试目录，autoime-host-user-* 为 0；WSL 删除 /home/visus/plan-025（realpath 守卫非软链接，258 文件 / 636126942 字节） | model_ort_staging: 下载暂存的模型与 ORT（Windows work/models、work/ort 及 WSL models/ort）随上述自有目录一并删除，仓内仅保留锁定的清单与哈希；安装包不含模型/ORT | retention: policy.json scope auto-input-plan-025-lockapp-hold 释放、holds 置 []、计划条目与 merge_closeouts 标记 deleted-at-merge (no holds) | env_final: HKCU CLSID 覆盖不存在，Program Files autoime_ime.dll SHA-256 085B69BA…EB9A9 未变，安装版默认 owner 正常存活，DEBTS.md 仅含用户原有顶部未提交两条目（HEAD 不含） | cleaned_commit_recorded_in: policy.json merge_closeouts 与 plans 条目（提交后写入真实 commit 哈希） | next: done

## 10. 待澄清事项

T-01 负责人验证只读枚举和可信词来源可识别性。T-02 在选型前用固定硬件确定推理与内存预算。无法证明原生身份一致时只做离线评分，禁止发布改序。
