# PLAN-025 本地神经候选重排与上下文预测 — Review（`review_scope: final` 通过）

## Final 复审（`review_scope: final`，2026-12-24，`outcome: pass`）

- **Plan ID / revision / 范围**：PLAN-025 / `plan_revision: r2`；`review_scope: final`；**`outcome: pass`（0 blocking findings，授予最终通过）**。
- **`reviewed_commit`**：`9ecb88355e0ef49e553db5d806e895d80c6feead`（精确绑定提交；本 Review 文档与 Plan `reviewed` 回执作为随后的 documentation-only review landing 提交落盘，不改 `reviewed_commit`）。
- **`code_commit` / `test_evidence_commit` / `base_commit`**：
  - 产品 C++/Lua 最终代码提交 `code_commit`：`ccb02a2f4295babf5d6dadb838a1e15c9b9194e1`（自 `ccb02a2..9ecb883` `core`、`windows/engine`、`windows/probe`、`rime_engine.*`、`textservice.cpp`、`ime.h`、`linux/engine`、`linux/fcitx5`、`shared/resources` diff 为空，产品二进制哈希不变）。
  - 宿主/测试脚本与折叠证据提交 `test_evidence_commit`：`cba4bff9915bb4a5091c14e6d1bc2eb3d407410f`（宿主脚本 SHA-256 `DAD83804A11328628555557DD721C735467E36506E27E884E10BAA73F37E59A9`）。
  - `base_commit`：`324af9c8a9699768021e837b32a57079bb6e219d`。
- **Reviewer 身份与限制**：
  - 独立审查者：独立只读 `explore` 子代理 `agent-9`（与实施主会话分离的独立上下文，Round 1 `needs_fix` → Round 2 `internal` 聚焦复审 `pass` → 本次续作执行 `review_scope: final` 只读复审；未修改/创建/删除任何文件，未构建或运行测试/GUI/键鼠命令）。最终审查回执原文完整给出 0 blocking 及非阻塞注记 N-1–N-5（已在下文闭环或交 merge）。
  - 主会话独立动态复跑：在 `reviewed_commit` `9ecb88355e0ef49e553db5d806e895d80c6feead` 上、无代码修改的条件下由主会话做定向动态复跑与身份/环境保护核验（与 work 证据分开列于下文）；本 Review 文件由主会话根据独立审查报告与实测结果汇总落盘，作为 documentation-only 提交。
