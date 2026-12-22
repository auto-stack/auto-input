# PLAN-024 Rime 万象语法模型与长句组词 最终复审

- `review_scope`: `final`
- **Verdict**: `pass`（0 项阻断 findings；4 条非阻断记录/加固备注 N1–N4，其中 N1/N2 文档精度已在复审落盘时更正）
- **Plan / revision**: `PLAN-024`，`plan_revision: 1`（复审进入时 `status: execution_done`、`current_step: 4`、`total_steps: 4`）
- **Reviewer identity / limits**:
  - 最终复审检查由一个独立的 `explore` 子代理上下文执行（与实施主会话上下文隔离；工具策略只读仓内文件，未在 `D:/autostack/auto-input` 创建/修改/删除任何文件，未做任何 git 写操作，所有临时档案副本与日志均放在仓外 `D:/autostack/plan-artifacts/input-plan-024-review/` 且临时档案副本已清干净）。子代理完整原始结论另存其会话日志，本文件由主会话核对原始输出与证据后落盘成文。
  - 局限：复审未重跑全量 234 次含副本清理的提交矩阵（复用了同身份、原始哈希可核的池/提交行，并在隔离副本上做了新跑抽检与全量池重放），未重跑真实安装版 TSF 宿主（记事本/WinForms）逐键试打；Linux 侧复审通过核对原始探针日志、`/proc/self/maps` 记录、`ERROR` 日志与 `LastTest.log` 验证，未另跑一轮新 CTest（执行轮 102.63s 与首轮 129.09s 已在 work 实测）。
- **Worktree / branch**: `D:/autostack/auto-input`，分支 `main`（AutoInput 独立仓 main 直开发，无独立 Plan worktree）。
- **Commits**:
  - `base_commit`: `161e51a445515c968c3520a9559be198a7bdbe73`
  - `code_commit`: `545e2b9f5211d52310702a1ac38686886fabd68f`（`545e2b9..d4518f1` 只改 Plan §9 work 证据交接）
  - `reviewed_commit`: `d4518f1ecd92a0fb170f4a85dcf577b4eaecb5cd`（复审子代理进入与退出时 HEAD 均为该值；本 Review 与其后的归档/文档更正为 documentation-only 后代提交，`reviewed_commit` 保持不变）
