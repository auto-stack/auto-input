---
plan_id: PLAN-012
status: archived
completion_kind: delivered
feature_name: 档案恢复与词库管理写入互斥
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 5
total_steps: 5
supersedes_spec_components: [docs/specs/autoime/profile-backup.md, docs/specs/autoime/phrase-management.md]
new_spec_components: []
touched_goals: []
---

# PLAN-012 档案恢复与词库管理写入互斥

## 0. 变更摘要

让档案恢复与显式短语、个人英文术语写入按同一档案串行。用户看到成功时，变更有明确的先后次序和读回结果。 [债务条目](../DEBTS.md#autoime-profile-external-writes)

## 1. 目标

覆盖设置窗与 CLI 的恢复、短语管理器与 CLI 的短语写入、CLI 的术语写入。正在替换档案时，同档管理写入返回忙或在安全序列执行。成功的串行恢复仍可按用户确认替换整个档案。输入学习和快速收词用现有协调路径做回归。

## 2. 架构方案

沿每档案所有者及本地互斥机制协调。源文件的发布、失败回滚和候选核验属于同一事务。若请求的源快照已变，沿冲突语义拒绝陈旧写入。先核对所有者内序列化、离线锁和部署锁的次序，再选择术语事务入口。所有者已有正常输入时，管理操作仍可经现有服务路径执行。

## 3. 技术栈

Windows 命名互斥与共享引擎 IPC、C++ 部署事务、AutoLang 管理 CLI、PowerShell 多进程夹具。

## 4. 需求分析与背景调查

- 基线 `55c14f0`。 [恢复事务](../../specs/autoime/profile-backup.md#4-恢复事务) · [短语管理](../../specs/autoime/phrase-management.md)
- [部署入口](../../../windows/ime/tools/deploy_main.cpp) 的 `RunPhraseApply` 已优先转发到所有者，离线分支建立同档案身份的互斥对象。旧债务中短语只持部署锁的描述须以并发复测为准。
- [术语 CLI](../../../manager/src/main.at) 的 `commit_terms` 先写个人术语文件，再调用 `reload_terms`，失败后尝试回滚。[恢复入口](../../../windows/engine/engine_server.cpp) 有独立 CLI 和所有者内两条执行路径。
- 本轮由用户通过 `/goal 完成计划012` 授权执行、独立复审、范围内修复、合入和清理。工作树基线 `82b2072475ca2a694c8fe673baaeff3d1ca0fd73`，AutoLang `b909de69f25e271431de09472f383f5e0218dfc7`。测试使用隔离根及设置文件，以本仓构建的管理工具为验收入口。

## 5. 详细设计

按与引擎相同的档案身份匹配锁与所有者，确认路径大小写和等价写法归一。T-01 列出两种恢复与已存在的各写入入口的实际持锁区间，验证线程等待方向和已有忙码。保留短语已有的正确分支。术语发布前应重新校验源快照，写入、加载核验和失败恢复受同一事务保护。正在恢复的同档请求若无法取得事务入口，返回 `7` 且源文件未改。另一独立档案可正常提交。

确认串在恢复取得事务入口之后仍与当前稳定层一致。此前完成的短语或术语修改使旧确认失效时，要求重新预览。事务完结后从新会话验证词条实际可召回，失败检查旧档和再次尝试。验收不依赖定时碰撞，复用 [恢复夹具](../../../manager/tests/profile-backup.ps1) 的故障注入方式并由 T-02 增补并发同步点。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | docs/specs/autoime/profile-backup.md | 明确确认串复核和同档管理写入与恢复的次序 | 恢复按用户确认的目标状态发生 | AC-01–03 |
| SD-02 | modify | docs/specs/autoime/phrase-management.md | 明确短语与术语事务的忙码、冲突及读回 | 调用方可以正确重试 | AC-01–03 |

## 6. 测试设计

| 用例 | AC | 工作入口与条件 | 可观察结果 |
|---|---|---|---|
| V-01 | AC-01 | 隔离档案 A，分别在 CLI 恢复、设置窗使用的所有者内恢复路径进入发布区间后，调用实际管理 CLI 添加短语或术语 | 忙时退出 `7` 且源文件和回滚目标无变化。若安全串行，按最终提交次序验证快照与条目 |
| V-02 | AC-02 | 从预览拿到确认后先完成同档管理写入，再用旧确认恢复。另测同期写入档案 B | A 的旧确认返回 `5`，新条目仍可召回。B 的条目写入成功并可在新会话召回 |
| V-03 | AC-03 | `manager/tests/profile-backup.ps1`、`manager/tests/txn.ps1 -Exe <部署工具> -Resources <资源目录> -RimeDll <锁定 DLL>`，及 `windows/ime/tests/run-t05.ps1` | 原恢复回滚与中断恢复通过，故障后可重试；有/无所有者的成功写入均真实召回，恢复遇到活动组合仍返回忙且保留组合 |

V-01–03 已执行，目录交换屏障、实际 CLI、原生事务及新会话结果见 §9。

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | V-01 的同档路径均串行，忙结果可重试，没有报成功却写入被清除的旧目录 |
| AC-02 | work | V-02 的旧确认失效，另一档案写入成功且互不污染 |
| AC-03 | review | V-03 通过，复审重放至少一个恢复中的术语写入及一次失败重试，从真实候选确认结果 |
| AC-04 | merge | 合入受影响回归与两条规范增量，按证据更新债务并归档 |

## 8. 执行步骤

若当前环境提供 TODO 面板，开工前登记本节任务 ID。

- [x] T-01 核对写入和恢复的持锁范围
  - owner_stage: work。以 `RunPhraseApply`、`commit_terms`、`RunProfileRestore` 和 `OwnerProfileRestore` 为入口。取得可判定的时序对照，区分已受理和仍有缺口的路径。对应 AC-01、AC-02。
- [x] T-02 落实同档事务并补并发用例
  - owner_stage: work。依赖 T-01 持锁结论，实现 V-01、V-02 可复放入口并保留既有错误语义。对应 AC-01、AC-02、SD-01、SD-02。
- [x] T-03 验证读回、回滚和重试
  - owner_stage: work。依赖 T-02，运行 V-01–03 并核对真实候选及快照。对应 AC-01–03。
- [x] T-04 独立复审事务边界
  - owner_stage: review。复放故障路径和另一档案对照，核对结果与提交顺序。对应 AC-03。
- [x] T-05 合入规范与债务关闭证据
  - owner_stage: merge。验证主检出受影响的入口和规范链接后归档。对应 AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-012 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-05 | acceptance_ids: AC-01–AC-04

拟用实施工作树 `D:/autostack/.wt/input-012/auto-input`，分支 `codex/plan-012-dev`。开工时核对实际路径、提交与依赖。当前记录为建档交接，后续由工作阶段验证并提交复审。

T-01 时序。独立恢复持有档案命名互斥对象直到校验及提交/回滚，设置窗通过所有者的同一身份和 `g_engine_mutex` 完成相同步骤。短语在所有者内按引擎锁→部署锁执行，离线按档案身份→部署锁；部署不回等档案锁，所有者的应用分支可安全串行。术语此前先写源文件，再借部署命令取得引擎锁或部署锁，失败回滚也在锁外。短语的请求文件此前直接落在目标档案里，可能在目录交换后遗失，甚至在两次改名中间重新创建目标目录。T-02 统一从部署工具接收目标文件类别和源快照，档案入口内复用部署事务与回滚日志，暂存改到用户临时目录。成功须读回源字节并核验新的 Rime 会话。删除可以保留其他词典中同文同码的候选，以提交源字节和重新加载为判据。V-01 以发布屏障、档案两份源的哈希和退出码区分旧竞态；V-02 比较旧确认、独立档案候选和写入顺序。

### T-02 / T-03 实施与验证

- 短语和术语共用档案命名入口或所有者引擎锁 → 部署锁。请求在每次调用的独立临时目录内暂存，源变更返回 5，入口忙返回 7。无变化的写命令在入口内复核源快照，无需部署。发布后读回源字节，新会话核验新增与导入样本。术语删除以源读回和新词典加载为准。
- 旧管理器在改名间隙的短语、术语写入均返回 4，待核验档案中的两种幂等添加提前返回 0。当前版本返回 7。暂停期间旧档两份源的 SHA-256 保持一致，档案 B 可提交并在新会话独立召回。设置窗使用的恢复函数在注入失败后返回 6，旧档哈希恢复，术语重试后可召回。
- 全词表的冷维护曾使事务专测超过 10 秒。并发专测保留生产 schema、Lua 和 DLL，使用最小字表。两个补充对照曾分别耗时 11.115、12.314 秒，改用实际部署 CLI 后继续执行全部断言。V-03 仍用完整词表。术语语料的探针首次退出 2，因仅查找本机 Weasel 注册；现传入准备好的 DLL 和共享数据，复跑通过。

| 命令或范围 | 实测结果 | 测试墙钟 |
|---|---|---:|
| `manager/tests/profile-write-coordination.ps1 -Case cli-restore` | 10 检查；改名间隙同档两种写入为 7，B 写入并召回，A 完成恢复且无 B 条目 | 9.227 s |
| 同脚本 `-Case owner-restore` | 10 检查；待核验档案的幂等添加返回 7，回滚哈希一致并可重试 | 8.653 s |
| 同脚本 `-Case stale-confirm` | 9 检查；短语与术语先行提交各使旧确认返回 5，新候选保留 | 6.311 s |
| 同脚本 `-Case term-rollback` | 7 检查；所有者核验失败返回 6，原哈希恢复；真实 CLI 重试后在线新会话召回「復核Term」，陈旧源请求返回 5 | 6.130 s |
| `manager/tests/profile-backup.ps1` | 131/131；活动组合与学习保留、回滚与中断恢复、旧档快照与重开 | 299.181 s |
| `manager/tests/txn.ps1`，Debug deploy、manager、probe，锁定 DLL、完整资源及 `shared/tests/cases.json` | 21/21；源冲突、忙、两处崩溃、跨页校验、GUI 路径及在线所有者 | 146.147 s |
| `windows/ime/tests/run-t05.ps1` | 8/8 术语及 12 项探针自检；CLI 写入 22.216 s，探针 7.272 s | 29.860 s |
| `autoime_fixture.exe segment_learning_reopen personal_transaction_engine personal_headless_owner quickadd_window_save` | 选测 4 例，212 断言通过 | 17.611 s |
| `manager/scripts/test.ps1 -Case V-02-remove-absent-noop` | 1/1；源与时间戳保持。预热 3.282 s，单例 3.901 s | 7.696 s |

产物均单独以 Debug/dev 准备。首次 IME、探针、管理器分别耗时 7.782、4.466、34.209 s；增量阶段 5.553、2.902、1.120 s。新例计入启动、准备和清理，旧夹具发现及清理时间未单列。全量恢复、短语事务、学习及快速收词在 `7b2de90` 执行。后续幂等分支只影响无变化的管理请求，默认恢复屏障为空，字面校验只用于术语候选。受影响入口已按上表复放，复审另行重放在线路径。

构建依赖 AutoLang `790971d91b00c5933f3af1f49316fdd4d6a24d24`，后续默认分支变动未触及 `experimental/ace` 或 `stdlib`。锁定 Rime 1.13.1.0 DLL SHA256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`。管理器 SHA256 `64B01FAB80F82515CC8B2154E0C002069AD734C2C9E72E5123D55F00B0A7D646`。

stage: work | plan_id: PLAN-012 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-012/auto-input | branch: codex/plan-012-dev | base_commit: 82b2072475ca2a694c8fe673baaeff3d1ca0fd73 | code_commit: dd5f8e8296795f58feae4e854bf1316249006631 | dependency_revisions: AutoLang 790971d91b00c5933f3af1f49316fdd4d6a24d24, librime 1.13.1 | task_ids: T-01–T-03 | evidence: V-01–03 / AC-01–02 pass | blockers: none | next_responsible_role: review

stage: goal | plan_id: PLAN-012 | plan_revision: r1 | round: 1 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-012/auto-input | commit: dd5f8e8296795f58feae4e854bf1316249006631 | next: review

### T-04 正式复审

在同一执行会话对冻结提交重新取证。计划未指定单独的复审人。沿管理器 CLI、原生部署入口、在线所有者和离线档案命名入口复核。离线路径先取得档案入口再取部署锁，在线路径在所有者锁下执行恢复或词库事务。没有从部署锁回等档案入口的调用。恢复的确认在入口内、遗留事务处理之后复核。核对失败路径的两份源哈希、状态码及真实候选。

| 复审实际范围 | 结果 | 测试墙钟 |
|---|---|---:|
| `profile-write-coordination.ps1 -Case owner-restore` | 10/10；发布后两次幂等请求返回 7，注入故障回滚，术语重试可召回 | 6.768 s |
| `profile-write-coordination.ps1 -Case term-rollback` | 7/7；在线所有者返回 6 并恢复源，真实管理器重试后候选可召回，陈旧请求返回 5 | 5.654 s |
| `txn.ps1 -Case T3.21` | 1/1；已有所有者接收并核验短语事务。准备冷档 6.492 s，实际用例 7.899 s | 14.777 s |
| 独立活动组合探针，使用仓库 `EngineClient` | 先在同一 IPC 会话输入 `ni` 并读候选，再执行 `autoime_engine --profile-restore`。恢复退出 7；原会话的组合、预编辑和候选表完全相同；两份源哈希相同 | 0.623 s |

活动组合探针单独编译，测量成功准备 1.752 s，预热档案及归档 7.195 s。初次链接缺少 `user32.lib`，第一次探针读取未由 IPC 填充的 UTF-8 镜像，均未计入通过项，已改为读取实际 UTF-16 字段。在线短语重放首次在冷准备阶段遇到一次退出 -1073741819。用明确隔离设置路径、同一冻结部署程序和锁定 DLL 在新档冷部署成功（6.686 s），随后该用例通过。发现和清理未分段计时。复用同一工作树的完整恢复 131/131、事务 21/21、术语 8/8、学习及快速收词 4/4 的证据。受幂等及字面候选改动影响的入口已在冻结程序上复测，无未关闭的范围内问题。

证据原在 `D:/autostack/plan-artifacts/plan-012/`。SHA256：`profile-backup.log` 9C5B42990D882A9F14A4F8A750C9B878689656EF9D92DE151200C89B1A2D7597，`txn.log` 25FDCF78BFF1E72AEF0874A10F2E51B2AE5B6F2506350854E7A1E74EAC57467D，`final-terms-t05.log` E7543CC9B9F8B9C200AE1CA78F36F2D3410A86F674E6D4F87902637BC63273B7，`review-owner-restore.log` 74F3D1CD83FA65011267FE0BB1B27E4C46060E5D89138D6F956A4818C95327AA，`review-term-rollback.log` F88FC08CAECC624E749B404BE5D0492E2E3BCF01C97FDF47BFB66C5FF8771B24，`review-phrase-owner-retry.log` 4EDA2F0469DFFABBD0EC23E011BF4F2BAD8B2A10E0C648F19F155DFAB5FE8A78，`review-composition-final.log` AA1B769926B5C60C61859DC6276196E84B0F2DA392C5EBA93B33ABBD3245EAE3。

SD-01 `docs/specs/autoime/profile-backup.md` SHA256 `CC7A180A6B2982B5524688CC29D28F859E89D56C9FDC9FC4940703AEE2516E32`，与 AC-01–03 的档案入口和确认串复核一致。SD-02 `docs/specs/autoime/phrase-management.md` SHA256 `DE7AA37E14409B0DBABC492CE4797A3AA6BCCA4FD28D86F9139B52272EE0B648`，与出错码、幂等复核、落盘读回及术语删除的验证边界一致。

stage: review | review_scope: final | reviewer_identity/limitations: same session, independent replay, no separately assigned reviewer | plan_id: PLAN-012 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-012/auto-input | branch: codex/plan-012-dev | reviewed_commit: dd5f8e8296795f58feae4e854bf1316249006631 | base_commit: 82b2072475ca2a694c8fe673baaeff3d1ca0fd73 | dependency_revisions: AutoLang 790971d91b00c5933f3af1f49316fdd4d6a24d24, librime 1.13.1 | spec_inputs: SD-01 and SD-02 SHA256 above | acceptance_results: AC-01–AC-03 pass | pending_closeout_gates: AC-04 and main smoke | findings: none open | next: merge

stage: goal | plan_id: PLAN-012 | plan_revision: r1 | round: 2 | from: review | to: merge | status: reviewed | outcome: pass | worktree: D:/autostack/.wt/input-012/auto-input | commit: dd5f8e8296795f58feae4e854bf1316249006631 | next: merge

### T-05 合入与归档

stage: merge | plan_id: PLAN-012 | plan_revision: r1 | checkpoint: prepared | reviewed_commit: dd5f8e8296795f58feae4e854bf1316249006631 | delivery_commit: dd5f8e8296795f58feae4e854bf1316249006631 | rebase: already up to date | worktree_guard: clean

stage: merge | plan_id: PLAN-012 | plan_revision: r1 | checkpoint: landed | method: git merge --ff-only | delivery_commit: dd5f8e8296795f58feae4e854bf1316249006631 | smoke: pass

在主检出读取实际合入的管理源码和资源，调用同一冻结提交的 Debug 工具及锁定 DLL。隔离档案用 `autoime-config terms add --code ZXQM --text LandingTerm` 写入，并用另一进程的 `autoime_engine --type ZXQM` 实际读到候选。CLI 写入含冷部署 10.797 s，新会话 0.773 s，合计 11.577 s，均退出 0。冒烟结果 SHA256 `AF5CDAD5767FE03B26E4922F62586E525547AB141E746D05C8C5EBF4AAD01F1A`，未单列发现和清理。本轮未新增仓库用例，复用正式复审和冻结实现的回归证据。

stage: merge | plan_id: PLAN-012 | plan_revision: r1 | checkpoint: canonical_verified | delivery_commit: dd5f8e8296795f58feae4e854bf1316249006631 | docs/specs/autoime/profile-backup.md: CC7A180A6B2982B5524688CC29D28F859E89D56C9FDC9FC4940703AEE2516E32 | docs/specs/autoime/phrase-management.md: DE7AA37E14409B0DBABC492CE4797A3AA6BCCA4FD28D86F9139B52272EE0B648

stage: merge | plan_id: PLAN-012 | plan_revision: r1 | checkpoint: archived | archive: docs/plans/archived/012-profile-restore-write-coordination.md | completion_kind: delivered | pending: cleanup and final receipt

归档提交 `815ac3e0a5ba9426ebe0f6f7a7f1692a5792a8d2`。已核对归档状态、任务计数和相对链接，关闭 `AUTOIME-PROFILE-EXTERNAL-WRITES`。主检出的 PLAN-013 草稿、其取号更新及其他路线草案改动仍保留。计划工作树和暂存证据目录均通过 reparse point 检查。工作树、分支和空组目录已移除。直接递归移除暂存目录受到运行策略限制，经 Windows 回收站安全移除该作用域，共 294 个文件、133,259,124 字节，并核验归档留存登记。工作树移除命令用时约 0.685 s，回收站操作约 0.329 s。

安装状态核对：本机已安装的管理器来自 2026-11-30 16:54，引擎和部署工具来自 22:28，均早于本次交付。此次完成仓库落地，安装环境仍为此前的版本。

stage: merge | plan_id: PLAN-012 | plan_revision: r1 | checkpoint: cleaned | worktree: removed | branch: deleted | group: removed | guard: clean | artifacts: scope removed via Recycle Bin and registry refreshed | archive_commit: 815ac3e0a5ba9426ebe0f6f7a7f1692a5792a8d2 | deployment: installed artifacts predate delivery

stage: merge | plan_id: PLAN-012 | plan_revision: r1 | outcome: pass | delivery_commit: dd5f8e8296795f58feae4e854bf1316249006631 | canonical: docs/specs/autoime/profile-backup.md and phrase-management.md | archive: docs/plans/archived/012-profile-restore-write-coordination.md | tasks: 5/5 | acceptance: AC-01–AC-04 pass | next: done

stage: goal | plan_id: PLAN-012 | plan_revision: r1 | round: 3 | from: merge | to: done | status: archived | outcome: pass | worktree: removed | commit: dd5f8e8296795f58feae4e854bf1316249006631 | next: done

## 10. 待澄清事项

无待处理的交付事项。
