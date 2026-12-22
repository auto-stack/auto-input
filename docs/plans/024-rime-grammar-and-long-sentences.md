---
plan_id: PLAN-024
status: executing
feature_name: Rime 万象语法模型与长句组词
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-22
plan_revision: 1
current_step: 1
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

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§3、§7、§8](../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[拼音质量规范](../specs/autoime/pinyin-quality.md)原先排除了整句模型。`shared/resources/autoime_pinyin.schema.yaml` 当前无独立语法模型，配置码长 32、页长 5。Windows 使用清单锁定的 1.13.1，Linux 1.16.1 见[设计](../design/08-auto-input-linux.md)。现有 `essay.txt` 参与排序，不能删掉后冒充对照。参考[万象数据](https://github.com/amzxyz/rime-wanxiang-data)。本计划不替换整套万象输入方案。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 在空档和固定学习档逐键记录 31、32、33 字母和更长的合法全拼、简拼、混输。追踪原始串、预编辑、截断、自动提交与候选覆盖。仅在证实存在阻断时调整边界，同时验证退格、分词和长词部署兼容。
2. 准备配对的上下文、目标、可接受同义项和保护样例。冻结评测集后再调参，调参集与验收集分离。记录硬件、DLL、方案、模型版本和摘要，按平台独立统计。至少记录候选池召回、首选和前五命中、原本正确却被改错的比例、更正次数、延迟和内存。
3. 建立可选资源清单、完整性检查、启停及重新部署回退。核验许可后才纳入分发。保持旧方案键、档案路径和原生学习库。Windows 按键往返 p95 沿用[共享引擎 §7](../design/07-auto-input-shared-engine.md#7-计时与实测证据)同口径 10 ms 上限，冷部署另计。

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
- [ ] T-02 依赖 T-01。探测 Windows/Linux 模块与模型，设计资源锁定、可选配置和 `windows/ime/deployment.cpp` 回退，验证 AC-02。
- [ ] T-03 依赖 T-02。接通 `shared/resources/autoime_pinyin.schema.yaml` 的可选语法配置和真实部署，执行 A/B、升级和原语料回归，覆盖 AC-01 至 AC-03。
- [ ] T-04 依赖 T-03。固化判据、基线身份与规范，向后续重排交付候选池观测办法，复核 AC-01 至 AC-03。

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

### 正式冻结集验收中间结果（ab-accept）

- `Prepare`（67.11s）通过：A0 原版部署 9.334s、A1 关闭 9.006s（资源版本 `r1fbf…`）、B `zh-hant` 启用 13.882s（`grammar_state=ready`、`grammar_detail=verified`、资源版本 `r…`，`autoime_grammar.yaml` 生成且编译后 `language:` 存在）；三档冷/学习档训练计数与四主档一次性副本构建戳预检全过。`ab-identity.json` 绑定冻结语料哈希、`c23a515` 清单哈希、`zh-hant` 模型 SHA-256、探针/共享探针哈希与三布局逐文件哈希。
- `Fallback`（111.19s，`ok=true`）通过：
  - 真实加载证据：B 的 `gram_db.cc` 日志有 `loading gram db`（1 处）与 `gram_db.cc` 双数组镜像加载行（1 处），`use grammar:` 存在、无 `failed to load grammar database`；A1 的 `gram_db` 加载行数为 0。B 的候选池相对 A1 在 `ls-disable-option`、`ls-meeting-plan` 两个基线错句上出现 `first`/`text_rank` 与 `top5` 变化（排除“配置已写但模型未用”）。
  - 回退重现 A：在已启用 B 的档案副本上分别执行关闭、缺模型目录、缺模型文件、坏大小（1024B -> `corrupt/model-size-mismatch`）、同大小同 magic 坏 SHA-256 稀疏文件（-> `corrupt/model-sha256-mismatch`），五种状态下 `deployment` 全部返回主方案 `ready`/`fallback=0`，移除 `autoime_grammar.yaml`、编译后 `language:` 消失、候选池与 A1 **全部 35 行 `first` 与 `text_rank` 完全一致**（`diff_ids=[]`），学习计数保持冷档预期。把已切到缺模型的档案在不带 `AUTOIME_GRAMMAR_ENABLE`/`MODEL` 环境变量的新进程中直接回放，池仍与 A1 完全一致（持久状态在无环境变量宿主中保持正确回退）。

T-01/T-02 已确认的中间事实：
- Windows 随包 `rime.dll` 1.13.1 的 `kDefaultModules` 实测为 `default,lua,octagram,predict`，Nix 锁定 `librime` 1.16.1 为 `default,lua,octagram`；两端默认已加载 Octagram 模块与 `grammar` 组件，未设 `grammar/language` 时 `db_` 为空且 `Poet` 走 BeamSearch。因此 A/B 单变量定为「仅 B 设置经核验的 `grammar/language` 与语法参数」，另以 `no-octagram` 模块列表作解释性参照。
- 模型选定简体 LTS `wanxiang-lts-zh-hans.gram`：383,997,996 字节，SHA-256 `f524299e34277883f36068ec2cd036bac91d16656c39f66279c91408aa0a742b`，与 GitHub API 资产摘要一致；文件头 17 字节 `Rime::Grammar/1.0`，建模键为汉字序列（脚本构建与 `Octagram::Query` 源码核实），与无调拼音兼容。许可边界：根许可 CC BY 4.0，`LICENSE-SCOPE.md` 未逐名点出 `.gram`，故 `redistribute_in_installer: false`，模型不入 git/安装包，只分发锁定清单与本地路径校验加载。
- `speller/max_code_length: 32` 源码仅作用于 `auto_select`/`auto_clear`（当前方案均未开启）；`t01-clean` 干净预备档上 `Prepare`（45.924s）与 `Boundary`（248.111s，84 个逐例独立副本行，每行含副本、本地或远程探针、所有者退出与删除清理）全部通过：最大单例墙钟 **4.287s**（≤10s）；本地 84/84 行 `raw_matches_keys=true`（31–79 字母、31–33 音节、简拼、全简混输全部完整保留）、退格后原始串长度精确等于 `字母数-退格数`、自动提交 0 次、`retype_matches_straight` 全部 true、空格提交恰好 1 次且残余预编辑为空；`segment_keys` 用例 Esc 后无组合无提交，`xi'an` 首选「西安」。本地与远程基线的预编辑、首选、空格上屏 0 差异，同构建基线/候选重复回放 0 差异。逐键 `ProcessKey`+`GetContext` 预热 p95：本地最大 6.838ms，远程全拼最长 5.838ms，极端 31–33 简拼/混输尾键远程单点最高 11.127ms（基线 A 自身的简拼长码开销，非截断；AC-03 的 10ms 门槛仍按 §7 标准 n=200 单键 IPC 口径另测）。
- Linux（WSL `nix develop` 锁定 librime 1.16.1、Debug、`/home/visus/.cache/autoinput-build-024`）：`ctest --test-dir <build> -R linux_corpus_test --output-on-failure` 129.09s 通过，既有 6 组全过（13/61/20/5/15/2）；新增 `long-sentences.json` 11 例边界子集 11/11 通过，逐例 79.176–302.500ms（含进程内会话建立、退格重输与提交清理；11 例共用一次引擎部署，部署在 `linux_corpus_test` 既有准备阶段），straight 与退格重输后预编辑逐例一致，空格一次提交，分词 Esc 取消干净。
- T-02 部署侧单测 `grammar_pack_deployment_fallback` 在 Debug `autoime_fixture` 通过：30 checks、362.699ms（≤10s），覆盖合成小模型+匹配清单正路径、启用/关闭持久化、未提交回滚恢复语法文件、已提交坏包持续回退及模型修复后无环境变量自动恢复、坏 magic/坏大小/坏 SHA-256/缺清单分类。T-02 完整真模型 V-02 与 Linux A/B 待 `t01-clean` 的 Replay/Upgrade 完成后在无并发回放的环境下执行。

### T-01 最终冻结与首超记录

- 语料最终冻结提交 `5f7f2994e4e8cc1b56e0b8f8601b8d90d4b044ad`（`shared/tests/long-sentences.json` 39 条 `cases` + 21 条 `boundary_cases`，新增 `jiu`/`guo` 独立保护例，长句备用 `steps` 改为自然词边界；冻结后不再改语料键流或目标）。前一轮同构语料（37 例 `cases`，`t01-clean`）已完成 `Prepare`（45.924s）、`Boundary`（248.111s，84 行最大单例 4.287s）和 `Replay`（453.398s：四态各 32/37 整句直出成功，其余 5 例均为整句未召回且旧 4 字硬切备用段中途未匹配；各态提交最大单例 7.052s，均 ≤10s）；其 `Upgrade` 因自检时基线与候选同布局触发 light 维护未重写戳而失败，正式升级在跨版本 A0→B 的 `run-plan024-ab.ps1 -Phase Upgrade` 中执行。
- 最终冻结语料首轮 `Boundary`（`t01-frozen`）保留首超结果：`candidate/boundary-remote/sylcount-32` `case_seconds=11.532967s`（>10s 失败，不隐藏）。当时另有其他 agent 的 `cargo test --release`（PID 15268/63144）、`cargo install typst-cli`（PID 71016）及多个 Python 测试并发，6+ 个 `rustc.exe` 活跃；该例探针内部 `QUALITY_PREPARE ms=1508.546`、用例行 `ms=2747.764`、日志文件活动跨度约 4.53s，说明大部分超出在探针外 PowerShell 复制/清理或进程等待。为此在脚本中补充 `copy_seconds`/`probe_seconds`/`cleanup_seconds` 与 `QUALITY_TEARDOWN` 分项计时，并把准备/清理原语从慢速 `Copy-Item`/`Remove-Item` 换成保留 NTFS 时间戳的 `robocopy /COPY:DAT`（实测整档复制 0.045s、build 时间戳 0 差异）和 `rd /s /q`（0.019s）。
- **修复后终版正式证据（T-01 关闭）**：在最终冻结语料哈希（提交 `5f7f299` 起未再改）和同一探针二进制上，`t01-final-boundary` 的 `Prepare` 49.41s 通过、`Boundary` 233.41s 通过：84 个逐例独立副本行（baseline/candidate × boundary/boundary-remote）`overruns=[]`，最大 `case_seconds` **5.0697s**（含副本、探针、所有者关闭与删除清理，≤10s），平均 `copy_seconds` 0.0825s、`cleanup_seconds` 0.0442s。原始首超日志仍保留于 `t01-frozen/Boundary-d81a18463bc34d0a9764125bf38b6412/`。Linux 侧锁定环境 CTest 复跑 102.63s 全过（`linux_corpus_test` 含 11 例新边界子集）。AC-01 满足，T-01 标记完成。

## 10. 待澄清事项

T-01 负责人核实码长真实语义。T-02 负责人固定适配无调拼音的模型版本、平台能力和可分发性。模块不兼容时先提交证据，运行库升级需另评兼容范围。
