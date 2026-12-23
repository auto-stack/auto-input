# PLAN-025 本地神经候选重排与上下文预测 — Review（内部范围，非最终验收）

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
