---
plan_id: PLAN-018
status: archived
completion_kind: delivered
feature_name: Windows 用词和组句质量
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-02
plan_revision: 1
current_step: 6
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md]
new_spec_components: []
touched_goals: []
---

# PLAN-018 Windows 用词和组句质量

## 0. 变更摘要

补充人名、地名和现代术语，改进纯中文及中英混输短句的输入。用同一套冻结语料分别回放改动前后的空档案和学习档案，逐例比较召回、候选名次、选词次数和最终上屏。

## 1. 目标

在 Windows 默认全拼方案的自然候选中补齐有证据的词汇缺口，提高目标词或整句的可达性，并减少有代表性的短句输入操作。用实际选择和提交验证个人学习在重开后仍按原文与标准读音生效。范围为现有离线拼音和中英混输。继续使用已锁定的引擎、基础词库和既有输入设置。

## 2. 架构方案

标准拼音词条进入 `autoime_words` 的自然候选路径，随包项目术语沿用对应资源。引擎通过原有音节图、词频和 `autoime_user` 产生候选及学习。中文短句走原生组句与部分选词路径。中英短句用现有精确别名和英文原样输入拼接，按实际组合边界记录文本及选词代价。质量回放使用同一批固定输入和目标词句，在每套构建的隔离档案中走真实查询、确认和提交。

## 3. 技术栈

librime 1.13.1、Rime YAML、C++ Windows 探针及共享所有者、TSF 宿主、PowerShell 隔离回放。部署仍使用小狼毫 0.17.4 的锁定共享数据。

## 4. 需求分析与背景调查