- **工作区保护**: 复审进入与退出时 `git status --short` 均只有 ` M docs/plans/DEBTS.md`（用户未提交改动）；`git log 161e51a..HEAD -- docs/plans/DEBTS.md` 为空，本计划全程未暂存或提交 `DEBTS.md`。
- **Approved semantic baseline**: `plan_revision: 1`，§0–§7 合同文字与基线逐字一致（程序核对通过）；冻结语料 `shared/tests/long-sentences.json` 自冻结提交 `5f7f2994e4e8cc1b56e0b8f8601b8d90d4b044ad` 起 `git diff` 为空（39 `cases` + 21 `boundary_cases`）；选模固化提交 `c23a51582f690791fa5c57d005d61ce35bd37952` 的独立选型集 `shared/tests/grammar-selection.json` 25 主样本与验收集 `keys`、`target` 重叠均为 0。
- **Dependencies / identities**:
  - Windows `rime.dll` 1.13.1（Weasel 0.17.4，SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`）内嵌 `octagram`；Linux Nix `librime` 1.16.1 + `librime-octagram` rev `dfcc151` + rime-data 0.38.20231116。
  - 模型 `wanxiang-lts-zh-hant.gram`：384,967,724 字节，SHA-256 `00f747b9b0df1867e638244b599c2dd2faf394c2986b07748440a4a5d9c10175`；`redistribute_in_installer: false`，`.gram` 未入 git/安装包（`git ls-files` 无 `.gram`）。
  - 正式矩阵 SHA-256 `928EEF53C9909254DEDA396B3B7CF055C5D71E9B7AEA2556613CD45515E2BE5F`；`runner_script_sha256` = `7746DE54B2B16E68FC0B92EEA62DE4E4A451F78E3399C59CF89BC0A3E4B0705C`（与提交的 `windows/ime/tests/run-plan024-ab.ps1` 实测一致）；矩阵 `identity` 与 `ab-accept/ab-identity.json` 一致；探针 `rime_probe.exe` SHA-256 `4EA8D142FE01E9D40022C3271B7679C70352A1920656FEF840C848E7B89D287E`、共享探针 `AF7321F9…` 及三布局全部哈希文件当前核对 0 不匹配；复用原始行日志时间戳晚于探针构建时间且 `valid=true`。
  - 仓内折叠证据包（小 JSON 摘要 + 原始文件 SHA-256 索引，含身份、矩阵 summary、边界/回退/升级、Linux A/B、干净延迟批次、选型 summary、本次复审抽检 JSON）：[`../plans/evidence/024/manifest.json`](../plans/evidence/024/manifest.json)。

## 1. AC 验收映射（复审独立重算与定向新跑）

### AC-01 长句边界与冻结语料 — PASS

- 冻结语料未改，选型集与验收集无重叠；`speller/max_code_length: 32` 仅作用于未开启的 `auto_select`/`auto_clear`，保持不改有实测依据。
- 复用证据核验：终版 `t01-final-boundary` 84 行 `overruns=[]`，最大含复制/清理单例 **5.0697s**（`candidate/boundary-remote/short-syl-31`，复制 0.0503s + 探针 4.9826s + 清理 0.0366s），SHA-256 `5293C3FC…` 与 Plan 一致；所有行 `retype_matches_straight=true`、无自动提交、空格恰好提交 1 次且无残余预编辑、分词 Esc 干净，本地行 `raw_matches_keys=true`。A/B `Boundary` 126 行最大 **3.9943s**（`a0/boundary-remote/full-longer-a`），A1 关闭与 A0 的 `preedit`/`top1`/`space_text` 0 差异。早期 `t01-frozen` 一例 11.532967s 外部 cargo/rustc 并发尖峰已在 Plan 披露且有同身份新证据替代。
- 本次复审新跑：B 隔离副本 `boundary-remote --quality-case full-33` 启动真实共享所有者 `autoime_engine.exe`（`prepare ms=1657.908`），`raw_input=null`、`retype_matches_straight=true`、空格提交 1 次无残余预编辑；新鲜 A1/B 副本 `sentence` 35 个非跳过行名次与矩阵完全一致。
- Linux：现存 `LastTest.log`（第二轮 102.63s）核对 11/11 LSB 子集 `[PASS]`，`post_space_preedit=''`、`space_commit_bytes>0`，单例 99.786–328.579ms。

### AC-02 真实模型加载、启停/缺包/坏包回退与升级 — PASS

- 复用证据核验：`Fallback` `ok=true`（elapsed 110.837s，SHA-256 `7FF2049A…` 与 Plan 一致）：B `gram_db.cc` 加载 1 次/双数组镜像 1 条，A1 为 0；`disable`、`missing-dir`、`missing-file`、`bad-size`（`corrupt/model-size-mismatch`）、`bad-hash`（`corrupt/model-sha256-mismatch`）5 种回退均无 `autoime_grammar.yaml`、编译方案无 `language:`、候选池与 A1 完全一致，学习计数保持，清 env 重启仍一致。`Upgrade` `ok=true`（37.263s，SHA-256 `A87F3533…`）：A0 旧学习档升级 B 与切缺模型回退均保持学习计数，`mohe_confirmations=1`、容器短语 1 次提交。
- 本次复审新跑（全部在 robocopy 副本上，保留构建戳 mtime）：
  - B 副本清 env 持久加载精确模型 `wanxiang-lts-zh-hant.gram`（`gram_db.cc` 日志路径核对），`ls-disable-option` 首选变为目标（`text_rank` 0→1）；A1 0 次 gram 加载。
  - 1024B 假模型（带 magic）部署返回 `ready=1, fallback=0, grammar_state=corrupt, grammar_detail=model-size-mismatch`，YAML 删除、编译方案无 `language`、版本回退为 A1 版本 `r1fbf732939cbc4aa`；随后无 env 探针 35 行池与新鲜 A1 完全一致、0 gram 加载。
  - 目录输入 `AUTOIME_GRAMMAR_MODEL=<downloads 目录>` 启用得 `ready/verified`、YAML 写绝对路径词干，清 env 探针加载 `zh-hant` 并命中目标；再 `ENABLE=0` 部署恢复 `disabled` 并移除 YAML。
  - `autoime_fixture.exe grammar_pack_deployment_fallback`（30 checks：备份恢复/删除、未提交/已提交回滚、持久化、自愈、坏 magic/大小/SHA、缺清单）通过，完整进程墙钟 **0.703559s**。

### AC-03 A/B 质量/保护/确认、延迟内存与分平台建议 — PASS（默认保持关闭）

以下指标由复审直接从 `matrix.json` 的 `states` 原始行重算（非仅读 `summary`），与 Plan/spec 一致：

- 主评测 17 例（`long-sentence` 12 + `context-homophone` 5）首选 **12→13（净 +1）**、前五 **12→13（净 +1）**，得 `['ls-disable-option']`、失 `[]`，误改 **0/12 = 0%**。首选变化共 2 例：另一例 `ls-meeting-plan` 两侧均未中目标（`text_rank` 均 0，目标未达），已在 Plan 披露。全冷 35 例首选 28→29、前五 30→31。
- 保护回归：冷档与学习档均为 **0**（19 个冷保护 ID + 学习 `learn-mohe`）；提交成功率 A0/A1/B 冷档与学习档均 **39/39**；联合成功冷例确认次数总和 **64→57**，减少仅 `ls-disable-option`（8→1），增加 0 例；B 与 A0 提交差异仅 `ls-disable-option`。
- 默认关闭零影响：`a1_disabled_matches_a0_pool=true`，A1 与 A0 冷池 0 差异（首选 28→28、前五 30→30）。
- 延迟与 `enable_recommended=false` 的判定（明确回答复审提问）：正式矩阵批次 B 三轮 P95 `[6.820, 8.246, 10.493]`ms，第 3 轮真实超 10ms，`latency_all_pass=false` 与矩阵 `enable_recommended=false` 原样保留，未隐藏。干净批次新测 B 三轮 `[5.292, 4.884, 5.159]`ms（全部 ≤10ms，第 1 轮开始采样虽有 8 个编译器仍 5.292ms 通过）、A0 `[5.531, 5.142, 5.130]`ms，A1 第 2 轮 `[5.665, 14.611, 5.230]`ms 的 14.611ms 尖峰同样保留（`clean_batch2_strict_pass_all_labels_and_model_logs=false`）。SD-02 明确未满足延迟判据时产品默认保持关闭；本次交付**两个平台出厂默认均关闭**（方案不含 `language`、模型不入包、A1=A0 池），正面结论仅为「Windows 上已显式安装并核验模型的用户可选启用」的建议，并在 SD-02/设计中披露 10.493ms 尖峰与全机基线尾延迟上漂（A0 同期也从约 3.4ms 漂至 5.1–6.7ms）。该表述符合 Plan §5.2/§5.3、§7 测量方法与 SD-02，不构成默认开启。
- Linux：复审从原始 `/home/visus/.cache/autoinput-024-ab-hant/{a,b,b-missing}.log` 35 个非跳过行重算：主样本 17 例首选 13→13、前五 13→13（净 0/0），全冷 35 例 29→29、30→30，池保护 0 回归（Linux 探针为纯池回放，不含 `raw/segmented/cancel` 提交形态）；B 全部映射唯一 `wanxiang-lts-zh-hant.gram`，A 与缺包 B 映射 0，缺包 B 有 `failed to load grammar database` ERROR 日志；`VmRSS` 均值 25.67→246.88MB（+221.21MB）。净增 0 且内存代价约 +221MB，按 SD-02 得出 Linux 不建议启用、保持默认关闭的结论正确。
- 内存（Windows 本地池进程）：均值工作集 A0 16.115MB→B 33.371MB，均值峰值 22.414→39.025MB；干净批次共享所有者 RSS 最大约 277–278MB（峰值约 280.7–281.6MB），三档相近。

## 2. 本次复审实测命令、结果与耗时表

机器占用：复审开始、新鲜测试前、全部结束后全机 `cl.exe`/`rustc.exe`/`link.exe`/`msbuild.exe`/`cargo.exe` 计数均为 **0**。未启动编译或统一测试，产品测试全部使用现成 Debug 二进制。一个早于复审很久启动的系统既有 `autoime_engine.exe`（PID 16968）保持未动。

| 检查范围 | 结果与计数 | 复制/准备 (s) | 发现 (s) | 探针/测试 (s) | 清理 (s) | 总墙钟 (s) |
|---|---|---:|---:|---:|---:|---:|
| 新鲜 A1 副本 `sentence` 全 39 例（清 env，独立日志目录） | exit 0；39/39 valid（35 非跳过 + 4 skip）；0 gram 加载；`QUALITY_PREPARE ms=85.123`、teardown 0.597ms；行 `ms` 最大 121.729 | 0.1796 | 0（固定语料） | 2.4154（含准备/清理） | 0.0169 | **2.6120** |
| 新鲜 B 副本 `sentence` 全 39 例（无 env 持久启用） | exit 0；39/39 valid；1 次精确模型加载；`ls-disable-option` 首选命中目标；`ls-meeting-plan` 首选变化；保护池不变 | 0.2163 | 0 | 2.7400（含准备 450.304ms、清理 6.999ms） | 0.0091 | **2.9654** |
| 新鲜 B 副本 `boundary-remote --quality-case full-33` | exit 0；1/1 valid；真实共享所有者；raw 不截断、重输一致、空格 1 次提交无残余；行 `ms=543.576`、热键 P95 6.08ms | 0.1586 | 0 | 2.2841（含所有者准备） | 0.0164 | **2.4591** |
| 假模型坏包部署 + 清 env 池回退核对 | 部署 exit 0 `corrupt/model-size-mismatch`、`ready=1`；YAML 移除；35 行与新鲜 A1 差异 `[]`、0 gram 加载 | 0.3256 | 0 | 部署 14.5334 + 探针 2.4794 = 17.0128（部署进程非测试用例） | 批量清理已核 0 残留（未单例计时） | 部署步 14.859；探针步 2.4794 |
| 目录模式启用→无 env 探针→关闭部署 | 启用 `ready/verified`、探针命中目标并加载 `zh-hant`、关闭 `disabled` 且移除 YAML，exit 全 0 | 0.2337 + 0.1488 | 0 | 启用部署 10.9162 + 探针 0.6079 + 关闭部署 10.5321 | 批量清理已核 0 残留 | 启用步 11.1498；关闭步 10.6809；探针 0.6079 |
| `autoime_fixture.exe grammar_pack_deployment_fallback` | exit 0；30 checks 0 失败；`CASE ms=593.694` | 进程内合成 | 0 | 0.593694（含 setup/断言/清理） | 进程内自清理 | **0.703559**（完整进程墙钟） |
| 新鲜 B 副本 `--require-prepared --cases-only pinyin-quality.json`（启用模型态跑既有正式语料） | exit 0；61/61 通过 | 0.2254 | 0 | 5.0479 | 0.0104 | 5.2837（既有正式用例） |
| Python 静态/哈希/矩阵重算审计与 WSL 只读原始日志核对 | 全部 exit 0，数值如上 | 只读 | n/a | 单次 Bash 调用约 0.3–9s（首次 WSL 冷启动列表 18.255s 为只读枚举） | 无 | 每次调用 ≤18.3s（只读审计脚本） |

说明：表中 `autoime_deploy.exe` 是部署工具进程（含真实 Rime 全量编译，10–15s 为其正常工作耗时），不是新增 CTest/夹具测试用例；新增测试用例的单例耗时均满足 ≤10s（见下节）。

## 3. 测试纪律与新用例 ≤10s 审计

- **新增 `grammar_pack_deployment_fallback` 用例**：复审新跑完整进程墙钟 0.7036s；work 历次 362.699–1213.334ms，均 ≤10s。
- **新增 `boundary` / `boundary-remote` 用例（21 个语料条目）**：终版 84 行含复制/清理最大 5.0697s、A/B 126 行最大 3.9943s、复审新跑远程 33 码单例含复制清理 2.4591s，均 ≤10s。保留的首次并发尖峰 11.532967s（`t01-frozen`，外部 cargo/rustc 高峰 + 旧复制清理）已如实披露，原始记录未删且有同身份合格替代证据。
- **新增 `sentence` 池观测**：单行探针 `ms` 最大 1238.904ms；复审整会话 39 行含准备清理总进程墙钟仅 2.4154s（A1）/2.7400s（B）。
- **提交形态新语料行**：正式矩阵复用行探针内部 `ms` 最大 2723.839ms（210 行池 `ms` 最大 1238.904ms，210/210 与 234/234 `valid` 且提交行 `attempts` 非空）；新跑含复制+探针+清理抽检 12 例最大 2.1596s；同架构早期全量逐例独立副本 `case_seconds` 最大 7.052s。复用矩阵行只含探针内部 `ms` 不冒充含清理 `case_seconds`，Plan 与矩阵 `evidence_mode` 均已显式标注，复审认可该复用。
- **Linux 新增 11 例边界子集**：两轮单例均 ≤0.33s（第二轮现存 `LastTest.log` 99.786–328.579ms）；新增独立探针 `linux_grammar_probe` 未注册进 `add_test` 正式套件，5 次进程墙钟 9.455 / 8.398 / 0.648 / 0.692 / 8.893s 均 ≤10s。既有 `linux_corpus_test` 保持原注册与原样本规模，两轮总时长 129.09s/102.63s 如实报告。
- **夹具环境失败披露**：work 首次 3 例夹具子集未设 `AUTOIME_RIME_DLL`/`AUTOIME_RIME_SHARED_DATA_DIR` 导致既有 `shift_symbols_real_engine` 未就绪失败（0.794ms），补齐环境后 3/3 通过；既有 `shift_symbols_real_engine` 重跑 10230.918ms 属既有正式用例保留原规模（含首次 base 编译），新用例 `grammar_pack` 在该次为 515.151ms。所有失败与尖峰记录均保留。
- **脚本纪律**：`run-plan024.ps1` 与 `run-plan024-ab.ps1` 测试体、辅助函数与恢复分支均无隐式编译；只调用预构建二进制与 `robocopy`（`/COPY:DAT /DCOPY:DAT` 保留 mtime，`rc>=8` 判失败）和受 `RunRoot` 前缀严格约束的清理。正式矩阵用 `-LatencyRuns 3` 新测延迟与所有者内存。

## 4. Findings 与非阻断备注/残余风险

**阻断 findings：0。**

非阻断备注（不推翻 AC 证据，处理如下）：

- **N1（已在本复审文档提交中更正）**：`sentence-models.md:319` 与 Plan §9 原先把 A1 干净批次第 2 轮 14.611ms 尖峰归因于「当轮开始并发编译器跳到 8」。原始 `clean-latency-and-followup.json` 中第 2 轮 `heavy_compilers_at_start=0`，`8` 是第 3 轮开始采样（B 第 1 轮开始采样同为 8 仍 5.292ms 通过）。已将 `sentence-models.md` 与 Plan §9 相关三处措辞更正为「当轮开始采样 0、第 3 轮开始采样 8，尖峰未完全归因于外部编译突发并保留记录」。B 的 P95 实测值与 AC-03 结论不受影响。
- **N2（已补充可追溯说明）**：Plan §9 引用的 Linux 首轮 `129.09s` 与 LSB `79.176–302.500ms` 来自首轮当轮输出，首轮 `LastTest.log` 已被第二轮覆盖。已在 Plan §9 注明现存 `LastTest.log` 属第二轮（102.63s，LSB 99.786–328.579ms、11/11 通过、`post_space_preedit=''`、`space_commit_bytes>0`），两轮均远低于 10s 新例上限。
- **N3（保留为非阻断加固项，留后续脚本维护）**：`run-plan024-ab.ps1:661-677` 在 `-LatencyRuns 0` 调试分支把所有者内存写 `0.0`，而 `:853` 的 `evidence_mode` 只按 `-ExistingRunDir` 判定——若不带 `-ExistingRunDir` 使用 `-LatencyRuns 0`，输出会被标成 `fresh-full-run` 但内存为 0。SD-02 已明确该调试分支仅供离线调试、禁止交付使用，正式矩阵用的是 `-LatencyRuns 3` 且内存/墙钟字段均真实非零。另 `Remove-TreeFast`（两脚本）的 `WaitForExit(30000)` 未检查超时返回值，本次及复审均未出现残留副本。
- **N4（保留为非阻断加固项）**：`quality_cases.cpp:504` 边界 `ok` 判定主要依赖 `valid`/执行成功，脚本 Boundary 块与 Linux LSB 子集主要记录 `retype_matches_straight`/`space_commit_count`/`post_space_preedit` 等字段而未全部写成硬断言（Linux 断言了执行与提交发生，详细字段打印在日志）。实际全部 84/126 行、11 条 Linux 日志及复审新跑远程行的这些字段值均满足预期不变量，故 AC-01 证据成立；后续可将这些已验证不变量提升为硬断言。另远程模式下 `RimeEngine::grammar_state()` 返回默认值（仅本地 `EnsureReady` 赋值），其唯一调用方是本地 `deploy_main.cpp`，当前无消费者受影响。

其余残余限制：高负载争用机器上基线与 B 的 IPC P95 尾延迟都可能瞬时超过 10ms（已有多轮原始记录佐证），故默认保持关闭、仅作显式安装核验用户的可选启用建议；真实安装版 TSF 宿主（记事本/WinForms）启用态逐键试打与真实麦克风/桌面输入法手工体验不在本轮自动化覆盖内。

## 5. 代码与规范一致性审计（SD-01 / SD-02）

- **SD-01**（更新 `docs/specs/autoime/pinyin-quality.md`）：保留原有全部强制断言原文，仅增加长句/边界语料与交叉引用，与 `long-sentences.json`（39+21）、边界实测结论一致。
- **SD-02**（新增 `docs/specs/autoime/sentence-models.md`）与代码逐项核对一致：
  - 环境变量 `AUTOIME_GRAMMAR_ENABLE`/`AUTOIME_GRAMMAR_MODEL` 优先级与目录输入解析；持久状态文件 `<user>/.autoime-grammar-source`（两行、非 YAML 不进构建戳）与 `<user>/autoime_grammar.yaml`（顶层 `*.yaml`，`AppendUserSources` 纳入 `.autoime-build-stamp`，`deployment.cpp:979-994`）。
  - 五态 `disabled`/`ready`/`missing`/`corrupt`/`unsupported` 与 `InspectGrammarPack` 流式校验（`GetFileSizeEx` 精确字节、≥17 字节 `Rime::Grammar/1.0` magic、4MiB 分块 BCrypt SHA-256、`total == expected_bytes` 后完成哈希、大写十六进制比较）；`file_name` 拒绝路径分隔符；YAML 写已核验模型的绝对路径词干可避免搜索路径中同名未核验 `.gram` 抢占。
  - `status.version` 混入 `grammar_yaml` 字节，启停/换模型必走非 `unchanged` 路径并清 `build/`；`Rollback` 在 `Commit` 前恢复或删除备份中的 `autoime_grammar.yaml` 与 `.autoime-grammar-source`（含备份中原本不存在则删除的分支）。回退保持 `ready=1, fallback=0`、不动学习库。
  - `autoime_pinyin.schema.yaml` 在 `grammar` 下嵌套 `__patch: - autoime_grammar:/?`，不抑制根级 `autoime_pinyin.custom.yaml` 自动补丁；A1（关闭）无 `language:` 且池与 A0 完全一致（实证通过）。
  - `RimeEngine::RawInput()` 本地只读；`ConfirmCommit(session, token, false)` 仅在一次性边界副本的 `boundary`/`boundary-remote` 中清除 pending 段记录并跳过学习，不污染 `sentence`（从不提交且调 `ClearComposition`）；`PrintBoundary` 的 `session`/`session2`/`session3` 各只销毁一次；`PrintSentencePool` 有 `max_pages` 上限、页码不前进与 `is_last_page` 终止条件，`text_rank`（目标文本名次）与 `rank`（覆盖名次）/`top5_hit` 语义已在 SD-02 与设计写清供 PLAN-025 使用；内存字段统一 MiB（`/1048576.0`）。
  - `shared/resources/README.md` 中 `autoime_pinyin.schema.yaml`（7243 B，SHA-256 `CDC197DE…20A3`）与 `grammar-model.json`（777 B，SHA-256 `55AE266A…364CD8`）哈希/字节数与实际文件一致；改动规范/设计/README 的本地 Markdown 链接检查 0 失效。
- **Frontmatter 与交付物**：`supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md]`、`new_spec_components: [docs/specs/autoime/sentence-models.md]` 与实际改动及现存文件一致，`touched_goals: []`；无 `specs.json`；无二进制或发行产物入库。PLAN-025 行引用的冻结基线与候选池观测交接内容完整。

## 6. 冻结文档增量与 merge 待办

**冻结文档增量**：SD-01（`docs/specs/autoime/pinyin-quality.md` 增量引用长句/边界集）与 SD-02（`docs/specs/autoime/sentence-models.md`，模型身份/许可分发边界、五态与持久化/版本/回退契约、环境变量与启停方式、A/B 指标口径、`text_rank`/`pool` 候选池观测约定、分平台启用判据与默认关闭决策）已核验通过；`docs/design/09-intelligent-input.md` 状态与设计增量一致。复审仅对 SD-02 延迟表格中一处编译器计数归因做了事实更正（N1），未改合同语义。

**留给 merge 的收尾门禁**（本复审不执行）：

1. Plan frontmatter 改 `status: reviewed`，§9 加 `stage: review` 回执，与 Review 一起作为 documentation-only 提交；`reviewed_commit` 固定为 `d4518f1ecd92a0fb170f4a85dcf577b4eaecb5cd`。
2. 核对 `reviewed_commit` 是 HEAD 祖先、交付代码与复审版本一致；写交付报告 `docs/reports/024-rime-grammar-and-long-sentences.md`。
3. 更新 `docs/ROADMAP.md` 中 PLAN-024 状态与归档链接（PLAN-025–028 仍为草案的表述准确），`git mv` Plan 到 `docs/plans/archived/024-rime-grammar-and-long-sentences.md`，改 `status: archived`、`completion_kind: delivered`，修正移动后相对链接（含本 Review 链接从 `../reviews/` 改为 `../../reviews/`、折叠证据链接层级）并逐个验证 0 失效。
4. 按 delete-at-merge 清理自有暂存 `D:/autostack/plan-artifacts/input-plan-024/`、复审暂存 `D:/autostack/plan-artifacts/input-plan-024-review/` 及本次 WSL 缓存/临时模型文件（清理前已折叠小证据到 `docs/plans/evidence/024/`；**不得触碰**无关仓目录 `D:/autostack/plan-artifacts/plan-024`），检查 `D:/autostack/plan-artifacts/.retention/policy.json` 是否有本计划登记项，并在归档 Plan §9 写 merge 与 `cleaned` 回执。
5. 全程保持用户未提交的 `docs/plans/DEBTS.md` 原样不暂存、不提交，不做 `git push`。
