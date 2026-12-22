# PLAN-024 Rime 万象语法模型与长句组词 交付报告

2026-12-23，PLAN-024（`plan_revision: 1`，T-01–T-04 4/4）在 AutoInput `main` 主检出（`D:/autostack/auto-input`）交付归档，交付性质 `completion_kind: delivered`。

- [归档计划（含逐项 work/merge 记录）](../plans/archived/024-rime-grammar-and-long-sentences.md) · [正式最终复审（pass，0 阻断 findings）](../reviews/024-rime-grammar-and-long-sentences.md)
- 规范：SD-01 [拼音质量](../specs/autoime/pinyin-quality.md)（增量引用）与 SD-02 [可选语法模型与长句组句](../specs/autoime/sentence-models.md)（新规范） · [智能输入设计](../design/09-intelligent-input.md) · [路线](../ROADMAP.md)
- [仓内折叠证据包索引（原始 SHA-256 与小 JSON 摘要）](../plans/evidence/024/manifest.json)

## 1. 交付范围与提交身份

| 身份 | 提交 / 值 |
|---|---|
| `base_commit` | `161e51a445515c968c3520a9559be198a7bdbe73` |
| 冻结长句验收集提交 | `5f7f2994e4e8cc1b56e0b8f8601b8d90d4b044ad`（`shared/tests/long-sentences.json`，39 `cases` + 21 `boundary_cases`，此后 0 改动） |
| 选模固化提交 | `c23a51582f690791fa5c57d005d61ce35bd37952`（锁定 `zh-hant` 模型与独立选型集 `shared/tests/grammar-selection.json`） |
| `code_commit` | `545e2b9f5211d52310702a1ac38686886fabd68f` |
| `reviewed_commit` | `d4518f1ecd92a0fb170f4a85dcf577b4eaecb5cd` |
| 复审落盘（documentation-only） | `a99733591012b44201b486fa917a6b473b735ba8`（其后仅文档/归档/证据提交，交付代码未变） |

交付内容：

- **可选模型清单**：`shared/resources/grammar-model.json`（777 B，SHA-256 `55AE266A5C1D1685877AFA7F205BF23E345C3F88A15DA41544EDDB5284364CD8`），锁定上游万象 LTS `wanxiang-lts-zh-hant.gram`（384,967,724 字节，SHA-256 `00f747b9b0df1867e638244b599c2dd2faf394c2986b07748440a4a5d9c10175`，GitHub 资产更新于 `2026-12-22T09:07:49Z`，digest 与 GitHub API 核对一致）。
- **许可与分发边界**：上游根 `LICENSE` 为 CC BY 4.0，但 `LICENSE-SCOPE.md` 未逐名点出 `.gram` 模型文件，故清单设 `redistribute_in_installer: false`：`.gram` **不进入 git、不进入安装包**，只随包分发清单 JSON 与代码/文档。Windows `linux/CMakeLists.txt` 与安装暂存均只安装 `grammar-model.json`（Linux `install` 同步加入清单）。
- **方案配置**：`autoime_pinyin.schema.yaml` 升至 0.3.5（7243 B，SHA-256 `CDC197DE35B01DA91B2B17B356E4BB03E84B58227D44AE59E842B8460ADF20A3`），末尾在 `grammar` 下加嵌套可选补丁 `__patch: - autoime_grammar:/?`。默认不产出 `language`，且不抑制根级 `autoime_pinyin.custom.yaml` 自动补丁（A1 关闭态与 A0 原版池 0 差异实证）。`speller/max_code_length: 32` 保持不改（实测未开启 `auto_select`/`auto_clear` 时不截断字母/音节）。
- **部署与回退（`windows/ime/deployment.cpp` 等）**：`InspectGrammarPack` 单次流式核验文件大小 + 17 字节 `Rime::Grammar/1.0` 头 + BCrypt SHA-256；五态 `disabled`/`ready`/`missing`/`corrupt`/`unsupported` 及细分 `detail`；管理 `autoime_grammar.yaml`（仅 `ready` 写入已核验模型绝对路径词干与上游固定参数，其它态删除；纳入用户 YAML 构建戳）与 `.autoime-grammar-source`（非 YAML 持久启停意图，随 `Prepare` 暂存/备份、`Rollback` 恢复或删除，不进构建戳）。`status.version` 混入 `grammar_yaml` 字节，切换必走非 `unchanged` 路径并清 `build/`。env 优先级：`AUTOIME_GRAMMAR_ENABLE=0` 关、`ENABLE=1` 或 `MODEL` 非空开（`MODEL` 支持文件路径或含清单 `file_name` 的目录），env 均无则用持久意图——用户/管理侧设一次 env 跑 `autoime_deploy.exe` 即可持久化，宿主平时无需带 env。回退态引擎 `ready=1, fallback=0`、方案回 `autoime_pinyin`、学习库不动。`deploy_main.cpp` 输出 `grammar_state`/`grammar_detail`。
- **探针、脚本与测试**：`quality_cases.cpp` 新增本地/远程 `boundary`（含退格重输、空格提交、分词 Esc、不学习排空）与 `sentence`（本地只读候选池：输出 `first`/`top5`/`text_rank`/`rank`/`pool`（≤20 项）/`snapshot_version`/`ms`/工作集）；`key_router_test.cpp` 新增 `grammar_pack_deployment_fallback`（30 checks）；Linux `linux_corpus_test.cpp` 增加 11 例边界子集，新增独立探针 `linux_grammar_probe`（不注册进正式 `add_test`）；新增可复跑编排脚本 `windows/ime/tests/run-plan024.ps1` 与 `run-plan024-ab.ps1`（测试体无隐式编译，robocopy `/COPY:DAT /DCOPY:DAT` 保留构建戳 mtime）。
- **交予 PLAN-025 的基线与观测接口**：冻结语料 `long-sentences.json`、独立选型集 `grammar-selection.json`（25 主样本与验收集键/目标 0 重叠）、`sentence` 阶段的 `text_rank`（目标文字名次）与 `rank`（覆盖输入名次）区分及扫描/翻页边界，已写入 SD-02 与 `docs/design/09-intelligent-input.md` §3。