- 主检出基线 `22a2b0422b9ae70081440a2fb83c650f11678f42`。拼音规范与主方案最近一次相关提交为 `bfb8c44`。开工记录实际构建提交、资源和包内文件哈希。 [拼音质量规范](../../specs/autoime/pinyin-quality.md) · [随包清单](../../../windows/installer/bundle-manifest.json)
- 主拼音译码器使用 `autoime_words` 导入朙月，普通词和补充词共用 `autoime_user`。用户确认后的学习按文字和实际读音归属。项目术语和英文别名各有译码入口，精确别名及个人短码有独立准入。 [主方案](../../../shared/resources/autoime_pinyin.schema.yaml) · [自然词资源](../../../shared/resources/autoime_words.dict.yaml) · [资源来源](../../../shared/resources/README.md)
- 现有 `rime_probe --cases` 只读扫描候选。内建 `t11_partial_commit`、`t12_learning_persist` 及分段事件回放已经覆盖部分选词、真实提交和学习重开，但没有用同一组词句比较四种状态。英文模式的前缀补全有独立合同。 [质量语料](../../../shared/tests/pinyin-quality.json) · [探针](../../../windows/probe/rime_probe.cpp) · [分段事件](../../../windows/probe/segment_cases.cpp) · [英文候选规范](../../specs/autoime/windows-daily-use.md#11-英文候选plan-014)
- 用户选定本次需求并授权在 AutoInput 建档。本会话 `/goal 完成计划018` 已授权实施、独立复审、合同内修复、合入及归档。词条使用合成姓名、可核验的公共地名及原创编写的术语和句子，记录词条来源及读音依据。测试使用隔离目录。

## 5. 详细设计

### 语料与补词

T-01 在改动产品资源前冻结首批 20 个主样例，人名、地名、现代术语、纯中文短句和中英混输短句各 4 个。每例记录 ID、目标文本、按键、适用形态、词句边界及备查读音。有代表性的词再加简拼和全简混输。原有同码控制与必要新控制另计。形如「大兴安岭」「向量检索」「用 Git 查看变更」的词句可以进入初选，T-01 依冻结基线确定最终词和具体按键。首批至少冻结两个需要改善的词条和一个需要改善的短句，留存当时的结果和同码竞争项。

自然词条采用标准音节和与同类词相称的权重。按基线证据决定补缺词还是微调词频。句子用已有组句或分步选择来改善和验收，整句和缩写样例不得成为显式短码或专门的句表捷径。精确英文别名可作为真正在用的分段，完整原样拉丁文本使用现有直输路径。保持程序员符号、英文候选和已交付分段行为。本期使用基础组句机制。

### 回放与统计

- 同一语料按「改动前／改动后 × 空档／学习档」生成逐例矩阵。统一用简体、半角、默认标点及指定模式。每个学习档从同构建的空档单独创建，使用同一份固定选择序列按真实候选选择并成功提交，正常退出所有者后以新进程回放。至少两条在改动前即可找到的候选用于训练对照，冻结训练输入、顺序、次数、原文和读音。
- **召回与名次**按实际显示顺序，从 1 开始计。单词按文字及完整输入范围识别，整句只在覆盖完整组合且文字一致时记整句名次。前五及整表名次分别列出。若只读入口未暴露覆盖范围，T-01 先用实际选择后有无剩余组合核对判断，T-03 固定能复验的证据。若探针限制扫描范围且未扫描完，记「未扫完」，完整扫描后缺失才记「未召回」。中英分段路径报告各适用段的名次，最终文本命中单列。
- **选词次数**计算实际确认候选的次数。冻结每例允许的输入段、分步策略和确认方式，以同一规则选择当前候选的实际位置。翻页、英文直输及切换模式另记，避免把代价转移到未统计步骤。逐例记录最终正文和提交次数。文本不符或无法完成的样例标为失败。
- 查询名次使用只读回放。计数和提交用独立副本，结果不得影响后续样例。升级控制另用冻结旧版本产生的学习档，通过实际部署和新所有者读回。确保新旧版本、两类档案和结果能追溯至引擎、资源及语料哈希。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | docs/specs/autoime/pinyin-quality.md | 增加词句语料、组句回放、四组对照及召回、名次和选词次数口径 | 可以复现默认词频收益及个人学习影响 | AC-01–04 |

## 6. 测试设计

| 用例 | AC | 工作入口与条件 | 可观察结果 |
|---|---|---|---|
| V-01 | AC-01、AC-02 | 以 `rime_probe --schema autoime_pinyin --cases <语料> --cases-only` 和冻结基线采集词条排名。T-01 建立计划新增的 `shared/tests/word-sentence-quality.json` 及其排名回放输入 | 五类语料及控制清单固定。各词类至少一个代表性的全拼目标进前五，基线中选定的两个词条缺口获得召回或名次改善 |
| V-02 | AC-02、AC-03 | T-01 用现有组句及分段入口取基线。T-03 补可重跑的句子事件，验证纯中文和中英短句的候选、部分选择、确认、继续输入及取消 | 已有可完成样例仍得到逐字一致的正文。至少一条冻结短句从不可完成变为可完成，或整句排名提高，或实际确认数下降且未增加翻页及切换操作。Esc 取消不产生额外提交 |
| V-03 | AC-03 | 用 `SelectCandidateOnPage` 等真实提交路径训练，重启共享所有者后读回候选及学习归属。用升级前档案做一组独立控制 | 空档产生零条训练贡献。两条训练词均保留正确读音，重开后相对当次空档至少一条目标名次或选词次数改善。取消不增加学习。同一词的另一读音和同音词保留各自的记录。升级后有效学词可继续使用 |
| V-04 | AC-04 | 运行原有 `pinyin-quality.json`、`single-letter-ranking.json`、`en-admission.json`、`user-terms.json`、`segment-selection.json` 和相关路由夹具。用同包隔离档在记事本和 WinForms 各复验中文及中英短句 | 原有强制断言和验收样例通过。两个宿主最终文本、大小写、空格及选词计数与冻结路径一致。英文直输、程序员标点及已有分段保持原合同 |

所有用例待执行。T-03 提供计划新增的 `windows/ime/tests/run-plan018.ps1` 或等价仓内入口，接受明确的基线与候选构建和隔离根，并输出每例原始观察与四组对照。新格式沿用现有语料约定，现有语料继续由原有入口消费。

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | V-01 的语料、固定训练路径、基线证据和同码控制先于产品改动落定。四种状态均能按用例 ID 对照 |
| AC-02 | work | V-01 的两处词条改进及各词类前五目标通过。V-02 至少一个短句改善，已可完成的强制样例仍正常上屏 |
| AC-03 | work | 原始报告逐例给出召回、名次、确认次数、最终文本及必要的翻页/切换。按 V-03 验证学习隔离、重开和旧档升级 |
| AC-04 | review | V-04 的原有强制语料和两个安装版宿主通过。独立复验一个同码对照、一个学习重开和一条改善短句，核对报告与原始候选及提交 |
| AC-05 | merge | 合入复审版本和 SD-01，将同一语料及可复查结果关联到主线，再归档并核对路线链接 |

## 8. 执行步骤

若当前环境提供 TODO 面板，开工前登记本节任务 ID。

- [x] T-01 冻结词句语料并采集基线
  - owner_stage: work。核对锁定清单与现有探针。用只读排名、现有组句事件及针对性宿主回放采集冷档和学习参考，记录样例、控制、训练和待改善的路径。对应 AC-01，准备 V-01、V-02。
- [x] T-02 补词并改善组句
  - owner_stage: work。依赖 T-01。按证据调整 `autoime_words.dict.yaml` 或相关现有资源，保留原有 Rime/词库格式与按键语义。记录词条来源、读音和权重理由，并回放目标与同码控制。对应 AC-02、SD-01。
- [x] T-03 接入四组回放和学习证据
  - owner_stage: work。依赖 T-01，使用 T-02 结果做对照。复用词句回放和所有者训练入口输出逐例结果，实现 V-02、V-03 可重跑路径。对应 AC-01–03、SD-01。
- [x] T-04 验证旧档、现有语料和实机
  - owner_stage: work。依赖 T-02、T-03。运行 V-01–04，固定包与宿主身份，记录失败、跳过和实际结果。对应 AC-02–04。
- [x] T-05 独立复审指标与回归
  - owner_stage: review。复放冻结样例、同码竞争、升级与正式安装版宿主轨迹，核对统计能由原始证据重算。对应 AC-04。
- [x] T-06 合入规范、更新路线并归档
  - owner_stage: merge。检查受影响回归和新规范证据，核对主线与归档链接。对应 AC-05。

## 9. 复审记录

stage: new | plan_id: PLAN-018 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-06 | acceptance_ids: AC-01–AC-05

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 1 | from: work | to: work | status: executing | outcome: pass | worktree: D:/autostack/.wt/input-018/auto-input | commit: 22a2b0422b9ae70081440a2fb83c650f11678f42 | next: work

拟用实施工作树 `D:/autostack/.wt/input-018/auto-input`，分支 `codex/plan-018-dev`。开工时核对路径、分支、基线及依赖。实施验证后提交独立复审，复审通过后合入归档。

### T-01 冻结

- 语料先于产品资源提交，工作树提交 `e380d53`。20 条主样例按五类各 4 条，另有 16 条形态及控制。冷档完整扫描，陆清禾 252、沈知遥 182、程予安 184、漠河市 221、容器镜像 128 个候选中未召回。其各自首选为「路清河、甚至要、成员、磨合是、容器景象」。`配置容器镜像` 扫完 98 项，首选为「配置容器景象」，分 `peizhi`、`rongqi`、`jingxiang` 三次确认上屏，初次尝试翻页四次。原有 `mohe` 中「磨合」第 1 位、「漠河」第 4 位，`shide` 的「使得」第 2 位。
- 旧包 v0.3.18 SHA-256 `464250A1628F55A74E694360788BF4138ACB91B76FB009F4383F82ABE18416A9`，所有 15 项引擎随包哈希与锁定清单相同，所有者 SHA-256 `4DF152B8CC77787FB7C426FDAA228B61D9E7B3C42A134CDA8F6668AA113AB0CC`。冻结基线记录位于 `D:/autostack/plan-artifacts/plan-018/`，`frozen-rank.log` SHA-256 `786406DE2FE327A2474DE412162447AC0093B572F7FF8C49A5821295F6B2AE65`，`frozen-training.log` `36C69FA12DA3F1CB9D66848DBE1FE0637226E89BDB6AE37F8986F81D2B1E53B4`，`frozen-learned-counts.log` `F6721FFB7A95C62BB6EAD1AAF22A6B06C8EB5CC51830D7B5A7F0FFBE6CC13C14`。编译旧档 8.203 秒，冻结排名约 2.1 秒，学习与确切读音读回通过。
- 顺序训练 `di→的` 两次、`de→的` 两次、`mohe→磨合` 一次、`mohe→漠河` 三次、`lixian→李显` 三次，然后取消 `lixian` 和 `mohe`。重开后读得 `di/的=2`、`de/的=2`、`mo he/磨合=1`、`mo he/漠河=3`、`li xian/李顯=3`。`a/的` 和 `li xian/離線` 无记录。部分选词 `nihaoshi` 选「你好」保留组合，继续 `jie` 选「世界」，一次上屏「你好世界」。

### T-02 至 T-04 实施与自动验证

- 提交 `feda718eda3c709f302faa4dd6abce632362639c`，候选字典 SHA-256 `55819217F8726E215CE2260C583528DD4251C201FBE196B66F8FF40C3A3808AD`，拟合入规范 SHA-256 `DEE6A48C614E6D7EC169D9DBB370B332E98EA0F15772391959127F764AA00B5A`。锁定引擎和基础词库与 T-01 相同。保留同码竞争，补词采用自然音节路径，无整句或短码捷径。
- 四状态各 36 例。旧空档和学习档各 27/36 依冻结选词路径完整上屏，候选构建各 36/36。五条冻结缺口进入前五，依次为陆清禾 1、沈知遥 2、程予安 3、漠河市 1、容器镜像 1。四个状态的「配置容器镜像」依次为未召回、未召回、第 1、第 1，确认数均由 3 降至 1，翻页均由 4 降至 0。两构建各自学习重开后「漠河」4→1、「李显」2→1、`di`「的」15→1，「磨合」仍第 2。Esc 控制无提交，空档所有训练词无贡献。同字两读音、同音不同字和旧档升级计数均与冻结训练一致。
- 报告 `D:/autostack/plan-artifacts/plan-018/matrix-verified.json` SHA-256 `13CA495D383923FAEC7D8A7B19ED1C199513D094E884A81CC07F33F28CEDE9E4`；`Upgrade-9ec5d5c816d24a60a0f7a8fa30efd304/upgrade.json` SHA-256 `F1758A87FF5253A2F4FDAC44D8EACF6CDAF50817812670DDC34D14F5AC94D116`。全量首次收集完成后汇总脚本因未分组的逻辑表达式误判两类排名变化，`feda718` 修复后对同一逐例原始报告重算，确认五处收益。一次定向回放与并发部署重叠，所有者启动耗时 12.693 秒，整例 13.198 秒。后续独立定向四状态为 8.694 秒，完整采集最长逐状态单例 5.900 秒，另有同一只读用例 0.027 秒。
- 候选安装包 `D:/autostack/plan-artifacts/plan-018/AutoInput-PLAN-018-Setup-x64.exe`，34,370,952 字节，SHA-256 `9925FDD8AA97E9DB87D732FB9C163D7563F12DF21FDFCFDC32FC230DEBA26596`。同源码正式打包的 TSF DLL SHA-256 `89CD1B74F1F17537CE38F7B54D19F976F9879232B1155718373212D1F595CE4B`，所有者 `CE867521277D8DECD85ABC5FE8D21384099BC314ACD9ABE647049ABEB4AB5BC7`。显式 Release 编译 19.700 秒，Inno 打包 37.011 秒，15 个锁定分发文件逐项通过。汇总脚本修正不影响该安装包内容。

| 实际检查 | 结果 | 准备或执行墙钟 |
|---|---|---:|
| `run-plan018.ps1 -Phase Prepare` | 两空档及两训练档就绪 | 旧档部署 10.453 秒、训练及复制 3.684 秒；候选部署 8.892 秒、训练及复制 2.302 秒 |
| `run-plan018.ps1 -Phase Replay` + 重算 | 144 次独立档提交观察，144 条只读记录，预期旧版缺失 18 次；修正后断言通过 | 观测及收集 285.049 秒 |
| `run-plan018.ps1 -Phase Upgrade` | 测试目录升级后「李显」第 1，一次确认实际提交，五条训练记录与两个负控制正确 | 部署 12.43 秒，整次 16.87 秒 |
| `pinyin-quality.json`、`en-admission.json` | 61/61、20/20 | 2.492 秒、0.375 秒 |
| `single-letter-ranking.json`、`segment-selection.json` | 2/2、15/15 | 0.584 秒、10.607 秒，后者含 8.807 秒部署准备 |
| `user-terms.json` 与管理器真实 `terms add` | 8/8，两次写入通过。首次并发调用争用部署互斥量退出 7，串行重试通过 | 两次写入与部署 27.800 秒，探针 0.072 秒 |
| `autoime_fixture` 路由、英文、部分选词及学习子集 | 11 例、433 项、0 失败，未选其余 51 例 | 15.819 秒，包含已有的真实引擎 Shift 符号准备及执行 10.115 秒 |
| 旧安装版 WinForms 启动探针和独立桌面输入对照 | 已核对旧安装包及 TSF 激活。旧 WinForms 准备 4 项通过，输入探针失败。另用独立可见 WinForms 和记事本验证键盘输入均未到达 | 旧安装宿主日志 `baseline-host-winforms.log`，SHA-256 `2F19D42AD15CF9C085C0E9FFC17F8F31A343753AD8155E42EEF0F47B4DD87F17` |

新语料逐例最长耗时（四状态最大，秒，包含各例提交的准备和清理，加该状态的只读回放）。各组共用的只读所有者会话准备含在上表。

| 覆盖 | 用例及实际最长耗时 |
|---|---|
| 人名及拼写形态 | name-zhang 1.933、name-lu 2.810、name-shen 2.033、name-cheng 2.028、name-lu-abbr 2.348、name-lu-mixed 2.270 |
| 地名及拼写形态 | place-daxinganling 2.231、place-mohe-city 2.334、place-jiagedaqi 5.539、place-huzhong 2.999、place-jiagedaqi-abbr 2.922、place-jiagedaqi-mixed 2.167 |
| 现代术语及拼写形态 | term-vector 3.432、term-retrieval 2.773、term-prompt 2.463、term-container 2.397、term-container-abbr 2.154、term-container-mixed 2.230 |
| 中文短句 | zh-vector 2.128、zh-container 2.159、zh-world 2.140、zh-update 3.048 |
| 中英短句 | mixed-git 5.017、mixed-sqlite 5.927、mixed-tsf 2.268、mixed-ros 2.714 |
| 同码、读音、部分选词与取消 | ctl-li-xian 4.080、ctl-li-xian-peer 1.939、ctl-de 2.153、ctl-di 2.543、ctl-mohe 2.362、ctl-mohe-place 2.329、ctl-shide 2.265、ctl-partial 2.937、ctl-cancel 2.422、ctl-raw 2.679 |

stage: work | plan_id: PLAN-018 | plan_revision: r1 | outcome: blocked | worktree_path: D:/autostack/.wt/input-018/auto-input | branch: codex/plan-018-dev | base_commit: 22a2b0422b9ae70081440a2fb83c650f11678f42 | code_commit: feda718eda3c709f302faa4dd6abce632362639c | dependency_revisions: librime 1.13.1, Weasel 0.17.4 | task_ids: T-01–T-03 done, T-04 host pending | blockers: physical keyboard delivery in both installed hosts | next_responsible_role: user/interactive Windows

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 2 | from: work | to: user | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-018/auto-input | commit: feda718eda3c709f302faa4dd6abce632362639c | next: user


stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 3 | from: work | to: user | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-018/auto-input | commit: feda718eda3c709f302faa4dd6abce632362639c | next: user

本轮核对候选包哈希未变，本机仍是旧安装版，当前进程未提升。可见 VMware 客机均为 Linux，Windows Sandbox 当前未启用，未发现现成的隔离 Windows 验收环境。

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 4 | from: work | to: user | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-018/auto-input | commit: feda718eda3c709f302faa4dd6abce632362639c | next: user

连续三个目标回合均等待同一实机验收。最新核对显示本机仍为旧 TSF DLL，候选安装器及验收宿主无活动进程，也无新的候选包双宿主结果。

### 2026-12-02 本机安装核验

- 用户准许在本机发起候选包安装并确认权限提示。候选包 SHA-256 与工作记录一致。安装退出 0，TSF 注册、词库部署、用户输入列表登记和安装器内置核验各退出 0，无需重启。安装日志位于 `D:/autostack/plan-artifacts/plan-018/installation-2026-12-02.log`，SHA-256 `77A92EAA49F88A4CE7A2F92BD61F9446E86D4D35C641370C15495CC865DD046A`。
- 已安装 TSF DLL、引擎、主词表及 `rime.dll` 与候选包分发内容哈希一致。以 Windows 原生路径调用安装版 `verify_registered.exe` 退出 0，报告 `registered=1 enabled=1 path_matches_expected=1 version=0.3.18.0`。候选包仍沿用 0.3.18 显示版本，以哈希识别。
- 同包隔离 WinForms 和记事本档案已准备，资源标记 `rfaad529c746307e1`，隔离初次部署 5.550 秒。安装关口通过，待收集双宿主实际输入。

### 2026-12-02 定向复验

- 在干净实施工作树 `feda718eda3c709f302faa4dd6abce632362639c` 使用 `run-plan018.ps1 -Phase Replay -Case <ID>`。本轮为同一会话的定向复验，单独从报告重算排名、文本、确认和翻页，使用与完整矩阵绑定的旧构建、候选构建、隔离档及探针。未新增测试。规范增量仍为 SD-01，核对 SHA-256 `DEE6A48C614E6D7EC169D9DBB370B332E98EA0F15772391959127F764AA00B5A`。未开启待最终条件满足的统一回归。
- 原始逐态观察和子报告哈希汇总在 `D:/autostack/plan-artifacts/plan-018/review-targeted-replay-2026-12-02.json`，SHA-256 `680AE4065C3B452A40F3F9BF071B002517ADE5D47953E73A06E6006F0447B480`。

| 定向输入 | 复核结果 | 四状态进程墙钟 | 最长独立提交用例 |
|---|---|---:|---:|
| ctl-mohe | 两构建的「磨合」空档第 1、学习档第 2，均一次确认 | 9.288 秒 | 2.049 秒 |
| ctl-li-xian | 两构建的「李显」空档第 2、学习档重开后第 1 | 7.796 秒 | 1.411 秒 |
| zh-container | 两个候选档都由未召回改善为第 1，3 次确认、4 次翻页变为 1 次确认、0 次翻页，正文一致 | 8.557 秒 | 1.706 秒 |

- 安装版隔离测试窗口已启动，包括独立回放用 WinForms 和新的记事本进程。WinForms 前一对照窗口曾收到实际文字，验收指定短句尚无记录。新的桌面自动回放遇到 `input_required did not complete within 10 MRTR rounds`，复查两个验收文件尚无指定正文。AC-04 为 partial。等待实际试打后继续 T-04 和最终复审。

stage: review | review_scope: phase | reviewer_identity/limitations: same-session targeted replay | plan_id: PLAN-018 | plan_revision: r1 | outcome: blocked | reviewed_commit: feda718eda3c709f302faa4dd6abce632362639c | acceptance_results: AC-04 partial, three probe controls pass, actual host results pending | next: V-04 installed hosts

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 5 | from: work | to: user | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-018/auto-input | commit: feda718eda3c709f302faa4dd6abce632362639c | next: V-04 installed hosts

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 6 | from: work | to: user | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-018/auto-input | commit: feda718eda3c709f302faa4dd6abce632362639c | next: V-04 installed hosts

候选安装后的第 2 个目标回合。WinForms 和记事本测试进程均存活。WinForms 无上屏捕获，记事本隔离文件仍为 0 字节，尚无新的试打结果。

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | round: 7 | from: work | to: user | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-018/auto-input | commit: feda718eda3c709f302faa4dd6abce632362639c | next: V-04 installed hosts

候选安装后连续三个目标回合等待双宿主实机试打。两个隔离宿主当前存活，WinForms 尚无指定输入记录，记事本验收文件仍为空。T-04 的安装前提已通过，剩余条件是同包两个宿主的真实候选确认及上屏文字。

### 2026-12-02 记事本实机通过

- 用户实际试打。候选安装版记事本进程 41452 使用隔离档 `installed-notepad-2026-12-02`，映射的已安装 TSF DLL 和该档共享所有者均与候选包一致。已保存的正文为「配置容器镜像测试ROS 2接口」，包括大写 ROS 和单个半角空格，文件 SHA-256 `17D32A81C327EEA66D1DC7250FC429EDC697DEB4E5B24E78758C7CA4BD290BB5`。TSF 诊断从 01:52:24 到 01:52:43 记录四次提交，依次为 25.866、33.754、36.560、42.850 秒，对应最后一次完整短句（一段中文、三个混输分段）；此前另有试打，未计入该次计数。
- 独立 WinForms 窗口 `AutoInput PLAN-018 Replay` 进程 16224 同样映射候选包 DLL，使用同包独立档和候选版所有者。初次检查时窗口正文与捕获文件均为空。记事本验收已通过，WinForms 最终试打仍待回读。
### 2026-12-02 WinForms 实机与最终复审

- 用户完成 WinForms 隔离窗口试打。进程 16224 映射已安装候选 DLL `89CD1B74F1F17537CE38F7B54D19F976F9879232B1155718373212D1F595CE4B`，连接同包所有者并使用独立测试档。WinForms 上屏文件与记事本逐字节相等，正文均为「配置容器镜像测试ROS 2接口」，SHA-256 `17D32A81C327EEA66D1DC7250FC429EDC697DEB4E5B24E78758C7CA4BD290BB5`。
- WinForms TSF 诊断在 01:58:50.533、53.178、54.429、56.340 各记录一次提交。记事本最终一轮有四次提交，时刻见上节。两边的试打路径各为完整中文短句一次确认，混输三段各一次确认。正文、大小写、半角空格和计数通过。
- 最终复审在同一会话重建证据，使用已冻结提交、语料、依赖、原始报告和独立发起的定向复验。AC-01 冻结顺序和 36 条四状态一一对应通过。AC-02 五个召回缺口进入前五，组句及保留控制通过。AC-03 全部计数、读音、旧档升级及取消验证通过。AC-04 的双宿主、三项定向复验和既有回归通过。SD-01 的 [拼音质量规范](../../specs/autoime/pinyin-quality.md) 经核对与冻结行为一致。
- 回归复用同输入、同探针和同源码的有效结果。拼音 61/61，英文别名 20/20，单键 2/2，分段 15/15，个人术语 8/8，11 个相关路由夹具 433 项零失败。定向复验墙钟 9.288、7.796、8.557 秒，完整矩阵逐例计时见上文。本轮核对双宿主保存结果和四次提交事件，无新增测试或构建。

stage: review | review_scope: final | reviewer_identity/limitations: same-session evidence reconstruction | plan_id: PLAN-018 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-018/auto-input | branch: codex/plan-018-dev | reviewed_commit: feda718eda3c709f302faa4dd6abce632362639c | base_commit: 22a2b0422b9ae70081440a2fb83c650f11678f42 | dependency_revisions: librime 1.13.1, Weasel 0.17.4 | spec_inputs: docs/specs/autoime/pinyin-quality.md SHA-256 DEE6A48C614E6D7EC169D9DBB370B332E98EA0F15772391959127F764AA00B5A | acceptance_results: AC-01–04 pass | findings: none | next: merge AC-05

### 合入与归档

- 复审工作树通过 `wt-guard.ps1`，无重解析点。相同 Git 基线上的 rebase 未改写提交，`git merge --ff-only codex/plan-018-dev` 将 `main` 从 `22a2b0422b9ae70081440a2fb83c650f11678f42` 快进到复审提交 `feda718eda3c709f302faa4dd6abce632362639c`。
- 主线规范 `docs/specs/autoime/pinyin-quality.md` SHA-256 `DEE6A48C614E6D7EC169D9DBB370B332E98EA0F15772391959127F764AA00B5A` 与冻结 SD-01 一致。主线 `rime_probe --cases shared/tests/pinyin-quality.json --cases-only --require-prepared` 61/61，探针加载准备 9 毫秒，探针与已安装注册复核总墙钟 3.363 秒，日志 SHA-256 `C2040B0FD643827676935F998550880CAC841FD3AE721442BD2A47D0D8CF6414`。已安装词表与主线文件哈希相同，已安装注册核验退出 0。本步骤无新增测试或生产构建。
- 归档正文及路线导航指向实际归档路径，全部内部文件链接可解析；归档时 5 项已完成，剩余 T-06 清理。

stage: merge | plan_id: PLAN-018 | plan_revision: r1 | checkpoint: prepared,landed,canonical_verified | delivery_commit: feda718eda3c709f302faa4dd6abce632362639c | next: archive link gate and cleanup

- 已校验归档任务、相对链接和路线导航，并确认归档材料由提交 `a8a174a613b3a6d198b3a6b0a62f261c350dbc38` 签入。路线中本计划的改动已单独暂存提交，既有的 PLAN-013 和其他路线编辑保留在工作目录。
- 两个隔离测试窗口已关闭。工作树和临时分支已移除，空组目录已清理。工作树和证据目录均通过重解析点检查；4,313 个计划临时文件（2,512,696,462 字节）移入回收站，原证据目录已不存在。证据摘要、命令、结果和哈希已纳入归档。
- 已安装的候选程序和词表与主线核验结果一致。AC-05 通过，六项任务全部完成。

stage: merge | plan_id: PLAN-018 | plan_revision: r1 | outcome: pass | checkpoint: archived,cleaned | delivery_commit: feda718eda3c709f302faa4dd6abce632362639c | archive_commit: a8a174a613b3a6d198b3a6b0a62f261c350dbc38 | acceptance_results: AC-05 pass

stage: goal | plan_id: PLAN-018 | plan_revision: r1 | from: reviewed | to: archived | outcome: pass | next: done
## 10. 结项说明

实机验收、回归和复审已通过。安装前的等待与两宿主结果保留在 §9。
