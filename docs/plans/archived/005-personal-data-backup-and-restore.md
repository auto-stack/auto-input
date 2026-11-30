---
plan_id: PLAN-005
status: archived
feature_name: AutoInput 个人数据离线备份与恢复
author: [Codex]
created_at: 2026-11-28
updated_at: 2026-11-30
plan_revision: 1
depends_on: [PLAN-004]
current_step: 6
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/phrase-management.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: [docs/specs/autoime/profile-backup.md]
touched_goals: []
---

# PLAN-005 AutoInput 个人数据离线备份与恢复

## 0. 变更摘要

提供个人档案的单文件离线备份、只读恢复预览与事务化恢复。可把输入设置、显式短语、个人英文术语和引擎学习带到新的 Windows 档案。个人自然拼音词已随版本交付时，由同一备份入口覆盖。 [路线图](../../ROADMAP.md) · [Windows 日用设计](../../design/05-auto-input-windows.md#8-日用能力盘点)

## 1. 目标

- 普通用户可从输入设置页导出并执行预览、确认恢复。管理器 CLI 使用同一业务入口，供自动化和离线处理使用。
- 一份备份能在全新档案恢复配置、两条同码不同文字的短语、英文个人术语和已验证的学习结果。重开后，从真实输入宿主仍可使用。
- 非空档案的恢复首期采用显式整档替换，开始前建立可独立恢复的旧档快照。预览清楚标注替换范围，显示各层是否存在和记录数。坏档、用户取消、并发变更、写入或部署失败时保留此前有效档案。

首期覆盖同一版本档案合同下的 Windows 11 x64 离线恢复。沿用现有文本 TSV 命令。跨系统、跨不兼容引擎版本、云同步、词频合并和带账户服务的备份另行评估。

## 2. 架构方案

输入设置页或管理器 CLI → 档案备份服务 → 当前用户档案的独占协调 → 可验证快照文件。恢复由同一服务先预检，再在独立 staging 档案恢复并校验，最后按目标用户数据根发布。

普通宿主仍通过共享所有者访问生产学习库。备份和恢复都沿档案根查找真实所有者。涉及所有者重开时等待已确认的库释放，并持有协调锁至验证或回滚完成。最早可以独立运行 T-01 的隔离引擎探针。设置快照和用户入口在 T-05 结合 PLAN-004 验收。 [共享引擎生命周期](../../design/07-auto-input-shared-engine.md#4-所有者生命周期) · [PLAN-004](004-windows-input-preferences.md)

## 3. 技术栈

Windows 11 x64、C++ 共享引擎、librime 1.13.1、Auto 与 ACE AV 的 `autoime-config`、现有原生部署流程。执行和独立复审顺序使用 `D:/autostack/auto-input` 的 `main`，以隔离的合成档案运行。实施日志与原始证据保存在 `D:/autostack/plan-artifacts/plan-005-auto-input/`，持久验收只记录结构、数量、身份及状态。

## 4. 需求分析与背景调查

用户于 2026-11-28 确认建立路线图中下一批两项计划。本案交付离线备份与恢复的实施契约。调查基线为 `04b0cd18154c324e1c0518591cabdd7e54cbac95`。

| 已观察事实 | 本案约束 |
|---|---|
| [管理器](../../../manager/README.md#commands) 已有 `phrases`、`terms` 导入导出，以实际 `custom_phrase.txt` 和个人英文术语表为来源。 | 复用现有解析、同码键和验证事务，保留原有命令与文件内容语义。 |
| [日用规范](../../specs/autoime/windows-daily-use.md#2-多宿主共享引擎与学习) 规定每个用户数据根只由一个共享所有者写入，学习和显式短语分域。`kShutdown` 在 finalize 前应答。 | 单靠收到关闭应答还未证明引擎释放词库。T-01 以重新打开、刷新后的词频和跨进程互斥为准。 [所有者实现](../../../windows/engine/engine_server.cpp) |
| 锁定版的 `sync_user_data` 会清理会话并调度维护。其接口返回值无法单独证明词频快照已完成或目标已经恢复。 | T-01 在隔离新档案验证规范快照和恢复候选路径，测失败、活动会话边界及维护完成条件。 [librime 1.13.1 实现](https://github.com/rime/librime/blob/1.13.1/src/rime_api_impl.h) |
| [PLAN-004](004-windows-input-preferences.md) 将固定配置存取和应用边界，[PLAN-003](003-personal-chinese-lexicon-and-tray-quick-add.md) 将交付自然拼音词库。 | T-05 接入 004。003 已进入目标发行版时接入其正式数据接口并跑整档回放。旧档案可缺少该可选层。 |

## 5. 详细设计

### 档案内容与预览

单文件具备格式版本、兼容身份、层标识、完整性摘要和数据。首版白名单为 AutoInput 输入设置、显式短语、英文术语、学习快照与按发行能力提供的自然拼音个人词。部署缓存由恢复目标重新生成。运行日志、密钥、安装文件和用户绝对路径排除在快照外。快照是含个人数据的本地文件，由用户选择目的地。

预览校验格式、大小、版本、完整性和各层业务数据，给出备份来源版本、目标档案、分层状态及替换范围。归档成员只能映射到已声明的档案层，无效路径、未知格式、重复成员和超限输入在触碰活动档案前拒绝。T-01 依据代表性档案和容器选择固定单项与总量上限及错误分级。非空档案的确认绑定当前备份摘要、目标档案与有效版本，变更后需要重读预览。相同的整个备份再次恢复，不叠加词频或增加重复词。

### 发布与恢复

导出建立一致的版本视图，完整写入并复读通过后才发布备份文件。若与用户输入或词表部署冲突，等待安全边界或报告忙，保留先前输出。

恢复先在目标用户范围内的隔离档案校验短语、术语、设置、学习记录及真实召回，再将完整版本发布到目标。共享所有者及客户端在恢复期间继续遵循单一写入和会话失效约定。替换现有档案前，保留与待恢复数据独立的旧档快照。用版本切换或可恢复事务日志保证中断后只可读取一整份有效档案。在任何宿主重新打开该用户词库前完成必要的恢复。新版本校验失败则恢复旧版，明确报告结果。

管理器新增 `profile backup`、`profile preview`、`profile restore` 三个入口，接收用户选择的文件与显式目标档案，默认目标沿现有管理器规则解析。非空目标由预览或等效确认结果授权替换，恢复执行前复核该绑定。

由 T-01 选择满足上述要求的学习快照机制。若锁定 API 的同步路径会触发会话重建或合并，只把实证可控的操作纳入备份服务。交付路径复用普通用户权限，不把备份解析、写入或任意文件路径扩展到提升权限的共享所有者入口。 [所有者权限台账](../DEBTS.md#autoime-owner-integrity)

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | `docs/specs/autoime/profile-backup.md` | 定义备份格式、支持的数据层、只读预览、确认、幂等和事务恢复。 | 固定恢复与数据所有权。 | AC-01–05 |
| SD-02 | modify | `docs/specs/autoime/phrase-management.md` | 保留已有 TSV 合同，增加档案备份的管理入口及其与分层数据的关系。 | 同码语义与旧自动化兼容。 | AC-01、AC-04、AC-05 |
| SD-03 | modify | `docs/specs/autoime/windows-daily-use.md` | 增加所有者协调、发布恢复和安装版验收。 | 保证双宿主读到一致档案。 | AC-03、AC-05 |

## 6. 测试设计

以下均为待执行验收。用隔离合成档案，通过管理器与现有引擎回放。`windows/ime/tests/run-t04.ps1`、`manager/scripts/test.ps1` 和 `windows/installer/run-t07.ps1` 作为兼容回归。新增 `manager/tests/profile-backup.ps1` 作为隔离备份回放入口，由 T-02 建立并随 T-03 至 T-05 增加用例。用 `pwsh -NoProfile -File manager/tests/profile-backup.ps1` 执行，失败用例必须验证明确错误及数据回读。

| 用例 | 入口与输入 | 预期与区分性 |
|---|---|---|
| V-01 | 从设置页与 CLI 导出带配置、两个同码短语、个人英文词及已训练候选的档案。预览后恢复到新档案并重开。 | 配置正确，两条同码词和英文词均可选。学习候选在训练前后的区别仍可测，能区分只恢复文本词表的实现。若交付版含 003，再验证同一自然词三种拼法。 |
| V-02 | 以 CLI 预览或恢复摘要错误、截断、未知格式、越界／重复成员及超限备份。 | 明确分类失败。活动档案哈希与实际召回保持此前结果，越界目标无写入。 |
| V-03 | 两真实宿主交错确认候选与导出。恢复时分别在 staging 校验失败、发布中断和发布后确认前重开注入故障。 | 导出是完整的一代状态或明确忙。恢复失败并重开后得到旧档，恢复完成后只读到新档。旧词库的同码与已学习结果均可复验。 |
| V-04 | 对非空档案预览，分别取消、在确认前改目标、确认替换、再次恢复同一备份。 | 取消与过期确认无修改。替换前旧档快照可恢复。重复恢复词条数和学习状态一致。 |
| V-05 | 实际离线包由普通用户从设置页操作。复验旧 `phrases`／`terms` TSV 路径和再部署。 | 预览、确认和失败回读在可见入口可操作。旧命令仍符合已有规范。核对包、加载的引擎与档案身份。 |

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 证明现有各层从同一快照恢复、同码保留和学习跨重启可用。 |
| AC-02 | work | V-02 证明无效输入提前拒收，目标及档案外文件保持原状。 |
| AC-03 | work | V-03 证明所有者协调、版本一致、失败回滚，重开后仍可正常输入。 |
| AC-04 | work | V-04 证明确认与当前目标绑定，旧档可恢复，恢复幂等。 |
| AC-05 | work | V-05 证明实际安装版入口可达、权限合适，TSV 和部署回归通过。 |
| AC-06 | review | 独立在冻结提交复核 V-01–05、实际所有者和事务失败证据、兼容边界与 SD-01–03。 |

2026-11-30 状态：AC-01–AC-04 由 `manager/tests/profile-backup.ps1` 与真实窗口/
引擎证据覆盖；AC-05 已由安装版 0.3.9 的 `run-t07` 27/27 和设置窗口
备份→预览→恢复走查覆盖；AC-06 已完成两轮独立只读复核（`9da81d9`，残余 R1–R7
见 §9）并核对安装版证据。

## 8. 执行步骤

实现前在可用任务面板登记任务 ID。首个依赖就绪任务为 T-01。早期隔离验证可先做，T-05 等待 004 的配置和入口合同。

- [x] T-01 验证学习快照及协调边界
  - owner_stage=work。在隔离档案用真实 librime 将已有学习迁到新档案，记录所选快照机制、维护和释放证明、备份容器及资源上限、并发退出条件。以 V-01 的学习控制和 V-03 的所有者控制收口。AC-01、AC-03。
- [x] T-02 实现导出与只读预览
  - owner_stage=work。依赖 T-01。沿 `manager/src/main.at` 及部署工具的业务入口，新增档案导出、预览的验证与结构化结果。V-01、V-02，AC-01、AC-02。
- [x] T-03 实现事务恢复
  - owner_stage=work。依赖 T-01、T-02。复用 `windows/ime/deployment.cpp` 与共享所有者协调，交付分层恢复、新档部署、确认绑定和旧档回滚，扩展隔离备份回放。V-01、V-04，AC-01、AC-04。
- [x] T-04 验证并发和失败重开
  - owner_stage=work。依赖 T-03。沿 `windows/probe/shared_probe.cpp` 和部署套件补并发、坏档及中断反例，通过 V-02–04 和现有 TSV 与部署回归。AC-02–04。
- [x] T-05 接入设置并验收离线包
  - owner_stage=work。依赖 T-02–04 和 004。接入实际设置入口和输入配置层，按目标发行能力验证 003。完成 V-01、V-05、实体包身份核对和规范增量草案。AC-01、AC-05。
- [x] T-06 独立复核
  - owner_stage=review。依赖 T-05。复核冻结提交、恢复失败的直接证据、兼容报告及 SD-01–03。AC-06。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-005 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–06 | acceptance: AC-01–06

计划草案已核查相关版本、所有者和资料来源。格式探针、端到端恢复和实机操作待执行。

stage: work | repository: auto-input | plan_id: PLAN-005 | plan_revision: 1 | outcome: pass（T-01–T-04；T-05 部分）| worktree_path: D:/autostack/auto-input | branch: main | base_commit: 6980c93 | code_commit: a5fee5c（含两轮复审及残余项修复；实现首提交 23799a5）| dependency_revisions: 无 | task_ids: T-01、T-02、T-03、T-04（T-05 部分）| evidence: D:/autostack/plan-artifacts/plan-005-auto-input/ | blockers: 安装版 V-05 需要管理员安装 0.3.9；2026-11-30 已询问，未获答复 | next_responsible_role: review T-05/T-06

2026-11-30 执行 T-01–T-04，交付设置窗口入口、0.3.9 离线包和规范增量；安装版 V-05 待授权。

| 任务 | 交付与证据 |
|---|---|
| T-01 学习快照 | 真实 librime 在隔离档案训练「妳好」（`sd`/`nihao` 非首选，召回名次 2），优雅结束引擎后复制 `autoime_user.userdb` 到新档案并部署，名次为 1（与源一致）。因此快照机制固定为“所有者停止/档案锁内复制 LevelDB”，而不是运行中拷贝。探针还发现一次性 `--type` 进程从不 finalize librime，学习未落盘；已修 `RunHeadless`/`RunBatch` 收尾并成为 V-01 的区分性证据。容器固定为 `AIPROF01` 头 + 清单 + 逐成员 SHA-256 + 整体 SHA-256；上限 256 MiB / 单文件 64 MiB / 4096 成员 / 路径 200 字节。 |
| T-02 导出与预览 | `windows/engine/profile_backup.cpp` 实现五层白名单、路径语法、重复/未知成员、清单一致性、逐成员与整体摘要校验；`profile preview` 只读输出层记录数。管理器新增 `profile backup|preview|restore`，经 `autoime_engine.exe --profile-*` 执行。 |
| T-03 事务恢复 | 恢复先完整校验，再停止服务中的所有者并取得每档案互斥量；写旧档快照（默认 `<target>.pre-restore-<UTC>.aipb`）、在暂存档案用真实引擎部署并核验短语/术语/个人词条召回，随后按日志交换目录并发布设置。暂存、发布或发布后核验失败均回滚；发布中断由下一次操作按日志收敛。设置窗口增加「备份个人数据…」「预览备份…」「恢复备份…」，由所有者先结束 librime 再重启，活动会话全部失效。 |
| T-04 并发与失败 | `manager/tests/profile-backup.ps1` 131 检查 0 失败：V-01 分层恢复与学习跨进程（基线名次 >1）、V-02 坏摘要/截断/未知版本/路径穿越/重复/未知成员/未知清单字段且目标逐字节不变、V-03 所有者退出、活动组合忙（7）、并发恢复（0+7）、暂存/发布/核验失败回滚、发布中断、发布后交换中断、回滚中断恢复、设置窗口回调路径与第二写者拒绝、V-04 确认串绑定（含同层不同目标）、旧档快照、重复恢复层计数一致、旧 `phrases`/`terms` export 回归。现有 `windows/ime/test.cmd` 49 例 3909 断言 0 失败；`manager/scripts/test.ps1` 34/34；`run-plan003.ps1` 27/27；`run-plan004.ps1` 40/40；`run-t04.ps1` 32/32；个人英文术语语料 8/8（`rime_probe --cases user-terms.json`，本机未装小狼毫，直接用随包 `rime.dll`/`data` 回放）。 |
| T-05 设置与离线包 | 设置窗口三项按钮已由真实窗口枚举确认，保存/关闭保持在客户区；0.3.9 包：包 `6EB529CC1E69FE24EC2ABDC4E6ADE5CDD7C5D8AA0C94F542D3970C4B56939812`（9,386,658 字节）、DLL `1D690993…6CA888`、引擎 `0075E170…B7E443`、部署工具 `B2F86857…52209`、`rime.dll` `2D8F1BC3…9C45B`、管理器 `32448C3A…9B859CCD`、TSF 版本 0.3.9.0。`run-t07.ps1` 27 项中 24 项通过；三项“安装版文件与包一致”因本机仍是 0.3.8 失败。实际安装需要 UAC，2026-11-30 询问未获答复，未执行。 |

stage: goal | plan_id: PLAN-005 | plan_revision: 1 | round: 1 | from: drafting | to: executing | status: archived | outcome: pass（自动化）/ waiting（安装版）| worktree: D:/autostack/auto-input | commit: 23799a5 | next: user（安装授权）

stage: review | review_scope: final | reviewer_identity: 独立只读子上下文（未参与实现）| plan_id: PLAN-005 | plan_revision: 1 | outcome: needs_fix | reviewed_commit: 23799a5 | findings: P1-1 设置窗高度截断保存/关闭（回归）、P1-2 提交内缺发布后交换崩溃恢复、P2-1 恢复后设置窗陈旧、P2-2 确认未绑定目标且存在 TOCTOU、P2-3 回滚失败仍删日志、P2-4 日志路径未校验、P2-5 版本身份不一致、P2-6 设置窗所有者路径无自动化、P3 若干 | next: work

2026-11-30 第一轮独立复审。复审用真实窗口测量确认设置窗客户区仍为 292 而保存/关闭在 300..328（P1-1），并指出提交 23799a5 的发布后交换崩溃恢复会把旧设置写回新档案（P1-2）。修复提交 b93b132：高度 342 + 夹具断言、`target_is_new`/`PublishSettingsFromTarget`、确认串（档案摘要 + 规范目标 + 稳定层）、回滚保留日志、日志路径校验、版本头、所有者回调测试、活动组合忙、备份目标/快照守卫、NTFS 别名、读回复核。设置窗恢复后重新读回控件。

stage: review | review_scope: final | reviewer_identity: 同一独立只读子上下文 | plan_id: PLAN-005 | plan_revision: 1 | outcome: needs_fix（残余）| reviewed_commit: b93b132 | findings: N1 回滚中恢复删旧档、N2 日志路径拼写敏感、N3 状态写失败未检查、N4 确认摘要读取学习库、N5 所有者路径先绑定后收敛、N6 所有者测试绕过单写者、N7 测试区分性、N8 文档 | next: work

2026-11-30 第二轮独立复审：P1/P2 原项均关闭；新发现 N1–N8。修复提交 9da81d9：先处理 rolling_back/rolled_back、检查状态写、规范化日志路径、稳定层摘要不读学习库、所有者先收敛再绑定、拒绝第二写者、补充回滚中断/同层跨目标/学习文件哈希/所有者忙用例、文档补 `--user-data-dir`。

stage: review | review_scope: final | reviewer_identity: 同一独立只读子上下文 | plan_id: PLAN-005 | plan_revision: 1 | outcome: pass（代码与规范；安装版门未开）| reviewed_commit: 9da81d9 | residual: R1–R7（P3）| next: work（残余）→ user（安装）

2026-11-30 最终确认：N1–N8 全部关闭，未引入新的 P1/P2。R2（旧档原本无设置时回滚未删除设置）、R3（旧树消失时把旧设置混入未验证新树）、R4（回滚移动后崩溃未覆盖）、R6（跨目标测试前提未断言）已在 a5fee5c 修复；R1（日志写失败时保留未验证新档）、R5（本记录）、R7（备份内容错误仍返回 4）分别接受/已更新/保留为低影响。最终 `manager/tests/profile-backup.ps1` 131 检查 0 失败。

2026-11-30 安装版 V-05（管理员安装 0.3.9 后）：

- 安装包 `6EB529CC…9812`（9,386,658 字节）；安装版 DLL `1D690993…6CA888`、引擎 `0075E170…B7E443`、部署工具 `B2F86857…52209`、`rime.dll` `2D8F1BC3…9C45B`；`run-t07.ps1` 27/27。
- 设置窗口（安装版 `C:\Program Files\AutoIMEutoime_engine.exe`，隔离档案
  `%TEMP%\plan005-installed`）：真实文件对话框完成「备份个人数据…」→
  `Documents\AutoInput-profile.aipb`（6,197 字节，摘要 `294fc82c…`，来源 `0.3.9`）；
  「预览备份…」状态行「已预览」；修改档案后「恢复备份…」经预览与确认，状态行
  「恢复完成。旧档快照：`…pre-restore-20261130-043351.aipb`」。
- 恢复后设置窗自动读回简体/繁体 = 繁体、全角；引擎回读 `traditional=1 full_width=1`；
  备份中的个人词「甲词短语」rank 1，备份后新增的「乙词短语」rank 0，学习词「妳好」
  rank 1；旧档快照可再次预览。
- 安装版 TSF `registered=1 enabled=1 path_matches_expected=1`；`verify_registered`
  的固定版本字段仍为 `0.3.8.0`，而文件 StringFileInfo/哈希均为 0.3.9，记入
  [AUTOIME-TSF-VERSION-RESOURCE](../DEBTS.md#autoime-tsf-version-resource)。

stage: merge | repository: auto-input | plan_id: PLAN-005 | plan_revision: 1 | outcome: pass | delivery_commit: a5fee5c（代码与测试）+ b048288/4dc8296（复审与安装门记录）| canonical: docs/specs/autoime/profile-backup.md、phrase-management.md、windows-daily-use.md | archive_path: docs/plans/archived/005-personal-data-backup-and-restore.md | cleanup: plan-artifacts/plan-005-auto-input 折入本文件后删除

2026-11-30 合并归档。检查点：

| 检查点 | 证据 |
|---|---|
| prepared | 两轮独立复审通过（代码/规范；残余 R1–R7 已处理或接受）；安装版 0.3.9 `run-t07` 27/27；设置窗口备份→预览→恢复通过 |
| landed | 本仓按 [AGENTS.md](../../../AGENTS.md) 在 `main` 开发，无开发分支；实现与修复提交均在 `main`，历史线性 |
| canonical_verified | `profile-backup.md`（格式/层/确认串/事务/退出码）、`phrase-management.md` 备份入口、`windows-daily-use.md` §2.2，与代码逐条对照 |
| archived | 本文件位于 `docs/plans/archived/`，`status: archived`、`current_step: 6`；ROADMAP/DEBTS/规范链接指向该路径 |
| cleaned | 除本文件与债务台账外的 plan-005 证据在摘要折入后删除；构建产物与安装包为本地忽略数据 |


## 10. 待澄清事项

- T-01 已固定：停止所有者/档案锁内复制 `autoime_user.userdb`；容器限额与错误分级见
  [profile-backup.md](../../specs/autoime/profile-backup.md)。
- 004 设置字段与 003 自然拼音词层已按交付版本接入；旧档案缺个人中文词层时按缺省
  处理，带该层的档案由 0.3.9 及更新版本恢复。
- 安装版 V-05 已关闭：管理员安装 0.3.9 后 `run-t07.ps1` 27/27，设置窗口
  备份→预览→恢复走查通过（见 §9）。两次被取消的非管理员 UAC 尝试只保留为历史，
  不再是验收门。
- 安装版 TSF 固定版本字段仍为 `0.3.8.0`（StringFileInfo 与哈希为 0.3.9），
  记入 [AUTOIME-TSF-VERSION-RESOURCE](../DEBTS.md#autoime-tsf-version-resource)。