## 2. 模块事实与选模结论（T-02）

- Windows 随包 `rime.dll` 1.13.1（SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`）与 Linux Nix `librime` 1.16.1（含 `librime-octagram` rev `dfcc151`）均内嵌 `octagram` 且默认模块表已含它（Windows `['default','lua','octagram','predict']`、Linux `['default','lua','octagram']`），默认注册 `grammar` 组件；未设 `grammar/language` 时 `db_` 为空、`Poet` 走 BeamSearch。因此对照组 A=默认模块且不设 `language`，B=同代码同词库仅加经核验的 `grammar/language` 与固定上游参数。
- **内部字形根因**：librime `Octagram` 在 `simplifier`（朙月 `t2s`）之前用 `entry->text` 汉字查 `.gram`；朙月 `luna_pinyin.dict.yaml` 内部是繁体（「項目」「自動」有，「项目」0 条），上游万象简体词库内部是简体（配 `s2t`、上游默认 `zh-hans`）。故本仓配朙月系词库须用 `zh-hant`。
- 固定上游默认参数（`collocation_max_length: 6, collocation_min_length: 2, collocation_penalty: -14, non_collocation_penalty: -6, weak_collocation_penalty: -100, rear_penalty: -18`，未调参）在独立选型集 25 主样本上的预声明规则 `max main_top1 -> max main_top5 -> fewer protected fails -> b-hant` 结果：A1 首选/前五 15/25，B-`zh-hans` 17/25，B-`zh-hant` **19/25**，三者共享保护控制均 5/5。据此选定 `wanxiang-lts-zh-hant.gram`。汇总见 [`selection-summary.json`](../plans/evidence/024/selection-summary.json)。

## 3. 验收结果汇总（AC-01–AC-03）

最终复审由独立 `explore` 子代理上下文执行（仓内只读、与实施上下文隔离），结论 `pass`、0 阻断 findings；复审直接从矩阵 `states` 原始行重算了下表质量/保护/确认数字，并在隔离副本上做了新跑复核。

### AC-01 边界与长句基线 — PASS

- 终版 `t01-final-boundary`：84 行全过、`overruns=[]`，最大含复制/清理单例 **5.0697s**（`short-syl-31` 远程；复制 0.0503s + 探针 4.9826s + 清理 0.0366s）。所有行原始输入与键一致（本地）、无截断、零自动提交、退格重输一致、空格恰好提交 1 次无残余预编辑、分词 Esc 干净。
- A/B 验收批次 `Boundary`：126 行最大单例 **3.9943s**，机械不变量全过，A1（默认关闭）与 A0 的 `preedit`/`top1`/`space_text` 0 差异。
- 保留记录：早期 `t01-frozen` 有一例 `11.532967s`（外部 cargo/rustc 高峰 + 旧 PowerShell 复制清理），原始日志披露保留，已由同身份新证据替代。
- Linux 锁定 `nix develop`（librime 1.16.1）下 `ctest ... -R linux_corpus_test` 两轮 100% 通过（CTest 总时长 129.09s、102.63s），既有 13/61/20/5/15/2 六组全过，新增 11 例边界子集全过（第二轮现存 `LastTest.log` 单例 99.786–328.579ms，首轮记录 79.176–302.500ms 已注明日志覆盖情况；`post_space_preedit=''`、`space_commit_bytes>0`）。
- 复审新跑 B 副本 `boundary-remote` `full-33`（真实共享 `autoime_engine.exe` IPC）2.4591s 含复制清理通过。

### AC-02 真实加载、启停/缺包/坏包回退与升级 — PASS

- `ab-accept` `Prepare`（67.11s）：A0/A1/B 就绪，B `grammar_state=ready`/`verified`，学习计数与构建戳预检通过。`Fallback`（约 111s，`ok=true`）：B 日志 `gram_db.cc` 加载与双数组镜像各 1 条、A1 为 0，B 改变候选（`ls-disable-option`/`ls-meeting-plan`）；关闭、缺目录、缺文件、坏大小、坏哈希 5 种回退池与 A1 35 行完全一致、YAML 移除、学习计数保持、清 env 重启仍一致。`Upgrade`（37.68s，`ok=true`）：A0 旧学习档升级 B 启用与切缺模型回退均保持学习计数，`mohe_confirmations=1`、容器短语 1 次提交。
- 复审在副本上独立新跑确认：无 env 持久加载精确 `zh-hant` 模型并改变候选；1024B 坏模型部署回 `corrupt/model-size-mismatch`、`ready=1`，版本回退为 A1 版本且清 env 池与新鲜 A1 35 行 0 差异；目录模式 `MODEL=<目录>` 启用→清 env 探针命中目标→`ENABLE=0` 关闭全流程通过。

### AC-03 A/B 质量、保护、确认、延迟与分平台结论 — PASS（产品默认两端关闭）

- **质量与误改**：主评测 17 例（12 `long-sentence` + 5 `context-homophone`）首选 **12→13（净 +1）**、前五 **12→13（净 +1）**，得 `ls-disable-option`（首选从错句 `用户可以在设置礼冠比这个选项` 变为目标 `用户可以在设置里关闭这个选项`，`text_rank` 0→1），失 `[]`，误改 **0/12 = 0%**。另一首选变化 `ls-meeting-plan` 从 `这次会议讨论项目锦缎拍` 变为 `这次会议讨论项目进度按拍`，两侧目标 `这次会议讨论项目进度安排` 均未中（`text_rank` 均 0），已如实披露。全冷 35 例首选 28→29、前五 30→31。
- **保护与确认**：冷档/学习档保护新增失败均 **0**；`prot-jiu`「就」1→1、`prot-guo`「过」1→1、`zcbh`/`zlby` 1→1；A1 关闭池与 A0 完全一致（`a1_disabled_matches_a0_pool=true`）。提交成功率 A0/A1/B 冷档与学习档均 **39/39**；39 例确认次数总和 **64→57**，`ls-disable-option` 确认 **8→1**，增加确认的用例 0 个。
- **内存**：本地池进程均值工作集 A0 16.115MB → B 33.371MB（+17.26MB），均值峰值 22.414 → 39.025MB。干净批次共享所有者 RSS 最大约 A0 277.2 / A1 278.4 / B 277.4MB（峰值约 280.7–281.6MB），三档相近。

**§7 延迟全批次保留表**（`rime_shared_probe` 热键→快照 IPC 往返，n=200/轮，阈值 P95 ≤10ms）：

| 批次（证据文件） | A0 P95 (ms) | A1 P95 (ms) | B P95 (ms) | 判定与保留说明 |
|---|---|---|---|---|
| 正式矩阵批次 1（`ab-accept-matrix.json`，SHA-256 `928EEF53C9909254DEDA396B3B7CF055C5D71E9B7AEA2556613CD45515E2BE5F`） | 5.088 / 6.149 / 6.708 | 6.169 / 6.693 / 6.200 | 6.820 / 8.246 / **10.493** | B 第 3 轮超 10ms，`latency_all_pass=false`、矩阵 `enable_recommended=false` **原样保留未改**；A0 同期也较历史 ~3.4ms 上漂，存在全机基线尾延迟漂移 |
| 干净批次 2（`clean-latency-and-followup.json`，批次开始重型编译器 0 个） | 5.531 / 5.142 / 5.130 | 5.665 / **14.611** / 5.230 | **5.292 / 4.884 / 5.159** | **B 与 A0 三轮全部 ≤10ms**；A1 第 2 轮 14.611ms 尖峰保留（该轮开始编译器采样为 0，`[0,0,8]` 中 8 为第 3 轮开始采样；B 第 1 轮开始采样为 8 仍 5.292ms 通过），复审 N1 已更正原「当轮编译器 8」误述 |

**分平台结论**：

- **Windows**：在无外部编译突发批次满足 §7 三轮 P95 ≤10ms，质量/保护/误改/回退门槛均过，支持「**对已显式安装并核验模型的 Windows 用户可选启用**」的建议。但产品出厂方案与安装包默认**保持关闭**（不设 `language`、模型不入包），因为默认关闭时 A1 与原版 A0 池零差异，且争用机器上仍可能出现超 10ms 尾延迟尖峰。
- **Linux（Nix librime 1.16.1）**：正式 `zh-hant` A/B 中 B 全部 35 行 `/proc/self/maps` 映射精确模型（A 0 行），缺模型 B 无映射且有 `failed to load grammar database` ERROR 日志；主样本 17 例首选 13→13、前五 13→13（净 0/0），全冷 35 例首选 29→29、前五 30→30，保护回归 0；池查询均值 24.07→24.92ms，`VmRSS` 均值 **25.67→246.88MB（+221.21MB）**。净收益为 0 而内存代价约 +221MB，按 SD-02 判据 **Linux 不建议启用、保持默认关闭**。Linux 原始摘要见 [`linux-hant-ab-summary.json`](../plans/evidence/024/linux-hant-ab-summary.json)。

## 4. 测试会话、耗时与复用证据说明

机器占用纪律：测量前检查全机重型编译进程并做短时占用平滑，测试体内无编译（Debug 二进制增量预构建），所有探针与部署均在一次性隔离档案副本上运行（保护主档构建戳）。

| 测试/会话范围 | 实际结果 | 耗时与单例 ≤10s 核对 |
|---|---|---|
| `t01-final-boundary` `Prepare` / `Boundary` | `Prepare` 就绪、84 行全过 | `Prepare` 49.41s、`Boundary` 233.41s 整批；单例含复制清理最大 **5.0697s**（≤10s） |
| A/B `ab-accept` `Prepare` / `Fallback` / `Upgrade` / `Boundary` | 全过（`Fallback`/`Upgrade` `ok=true`） | 67.11s / 111.19s（或 110.837s 内部计）/ 37.68s（或 37.263s 内部计）/ 320.02s 整批；边界单例最大 **3.9943s** |
| 正式 `matrix.json` | 6 状态（A0/A1/B × 冷/学习）池+提交汇总，新跑 3 轮延迟与所有者内存 | 矩阵内延迟单轮约 15–17s（n=200 延迟测量会话，非单用例）；复用池单行 `ms` 最大 **1238.904ms**、复用提交行探针内部 `ms` 最大 **2723.839ms** |
| 新跑含 robocopy 复制+探针+清理抽检 | 12 例（A0/B 各 6）全部成功 | 单例最大 **2.1596s**（≤10s）；同架构早期 37 例全量逐例独立副本 `case_seconds` 最大 **7.052s** |
| 原语料 `--require-prepared --cases-only`（A0 与 B） | `pinyin-quality.json` 61/61、`cases.json` 13/13、`en-admission.json` 20/20 全过；复审新跑 B 61/61 | 既有正式语料保留原规模：每次含复制清理墙钟 A0 4.406/0.257/0.897s、B 4.756/0.331/0.602s（复审新跑 B 5.2837s） |
| 新增夹具 `grammar_pack_deployment_fallback` | 30 checks，0 失败；复审新跑进程墙钟 **0.7036s** | work 历次 362.699–1213.334ms，最大 **1.213s ≤10s** |
| 夹具子集环境失败与重跑 | 首次临时子集漏设 `AUTOIME_RIME_DLL`/`AUTOIME_RIME_SHARED_DATA_DIR` 致既有 `shift_symbols_real_engine` 未就绪失败（0.794ms，已保留记录）；补齐 `layout-b` 的 DLL/data 环境后 3/3 通过（84 checks） | 重跑 `grammar_pack` 515.151ms、既有 `phrase_rollback` 56.201ms、既有 `shift_symbols_real_engine` **10230.918ms**（既有正式用例含首次编译 base，保留原样报告，不受新例 10s 上限约束） |
| Linux `ctest -R linux_corpus_test` 两轮 + `linux_grammar_probe` 5 次 | CTest 两轮 100% 通过；Linux 探针 5 次均完成映射/回退断言 | CTest 整轮 129.09s / 102.63s（既有测试原规模）；LSB 新增单例 ≤0.33s；`linux_grammar_probe` 进程墙钟 **9.455 / 8.398 / 0.648 / 0.692 / 8.893s**（均 ≤10s） |
| 复审新跑池/远程边界（独立 `explore` 子代理） | A1 39 行、B 39 行池回放与远程 33 码边界均通过 | A1 会话总进程墙钟 **2.4154s**（含复制 0.1796s、清理 0.0169s 总 2.6120s）、B **2.7400s**（总 2.9654s）、远程边界总 **2.4591s** |

**复用证据说明**：正式 `matrix.json` 的 `evidence_mode` 明确为 `reused-validated-raw-probe-rows-same-identity-plus-fresh-latency`——池/提交行复用自 `ab-accept/Replay-41522ff5297c4d7591460491df83923d/`（210 行非跳过池、234 行提交全部 `valid=true`、提交 `attempts` 非空，日志时间晚于探针构建时间），与正式矩阵具有完全相同的探针二进制哈希（`4EA8D142…`）、脚本哈希（`7746DE54…`）、冻结语料哈希与三布局身份（`ab-identity.json`）；延迟 3 轮与所有者内存为该次全新测量。复用行只引用探针内部 `ms`，未冒充含副本清理墙钟，并由 12 例全新含复制清理抽检与早期全量 `case_seconds`（最大 7.052s）佐证单例预算。原始暂存目录已按 merge 清理规约删除，上述原始文件的 SHA-256 索引与小 JSON 摘要已折叠在 [`docs/plans/evidence/024/`](../plans/evidence/024/manifest.json)。

## 5. 剩余限制与后续事项

- **默认关闭的产品边界**：本次交付不改变终端用户开箱默认输入行为；`.gram` 模型不入 git 与安装包。若未来要将模型纳入安装包或提供下载分发，须先取得上游对 `.gram` 在 CC BY 4.0 `LICENSE-SCOPE.md` 下授权覆盖的明确确认，并评估包体积、签名与增量分发。
- **未覆盖宿主手工体验**：真实安装版 TSF 宿主（记事本/WinForms）启用态逐键试打未在本轮重跑（已覆盖本地引擎、真实共享所有者 `autoime_engine.exe` 键路与 Linux 引擎回放；默认关闭零差异已由 A1=A0 证明）。用户可在管理工具或部署环境设置 `AUTOIME_GRAMMAR_ENABLE=1` 与 `AUTOIME_GRAMMAR_MODEL` 后运行 `autoime_deploy.exe` 启用并手工体验。
- **复审非阻断加固备注（已记入 Review，留后续测试维护，不影响本次 AC）**：N3（`run-plan024-ab.ps1` 的 `-LatencyRuns 0` 调试分支会把内存写 0 且 `evidence_mode` 仍可能标 `fresh-full-run`，SD-02 已禁止其用于交付；`Remove-TreeFast` 未检查 `WaitForExit` 返回值）；N4（`quality_cases.cpp` 边界 `ok` 与 Linux LSB 的部分机械不变量目前是打印/外部核对，可进一步固化为硬断言；远程 `grammar_state()` 未赋值但当前无消费者）。
