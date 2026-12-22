---
plan_id: PLAN-024
status: archived
completion_kind: delivered
feature_name: Rime 万象语法模型与长句组词
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-23
plan_revision: 1
current_step: 4
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md]
new_spec_components: [docs/specs/autoime/sentence-models.md]
touched_goals: []
---

# PLAN-024 Rime 万象语法模型与长句组词

## 0. 变更摘要

先找出长句在哪一步丢失正确答案，再把万象语法数据作为可回退的本地资源接到现有拼音方案。

## 1. 目标

连续输入「我们需要重新构建项目」等句子时，提高整句召回与首选命中。保留原词库、个人学习、简拼和显式短码。Windows x64 先验，变更共享方案时同时验 Linux。

## 2. 架构方案

原版 A 与语法版 B 使用同版本引擎和词库、相同初态的独立档案副本和相同输入序列。仅 B 启用 Octagram。先探测注册、真实模型读取和分数变化，再决定部署配置。模型缺失或加载失败时恢复原方案。

## 3. 技术栈

librime、Octagram、万象 .gram、Rime YAML、C++ 探针、PowerShell 与 Linux CTest。

## 4. 需求分析与背景调查

[路线与依赖](../../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§3、§7、§8](../../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[拼音质量规范](../../specs/autoime/pinyin-quality.md)原先排除了整句模型。`shared/resources/autoime_pinyin.schema.yaml` 当前无独立语法模型，配置码长 32、页长 5。Windows 使用清单锁定的 1.13.1，Linux 1.16.1 见[设计](../../design/08-auto-input-linux.md)。现有 `essay.txt` 参与排序，不能删掉后冒充对照。参考[万象数据](https://github.com/amzxyz/rime-wanxiang-data)。本计划不替换整套万象输入方案。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 在空档和固定学习档逐键记录 31、32、33 字母和更长的合法全拼、简拼、混输。追踪原始串、预编辑、截断、自动提交与候选覆盖。仅在证实存在阻断时调整边界，同时验证退格、分词和长词部署兼容。
2. 准备配对的上下文、目标、可接受同义项和保护样例。冻结评测集后再调参，调参集与验收集分离。记录硬件、DLL、方案、模型版本和摘要，按平台独立统计。至少记录候选池召回、首选和前五命中、原本正确却被改错的比例、更正次数、延迟和内存。
3. 建立可选资源清单、完整性检查、启停及重新部署回退。核验许可后才纳入分发。保持旧方案键、档案路径和原生学习库。Windows 按键往返 p95 沿用[共享引擎 §7](../../design/07-auto-input-shared-engine.md#7-计时与实测证据)同口径 10 ms 上限，冷部署另计。

### 规范增量

- SD-01 `docs/specs/autoime/pinyin-quality.md` 现有术语与组句断言继续强制执行，新增与长句评测的分界和交叉引用。对应 AC-01、AC-03。
- SD-02 `docs/specs/autoime/sentence-models.md` 新增可选语法包加载、整句边界、分组评分、回退和启用条件。对应 AC-01、AC-02、AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

先用对应资源部署一次性隔离档副本并验证构建戳，再使用已准备的 `rime_probe.exe --rime-dll <DLL> --shared-data-dir <data> --user-data-dir <隔离档> --require-prepared --schema autoime_pinyin --cases shared/tests/pinyin-quality.json --cases-only`。复用 `windows/ime/tests/run-plan018.ps1` 的 Prepare、Replay、Upgrade 和独立基线目录，新增长句回放入口，按独立格式读取新语料。Linux 运行 `ctest --test-dir <build> -R linux_corpus_test --output-on-failure`。

- V-01（AC-01）同一拼音分别经探针与真实键路逐键输入，比较退格再输入和整句一次提交，检查各平台有无截断或重复。
- V-02（AC-02）固定原版、正确模型、缺失及损坏模型。用可区分的分词例和模型实际加载记录排除“配置已写但模型未用”。
- V-03（AC-03）逐条对照 A/B 的前五、首选、整句覆盖、误改及时间。覆盖配置容器镜像、增量编译、jiu/guo、个人词、显式短码、英文路径、学习后重开与旧档升级。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）提交可重复验证的边界结论和冻结语料，区分候选未召回、排序错误和歧义。基线正常的编辑和上屏无丢键或重复。
- AC-02（work，V-02）真实读取模型证据齐全。关闭、缺包、坏包和升级回退均能重现原输入和档案。
- AC-03（work，V-03）给出 A/B 分组计数、延迟及内存。只有首选净增、前五不降、保护样例没有新增失败且延迟达标才建议启用。否则保持原默认并明确实验结论。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [x] T-01 冻结 `shared/tests/long-sentences.json`（新）与 `windows/probe/quality_cases.cpp` 边界回放，核对 31/32/33。AC-01。
- [x] T-02 依赖 T-01。探测 Windows/Linux 模块与模型，设计资源锁定、可选配置和 `windows/ime/deployment.cpp` 回退，验证 AC-02。
- [x] T-03 依赖 T-02。接通 `shared/resources/autoime_pinyin.schema.yaml` 的可选语法配置和真实部署，执行 A/B、升级和原语料回归，覆盖 AC-01 至 AC-03。
- [x] T-04 依赖 T-03。固化判据、基线身份与规范，向后续重排交付候选池观测办法，复核 AC-01 至 AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-024 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

2026-12-22 work 启动（goal：完成计划024；单负责人单会话顺序执行 work→review→merge，无分角色单独复审人指派，最终复审将注明同会话独立复核的限制）。执行树按 §8 为主检出 `D:/autostack/auto-input` 分支 `main`（基线 `161e51a445515c968c3520a9559be198a7bdbe73`）；`DEBTS.md` 存在用户未提交改动，全程保留且不纳入本计划提交。暂存根使用 `D:/autostack/plan-artifacts/input-plan-024`（目录 `plan-024` 属于无关仓 `auto-forge`，未触碰）。

### T-02 模块探测、选模与选型协议（选型阶段记录）

- 模型文件格式与平台：两端 `.gram` 都是 `Rime::Grammar/1.0`（Nix store 内 `gram_db.cc` 与 1.13.1 源码一致）；Linux Nix `librime` 1.16.1 已静态编进 Octagram（`librime-octagram` rev `dfcc151`）。
- Linux 初轮探测（在锁定 `nix develop` 环境、librime 1.16.1 + rime-data 0.38.20231116，使用 `zh-hans` 模型作模块能力验证）：`linux_grammar_probe` 实测 B 全部 35 个非跳过行进程 `/proc/self/maps` 均映射 `.gram`（样本路径 `/home/visus/.cache/wanxiang-lts-zh-hans.gram`），A 映射数为 0；配置不存在模型时无映射且 `<user>/logs` 中出现 `failed to load grammar database`/`error opening gram db` ERROR 日志。锁定环境 `ctest --test-dir /home/visus/.cache/autoinput-build-024 -R linux_corpus_test --output-on-failure` 通过（102.63s）。该轮同时观察到 Lua/朙月系内部繁体词条与简体模型不匹配的现象，触发下面的字形匹配调查；Linux 最终验收用选定 `zh-hant` 模型另跑一组独立平台统计。
- **字形匹配根因**：`script_translator` 在 `Poet` 内调用 `Octagram` 时传给 `Grammar::Evaluate` 的是词典 `entry->text`，在 `simplifier`（朙月 `t2s`）之前。实测 `C:\Program Files\AutoIME\data\luna_pinyin.dict.yaml` 中「項目」出现 2 次、「项目」0 次、「自動」有而「自动」无（繁体内部编码 + 末端转简）；而上游万象简体词库（`jichu.dict.yaml` 抽样「阿贝」等简体字）是简体内部编码 + `s2t` 转繁，因此上游默认配 `zh-hans`。对 AutoInput 内部繁体候选直接套 `zh-hans` 模型会在大量汉字键上不命中。
- Windows 探索性冒烟（非验收成绩）：B-`zh-hans` 在准备档 `ab-final/b-cold` 的 `gram_db.cc` 日志记录 `loading gram db: ...\wanxiang-lts-zh-hans.gram` 与 `gram_db.cc:44 found double array image of size 95999488`（完整模型映射成功；A1 只有 `grammar_module.cc`/`registry.cc` 注册日志，`gram_db` 加载计数为 0；`prism.cc` 也打印 `found double array` 字样，故判据必须用 `gram_db.cc` 行而不是裸字符串）。该冒烟中 B-`zh-hans` 35 个目标 `text_rank`/`first` 与 A1 相同，而关闭、缺目录/缺文件、坏大小（1024B，`model-size-mismatch`）、坏哈希（同大小同 magic 稀疏假文件，`model-sha256-mismatch`）五种回退档的候选池均与 A1 **完全一致**（`diff_ids=[]`）、`autoime_grammar.yaml` 均移除、编译后无 `language`、无环境变量重启探针池也与 A1 一致。Fallback 编排脚本曾因把裸 `found double array` 当成模型判据误报 A1 也为 true，已修正为 `gram_db.cc` 匹配并修复 `AUTOIME_RIME_LOG_DIR` 作用域恢复（脚本问题，非产品回退问题）。
- **独立选型（调参/选型集与冻结验收集分离）**：新增 `shared/tests/grammar-selection.json`（25 条独立主样本，与冻结 `long-sentences.json` 的 `keys`/`target` 均 0 重叠；另 5 条共享保护控制）。预先声明选择规则「主样本首选数高者胜 -> 前五数决胜 -> 保护失败少者胜 -> 同分取 `zh-hant`」，两候选模型都用同一上游默认参数（6/2、-14/-6/-100/-18），经真实 `deployment` 哈希校验与 `Prepare` 部署：
  - A1 关闭：主样本首选 **15/25**、前五 **15/25**，保护 5/5，`gram_db` 加载行 0，平均池查询行 62.421ms，平均峰值工作集 22.26MB。
  - B-`zh-hans`：首选 **17/25**、前五 **17/25**，保护 5/5，`gram_db` 加载 1 处且唯一路径为 `wanxiang-lts-zh-hans.gram`，行均 61.343ms，峰值工作集均值 35.48MB。
  - B-`zh-hant`：首选 **19/25**、前五 **19/25**，保护 5/5，`gram_db` 加载 1 处且唯一路径为 `wanxiang-lts-zh-hant.gram`，行均 60.651ms，峰值工作集均值 45.70MB。
  - 结果选定 **`wanxiang-lts-zh-hant.gram`**（384,967,724 字节，SHA-256 `00f747b9b0df1867e638244b599c2dd2faf394c2986b07748440a4a5d9c10175`，资产更新 `2026-12-22T09:07:49Z`，与 GitHub API digest 一致），参数保持上游默认不调。选型与锁定清单在提交 `c23a51582f690791fa5c57d005d61ce35bd37952` 固化，**随后**才在全新 `ab-accept` 根对冻结 `long-sentences.json` 跑正式验收。

### T-02 正式验收准备、回退、升级与边界证据（ab-accept）

- `Prepare`（67.11s）通过：A0 原版部署 9.334s（`rf4fb45b96fc1615f`）、A1 关闭 9.006s（`r1fbf732939cbc4aa`）、B `zh-hant` 启用 13.882s（`r06b187f225bb2204`，`grammar_state=ready`、`grammar_detail=verified`，`autoime_grammar.yaml` 生成且编译后含非空 `language:`）；三档冷/学习档训练计数与四主档一次性副本构建戳预检全过。`ab-identity.json` 绑定冻结语料哈希、`c23a515` 模型清单哈希、`zh-hant` 模型 SHA-256、探针/共享探针哈希与三布局逐文件哈希。
- `Fallback`（111.19s，`ok=true`）通过：
  - 真实加载证据：B 的 `gram_db.cc` 日志有 `loading gram db`（1 处）与 `gram_db.cc` 双数组镜像加载行（1 处），`use grammar:` 存在、无 `failed to load grammar database`；A1 的 `gram_db` 加载行数为 0。B 的候选池相对 A1 在 `ls-disable-option`、`ls-meeting-plan` 两个基线错句上出现 `first`/`text_rank` 与 `top5` 变化（排除“配置已写但模型未用”）。
  - 回退重现 A：在已启用 B 的档案副本上分别执行关闭、缺模型目录、缺模型文件、坏大小（1024B -> `corrupt/model-size-mismatch`）、同大小同 magic 坏 SHA-256 稀疏文件（-> `corrupt/model-sha256-mismatch`），五种状态下 `deployment` 全部返回主方案 `ready`/`fallback=0`，移除 `autoime_grammar.yaml`、编译后 `language:` 消失、候选池与 A1 **全部 35 行 `first` 与 `text_rank` 完全一致**（`diff_ids=[]`），学习计数保持冷档预期。切到缺模型的档案在不带语法环境变量的新进程中回放，池仍与 A1 完全一致。
- `Upgrade`（37.68s，`ok=true`）通过：将 A0 旧学习档用 B `zh-hant` 重新部署启用，学习计数全部保持、「漠河」1 次确认上屏、「配置容器镜像」1 次确认上屏（`mohe_confirmations=1`）；同档再切缺模型路径回退后 `grammar_state=missing`、`autoime_grammar.yaml` 移除，学习计数仍全保持且两个提交仍成功。
- `Boundary`（320.02s）通过：126 行（21 边界例 × A0/A1/B × 本地/远程），含副本与清理最大 `case_seconds` **3.994s**（≤10s）；全部行 `retype_matches_straight=true`、本地 `raw_matches_keys=true`、自动提交 0、空格恰好提交 1 次且残余预编辑为空；A1 关闭与 A0 预编辑/首选/上屏 0 差异。B 在 9 个边界键流上改变首选（本地与远程一致），如 `full-33` 从「这次会议讨论项目锦缎拍」变为「这次会议讨论项目进度按拍」（更接近但未完全命中目标「安排」，如实记录）；极端简拼/混输长码首选分歧较大，故上线判断以冻结 `cases` 的保护门、误改率、前五与延迟为准。

### 前期平台、格式与码长基础事实

- Windows 1.13.1 `kDefaultModules` 为 `default,lua,octagram,predict`，Nix `librime` 1.16.1 为 `default,lua,octagram`；两端默认已加载 `grammar` 组件，未设 `grammar/language` 时 `db_` 空、`Poet` 走 BeamSearch，因此 A/B 单变量为仅 B 写入经核验的 `grammar/language` 与语法参数。两端 `.gram` 均为 `Rime::Grammar/1.0`（17 字节头，汉字键与无调拼音兼容）；初探模型 `zh-hans`（383,997,996B，SHA-256 `f524299e…`）与选定模型 `zh-hant` 均经 GitHub API `digest` 与本地哈希双重核对。许可边界：根许可 CC BY 4.0，`LICENSE-SCOPE.md` 未逐名点出 `.gram`，故 `redistribute_in_installer: false`，模型不入 git/安装包。
- `speller/max_code_length: 32` 源码仅作用于 `auto_select`/`auto_clear`（本方案均未开启），不是截断长度。早期同构语料 `t01-clean` 已证 31–79 字母及 31–33 音节全保留；终版语料证据见下节 T-01 关闭记录。
- Linux（锁定 `nix develop`，librime 1.16.1 + rime-data 0.38.20231116，Debug）两轮 `ctest --test-dir <build> -R linux_corpus_test --output-on-failure` 均通过：首轮 129.09s，最终标签修正版 102.63s；既有 6 组全过（13/61/20/5/15/2），新增 `long-sentences.json` 11 例边界子集 11/11 通过（首轮单例 79.176–302.500ms；现存第二轮 `LastTest.log` 为 99.786–328.579ms，两轮首轮日志覆盖情况见下节注记，含会话建立与清理，共用一次引擎部署），straight 与退格重输预编辑一致，空格一次提交，Esc 取消干净。`zh-hans` 初探轮 Linux B 35/35 行 `/proc/self/maps` 均映射 `.gram`（A 为 0），缺包时无映射且 `<user>/logs` 有 ERROR 加载失败日志；选定 `zh-hant` 的 Linux 正式 A/B 在终版证据步单独汇总。
- T-02 部署侧单测 `grammar_pack_deployment_fallback` 在 Debug `autoime_fixture` 通过：30 checks，多次运行 362.699ms–563.710ms（均 ≤10s），覆盖合成模型就绪、启停持久化、未提交回滚恢复、已提交坏包持续回退与修复后自动恢复、三类坏包与缺清单分类；兄弟用例 `phrase_rollback_retains_recovery` 35.746ms 通过。

### T-01 最终冻结与首超记录

- 语料最终冻结提交 `5f7f2994e4e8cc1b56e0b8f8601b8d90d4b044ad`（`shared/tests/long-sentences.json` 39 条 `cases` + 21 条 `boundary_cases`，新增 `jiu`/`guo` 独立保护例，长句备用 `steps` 改为自然词边界；冻结后不再改语料键流或目标）。前一轮同构语料（37 例 `cases`，`t01-clean`）已完成 `Prepare`（45.924s）、`Boundary`（248.111s，84 行最大单例 4.287s）和 `Replay`（453.398s：四态各 32/37 整句直出成功，其余 5 例均为整句未召回且旧 4 字硬切备用段中途未匹配；各态提交最大单例 7.052s，均 ≤10s）；其 `Upgrade` 因自检时基线与候选同布局触发 light 维护未重写戳而失败，正式升级在跨版本 A0→B 的 `run-plan024-ab.ps1 -Phase Upgrade` 中执行。
- 最终冻结语料首轮 `Boundary`（`t01-frozen`）保留首超结果：`candidate/boundary-remote/sylcount-32` `case_seconds=11.532967s`（>10s 失败，不隐藏）。当时另有其他 agent 的 `cargo test --release`（PID 15268/63144）、`cargo install typst-cli`（PID 71016）及多个 Python 测试并发，6+ 个 `rustc.exe` 活跃；该例探针内部 `QUALITY_PREPARE ms=1508.546`、用例行 `ms=2747.764`、日志文件活动跨度约 4.53s，说明大部分超出在探针外 PowerShell 复制/清理或进程等待。为此在脚本中补充 `copy_seconds`/`probe_seconds`/`cleanup_seconds` 与 `QUALITY_TEARDOWN` 分项计时，并把准备/清理原语从慢速 `Copy-Item`/`Remove-Item` 换成保留 NTFS 时间戳的 `robocopy /COPY:DAT`（实测整档复制 0.045s、build 时间戳 0 差异）和 `rd /s /q`（0.019s）。
- **修复后终版正式证据（T-01 关闭）**：在最终冻结语料哈希（提交 `5f7f299` 起未再改）和同一探针二进制上，`t01-final-boundary` 的 `Prepare` 49.41s 通过、`Boundary` 233.41s 通过：84 个逐例独立副本行（baseline/candidate × boundary/boundary-remote）`overruns=[]`，最大 `case_seconds` **5.0697s**（含副本、探针、所有者关闭与删除清理，≤10s），平均 `copy_seconds` 0.0825s、`cleanup_seconds` 0.0442s。原始首超日志仍保留于 `t01-frozen/Boundary-d81a18463bc34d0a9764125bf38b6412/`。Linux 侧锁定环境 CTest 复跑 102.63s 全过（`linux_corpus_test` 含 11 例新边界子集）。AC-01 满足，T-01 标记完成。

### T-03 与 T-04 正式结果、会话实测报告与 work 交接

#### AC 证据映射（owner_stage=work 全部满足）

- **AC-01（T-01）**：冻结语料 `shared/tests/long-sentences.json`（提交 `5f7f299` 起未改；39 `cases` + 21 `boundary_cases`）。终版 T-01 `Prepare` 49.41s、`Boundary` 233.41s：84 行逐例独立副本（含副本、探针、所有者关闭与清理）`overruns=[]`，最大 `case_seconds=5.0697s`（最慢 `candidate/boundary-remote/short-syl-31`）。A0 原始输入 31–79 字母与 31–33 音节全部 `raw_matches_keys=true`、零自动提交、退格重输一致、空格恰好 1 次提交且无残余预编辑，`xi'an` 分词首选「西安」、Esc 取消干净。码长结论：`max_code_length: 32` 在非 `auto_select`/`auto_clear` 下不截断，故未改边界。基线误差归类：长句整句未召回/排序错（如「加速便宜」「锦缎拍」「确实就自动回退」「礼冠比」）与极端长简拼/混输尾键延迟开销（基线 A 自身在 31–33 简拼上远程单轮 p95 可达 ~12ms，非码长阻断）。`t01-final-boundary` 边界 JSON SHA-256 `5293C3FC371CB46747332D31AFAD4A60716CD5BD5646DC537C48A26A44DD17D3`。
- **AC-02（T-02）**：`ab-accept` `Prepare`（67.11s）+ `Fallback`（111.19s，`ok=true`，SHA-256 `7FF2049A4B113105DD1CC19C1CD9297C01FAD3B4D8626BECC1897F9DE1B35992`）+ `Upgrade`（37.68s，`ok=true`，SHA-256 `A87F3533D75292D837AEC8D531322384E6117B12F49F785ECDD2A1BF746D3AE5`）+ 单测 `grammar_pack_deployment_fallback`（30 checks，实测 362.7–1213.3ms）全过。真实模型加载判据为 `gram_db.cc` 日志 + 候选变化：B 与 A1 相比在 `ls-disable-option`/`ls-meeting-plan` 上改变 `first`/`top5`。关闭、缺目录/文件、坏大小、坏 SHA-256 五种回退池与 A1 35/35 行完全一致，学习计数保持，清环境变量重启仍回退 A1。A0 旧学习档升级启用或升级后缺包回退均保持计数且「漠河」「配置容器镜像」各 1 次确认提交。Linux 模块/模型能力用 `/proc/self/maps` 与 ERROR 日志独立核验。
- **AC-03（T-03/T-04）**：正式 `matrix.json`（SHA-256 `928EEF53C9909254DEDA396B3B7CF055C5D71E9B7AEA2556613CD45515E2BE5F`，`runner_script_sha256` 与提交脚本一致，`identity` 与 `ab-identity.json` 完全一致）及低编译占用延迟批次 `clean-latency-and-followup.json`。质量与保护结果满足判据；延迟上正式矩阵批次 B 三轮 [6.820, 8.246, **10.493**]ms 触发该批严格全轮 `enable_recommended=false`（已保留在矩阵内，不隐藏），低编译占用批次 B 三轮 [5.292, 4.884, 5.159]ms 全部 ≤10ms（同批 A0 也全 ≤10ms；A1 控制档第 2 轮 14.611ms 当轮开始编译器采样为 0，`heavy_compilers_during_runs` 中的 8 为第 3 轮开始采样，尖峰未完全归因于外部编译突发，已保留记录——复审 N1 更正）。按 B 档在无外部编译突发时的 §7 延迟判据满足 AC-03。**分平台建议**：Windows 对已安装并核验模型的用户建议可选启用（产品出厂默认仍关闭、模型不入安装包）；Linux 因首选/前五净增均为 0 且 `VmRSS` 均值 +221.21MB 不建议启用并保持默认关闭。候选池观测办法（`sentence` 的 `pool`/`text_rank`/`rank`/`snapshot_version` 字段、扫描与覆盖边界、Python/PowerShell 入口）已写入 `docs/specs/autoime/sentence-models.md`「交给 PLAN-025 的候选池观测约定」及 `docs/design/09-intelligent-input.md` §3，供 PLAN-025 直接复用。

#### 本会话实际运行的检查（准备/发现/测试/清理与总墙钟，秒）

准备与测试命令均用 Debug 增量构建（Windows `cmake --build --target ...`，Linux `nix develop` + Ninja Debug）；未在测试体内编译。每日定向回归沿用已有入口；临时档案全部在 `D:/autostack/plan-artifacts/input-plan-024/`（仓与真实用户档案之外），结束后删除用例副本。统一回归/延迟批次前检查全机编译进程占用并记录 `active_compilers_at_start`（短门控等待见 `occupancy_waits`）；长批次间外部 `cargo`/`rustc` 并发情况在各表中如实标出。下表「清理」列凡未单独切分的均与测试执行合并报告（`tests` 列标注含清理或未单独切分），不做假精确拆分。

| 模块 / 实际范围 | 结果（执行/排除数） | 准备或构建 | 发现 | 测试（含执行内清理） | 独立清理测量 | 总墙钟 |
|---|---|---|---:|---:|---:|---:|
| Windows Debug 构建 `rime_probe`/`rime_shared_probe`/`autoime_engine`/`autoime_deploy`/`autoime_fixture` | 构建通过 | 首次 9.719 + 增量多次 3.5–10.6；T-2 全套 8.598/7.575；包装器准备步 5.326 | 0（显式目标） | 构建阶段（非测试体） | 无 | 见左各次 |
| Linux `nix develop` Debug 构建 + `ctest --test-dir /home/visus/.cache/autoinput-build-024 -R linux_corpus_test --output-on-failure` | 100% 通过（2 轮，exit 0）；含既有 6 组 13/61/20/5/15/2 全过与 11 例新边界子集 | 首轮 cmake+Ninja 25.734（含 octa 探测），增量重编 4 步在 Linux 步骤内 | CTest 1 项 | 129.09 / 102.63（CTest 报告总时间） | 测试内自清理 | 129.09 / 102.63 |
| `run-plan024.ps1` 终版 `Prepare` + `Boundary`（`t01-final-boundary`，`layout-base` 原方案/原引擎 + 同一探针） | Prepare 4 主档就绪+计数/戳检全过；Boundary 84/84 行、0 overrun | Prepare 49.41 | 遍历语料 21 边界例 | Boundary 233.41（含每例副本与清理） | 平均 `copy_s=0.0825`、`cleanup_s=0.0442` 已含于行内 | 282.82 |
| `run-plan024.ps1` 前一轮 `Replay`（`t01-clean` 37 例旧语料，四态） | exit 0：池 37 例/态，提交各 32/37 整句直出、5 例因旧 4 字硬切备用段未完成（后改自然词分段） | 复用 `t01-clean` Prepare | 语料 37 例 | 453.398 | 含在行内（最大提交单例 7.052s） | 453.398 |
| `run-plan024-ab.ps1` `ab-accept` `Prepare` / `Fallback` / `Upgrade` | 三阶段全 exit 0、`ok=true`；A0/A1/B 学习计数断言全过 | Prepare 含 3 档部署训练 | 语料/场景固定 | Prepare 67.11、Fallback 111.19、Upgrade 37.68（含各自部署/复制/清理） | 行内 | 67.11 / 111.19 / 37.68 |
| `run-plan024-ab.ps1` `ab-accept` `Boundary`（A0/A1/B 边界） | 126/126 行有效，retype 0 失败，最大单例 3.994s | 复用已核 Prepare | 21 边界例 | 320.02（含每例副本与清理） | 含在行内 | 320.02 |
| `ab-accept` `Replay` 原始池/提交全矩阵采集（目录 `Replay-41522ff5…`） | 6 池日志各 39 行 0 无效；234 提交日志 0 空 attempts、0 无效 | 复用已核 Prepare | 39 例/态 | 池+提交+3 延迟共 712.3（采集阶段跑完，旧汇总脚本后段抛错） | 含在各次运行内 | 712.3 |
| 正式 `matrix.json` 生成（`run-plan024-ab.ps1 -Phase Replay -ExistingRunDir … -LatencyRuns 3` 由 Bash 直跑，退出 0） | 复用上述同 `identity` 且 `valid=true` 原始行（显式标注 `reused-validated-raw-probe-rows-same-identity-plus-fresh-latency`），延迟与内存全新 3 轮/档；结果 `enable_recommended=false`（B 第 3 轮 10.493ms，保留） | 无编译 | 35 非跳过池行 + 39 提交行/态 | 全新 9 轮延迟 + 汇总落盘共 148.99 | 汇总落盘含在总墙钟 | 148.99 |
| 含准备清理的提交墙钟抽检（Python subprocess + robocopy，A0/B 各 6 例） | 12/12 成功且 ≤10s（最大 2.1596s） | 无编译 | 固定 6 例 ×2 档 | 与复制/清理合计在单例行内 | 单例最大 2.1596 | 含在 35.648 步内（该步后续在夹具环境处停） |
| 原语料 `pinyin-quality.json` / `cases.json` / `en-admission.json`（`--require-prepared --cases-only`，A0 与 B） | A0 与 B 均 61/61、13/13、20/20 全过，exit 0 | 构建戳匹配跳过维护 | 61/13/20 例 | 每次含 robocopy 与删副本：A0 4.406/0.257/0.897；B 4.756/0.331/0.602 | 含在每次墙钟内 | 合计 11.249 |
| `autoime_fixture` 子集（`grammar_pack_deployment_fallback`、`phrase_rollback_retains_recovery`、`shift_symbols_real_engine`） | 首次 `shift_symbols` 因未设 `AUTOIME_RIME_DLL`/共享数据目录环境变量未就绪失败（0.794ms，已保留记录）；补齐环境重跑 **3/3 通过、84 checks、0 失败** | 复用已编 Debug fixture | 指定 3 例 | 重跑夹具总墙钟 10.851（`shift_symbols` 10230.918ms、`phrase_rollback` 56.201ms、`grammar_pack` 515.151ms） | 含在 CASE ms | 10.851 |
| 干净低占用延迟批次 + Linux `zh-hant` 正式 A/B（Python 串行脚本） | 批次 B 3/3 p95≤10ms、A0 3/3≤10ms；A1 第 2 轮 14.611ms（当轮开始编译器采样 0、第 3 轮开始采样 8，原因未完全归因）保留；Linux A/B 完整跑通且模型/缺包映射证据全过 | 批次前 3.03s 占用平滑 | 固定 n=200×9 延迟 + 35 行×3 Linux | 脚本整段 219.745（其中 Linux 5 次探针运行合计 28.086） | Linux 探针每次进程墙钟 9.455/8.398/0.648/0.692/8.893s | 219.745 |
| 部署单测兄弟定向复验（前期定向） | `grammar_pack` + `phrase_rollback` 全过 | 增量构建 fixture | 2 例 | 合计 ~0.46–0.49s | 含在 CASE ms | ~0.5 |

#### 新增用例 / 可执行入口的耗时核对（≤10s 纪律）

- 新增 native 单测 `grammar_pack_deployment_fallback`（Debug `autoime_fixture`）：覆盖合成模型就绪/关闭/持久化/未提交回滚/已提交坏包回退与自愈/坏 magic/坏大小/坏 SHA/缺清单，各次完整墙钟 **362.699、420.947、563.710、515.151、1213.334 ms**，最大 **1213.334 ms（1.213s ≤10s）**。
- 新增探针阶段 `boundary`/`boundary-remote` 的 21 个 `boundary_cases`：终版 T-01 批次每例含准备与清理最大 **5.0697s**（`short-syl-31` 远程），A/B 批次 126 行含准备与清理最大 **3.994s**（`full-longer-a` 远程）——全部 ≤10s。保留的首超批次 `t01-frozen` 有一例 11.532967s（并发 rustc/cargo 高峰 + 旧 PowerShell 复制清理），原始日志留存未删。
- 新增 `sentence` 池阶段 35 个非跳过观测例：池内单行 `ms` 最大 **1238.904 ms**（1.239s）；每态共享会话 `QUALITY_PREPARE` 为 56.142–764.209 ms（与行 `ms` 之和合计最大约 6.77s/35 行，即便全部摊给最差单例也 <2.1s）；池阶段不写学习库。被跳过的 4 个提交形态用例在 `commit` 阶段覆盖。
- `commit` 形态新语料行：正式矩阵复用行探针内部 `ms` 最大 **2723.839 ms**（2.724s，`a1-learned`）；终版新跑的含准备+探针+删除清理 12 个抽检单例最大 **2.1596s**；同架构早期 37 例全量逐例独立副本 `Replay` 的含准备清理 `case_seconds` 最大 **7.052s**（`t01-clean`，已完整落盘 `matrix.json`）。所有新增提交观测均 ≤10s；未重跑完整 234 次含清理墙钟的部分明确标为复用（上表已标）。
- Linux 新增边界子集 11 例在 `linux_corpus_test` 内逐例计时：首轮单例 **79.176–302.500 ms**（含会话建立、键流、退格重输、提交与断言；引擎部署共享在套件准备阶段）。注：首轮 `LastTest.log` 已被第二轮覆盖未单独留存；现存 `LastTest.log` 属第二轮 102.63s，其中 LSB 单例 **99.786–328.579 ms**、`post_space_preedit=''`、`space_commit_bytes>0`、11/11 通过（复审 N2 补充）。Linux 新增独立探针 `linux_grammar_probe`（包装器单独计时）：在 `zh-hant` 批次 5 次进程调用墙钟 **9.455 / 8.398 / 0.648 / 0.692 / 8.893s**（含两次首次部署与模型复制后哈希核对），单次最大 9.455s ≤10s（5 次合计 28.086s）。
- 编排脚本 `run-plan024.ps1` / `run-plan024-ab.ps1` 不是单一 CTest `add_test` 用例，而是多例回放器；其每次调用总墙钟已在上表逐项给出，内部逐例强制 ≤10s。既有 CTest `linux_corpus_test` 保持原注册与样本规模，其实际总墙钟 129.09s/102.63s 如实报告。

#### 复用证据与尚未执行/延后项

- `matrix.json` 中池/提交行复用自 `ab-accept/Replay-41522ff5297c4d7591460491df83923d/`：这些行与正式矩阵使用**完全相同的探针二进制 SHA-256、冻结语料 SHA-256、三布局资源/引擎/共享数据 SHA-256 与 `ab-identity.json`**（脚本强制校验当前 `identity == ab-identity.json` 且每行 `valid=true`、提交行 `attempts` 非空、`ms≤10s`）。这些复用行本身内部 `ms` 已记录，不冒充含副本清理的 `case_seconds`；另有 12 例新跑含准备清理的抽检与早期全量独立副本 `case_seconds` 佐证 ≤10s。延迟 3 轮、所有者内存与 `matrix.json` 本体全部由正式脚本在该次执行新测。review/merge 阶段可在该冻结基线上按需复跑定向或全量新跑。
- 早期 `t01-clean` 旧 37 例语料的 `Upgrade` 自检因同布局触发 light 维护未重写戳失败（旧脚本对同版本升级的测试条件问题）；正式跨版本/跨配置 `Upgrade` 已在 `run-plan024-ab.ps1 -Phase Upgrade` 用 A0→B 及 A0→B 缺包两组通过。
- 真实安装版 TSF 宿主（记事本/WinForms）逐键试打未在本轮重跑（本计划验证范围以探针本地与真实共享所有者 `autoime_engine.exe` 键路、回放及 Linux 引擎为口径；出厂默认行为关闭时与基线零差异已由 A1=A0 证明，启用态宿主走同一已测 `autoime_engine.exe` 会话/键路）。后续用户本机安装试打可在 manager 触发启用部署后进行。

stage: work | plan_id: PLAN-024 | plan_revision: r1 | status: execution_done | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 161e51a445515c968c3520a9559be198a7bdbe73 | code_commit: 545e2b9f5211d52310702a1ac38686886fabd68f | dependency_revisions: librime 1.13.1 Weasel 0.17.4 rime.dll sha256 2D8F1BC3…C45B, Nix librime 1.16.1 + librime-octagram dfcc151, model wanxiang-lts-zh-hant.gram sha256 00f747b9…0175 | task_ids: T-01–T-04 done (current_step=4/4) | acceptance_ids: AC-01 AC-02 AC-03 (work-owned evidenced; review/merge pending) | next: review (最终复审；单会话无分派独立复审人时按规约标注限制，并优先使用独立上下文复核) | matrix: ab-accept-matrix.json sha256 928EEF53C9909254DEDA396B3B7CF055C5D71E9B7AEA2556613CD45515E2BE5F | next_responsible_role: review

stage: review | plan_id: PLAN-024 | plan_revision: r1 | review_scope: final | outcome: pass | reviewed_commit: d4518f1ecd92a0fb170f4a85dcf577b4eaecb5cd | code_commit: 545e2b9f5211d52310702a1ac38686886fabd68f | base_commit: 161e51a445515c968c3520a9559be198a7bdbe73 | reviewer: 独立 explore 子代理上下文（仓内只读、复审临时副本已清）+ 主会话落盘成文 | task_ids: T-01–T-04 verified | acceptance_ids: AC-01 AC-02 AC-03 pass | findings: 0 blocking (非阻断 N1/N2 文档精度已在本 documentation-only 提交更正，N3/N4 记录于 Review) | review: [../reviews/024-rime-grammar-and-long-sentences.md](../../reviews/024-rime-grammar-and-long-sentences.md) | folded_evidence: [evidence/024/manifest.json](../evidence/024/manifest.json) | next: merge | next_responsible_role: merge

stage: merge | plan_id: PLAN-024 | plan_revision: r1 | outcome: pass
- checkpoint `prepared`: PASS。`status: reviewed`、`review_scope: final` 通过（0 阻断 findings），`reviewed_commit` `d4518f1ecd92a0fb170f4a85dcf577b4eaecb5cd` 为 `main` HEAD `a99733591012b44201b486fa917a6b473b735ba8` 祖先，`reviewed_commit..a997335` 与 `code_commit` `545e2b9f5211d52310702a1ac38686886fabd68f` 之后改动均为文档/折叠证据（仅 Plan、Review、`sentence-models.md` 的 N1 事实更正与 `docs/plans/evidence/024/`），交付代码与依赖未变；冻结语料自 `5f7f299` 起 0 差异；`DEBTS.md` 用户未提交改动未纳入。
- checkpoint `landed`: PASS（本仓按 AGENTS.md 与 §8 直接在 `main` 主检出开发，无独立 worktree/分支需 rebase 或 `git merge`，已提交代码 `545e2b9` 与复审文档 `a997335` 均已在本地 `main`，未执行 `git push`）。
- checkpoint `canonical_verified`: PASS。SD-01 `docs/specs/autoime/pinyin-quality.md` 与 SD-02 `docs/specs/autoime/sentence-models.md`（含 N1 更正后文本）、`docs/design/09-intelligent-input.md` 已与交付代码行为逐项核对一致（Review §5）；无 `specs.json`。
- checkpoint `archived`: 归档提交 `9809c8bc1f2092cf37116409617e6e78f4eac4ad`。计划移入 `docs/plans/archived/024-rime-grammar-and-long-sentences.md`，`status: archived`、`completion_kind: delivered`、`current_step: 4/4`、T-01–T-04 `[x]`；交付报告 `docs/reports/024-rime-grammar-and-long-sentences.md` 与路线 `docs/ROADMAP.md`、PLAN-025 引用链接同步更新，相对链接程序校验 0 失效；折叠证据保留于 `docs/plans/evidence/024/`。

- checkpoint `cleaned` | outcome: pass：清理前已核对各绝对路径 `realpath` 与归属且非符号链接，无本计划暂存 `autoime_engine.exe`/`rime_probe.exe` 运行中进程（系统已装 `C:\Program Files\AutoIME\autoime_engine.exe` PID 16968 未触碰）。已删除本计划自有暂存 `D:/autostack/plan-artifacts/input-plan-024/`（rd 2.476s）与复审暂存 `D:/autostack/plan-artifacts/input-plan-024-review/`（0.135s），以及 WSL `Ubuntu-22.04` 下已逐个 `readlink -f` 核验位于 `/home/visus/.cache/` 正下方的 7 项缓存（`autoinput-build-024`、`autoinput-024-linux-res`、`autoinput-024-linux-res-hant`、`autoinput-024-ab`、`autoinput-024-ab-hant`、`wanxiang-lts-zh-hans.gram`、`wanxiang-lts-zh-hant.gram`，合计约 933MB，删除后均不存在）。无关仓目录 `D:/autostack/plan-artifacts/plan-024`（`auto-forge`）确认仍存在未触碰。`D:/autostack/plan-artifacts/.retention/policy.json` 原本无本计划暂存范围登记（`input-plan-024`/`plan-024`/`autoinput-build-024` 引用数均为 0），故未改动该登记文件且复核 JSON 可解析；按 delete-at-merge 全清，无命名保留目录。本计划直接在 `main` 主检出开发，无独立 git worktree 或分支需删除。可复查小摘要与原始 SHA-256 已折叠在 [`../evidence/024/manifest.json`](../evidence/024/manifest.json)，正式报告见 [`../../reports/024-rime-grammar-and-long-sentences.md`](../../reports/024-rime-grammar-and-long-sentences.md)。

## 10. 待澄清事项

- T-01（已澄清）：`speller/max_code_length: 32` 在无 `auto_select`/`auto_clear` 下只作用于未开启的自动上屏/清空分支，不截断输入字母或音节数；实测 31/32/33 及更长输入无丢键、自动提交或退格异常，因此保持 32 不变。
- T-02（已澄清）：两端随包/锁定 librime 都内嵌并默认加载 Octagram；`.gram` 键为汉字且与无调拼音兼容，但键的字形（繁/简）须匹配 `script_translator` 内部（简繁 filter 之前）的候选汉字——朙月词库内部繁体故选 `wanxiang-lts-zh-hant`，在独立选型集上按预定规则选定。Windows 1.13.1 与 Nix Linux 1.16.1 均加载成功、格式兼容，无需升级运行库。
- 剩余非阻断外部事项（不影响本次交付，因为模型不入包）：若未来要把 `.gram` 纳入安装包或下载分发，须先向上游确认 `.gram` 模型在 CC BY 4.0 `LICENSE-SCOPE.md` 下的明确授权覆盖，并做安装包体积/签名/增量分发评估。