- **Worktree / 分支 / 状态**：`D:/autostack/auto-input`，分支 `main`（按 Plan §8 与 AGENTS.md 在 main 主检出执行，无独立 worktree，故 `wt-guard.ps1` 不适用）。`reviewed_commit` 工作树仅有用户未提交改动 `docs/plans/DEBTS.md`（`git log 324af9c..9ecb883 -- docs/plans/DEBTS.md` 为空；用户顶部新增的两个未提交债务条目全程未碰）。
- **Approved semantic baseline（批准契约基线）**：程序逐字比对 `324af9c8a9699768021e837b32a57079bb6e219d` 与 `9ecb88355e0ef49e553db5d806e895d80c6feead` 的 Plan git blob：§0–§4（`## 0` 至 `## 5`）、§6–§7（`## 6` 至 `## 8`）以及 §5 原列项 1–3 均逐字未变；§5 变化仅为执行前已提交的「评测冻结」预登记块及已审查的实现精确注记。`supersedes_spec_components` 为 `docs/specs/autoime/sentence-models.md` 与 `docs/specs/autoime/segment-selection-learning.md`（两文件均真实存在并已写入 PLAN-025 增量）；`new_spec_components: []`、`touched_goals: []`（与 026 交付惯例一致）。进入 review 时 Plan 为 `status: execution_done`、`current_step: 4`、T-01–T-04 全 `[x]`。
- **Dependencies / 身份**：
  - 锁定模型 `selected_model="25m"`：`rerank-8x448.ort` 30,834,960 B，SHA-256 `827D9ECAE4FDFB8AC06D15FBCEF827705A55F72EA5E39C96F805F2F1350EE58F`；ORT 1.22.0 DLL SHA-256 `579B636403983254346A5C1D80BD28F1519CD1E284CD204F8D4FF41F8D711559`；`.gram` 模型 SHA-256 `00F747B9B0DF1867E638244B599C2DD2FAF394C2986B07748440A4A5D9C10175`。模型/ORT 不入 git 与安装包。
  - Windows librime `1.13.1`（`rime.dll` SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`）；Linux WSL `Ubuntu-22.04` Nix `librime 1.16.1`。
  - 正式引擎/探针/部署/脚本二进制 SHA-256 与 `manifest.identities.binary_sha256` 全部实测一致（`autoime_engine.exe` `60980B0D…`、`autoime_deploy.exe` `D5CD0DE4…`、`rime_probe.exe` `3C3BB9D6…`、`rime_shared_probe.exe` `57120D92…`、`autoime_segment.lua` `6C54D231…`）。staged 宿主 `autoime_ime.dll` SHA-256 `CD4393A68BBD85E2460BC6587DDF7A832D084B5364417033D13EB74F21B39DA3`；`autoime_fixture.exe` SHA-256 `1FD2B6AAAE863835B6EED42ED7D09A380604C1229033EFFF0605FCCB474185CA`。

### Final 验收与证据映射（独立审查核对 + 主会话复跑）

| 验收项 | Final 状态 | 核验结果与证据路径（均相对 `docs/` 或见链接） |
|---|---|---|
| AC-01（A/B/C/D、024 口径、池召回/可重排、得失与误改、提交/确认、保护、目标盲、回退、边界） | **PASS** | Windows `run-plan025.ps1` 硬门控在 `ccb02a2` 产品代码全过，`hist_match=true`（主 17 首选/前五 12→13、全冷 `text_rank=1` 28→29、前五 30→31）；C−A / D−B 主 17 首选/前五净增均 0、误改 0；`neural-commit` 冷 A/C=28、B/D=29（学习 A/C=29、B/D=30）与原生 `Play`（39/39、确认总和 64→57）分列且 `selected_failures=0`；保护新增失败 0，采集不变量与目标盲全 True；5 模式回退 C=A/D=B，异步 timeout/corrupt `poll_status=5/7` 页不变，`Boundary` 168 例 `all_clean=true` 最大 2.3583s。Linux A/B/C/D、映射 `.gram`（B 35/35、A 0）、保护、回退与 legacy 13→13 复核全过。证据折叠于 [plans/evidence/025/manifest.json](../plans/evidence/025/manifest.json)。 |
| AC-02 / V-02（视图选择绑定原词、一次上屏只学应学词、忘记/补偿、预测零学习、切页/F2/失焦/跨应用隔离） | **PASS** | `neural_rank_identity`（51 项检查）与 `neural_rank_stale`（65 项检查）覆盖第一/第三互换与同形异源 `MapSlot` 区分、非不动点排列下点击/空格/数字/Enter、跨页 `abs_index>=page_size` 与 `page_no>0` 低位全局下标、切页/F2/失焦/跨服务/乱序 supersede 失效、精确 `MapSlot(dn)` 忘记（`sug=2->-1 hidden=1->1`）、宿主拒写补偿 0 学习（关闭 owner 后磁盘级 `LearnedCommitCount` 对照干净基线精确 `-1→1`）、预测 F6 采用一次与 `userdb` 计数 `-1→-1` 不变。叠加四组真实物理键宿主 smoke 与 Linux 本地/UDS 测试。Linux Fcitx5 桌面手工 UI 与 `is_pred` 分支按披露未动态覆盖。 |
| AC-03（默认关闭无网络、晚到不改键位、延迟内存预算、D 对 C 成本、生成式预测结论、分平台启用结论） | **PASS** | 默认关闭，运行期 TCP/UDP 采样最大值 0；冷首请求超时落 `kSuggestionOnly`（status 9）不改数字键，预热 `kReady` 无重复建议行；Windows 合规 3 轮 n=200 每轮 P95 ≤10ms（两批 24/24 全 ≤8.937ms，编译器计数 0），争用尖峰轮（17.590/18.873/10.492ms）原样保留披露；Linux UDS P95 ≤0.668ms（≤15ms）；内存增量远低于预算（Windows 池均值 +80.117/+80.477MB ≤160MB，Linux `VmRSS` +77.649/+77.646MB ≤192MB）。因冻结冷档主集首选净增为 0 且无上文 `gongshi` 误改首选，按 AC-03 规则**两端均保持默认关闭且不建议启用**；D 对 C 成本与 CT2 离线单列结论（不集成默认链路、不链接 CT2）与数据一致。 |
| T-04（四组对照、真实 Windows 记事本与 WinForms 宿主、探针证据、分平台结论与规范增量） | **PASS**（宿主外部阻塞已闭合） | 真实 `notepad.exe --multiInst`（按启动 PID + 唯一文件名绑定且只关自身 PID）与真实 WinForms Form/TextBox，经临时 HKCU CLSID 覆盖加载 staged Debug `autoime_ime.dll`（与 026 `-StagedInstallDir` 相同口径，不改写 Program Files 安装版 DLL），每组前独立全新隔离冷档、每组独立神经环境 owner。打字走系统 `keybd_event` 物理注入（`Safe-Tap` 逐键前台与焦点守卫，非 `PostMessage`）；`ros`→`ROS 2` 专属探针证明由 AutoInput 接管；`on` 组 owner 加载 `onnxruntime.dll=True`、`off` 组 `loaded=False`；鼠标点击走 `CandidateMouse`（与 `host-acceptance.ps1` 同一机制）；Esc 恢复打字前原文且候选窗关闭。宿主断言边界：宿主验证神经开启/加载下真实宿主选词与保护/取消链路无回归，重排视图精确身份由原生 TSF 用例区分证明。 |
| SD-01 / SD-02 规范增量、frontmatter 与兼容保护 | **PASS** | SD-01（`sentence-models.md` 增量 §1–§8）与 SD-02（`segment-selection-learning.md` 增量）均为追加增量、不改已交付旧条款，数值与最终 JSON 及二进制身份一致；TSF CLSID/Profile GUID、安装器 AppId、Rime 方案名、用户数据根与持久化格式、协议号（能力位门控）兼容保护未变。环境保护：HKCU 覆盖键不存在、Program Files `autoime_ime.dll` SHA-256 `085B69BA…EB9A9` 不变、安装版默认 owner 当前存活（PID 17572；原 PID 16968 按 `--idle-exit-ms 600000` 自然空闲退出后重启，`win-host-receipt.json` 中 `default_owner_16968_alive:false` 属正常生命周期）、正式四组临时冷档目录已自动删除。 |

### 10s 测试纪律与耗时（work 实测与 review 独立动态复跑分列）

Review 动态复跑均在 `reviewed_commit` `9ecb88355e0ef49e553db5d806e895d80c6feead` 上执行，复跑前后编译器计数（`cl`/`link`/`rustc`/`cargo`）均为 `0`：

| 范围 | Work 最终实测（结果） | Review 独立复跑实测（结果） | ≤10s 与准备口径 |
|---|---|---|---|
| `neural_rank_identity` | `CASE` 6.603s / 6.472s（0 失败，51 项） | `CASE` **5.863352s**（0 失败；独立进程含启动/清理墙钟 **6.3865s**） | 均含清理 <10s；无需单独构建（复用预编二进制） |
| `neural_rank_stale` | `CASE` 5.498s / 5.829s（0 失败，65 项） | `CASE` **4.789139s**（0 失败；独立进程墙钟 **5.3022s**） | 均含清理 <10s |
| §6 点名回归 `tsf_segment_commit` / `candidate_click_version` / `stale_focus` | 1.219s 等全过（`segment_pipe_binding` 外部负载波动另列保留） | 分别 `0.693487s` / `0.000009s` / `0.000018s`（套件 `SUMMARY checks=14 failures=0`，批进程墙钟 1.3421s） | 全 0 失败且单例远 <10s |
| 前台 `ai_actions` / `ai_commit` | `4.406859s` / `4.692663s`（`checks=316 failures=0`） | `CASE` **4.220897s** / **3.726154s**（`checks=316 failures=0`，批进程墙钟 8.3964s） | 两例各自 <10s（多例批 `total_ms` 口径同 026 先例） |
| 宿主 WinForms `neural=on` | `NATIVE_CASE` 5557.337ms / `NATIVE_TOTAL` 6448.880ms / 外层 wrapper **7049ms**（11 checks，0 失败） | `NATIVE_CASE` **5539.148ms** / `NATIVE_TOTAL` **6503.385ms** / 外层 wrapper **7133.9ms**（11 checks，0 失败） | 所有计时层均 ≤7.134s（含子 `pwsh` 冷启动）；Prepare 部署 `deploy_ms` 5557.3ms 单列（准备 wrapper 6698.8ms） |
| 宿主 WinForms `neural=off` | `NATIVE_CASE` 5701.038ms / `NATIVE_TOTAL` 6608.221ms / 外层 **7204.5ms**（11 checks，0 失败） | `NATIVE_CASE` **5533.592ms** / `NATIVE_TOTAL` **6490.828ms** / 外层 **7112.0ms**（11 checks，0 失败） | 同上；Prepare `deploy_ms` 6062.3ms 单列 |
| 宿主 Notepad `neural=on` | `NATIVE_CASE` 4238.689ms / `NATIVE_TOTAL` 5273.300ms / 外层 **5861.2ms**（8 checks，0 失败） | `NATIVE_CASE` **4281.339ms** / `NATIVE_TOTAL` **5345.118ms** / 外层 **5974.6ms**（8 checks，0 失败） | 同上；Prepare `deploy_ms` 6413ms 单列 |
| 宿主 Notepad `neural=off` | `NATIVE_CASE` 4220.078ms / `NATIVE_TOTAL` 5270.659ms / 外层 **5864.4ms**（8 checks，0 失败） | `NATIVE_CASE` **4188.440ms** / `NATIVE_TOTAL` **5220.243ms** / 外层 **5825.7ms**（8 checks，0 失败） | 同上；Prepare `deploy_ms` 5813.8ms 单列 |
| Linux 精确 `ctest` 正则 / `linux_neural_test` / CT2 离线 | 复用 work 证据：§6 精确正则 4/4 通过（102.67s，套件级），`linux_neural_test` 6.36s（内部逐例 <10s） | 代码自 `ccb02a2` 未变，复用已核证据；CT2 离线评测结果见 `ct2-offline-summary.json` 与 SD-01 §7 | 显式 `--neural-owner-lat` 测量步骤已单列说明；既有非神经 `segment_pipe_binding` 波动如实披露 |

### 折叠证据完整性与未验范围

- 折叠证据共 **45 个数据文件**（**37 个逐字副本 + 8 个派生摘要**），另加 `manifest.json`（目录内共 46 个文件）。独立审查与主会话均程序核验：45 个文件的工作区字节等于 `reviewed_commit` 的 git blob 字节；37 个 `byte_identical_to_source` 文件的 SHA-256 与 manifest 记录的原始源 SHA-256 完全一致（根目录 `.gitattributes` `docs/plans/evidence/025/** -text` 消除 CRLF 归一化漂移）；manifest 引用的原始源文件 SHA-256 全部匹配。`reviewed_commit` 内 `identities.reviewed_commit` 与 `review_landing_commit` 暂留空，按 026 惯例与 reviewer N-2 建议在 merge 提交中**只做最小 JSON 字段编辑回填**（不重跑归约器，避免默认 `--fixture-log` 替换 `final-neural-1.log`）。
- 4 项 `unverified_scope`（`manifest.json.unverified_scope`）均属批准契约允许且已披露的边界，不阻塞 final pass，无虚假声称：
  1. Linux Fcitx5 真实桌面手工逐键 UI 与 `is_pred` 预测采用分支未动态执行（Fcitx5 与 Windows 均未接生产预测供给；SD-02 已明文披露）。
  2. Linux Nix librime 1.16.1 全新档案 `autoime_personal` 与 `autoime_user_terms` 侧表模板在 A/B/C/D（含未开神经的 A 组）一致报 `invalid metadata` / 加载错误；属环境共基线问题，差分对照成立，主学习库 `autoime_user` 计数 `1/3/2/-1` 已精确验证；按 AGENTS.md 要求交 merge 在 `DEBTS.md` 登记为已知兼容债务。
  3. 离线停顿预测批量初筛使用 `pypinyin` 正字法近似（仅用于离线初筛，引擎内精确 `pinyin_match` 正反例已由 TSF 与 Linux 测试覆盖）。
  4. 神经重排默认关闭且两端不建议启用（主集首选净增 0、无上文 `gongshi` 误改风险），启用态日常推广体验未做验证——保持默认关闭本身即 AC-03 要求。

### Final findings 闭环与非阻塞注记处置

- Blocking findings：**0**。独立审查结论为 `outcome: pass`。
- Reviewer 非阻塞注记处置：
  - `N-1`（Review/Plan 状态落盘）：本文件已新增顶部 Final 章节（原内部快照完整保留于下方附录），Plan `status` 置 `reviewed`、§9 追加 final `pass` 回执，随 documentation-only review landing 提交完成。
  - `N-2`（manifest 最小回填）：不在 review landing 重跑归约器；`manifest.json` 的 `reviewed_commit` 与 `review_landing_commit` 在 merge 提交中以最小 JSON 编辑回填。
  - `N-3`（措辞与孤儿临时目录）：Plan 中「45 个数据文件」已写清为「37 逐字 + 8 派生 = 45 个数据文件（另有 `manifest.json`）」；早期失败尝试残留的孤儿目录 `%TEMP%\autoime-host-user-dc5a8e0198cb43fc9a05f49422678be8` 已核验归属并清理（正式四组目录此前已删净）。
  - `N-4`（侧表兼容债务台账）：merge 时在 `docs/plans/DEBTS.md` 新增 Linux Nix librime 1.16.1 个人/用户术语侧表模板编译加载兼容问题条目，并以仅暂存新增 hunk 的方式保留用户未提交改动；同步登记状态也写入交付报告「剩余限制」。
  - `N-5`（`chain-receipt.log` 多轮记录）：报告中正式 Latency 结论继续引用 `win-latency-run-receipt.json` 与 `latency-ac03-gate.json`，`chain-receipt.log` 仅作为保留失败中间态的原始过程日志（其 20:34 `RC=1` 为脚本变量未初始化历史记录，非正式门控结果）。
- **Review 后待 merge 完成的 closeout 门控**：核对 `reviewed_commit` 与 review landing 提交祖先关系及 landing diff 仅文档；发布 `docs/reports/025-local-neural-candidate-ranking.md`；更新 `docs/ROADMAP.md` 行与草案表述、`docs/design/09-intelligent-input.md` 已验证范围；`git mv` 归档至 `docs/plans/archived/025-local-neural-candidate-ranking.md`（`status: archived`、`completion_kind: delivered`、相对链接程序校验 0 失效）并同步 `026`/`DEBTS.md` 链接；最小回填 `manifest.json` 两个提交字段；释放 `.retention/policy.json` 的 `auto-input-plan-025-lockapp-hold` 持有并对本计划自有 scratch（排除 `auto-forge/`）与 WSL 自有暂存做受保护清理、提交最终清理回执。

---

# 附：内部复审历史快照（以下原 internal Review 正文保留备查，其中 `status`/`T-04`/证据文件数等描述为当时内部复审阶段快照，最终状态以上方 Final 复审章节为准）

- **Plan ID / revision**：PLAN-025 / `plan_revision: r2`（批准契约快照见 §5「评测冻结」及 Plan 内两处 2026-12-23 实施精确注记）。
- **Review 范围**：`review_scope: internal`（Round 1 与 Round 2 两轮内部代码/契约/证据审查；**明确不授予 `final` pass**，不将 Plan 置为 `reviewed`）。
- **Reviewer 身份与限制**：
  - 独立审查者：独立 `explore` 只读子代理 `agent-9`（与实施主会话分离的独立上下文；Round 1 新起实例审查 `db1c197`，Round 2 以 `resume=agent-9` 聚焦复审 `980e9b4` 与修复 diff）。独立审查者不修改文件、不运行 GUI 或物理键命令。
  - 主会话补充动态核对：跨页全局下标反例 scratch 小工具（`ce-test`）与收紧后测试复跑、正式 A/B/C/D 与延迟/回退/边界阶段运行；本 Review 文档由主会话根据独立审查回执与实测证据汇总，并作为独立 documentation-only 提交入库。
- **Worktree / 分支 / 基线**：
  - 路径 `D:/autostack/auto-input`（主检出，`main` 分支，按 Plan §8 与 AGENTS.md 直接主检出执行，无独立 worktree，因此 `wt-guard.ps1` 不适用）。
  - `base_commit`：`324af9c8a9699768021e837b32a57079bb6e219d`；进入 `executing` 冻结提交 `2e6ea51`、独立选型集冻结 `d7eb81a`、`selected_model="25m"` 锁定 `1539958`。
  - 产品 C++/Lua 实现代码提交（内部复审确认范围）：`ccb02a2f4295babf5d6dadb838a1e15c9b9194e1`（初始实现 `369b0a7`，线协议与去重/撇号修复 `443c7be`/`1cf75fb`，Round 1 修复 `ccb02a2`）。`git diff` 核实自 `ccb02a2` 起产品 C++/Lua 目录零改动；后续仅测试断言收紧（`feef0b4` 中的 `ai_fixture_test.cpp` 两处断言加强）、文档、证据与归约脚本、`run-plan025.ps1` 的 `Latency` 门控判据行变化。
  - Round 1 `reviewed_commit`：`db1c197c1209ef2d58515216596f1a523f1dcda6`；Round 2 `reviewed_commit`：`980e9b4d7d31e84356e053c9f0391fbe393f5645`（其 R2 非阻塞测试断言收紧建议已在 `feef0b48f9d7a929673fe70d2ed8022ffbb62e6a` 落实并复跑验证）。
  - 工作区唯一未提交改动为用户既有的 `docs/plans/DEBTS.md`（全程未纳入任何提交、未修改）。
- **正式验收二进制身份**：`plan025-identity.json` 中 `autoime_engine.exe`、`autoime_deploy.exe`、`rime_probe.exe`、`rime_shared_probe.exe` 与 `lua/autoime_segment.lua` 哈希已复核与当前构建产物完全一致；`selected_model="25m"`（`rerank-8x448.ort` 30,834,960 B，SHA-256 `827D9E...0EE58F`），ORT 1.22.0 外部动态库摘要与 `.gram` `00F747...F4C8` 均按清单核验。`windows/librime` 1.13.1（`rime.dll` bundle 15 文件 SHA-256 全匹配）；Linux Nix `librime` 1.16.1 + `rime-data`。

## 1. 验收映射与已核实的证据

| 验收 | 内部范围状态 | 证据与边界 |
|---|---|---|
| AC-01（A/B/C/D 对照、池召回/可重排/首选与前五得失/误改/提交/024 口径/保护/目标盲/回退） | 探针与引擎层已覆盖并核验通过 | `windows/ime/tests/run-plan025.ps1` 硬门控在 `ccb02a2` 产品代码上全过：`hist_match=true`（12→13 主 17 首选/前五、28→29 / 30→31 全冷复核与 024 完全一致）；C 对 A、D 对 B 主 17 首选/前五净增均 0、误改 0；`neural-commit` 视图槽位 0 政策（A/C 28/28 冷、B/D 29/29 冷）与原生 `Play`（39/39，确认总和 64→57）并列；保护新增失败全 0（池与视图槽位与原生 commit 判据）；目标盲、C=A/D=B 采集不变、本地=远端池一致全 True。回退 5 模式 C=A、D=B 原页保留，异步 owner 故障 `poll_status=5/7` 且页不变；Linux A/B/C/D、映射 `.gram`（B 35/35、A 0）、保护 0、回退与 legacy 13→13/13→13 复核全过。原生默认关闭与出厂关闭结论成立。 |
| AC-02（视图选择绑定原词、一次上屏只学应学词、忘记/补偿/预测零学习） | Windows TSF 与共享核心层已覆盖并核验通过；Linux Fcitx5 桌面 UI 未动态覆盖 | `neural_rank_identity`（51 项含预算检查，收紧后两轮 6.603s / 6.472s，均 <10s、0 失败）覆盖：同形异源 `MapSlot` 区分、非不动点排列下点击/空格/Enter/数字 1/3 精确身份提交、`abs_index>=page_size` 跨页视图点击、页 2 选页 1 低位全局下标、20 项池下建议行 `native_display_count_` 忘记不误伤钉死 `view[dn]` 项（`sug=2->-1 hidden=1->1`）、预测建议行忘记拒绝且池计数不变、冷首帧落 `kSuggestionOnly`（poll_st=9）与预热 `kReady` 无重复建议行。宿主拒写补偿 + 关闭 owner 后本地只读磁盘级 `LearnedCommitCount` 对照干净克隆基线：点击与失败后重试各 `-1→1` 恰好一次、失败写入目标与两个未选邻居严格不变。预测 F6 采用一次与重复/旧版本/宿主拒写不重写，磁盘 `userdb` 计数前后 -1 不变。`linux_neural_test`（6.36s，`ctest`）覆盖 Linux 本地与 UDS 身份选词/跨页/跨会话 Poll 拒绝/上下文上限。 |
| AC-03（默认关闭无网络、晚到建议不改键位、延迟内存预算、D 对 C 成本、生成式单列结论） | 已覆盖（启用结论均为不建议启用、保持默认关闭） | Windows `rime_shared_probe` n=200 三轮正式批次 A/B/C/D P95 全 ≤10ms（正式通过轮两批 24/24 全 ≤8.937ms，最大 8.515/8.937ms），另有保留轮尖峰 B3 17.590/C1 18.873ms 与轮 2 的 B2 10.492ms 原样保留披露；内存增量远低于 160MB（池均值 +80.12/+80.48MB，所有者键路径 -1.60/-0.52MB，活跃模型所有者峰值 279.63MB）；owner 预热建议 e2e P95 42.720ms（正式轮）/18.823ms（安静补充轮），冷首请求 >100ms 正确降级 `kSuggestionOnly`；上下文清空+追加 P95 6.046ms；网络 TCP/UDP 采样 0。Linux UDS P95 ≤0.668ms（≤15ms），`VmRSS` C−A/D−B +77.65MB（≤192MB），D−C 语法在 Linux 无收益而 +340.7MB RSS。CT2 INT8 停顿预测离线：原池缺失词经冻结门控补 4/5，但 1 例精确同音错词（`径向`/`镜像`）、同码去重后增量 0、RSS +240~330MB、beam4 p95 ~337ms，明确不集成默认链路（未链接 CT2、无生产触发）。因冻结语料主集首选净增为 0 且无上文 `gongshi` 有误改首选风险，两端神经重排均不建议启用。 |
| T-04「分列 Windows 安装版记事本、WinForms 与探针证据」 | **未完成（外部锁屏阻塞）** | 探针证据与 TSF 服务级测试已完成；真实 `notepad.exe` 与 WinForms 的物理键宿主 smoke（`windows/ime/tests/run-plan025-host.ps1`）以及前台窗口用例 `ai_actions`/`ai_commit` 因 Windows 工作站处于 `LockApp` 锁屏（前台 PID 7796）不能执行。脚本内置锁屏拒输保护。 |
| 边界与既有回归、测试纪律、隐私 | 已覆盖通过（含既有负载波动如实披露） | `Boundary` 168 例本地/远程逐例复制+探针+清理最大 **2.3583s**，N3/N4 不变量全过、C=A/D=B 首项/空格文本无差异；`tsf_segment_commit`（1.219s）、`candidate_click_version`、`stale_focus`、`grammar_pack_deployment_fallback`、`ai_routing` 全过 0 失败。既有非神经 `segment_pipe_binding` 全部 0 失败，本机外部并发任务负载下 `CASE ms` 出现 10.0409s/10.7322s，同代码干净批次 7.7865s（原始多批日志全部折叠保留）。Linux 指定 §6 `ctest` 精确正则 4/4 通过（102.67s，`linux_corpus_test`/`linux_uds_probe`/`linux_fcitx5`）。`ImeLog` `test.cmd` 同款 findstr 隐私源审计通过（`PRIVACY_OK`）。新自动用例含清理全部 <10s；`--neural-owner-lat` 为显式离线测量步骤（正式墙钟 21.03s），已单列说明。 |
| SD-01 / SD-02 规范增量与 `supersedes_spec_components` | 已核对与代码及实测一致 | SD-01 `docs/specs/autoime/sentence-models.md`（「本地神经候选重排与停顿预测（PLAN-025 增量，默认关闭）」§1–§8）与 SD-02 `docs/specs/autoime/segment-selection-learning.md`（「重排视图与预测建议的原生选择绑定（PLAN-025 增量，默认关闭）」）均为追加增量、不改动已交付旧条款；`supersedes_spec_components` 指向这两个文件路径无误，`new_spec_components: []`、`touched_goals: []` 适用（无 goals 消费约定）。独立审查逐字核对 SD-01 §8 表格数值、三轮延迟、脚本身份链与折叠证据 JSON 零误差。发布/同步路线与设计状态属 merge 职责，未在 review 越权执行。 |

## 2. 两轮审查轨迹与发现闭环

- **Round 1（`internal`）**：独立审查者建议 `needs_fix`。阻塞项：`F-01` 视图激活时 `ForgetNeuralSlot` 用池总长 `view_n` 而非渲染行数 `native_display_count_`，在建议行下标会误忘隐藏 `view[display_n]`；`F-02` `kReady` 视图激活同时附加重复独立建议行；`F-03` 跨页绝对下标/非不动点空格/失败写入学习补偿缺乏区分性测试。非阻塞项 `N-01`–`N-08`：Enter 走原生高亮与 `'6'..'9'` 视图状态残留、Poll 未绑定会话与源版本、`pinyin_match` 忽略 `pm_code`、Fcitx5 键未消费/穿透清理与不可达 `is_pred` 范围说明、选词缺 `ascii_mode` 与池线 `has_leader` 往返、超时非抢占/窗口注释/`self_normalized` 死字段措辞、上下文内存瞬时放大与预测采用前置校验、部分测试空泛/脚本退出码/派生摘要与 `warm_key` 可追溯性。
- **Repair cycle 1（`ccb02a2`）**：全部代码项闭合；测试补强。过程中主会话测试发现并已修复 1 处失效后解引用 `vi` 指针生命周期问题，以及测试种子误学原首选触发 `leader_trusted` 的用例隔离问题。
- **Round 2（`internal` 聚焦复审，`agent-9`）**：独立审查者给出 `pass`（仅内部修复范围），确认 `F-01`–`F-03`、`N-01`–`N-08` 全部关闭，核对所有表格与日志数值零差异。其 2 个非阻塞测试 oracle 建议（R2-1 建议行测试隐藏项钉死在 `MapSlot(dn)` 且去恒真子式；R2-2 上下文清除后追加任务状态码校验）已在 `feef0b4` 落实，复跑两轮 0 失败且日志实测 `sug=2->-1 hidden=1->1`；同时修正了 Plan 中 `115 checks` 的累计检查计数误述（精确为 51 + 65 = `SUMMARY checks=116`），并将补充延迟与尖峰原始日志纳入折叠证据消除追溯盲区。
- **非阻塞文档/口径注记（已由 SD/Plan 明确或属设计事实）**：
  - `timeout_ms` 是打分返回后超时丢弃判据（非抢占 ORT 中断），SD-01 §5 已按实际行为写明。
  - 池线协议 `observed`/`has_leader` 只在 `kCapabilityNeuralRank` 同构建对等端之间使用，客户端旧端无能力位时发送 0 新字节；同协议不同开发中间版本混连会在解析处安全失败（不用于交付混装）。
  - 池 `view_top5_cover`/`view_top5_text` 字段在探针输出中为视图池内 `view_rank<=5` 口径，SD-01 已按视图池内前五表述，Windows 原生完整覆盖前五单列 `top5_cover`/`cover_rank`。

## 3. 折叠证据与未验范围

- 折叠证据：`docs/plans/evidence/025/`（34 个数据文件 + `manifest.json`），由入库脚本 `windows/ime/tests/reduce-plan025-evidence.py` 确定性生成。逐字文件标记 `byte_identical_to_source` 且已核对 SHA-256 一致；派生摘要记录原始来源 SHA-256 与归约脚本自身 SHA-256。`manifest.json` 的 `identities.reviewed_commit` 保持 `""`，因尚无 `review_scope: final` 正式通过结论，避免把内部通过误作最终批准哈希。
- 明确未验/外部限制（亦同步于 `manifest.json.unverified_scope`）：
  1. Windows 物理键 `notepad.exe`（安装版宿主进程）与 WinForms 神经 smoke，以及前台 `ai_actions`/`ai_commit` 受 OS `LockApp` 锁屏阻塞（未执行，不是失败掩盖）。
  2. Linux Fcitx5 真实桌面会话手工逐键 UI 与 Fcitx5 `is_pred` 分支未动态执行（Fcitx5 与 Windows 一样未接生产预测供给；SD-02 已明确写出）。
  3. Linux 全新干净档案下 `autoime_personal`/`autoime_user_terms` 侧表在四组一致报模板编译/加载错误（A 组未开神经亦同），这两个侧表自身词条 Linux 召回未验证；主学习库 `autoime_user` 计数已精确验证。
  4. 离线批量预测拼音初筛用 `pypinyin` 近似核对；引擎内精确核对已由 Lua `pinyin_match` 正反例单测覆盖。
  5. 由于冻结语料收益为 0，启用态日常手工体验未做推广验证（产品保持默认关闭）。

## 4. 结论与待关闭门控

- **当前裁决**：`review_scope: internal` Round 1 `needs_fix` 已在 `ccb02a2`（测试收紧至 `feef0b4`）闭合，Round 2 `pass`；**`final` pass 未授予**。Plan 保持 `status: executing`、`T-04` 未勾选为完成，`current_step: 4`。
- **进入最终复审与 merge 前必须完成的外部门控**：
  1. 用户解锁 Windows 工作站桌面（`LockApp` 不再占据前台；不得绕过 Windows 安全桌面）。
  2. 运行已就绪补跑脚本 `D:/autostack/plan-artifacts/plan-025/work/after-unlock-run.ps1`（脚本内再次自检非锁屏，执行前台 `ai_actions ai_commit`、staged HKCU 覆盖的 WinForms/Notepad `Neural on/off` 四组宿主 smoke 与 `Cleanup`，验证 HKCU 覆盖删除、Program Files `autoime_ime.dll` SHA-256 不变、用户默认安装版 owner PID 16968 存活未动）。若宿主/前台有任何失败，返回 work 修复并复审。
  3. 将宿主日志与前台结果纳入折叠证据（更新 `unverified_scope` 移除已闭合锁屏项）、正式独立 `review_scope: final` 复审（核对 `reviewed_commit` 并回填证据 manifest 与 Plan §9 正式回执，Plan 置 `reviewed`），再按 `auto-plan-merge` 更新 `ROADMAP.md`、`docs/design/09-intelligent-input.md` 已验证范围、交付报告 `docs/reports/025-local-neural-candidate-ranking.md`、归档到 `docs/plans/archived/` 并执行受保护 scratch 清理。
  4. scratch 保留说明：为支持解锁后无需重建/重下模型即可补跑，外部暂存 `D:/autostack/plan-artifacts/plan-025/`（保留用户无关既存 `auto-forge/`）与 WSL `/home/visus/plan-025/` 在本阻塞解除前作为**具名未解决问题持有**保留，已在 `.retention/policy.json` 登记；未做 merge 删除。
