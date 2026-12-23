# AutoInput 可选语法模型与长句规范（PLAN-024）

本规范定义可选 Octagram（万象语法模型）资源加载、模型锁定、启停、回退、
A/B 对照及长句评测边界。自然拼音召回、术语/简拼断言、单字学习、`essay.txt`
排序基准与 Shift/英文准入仍由[拼音质量规范](pinyin-quality.md)强制执行；
本规范不改变其中的任何强制目标。长句评测与这些既有断言的关系见下文
「与拼音质量规范的分界」。

## 平台能力与模块事实（实测）

- **模型格式**：`librime-octagram` 的 `GramDb` 使用 `Rime::Grammar/1.0` 双数组
  前缀树格式；`.gram` 文件偏移 0 处 17 字节为 `Rime::Grammar/1.0`。模型键是
  UTF-8 汉字序列（`Octagram::Query` 对上文汉字与候选汉字编码查询），因此与
  AutoInput **无调拼音**兼容，不需要给主词库或输入码加声调。
- **Windows（随包 librime 1.13.1，`rime.dll` SHA-256
  `2D8F1BC3…C45B`）**：`octagram`/`grammar` 模块内嵌在 DLL 中，
  `kDefaultModules` 实测为 `['default', 'lua', 'octagram', 'predict']`。
- **Linux（Nix flake 锁定 librime 1.16.1，`librime-octagram`
  `0-unstable-2024-11-18` rev `dfcc151`）**：Octagram 静态编进 `librime.so`，
  `kDefaultModules` 实测为 `['default', 'lua', 'octagram']`。
- **默认已加载模块但无模型**：两端 `octagram` 都在默认模块列表中，组件
  `Grammar::Require("grammar")` 默认非空，`Poet` 默认已走 BeamSearch；未设
  `grammar/language` 时 `Octagram::db_` 为空，查询恒返回默认
  `non_collocation_penalty`（-12）。因此「A 不加载模块」与「A 不配置模型」
  不等价；本规范的 A（原版默认）是**默认模块 + 未设 `grammar/language`**
  的原方案，B 与 A 使用同一 `rime.dll`/librime、同一 `shared/resources`、
  同一词库和 `essay.txt`，唯一差异是 B 配置了经核验的 `grammar/language`
  与语法参数。排查参照 `no-octagram` 模块列表（`default,lua,predict`）仅用于
  解释模块存在本身的影响，不作为产品默认。
- **语法参数路径**：`ScriptTranslator` 把方案根 `Config*` 传给 `Poet` 和
  `Octagram`，所以配置键在方案根 `grammar/`（不是 `translator/grammar`）。
  模型搜索顺序为用户数据目录 `<language>.gram` 优先、共享数据目录其次
  （`FallbackResourceResolver`）；`language` 也可为去掉 `.gram` 后缀的绝对
  路径词干，`std::filesystem` 拼接绝对右操作数后仍指向该绝对路径。

## 资源清单与许可核验

- 锁定清单：`shared/resources/grammar-model.json`（随 `resources` 复制到
  用户资源源目录；Linux CMake 安装包含同名 JSON）。当前锁定：
  - 文件：`wanxiang-lts-zh-hant.gram`
  - 语言 ID（Wanxiang 上游名）：`wanxiang-lts-zh-hant`
  - 字节：`384967724`
  - SHA-256：`00F747B9B0DF1867E638244B599C2DD2FAF394C2986B07748440A4A5D9C10175`
  - 来源：`https://github.com/amzxyz/rime-wanxiang-data/releases/download/LTS/wanxiang-lts-zh-hant.gram`
    （release `LTS`，本快照资产更新时间 `2026-12-22T09:07:49Z`，本地文件摘要与
    GitHub API `digest` 字段核对一致；上游 LTS 资产每日更新，后续同步必须
    重新固定摘要并重新跑 A/B）
  - **为何选 `zh-hant` 而非 `zh-hans`（字形匹配与独立选型）**：librime 的
    `Octagram::Query` 在 `script_translator` 内部用词典 `entry->text` 汉字序列
    查询模型，发生在 `simplifier`（朙月 `t2s`）简繁过滤**之前**。AutoInput 的
    朙月系 `luna_pinyin.dict.yaml` 内部词条是繁体（如「項目」「自動」，简体
    「项目」零条），而上游万象简体词库是简体内部编码（配 `s2t` 转繁）。因此
    简体 `zh-hans` 模型键与 AutoInput 内部繁体候选大量不匹配；`zh-hant` 的
    汉字键与内部候选字形一致。模型变体只用**独立选型语料**
    `shared/tests/grammar-selection.json`（25 条主样本 + 5 条共享保护控制，
    主样本键流与目标同冻结验收集 `long-sentences.json` 零重叠）按预先声明规则
    选定：A1 关闭主样本首选/前五为 15/25、15/25；固定上游默认参数下 B-`zh-hans`
    为 17/25、17/25（日志仅加载 `zh-hans.gram`），B-`zh-hant` 为 19/25、19/25
    （日志仅加载 `zh-hant.gram`）；两候选保护控制均 5/5。按「首选数高者优先、
    前五决胜、保护少失败决胜、仍同分选 `zh-hant`」规则选定 `zh-hant`。
    未在选型集或验收集上调整数值参数；选型前在验收集上对 `zh-hans` 的一次
    探索性冒烟观察（35 个目标 `text_rank`/`first` 与 A1 无差异，但确认模型已
    加载）不作为验收成绩，也不据此反复试参。
  - 语法参数：`collocation_max_length=6`、`collocation_min_length=2`、
    `collocation_penalty=-14`、`non_collocation_penalty=-6`、
    `weak_collocation_penalty=-100`、`rear_penalty=-18`（沿用上游参数初值；
    参数调整只允许在调参集上进行，验收集冻结后不得反复试参）。
- **许可与分发边界**：`rime-wanxiang-data` 根 `LICENSE` 为 CC BY 4.0；
  `LICENSE-SCOPE.md` 逐名点出词库、拼音数据、文档和数据说明按 CC BY 4.0 授权，
  未单独点名生成的 `.gram` 语法模型（README 将语法模型与词库并列为项目原创
  数据资产；第三方 `pypinyin`/工具代码另有 MIT/未授权声明）。审慎处理为：
  `redistribute_in_installer: false`——**git 与 Windows 安装包均不分发
  384 MB `.gram` 模型，也不分发其工具脚本**；只分发几十行 JSON 锁定清单与
  本仓原创代码/文档。用户自行获取模型后放在本地路径，经清单大小与 SHA-256
  校验后才启用。若日后要随包分发，须先取得上游对 `.gram` 模型 CC BY 4.0 覆盖
  范围的明确确认并按 CC BY 4.0 署名登记。

## 可选配置与部署契约

### 方案接线

`shared/resources/autoime_pinyin.schema.yaml` 末尾含嵌套可选补丁：

```yaml
grammar:
  __patch:
    - autoime_grammar:/?
```

- `autoime_grammar:/?` 表示引用用户目录 `autoime_grammar.yaml` 的根映射且
  **可选**：文件不存在时 librime 跳过该补丁，`grammar/language` 不设置。
- `__patch` 放在 `grammar` 节点下而不是方案根，因此 librime
  `AutoPatchConfigPlugin` 仍会应用根级自动补丁 `autoime_pinyin.custom.yaml`，
  不会抢走用户已有自定义配置。`deployment.cpp` 与 `RimeEngine` 都不改写
  `autoime_pinyin.custom.yaml`。

### 部署管理文件与状态优先级

部署在档案根目录维护两个专属文件（均不触碰 `custom_phrase.txt`、
`autoime_user.userdb`、`autoime_pinyin.custom.yaml` 或 TSF/方案注册）：

1. `autoime_grammar.yaml`：由 `deployment::Prepare` 生成的方案语法片段
   （`language` 为校验模型的绝对路径词干 + 清单参数）。属于部署管理文件，
   纳入既有 `kManaged` 备份/回滚逻辑（显式处理存在/不存在两种情形），并因
   是用户目录顶层 `*.yaml` 自动纳入 `.autoime-build-stamp`。
2. `.autoime-grammar-source`：保存用户启用意图与模型路径（两行：`1|0` 和
   模型路径），非 YAML、不进构建戳；每次部署一并暂存、原子替换、备份与
   回滚恢复，使后续**不带环境变量**重启的宿主或共享引擎所有者仍沿用同一
   启停决定。

`AUTOIME_GRAMMAR_ENABLE` 与 `AUTOIME_GRAMMAR_MODEL` 环境变量只在显式传入时
覆盖持久状态：

- `AUTOIME_GRAMMAR_ENABLE=0`：显式关闭，持久化为关闭；不生成语法 YAML。
- `AUTOIME_GRAMMAR_ENABLE=1` 或仅提供 `AUTOIME_GRAMMAR_MODEL`：期望启用，
  持久化期望启用与模型路径（若 `MODEL` 省略则沿用已存路径）。模型目录输入
  自动拼接清单中的 `file_name`。
- 两个环境变量均未提供：使用 `.autoime-grammar-source` 中的持久值；首次
  安装无该文件时为默认关闭。

### 完整性门与状态分类

`InspectGrammarPack` 在**同一次文件读取**中完成字节数核对、前 17 字节
`Rime::Grammar/1.0` 格式头核对和 BCrypt 流式 SHA-256（4 MiB 缓冲）计算，
不一次性把 384 MB 读入内存。结果五态：

| `grammar_state` | 条件 | 对 `autoime_grammar.yaml` 的处理 | 引擎结果 |
|---|---|---|---|
| `disabled` | 期望关闭或未配置模型路径 | 删除 | 原方案正常部署（`ready=1, fallback=0`） |
| `ready` | 大小、magic、SHA-256 全部匹配清单且参数有效 | 写入并原子替换 | 原方案 + B 语法配置 |
| `missing` | 模型文件不存在或父路径不存在 | 删除 | 原方案正常部署并回退 A 行为 |
| `corrupt` | 大小不符（`model-size-mismatch`）、magic 不符（`model-format-mismatch`）或 SHA-256 不符（`model-sha256-mismatch`） | 删除 | 原方案正常部署并回退 A 行为 |
| `unsupported` | `grammar-model.json` 缺失或字段非法 | 删除 | 原方案正常部署并回退 A 行为 |

期望启用但当前模型缺失/损坏时，`.autoime-grammar-source` 仍记录期望启用与
路径：后续重启若模型仍缺失/损坏则持续回退 A；模型修复后下次部署无需再设
环境变量即可自动恢复 `ready` 并启用。显式关闭（`ENABLE=0`）则持续关闭。

**启停操作方式**：启用只需在运行一次 `autoime_deploy.exe` 前设置
`AUTOIME_GRAMMAR_ENABLE=1` 和 `AUTOIME_GRAMMAR_MODEL=<.gram 文件或其所在目录>`
（例如目录 `/path/to/models`，部署器自动拼接清单 `file_name`）；停用只需把
`AUTOIME_GRAMMAR_ENABLE=0` 再运行一次同一条部署命令。两次操作后普通输入法
宿主与 `autoime_engine.exe` 均不需要再带这些环境变量——它们通过
`deployment::Prepare` 读取 `.autoime-grammar-source` 持久状态。管理工具后续
若加图形开关，也应在发起部署的子进程环境中设置上述两个变量，而不是自行
编辑 `autoime_grammar.yaml` 或 `autoime_pinyin.custom.yaml`。

### 版本、构建戳与回退

- 当 `autoime_grammar.yaml` 非空时，资源版本摘要同时混合 `manifest.digest`
  与 `grammar_yaml` 字节（`grammar_yaml` 为空时保持原 `VersionString` 计算）。
  因此切换启用、改换模型或模型从就绪变为缺失都会改变 `status.version`，
  不会误命中 `Prepare` 的 `unchanged` 快路径；`Prepare` 在非 unchanged 路径
  清除旧 `build/`，确保方案重新编译而不是沿用旧编译产物里的 `grammar/language`。
- 阶段流程沿用既有 `DeployLock`、`.autoime-staging` 哈希复核、`.autoime-backup`
  与 `.autoime-resources.pending`：只在引擎 `ValidateSchema` 通过后
  `Commit` 提升 pending 并删除备份；校验失败在 `Commit` 前调用 `Rollback`
  恢复上一可用 `kManaged`、标记及语法文件（含删除旧语法 YAML）并清除失败编译
  主方案产物。`autoime_user.userdb` 从不进入备份/替换集合，学习数据不受语法
  启停、缺包或回滚影响。

## 与拼音质量规范的分界

- [拼音质量规范](pinyin-quality.md)的 `must-*` 强制集、`shide`/`sd` 前五、
  `jiu`/`guo` 单键空档基线、单字学习归属、显式短码/个人词、英文别名完整码与
  Shift 标点断言继续作为保护项逐版执行；语法模型不得让「保护样例原本通过」
  变成「不通过」，也不得把整句改善建立在删掉 `essay.txt` 或加入整句显式短码
  之上。
- 长句质量以 `shared/tests/long-sentences.json`（格式
  `autoime-long-sentences@1`）和 `windows/ime/tests/run-plan024.ps1` 回放，
  与 `pinyin-quality.json`、`word-sentence-quality.json` 分开计组：
  - `boundary_cases`：31/32/33 字母与更长全拼、31/32/33 音节（双字母音节与
    单字母 `a/e` 交替）、简拼 31/32/33、全简混输 31/32/33、退格再输入与
    空格一次提交、单引号分词与 Esc 取消。
  - `cases`：`long-sentence`、`context-homophone`（上下文同音对照）、
    `synonym`（带 `alternatives` 可接受同义/异写）、`protected`（配置容器镜像、
    增量编译、`zlby`/`lxpy`、`shide`、`jiu`/`guo` 观察、英文别名与触发码、
    显式短码、英文路径、取消）、`learned`（学习档读回）。
- **码长边界结论**：librime 1.13.1 `speller/max_code_length: 32` 只在
  `speller/auto_select` 或 `speller/auto_clear` 开启时参与自动上屏/清空判断，
  当前方案两者均未开启，因此 32 不是输入字母截断上限。实测 31/32/33 及最长
  79 字母原始串全部完整保留、无自动提交、退格重输预编辑与首选和连续输入一致、
  空格一次提交一个字符串且无残余预编辑；基线存在的是**候选排序/分词错误**
  （如「配置容器镜像加速便宜」「这次会议讨论项目锦缎拍」）与**简拼极端长码**
  的高分词开销，不是长度截断。故保持 `max_code_length: 32` 不变。

## 回放与观测入口

- Windows 探针在既有 `--quality-cases`/`--quality-phase` 上新增三个只读/隔离
  阶段（均要求已预备隔离档与匹配构建戳）：
  - `boundary`（本地 `RimeEngine`）与 `boundary-remote`（真实共享所有者
    `autoime_engine.exe` IPC 键路）：逐键记录 `ProcessKey`+`GetContext` 延迟、
    原始 `get_input`（本地）、预编辑、自动提交次数与首个发生键位、首选、页一
    候选与覆盖名次；再在独立会话比较退格后原始串与重输一致性，最后空格提交
    并读残余预编辑；带 `segment_keys` 时验证 Esc 取消干净。输出进程工作集与
    峰值工作集（MB）。
  - `sentence`：只读扫描整句候选，报告首选、`top5`、目标文字名次
    `text_rank`、覆盖完整输入的目标名次 `rank`、扫描数、页数、首屏快照
    `snapshot_version` 与最多前 20 个覆盖输入候选（`pool`，每项含
    `rank`/`text`/`comment`），供 PLAN-025 候选池重排复用。每档只读池在
    一个一次性副本会话中跑完（会话准备+扫描墙钟 `pool_session_wall_seconds`
    单列，行内 `ms` 与 `case_seconds` 为该行观测耗时），用例只读不写学习库。
- `run-plan024.ps1` 阶段：`Prepare`（基线与候选冷档、固定训练学习档、计数
  断言、各主档一次性副本构建戳预检）、`Boundary`（逐例独立副本、本地与远程
  两种模式、每例含副本/清理 ≤10s）、`Replay`（每档只读池会话 + 每例独立副本
  真实提交）、`Upgrade`（旧学习档用候选资源重新部署并重开验证计数、名字召回
  与容器短语提交）。所有临时档案在仓库与用户档案目录之外的暂存根内，结束时
  删除当例可写副本。
- **V-02 模型实际读取判据**：通过 `AUTOIME_RIME_LOG_DIR`（`RimeEngine` 传给
  librime `RimeTraits.log_dir`）收集 INFO 日志时，必须以来源文件为 `gram_db.cc`
  的日志行判定：`gram_db.cc:<行号>] loading gram db: <绝对模型路径>` 与紧随的
  `gram_db.cc:<行号>] found double array image of size <size>` 同时存在，且
  `use grammar:` 存在、无 `failed to load grammar database`。不能直接匹配裸
  字符串 `found double array image`，因为音节图 `prism.cc` 也打印同字样（本次
  编排脚本曾因此把 A1 误判为加载了模型）；也不能只看模块注册日志
  （`grammar_module.cc`），因为 A1 默认同样注册 `grammar` 组件。Linux 侧用
  `/proc/self/maps` 中 `.gram` 映射路径与 `<user>/logs` 中 ERROR 级
  `failed to load grammar database` 交叉核验。
- A/B 对照编排入口 `windows/ime/tests/run-plan024-ab.ps1` 使用 A0（改动前原版布局与
  原版部署器）、A1（新部署代码 + 新可选补丁方案但 `ENABLE=0` 关闭语法）和 B
  （同 A1 代码与方案但启用经清单核验的模型）三档，`Prepare` 后把构建与配置身份
  写入 `ab-identity.json`，后续阶段逐一核对身份不变：
  - `Prepare`：三档独立冷档部署、固定 `training` 训练出学习档、`counts` 计数
    断言（冷档全 -1，学习档等于语料预期）以及四个主档在一次性副本上的只读
    构建戳预检（主档从不被探针打开）。
  - `Boundary`：逐例独立档案副本跑 `boundary` 与 `boundary-remote`，墙钟含
    `robocopy /COPY:DAT` 副本建立、探针运行和 `rd /s /q` 清理（单例 ≤10s）。
  - `Fallback`：在 B 冷档副本上分别部署关闭、缺目录/缺文件、坏大小与坏哈希
    模型，断言池与 A1 完全一致且 `autoime_grammar.yaml` 移除、计数不变，并用
    `gram_db.cc` 日志核验 B 真实加载且 A1 未加载、B 改变候选或前五；同时验证
    已切到缺模型的档案在清空语法环境变量的新进程中仍保持 A1 候选。
  - `Upgrade`：把 A0 学习档分别升级部署为 B 启用与 B 缺模型回退，验证学习计数
    全保留以及 `prot-container`、`learn-mohe` 一次提交成功。
  - `Replay`：每档每态一个只读池会话输出候选池，另对每个用例在独立可写副本
    跑一次 `commit`（含副本、探针与清理的 `case_seconds` ≤10s）；随后按
    `-LatencyRuns`（默认 3）轮在 A0/A1/B 上各跑 §7 同口径 `rime_shared_probe`
    （n=200 预热 key→候选快照 IPC 往返），记录每轮 P50/P95、所有者工作集
    采样峰值与 `gram_db` 加载日志是否符合该档预期。`-ExistingRunDir` 只在
    同一 `Root` 且当前 `identity` 与 `ab-identity.json` 完全一致时复用已落盘
    且 `valid=true`、`attempts` 非空的池/提交行，并重新跑延迟测量；此时行内
    只有探针内部 `ms`，脚本不把复用行标注为含准备清理的 `case_seconds`，正式
    报告须另附新跑的准备+执行+清理墙钟证据。探针行仍受 `ms` ≤10s 校验。
    `-LatencyRuns 0` 仅作离线重算已有延迟日志的调试模式（读取
    `LatencyLogDir`/`ExistingRunDir` 的 `*-lat-<n>-shared.log` 与 glog 目录，
    所有者内存字段记 0，不得用于交付延迟/内存结论）；正式矩阵用默认
    `-LatencyRuns 3` 全新实测。
- 保护样例判定规则：非跳过形态的 `cases` 按语料 `match` 字段判 `text_rank`
  1–5 或 `top5_hit`；`form` 为 `raw`、`segmented`、`cancel` 的保护用例不参与
  池名次判定（池阶段标记 `skipped`），保护通过以同档 `commit` 阶段
  `attempts[0].success` 为准。保护新增失败只统计「A0 通过而 B 不通过」。
- 原有强制回归入口不变：Windows 预备档上运行
  `rime_probe --rime-dll <DLL> --shared-data-dir <data> --user-data-dir <隔离副本> --require-prepared --schema autoime_pinyin --cases shared/tests/pinyin-quality.json --cases-only`，
  Linux 在 `nix develop` 环境运行
  `ctest --test-dir <build> -R linux_corpus_test --output-on-failure`（含
  `long-sentences.json` 边界子集）及 `linux_grammar_probe` 长句对照。
- 延迟口径分两类报告：§7 同口径预热 key→候选快照 IPC 往返（`n=200` P50/P95，
  上限 10 ms）以及长串逐键 `ProcessKey`+`GetContext` p50/p95（诊断极端简拼/
  混输边界自身的开销，不混淆两类指标）。内存报告进程工作集/峰值（Windows）
  或 VmRSS/VmHWM（Linux）的 A/B 增量。

## 启用判据与实验结论

建议默认启用（仅对安装了可选模型的用户）的条件全部同时满足：

1. 同一版本引擎与词库下，A/B 冷档目标语料首选净增 > 0；
2. 前五命中数不降（并逐例列出前五丢失与新增）；
3. 保护样例没有新增失败（基线已通过的目标前五/文字前五、学习后读回与旧档
   升级保护均保持）；
4. §7 同口径按键往返 p95 ≤ 10 ms，误改率（原本首选正确被改错的样本占原本
   首选正确样本的比例）明确给出。

任一不满足则产品默认保持关闭（可选配置继续可用但不默认开启），并把实验
结论与净收益/代价写回本节。

### 冻结验收集实测结论（`zh-hant` 选定模型，上游默认参数）

以下非延迟指标来自同 `ab-identity.json` 绑定的正式 `matrix.json`（完整 A/B/C
计数、逐例候选池和确认序列归档于 Plan 与交付报告）：

- **分组与首选/前五（冷档，池 `text_rank`/`top5_hit`）**：主评测集（12 条
  `long-sentence` + 5 条 `context-homophone` 共 17 例）首选 **12 → 13**
  （净 **+1**），前五 **12 → 13**（净 **+1**）。`long-sentence` 组首选/前五
  7/12 → 8/12（+1/+1），`context-homophone` 组 5/5 → 5/5（0/0），
  `synonym` 组 2/2 → 2/2，`protected` 池组 14 首选/15 前五 → 14/15（0/0）。
  全部非跳过冷档 35 例合计首选 28 → 29、前五 30 → 31。
- **错例明细与误改**：首选名次改善的唯一一例是 `ls-disable-option`
  （基线首选「用户可以在设置礼冠比这个选项」，B 首选变为目标「用户可以在设置里
  关闭这个选项」，目标 `text_rank` 从不中进入第 1）。另一首选文本变化
  `ls-meeting-plan` 基线首选「这次会议讨论项目锦缎拍」在 B 变为「这次会议讨论
  项目进度按拍」（A 与 B 都未把目标「这次会议讨论项目进度安排」排进第 1，目标
  未中不影响该例原本未中的状态）。原本首选正确的 12 例中改错 **0 例**，
  误改率 **0/12 = 0.0%**；首选与前五丢失均为 0 例。
- **保护样例**：`cold_protected_ids` 覆盖配置容器镜像、增量编译（`zlby` 与
  `zengliangbianyi`）、`lxpy`、`shide`、单字 `a`/`s`/`nh`、`jiu`（「就」）与
  `guo`（「过」第 1，前后均为第 1）、英文别名与 `SQ` 触发码、显式短码（种子 `zcbh` 与随包
  `gaosuhuancun`）、英文路径、英文原样、混合输入与取消。冷档保护新增失败
  **0**、学习档保护新增失败 **0**（含 `raw`/`segmented`/`cancel` 提交保护项），
  保护项在 `jiu`/`guo` 与显式短码上的基线名次均未退步。
- **提交、确认次数与局部选词**：`Play` 整句优先、未召回时按语料自然词分段
  的回放在 A0、A1、B 冷档均为 **39/39** 成功，A0 与 B 学习档也均 **39/39**
  成功。39 例全部成功时的确认次数总和 **A0 64 次 → B 57 次**：唯一减少的用例
  是 `ls-disable-option`（由分段多次确认降为整句一次确认上屏），确认次数增加
  的用例 **0** 个。点击/数字键与原生候选映射沿用 `RimeEngine` 既有提交路径，
  未改学习身份或用户库格式。
- **关闭态零影响（A1 对 A0）**：A1（新部署代码 + 新可选补丁方案但 `ENABLE=0`）
  冷档候选池与改动前 A0 相比目标 `text_rank` 差异数 **0**、首选变化数 **0**、
  前五新增/丢失均为 **0**（`a1_disabled_matches_a0_pool = true`）。默认出厂
  方案不含 `language`，因此基础包行为与 `161e51a` 基线保持一致；启用只发生在
  用户显式部署可选模型之后。

### 延迟、内存与分平台上线结论

**延迟（§7 同口径：`rime_shared_probe` 预热单键 key→候选快照 IPC 往返 n=200，
P95 上限 10 ms）**：测得两轮独立 3×3 批次（另有一次短批只作调试不作判据）：

| 批次与负载 | A0 三轮 P95 (ms) | A1 三轮 P95 (ms) | B 三轮 P95 (ms) | 判定与负载说明 |
|---|---|---|---|---|
| 正式矩阵批次（`ab-accept-matrix.json`） | 5.088 / 6.149 / 6.708 | 6.169 / 6.693 / 6.200 | **6.820 / 8.246 / 10.493** | B 第 3 轮超 10 ms，该批 `enable_recommended=false`；同批 A0 也从早期约 3.4 ms 漂到 5.1–6.7 ms，属全机基线抖动 |
| 低编译占用批次（`clean-latency-and-followup.json`，批次开始重型编译器 0 个，每轮记录开始瞬间编译器数） | 5.531 / 5.142 / 5.130 | 5.665 / **14.611** / 5.230 | **5.292 / 4.884 / 5.159** | **B 与 A0 三轮全部 ≤10 ms**；A1 第 2 轮 14.611 ms 当轮开始编译器采样为 **0**（`heavy_compilers_during_runs=[0,0,8]` 中的 8 是第 3 轮开始采样，B 第 1 轮开始采样同为 8 仍取得 5.292 ms），该尖峰未完全归因于外部编译突发，已作为保留尖峰如实记录（复审 N1 更正） |

首轮短测（`rime_shared_probe` 单轮初探）P95 曾为 A0 4.280 ms、A1 4.230 ms、B
3.675 ms，也是全 PASS。全部批次均保留原始日志；没有任何一次把超 10 ms 的轮次
删掉。按 B 档在**满足占用门控条件**下的 3/3 轮 p95 ≤ 10 ms 判据，Windows B 延迟
达标（干净批次 B 最大 P95 **5.292 ms**）；若把并发第三方编译突发也纳入强制
全轮上限，则存在偶发尖峰风险，故上线说明必须写明该环境敏感性。

**内存**：
- 本地池观测进程工作集均值：A0 16.115 MB、A1 16.050 MB、B 33.371 MB（B 比 A0
  **+17.26 MB**）；均值峰值工作集 A0 22.414 MB、B 39.025 MB（**+16.61 MB**）。
  模型本体在磁盘为 384.97 MB，Octagram 以 mmap 按需映射，Windows 池回放只触到
  部分 trie 页驻留。
- 共享所有者 `autoime_engine.exe`（低占用批次 `psutil` 50ms 采样最大值）最大
  常驻工作集：A0 277.20 MB、A1 278.40 MB、B 277.36 MB；最大峰值工作集分别为
  280.73 / 281.61 / 280.97 MB——共享所有者整进程工作集 A/B 差异很小（模型文件
  页映射计入的方式与单页复用使净增不明显，差异在 ±1.7 MB 内；先前批次轮询采样
  亦在 272–279 MB 区间）。
- **Linux（1.16.1）内存不同**：`VmRSS` 均值 A 25.67 MB、B **246.88 MB**
  （+221.21 MB），Linux 页面读取路径触到了更多模型 trie 页驻留，须在 Linux
  结论中明确计入成本。

**分平台结论（AC-03 按平台独立统计）**：
- **Windows 1.13.1 + 锁定 Weasel 词库/essay.txt**：满足 AC-03 全部条件——主评测
  首选净 +1、前五净 +1、保护样例零新增失败、无外部编译突发时 B 3/3 轮 p95 ≤10 ms
  且模型真实加载；`enable_recommended` 在干净 B 延迟批次下成立（正式矩阵文件
  保留其负载批次严格全轮判据得到的 `false`，两者差异即第 3 轮 10.493 ms 尖峰）。
  建议：**对已安装并核验该可选模型的 Windows 用户建议启用可选语法模型**；由于
  模型 384.97 MB 外部可选且许可不随包分发，**出厂方案与安装包默认仍保持关闭**
  （不写 `language`），与「可选资源、按需启用」架构一致。
- **Linux 1.16.1（Nix `librime` + `rime-data` 0.38.20231116）**：`zh-hant` 选定
  模型在冻结语料 17 条主样本上首选 **13 → 13（净 0）**、前五 **13 → 13（净 0）**
  （全冷档 35 例也是首选 29→29、前五 30→30），保护回归 0，池查询均值
  24.07 → 24.92 ms（+0.85 ms/例），`VmRSS` 均值 +221.21 MB。B 的 35 行
  `/proc/self/maps` 全部映射了锁定路径 `.gram`（A 为 0），缺模型时无映射且日志有
  ERROR 记录，证明差异不是「模型未加载」。**Linux 不满足首选净增条件，不建议在
  Linux 启用该模型，Linux 默认保持关闭**（实验结论为「模型已真实加载但在当前
  Linux 词库/词频组合下无命中收益且驻留内存成本高」）。

### 交给 PLAN-025 的候选池观测约定

- 语料与门槛：`shared/tests/long-sentences.json`（A/B/C/D 复用同一冻结文件）与
  选模记录中的 `shared/tests/grammar-selection.json`（选型用，避免把选型样本
  当全新验收集重复证明）。PLAN-025 的四组对照（A 原版 / B 语法 / C 神经重排 /
  D 两者叠加）应在同一构建、同一初始学习档案副本上运行，并记录每档候选 `pool`
  （含原生 `rank`、`text`、`comment`、首屏 `snapshot_version`）与目标 `text_rank`
  和覆盖名次 `rank`，保护显式短码、可信词典命中、英文别名和已学个人词不被重排
  误伤。字段口径、覆盖页扫描边界与回放入口见上文「回放与观测入口」。

## 本地神经候选重排与停顿预测（PLAN-025 增量，默认关闭）

本节在已交付的可选语法基线上定义可选本地神经重排与独立建议位契约；不改变
上文已交付的语法规则、方案默认与安装器标识。出厂与默认设置均保持关闭。

### 1. 默认态、运行库与协议能力

- 神经增强仅当设置/测试开关允许且 `AUTOIME_NEURAL_ENABLE=1` 且配置合法的
  `AUTOIME_NEURAL_MODEL` 时启用；未开启时四组中的 A 与 C 共用同一未重排原池，
  B 与 D 同理。模型权重、词表和 ONNX Runtime 动态库均不随 git 或安装包分发
  （`neural-model.json` 的 `redistribute_in_installer=false`）。
- ORT 1.22.0 C API 由所有者在后台工作线程按需 `LoadLibraryExW`（Windows）或
  `dlopen`（Linux）动态加载，`intra_op_num_threads=1`、CPU 推理、无 GPU provider。
  模型文件缺失或损坏时绝不回退冒充「已加载启用」。
- 共享线协议版本号保持 `3`，新增能力位 `kCapabilityNeuralRank`（`1u<<5`）及尾部
  追加 `Op`：`kNeuralContext`、`kNeuralPool`、`kNeuralSelect`、
  `kNeuralPinyinMatch`、`kNeuralRerankRequest`、`kNeuralRerankPoll`（旧 `Op`
  数值不变）。客户端 `Hello` 未获该能力位时，六个方法全部在客户端本地返回
  `kUnsupported`/`ok=false`，向旧端发送的新协议字节数必须为 0。

### 2. 模型清单核验与独立选型

- `shared/resources/neural-model.json`（格式 `autoime-neural-model@1`）锁定两档
  水杉 `rerank-v2` 逐键模型：`8m`（`rerank-6x256.ort`，8,220,336 B，SHA-256
  `E036FEBFB8F7BDF941F1637BE127FF539EA95B937A4C2A27F4C6AB897138FC6C`）与
  `25m`（`rerank-8x448.ort`，30,834,960 B，SHA-256
  `827D9ECAE4FDFB8AC06D15FBCEF827705A55F72EA5E39C96F805F2F1350EE58F`），并锁定
  各档 `.vocab.json` 与 `.model.json` 的字节数和 SHA-256、ORT 1.22.0 运行库摘要
  与上游语料署名（C4 ODC-BY、FineWeb-2 ODC-BY、LCCC MIT、DeepSeek 合成聊天）。
  加载前必须核对 `.ort` 字节数、SHA-256 与相邻元数据匹配；不符返回
  `missing`/`corrupt` 分类并拒绝加载。
- 打分规则 `margin_nats_per_char=0.0`：逐键上下文编码后与候选逐字拼接，模型输出
  按字平均对数概率，分数最高者排前，平分保持原相对次序（稳定排序）。模型选型
  在独立 `shared/tests/neural-selection.json`（21 条带已提交上文的同码主样本 +
  1 单字 + 2 英文表别名保护项；键与目标与 `long-sentences.json` 零重叠，避开
  预留 `gongshi` 列）上按预声明字典序完成，不在验收集 `long-sentences.json` 上调参。
  实测（保护修正后复验仍成立）：
  - `25m`：保护失败 0，主样本原生池首正确 15/21 → 视图首选 **21/21**（净 +6，
    误改 0/15），池内前五 21/21 → 21/21，`score_ms` p95 11.431 ms，本地探针均值
    工作集 97.588 MB（峰值均值 114.109 MB）。
  - `8m`：保护失败 0，视图首选 **19/21**（净 +4，误改 0/15），`score_ms` p95
    3.552 ms，均值工作集 54.718 MB（峰值均值 59.511 MB）。
  - 按预声明规则锁定 `selected_model="25m"`，对应 25m 内存预算上限（Windows
    所有者峰值工作集增量 ≤160 MB，Linux `VmRSS` 均值增量 ≤192 MB）适用。

### 3. 固定只读候选池、身份与目标盲

- 池宽 `pool_width=20`（收集到的完整覆盖候选上限），原始菜单扫描上限
  `max_scan=200`（等价 40 页×5），Lua 批查询 `pool:<start>:<count>` 每批 8 项
  （单批上限 16）。枚举终止原因：`exhausted`（遍历到底）、`pool_full`（覆盖池满
  20）、`scan_limit`（原始扫描达 200）。原 024 `sentence` 阶段与
  `PrintSentencePool`（提前命中即停）保持原样，仅用于历史口径复核。
- 完整覆盖：`cand._end == 原始输入字节长度`（含 `'` 的原始串字节长度）、输入非空，
  且会话局部态干净：`segment_local=false`、`segment_prefix_end==0`、无已锁分段、
  无未提交字面量组合、非 `ascii_mode`。任一局部态成立整池返回
  `protected_local` 不重排。
- 只读跨页枚举用 `composition:back():get_candidate_at(abs_index)`（librime 菜单
  `GetCandidateAt` 内部只读 `Prepare(index+1)`，不翻页、不改高亮）。枚举前后
  核对 `version`、`page_no`、高亮、当前页候选、preedit 与原始输入完全一致，否则
  状态置错误（不用于重排或选择）。每条池候选记录全菜单绝对下标 `abs_index`、
  `pool_index`、`end_pos`、`start_pos`、`learned_count`（按规范音节与内部词条文本
  查用户库 `commit_count`，无记录为 -1）、规范音节 `reading`、内部词条文本
  `genuine_text`、显示文本 `text`、`genuine_type`、`outer_type`、`comment` 与首屏
  `snapshot_version`；远端 `kNeuralPool` 线协议同时携带 `observed` 扫描序列使远端
  目标 `text_rank`/`rank` 与本地一致。
- 目标盲：池收集与模型评分函数均不接收目标文本；目标只在池收集、评分与排序
  完成后用于指标计算。把一半样本的 `target` 改为其他字符串重跑，原池数组、
  `raw_scanned`、终止原因、`view` 序列与 `view_first` 必须逐项不变。

### 4. 保护、可移位集、首选信任门与分组口径

- 锚定保护项（位置不动，`movable=false`，按序记原因）：个人显式词库
  `autoime_personal/` 前缀、项目术语源 `autoime_terms/` 前缀、`learned_count >= 0`
  （已有个人学习贡献）、`genuine_type` 不在 `{sentence, phrase, user_phrase}` 或
  `reading` 为空（含 `table`/`user_table`/`custom_phrase` 短码/`autoime_en` 英文
  表来源）、单字（UTF-8 字数 <2）、含 ASCII 字母或数字、音节数与 UTF-8 字数不符、
  `non_exact_code`（`reading` 去空格后字母串不等于去空格和 `'` 后的小写原始输入
  字母串——保护简拼、混输与容错码，如 `nh` 简拼 `你会` 不被改为 `你好`）。普通
  未学习 `phrase`/`sentence` 全音节同音词（如「公式」「公示」）可移位。
- 首选信任门 `leader_trusted`：菜单绝对下标 0 原首选非完整覆盖或自身不可移位时
  为真，整池不重排。`rerankable` 定义为 `status==kOk && !leader_trusted &&
  movable_count >= 2`。
- 重排仅把可移位项按分数降序填回原可移位位置，锚定项留在原池下标不动；显示视图
  `view` 为完整重排后的池序列（映射时附原 `abs_index` 身份）。`target_group` 字段
  由纯函数按下列精确条件给出（整池 `leader_trusted` 门控另由 `rerankable` 字段
  表达；在本冻结语料全部 `movable_in_pool` 行上 `rerankable` 均为 true）：
  - 在池且 `movable_count < 2`：`protected_single`（池内仅 0/1 个可移位候选）。
  - 在池、`movable_count >= 2` 且目标可移位：`movable_in_pool`（实际触发资格还须
    同时满足 `rerankable=true`）。
  - 在池、`movable_count >= 2` 且目标不可移位：`protected_or_cannot_move`。
  - 未入池且 `termination=="exhausted"`：`absent_exhausted`（`text_rank` 为全部
    已扫原始候选中的文字名次，0 表示已扫范围文字也未出现）。
  - 未入池且因 `pool_full`/`scan_limit` 停止：`not_scanned_limit`（受限未查明，
    不计入「遍历到底仍缺词」）。

### 5. 原生身份绑定、视图与独立建议位、首帧降级

- 原生选择只按完整身份 `version + abs_index + end_pos==input_len + text + reading +
  genuine_text` 严格核对，且当前输入长度、会话局部态、快照版本未变时调用
  `api_->select_candidate(abs_index)`（librime 全菜单绝对下标），忘记走同一身份的
  `forget` 路径；绝不按界面显示下标调用页内选择。重排视图映射状态机
  `NeuralViewModel` 绑定 `request_id`、`source_version`、`generation`、
  `input_epoch`、`context_epoch`、`page_no` 与高亮槽位；视图激活时数字键、点击、
  空格、未修饰 Enter 必须经 `MapSlot` 解析出 `NativeCandidateIdentity`，映射失败
  一律拒绝并恢复原生页。确认与学习仍走原会话提交确认/补偿通道（见 SD-02）。
- 首帧预算 `first_frame_budget_ms=100` ms：版本未变但任务从入队到完成墙钟
  `job_ms > 100` ms 时，结果降级为独立建议位（`kSuggestionOnly`），不替换首屏、
  不改变当前数字键；冷加载 25m 模型首次请求实测落入 `kSuggestionOnly`，模型预热后
  第二次请求返回 `kReady` 重排视图。返回 `kReady` 并应用重排视图时清空独立建议位，
  不在视图下方重复附加与视图首项相同的建议行；`kSuggestionOnly` 只发布独立建议位。
  模型打分超时参数 `timeout_ms`（默认 50 ms）是单次 ORT 推理返回后的超限丢弃判据
  （用于超时后回退原池），并非抢占中断正在执行的 ORT `Run`；`timeout_ms=0` 用于
  确定性触发超时回退测试。后台工作线程 `Shutdown` 等待当前打分返回后排空 join，
  不可移位池在加载模型前即直接判 `kNotRerankable` 返回。
- 独立建议位由无修饰 `F6` 显式采用（非自动采用、不占数字键 1..5、不替换首屏）。
  视图或建议在继续输入、翻页、F2 分词切换、切焦（含文档管理器焦点切换与前台窗口
  失焦）、敏感域或版本变化时立即失效；采用预测后或显式清空上下文后不再携带旧
  会话上文。乱序后台任务按 `session_key` supersede，旧任务结果一律丢弃；所有者
  `kNeuralRerankPoll` 绑定请求会话与任务 `session_key` 及 `source_version`：跨会话
  `job_id` 或 `source_version` 与客户端 `expected_version` 不符的已完成结果一律按
  `kStale` 丢弃并清空 `view` 与建议，不向客户端下发错归属视图；上下文单条 IPC 追加
  长度上限 4096 字节（超出拒绝），内存存储本身也按尾部 UTF-8 字符裁剪至最多 128 字。
  退出或关闭任务中心时工作线程排空 join（活动工作线程数为 0）。

### 6. 会话上下文生命周期

- 只取本会话已确认提交文本保存在所有者内存 `NeuralContextStore`（每会话最多保留
  最近 128 个 UTF-8 字符用于存储、模型窗口取末尾最多 64 字，另维护单调递增
  `epoch`），不落盘、不写日志、不跨会话/跨进程共享。普通确认提交成功后才追加；
  宿主写入失败走补偿路径时同时清空已追加的上下文；Esc 取消、切焦、切文档、失焦
  与进入敏感域清空。`NeuralSetContext(clear=true)` 清空并推进 `epoch`。上下文
  绝不发送到网络：重排开启与预测路径运行期间所有者进程不得新建 TCP/UDP 连接。

### 7. 停顿生成式预测边界与离线结论（CT2 INT8）

- 本轮不将 CTranslate2 运行时或停顿生成模型链接进交付二进制，也不在生产定时器
  启动生成任务；生产只保留默认关闭的门控辅助接口与独立建议位/显式 `F6` 采用路径
  （`OfferNeuralPrediction` / `AdoptNeuralPrediction`，采用走
  `FinalizeComposition` + `ClearComposition`，不 `SelectCandidate`、不
  `ConfirmCommit` 学习，采用成功后只追加会话内存上下文，重复/旧版本采用拒绝）。
- 预测门控契约（`PredictionEligible` / `IsCleanPredictionText` /
  `IsPredictionDuplicate` 及 Lua `pinyin_match:<code>:<text>`）：
  - 纯 `[a-z']` 拼音输入（`preedit` 允许空格与合法音节分隔 `'` 并去除后比对），
    非局部态/敏感域/英文模式，快照版本与代次当前有效，停顿 `pause_ms >= 300` ms；
  - 有已提交会话上文或紧凑拼音字母数 `>=12`；≥2 个非标点汉字、不含 ASCII 字母；
  - 输出与当前输入规范音节完全匹配：Lua `pinyin_match` 用真实只读
    `composition:back()`（保留 tags）以去 `'` 紧凑串 `input_compact` 调用
    `script_translator` 组件 `query(input_compact, seg)`；先强制要求调用方传入的
    `pm_code` 去空格与 `'` 后（`pm_compact`）与 `input_compact` 完全相等（不同即
    拒绝），再核对候选 `cand._end` 等于紧凑查询串长度 `#input_compact`、候选规范音节
    字母串等于 `input_compact`、显示/内部/简繁转换文本匹配；最多扫 80 项，请求码与
    文本拒绝控制字符且文本长度受限，绝不写 `userdb`；
  - 去重范围是收集的原生候选池（`pool_width=20` 池内 `text`/`genuine_text`），不在
    池内才作为新增建议进入独立建议位。离线批量评测拼音初筛另用 `pypinyin`
    （STYLE.NORMAL）作正字法近似核对并单独注明，不以它替代引擎内 `pinyin_match`。

**离线实测（CTranslate2 Python `ctranslate2` + `tokenizers` INT8，模型
`openbankai/librime-ai-predict` `zh-base-ct2-int8.tar.gz` 中
`ct2-medium-checkpoint-74000-int8`，`model.bin` 236,973,622 B，CPU 推理，beam1 主口径
按上游默认 `beam_size=1`、`repetition_penalty=1.2`、`length_penalty=1.0`、
`max_decoding_length=64`、`end_token="</hanzi_start>"`、`intra_threads=4`）**：
- prompt 严格按上游格式 `<上文><pinyin_start><当前拼音></pinyin_start>`，字节级 BPE
  解码后去特殊标签、空格与上游 `IsPunctCodepoint` 范围标点。模型加载约 **189 ms**，
  加载后进程 RSS 增量约 **+240 MB**（两档翻译器跑完后进程 RSS 约 332 MB）。
- `beam_size=1`：单条推理延迟 p50 **44.634 ms**、p95 **85.791 ms**（预热后）；
  对照 `beam_size=4, intra_threads=1` p50 137.380 ms、p95 336.903 ms。beam1 在
  21 条上下文同码选型样本上原始生成目标命中 20/21（beam4 21/21），`gongshi` 8 例
  命中 5/8，35 例冻结非跳过样本原始生成目标命中 25/35。
- 但经过冻结门控（非简拼/非保护、≥2 汉字、精确拼音、不在收集池内去重）后：全部
  保护输入（简拼 `nh`/`zlby`/`lxpy`、英文 `SQ`/`sqlite`、显式短码与 3 条独立选型
  保护项）**预测输出 0 条**（保护全过）；8 条 `gongshi`/`gongsi` 和 21 条上下文
  同码样本上目标均已在原生池内，去重后新增预测 **0 条**（模型生成的大多是原生池
  已有词）。净增量只出现在原池缺词的长句上：A 池缺失目标 5 例中 CT2 原始生成命中
  4/5，经门控后仍产出 5 条建议、其中 **4 条精确命中缺失目标**（`ls-missing-rollback`
  「如果模型文件缺失就自动回退」、`ls-disable-option`「用户可以在设置里关闭这个选项」、
  `ls-meeting-plan`「这次会议讨论项目进度安排」、`ls-longer-chain`「确认数据无误同步
  用户词库」），另 1 条在 `ls-container-build`（目标「配置容器镜像加速编译」）生成了
  **精确同音但错误的「配置容器径向加速变异」**（「径向」与「镜像」拼音相同，精确拼音
  过滤无法拦截同音错字）。
- **停顿生成式预测结论：不建议集成进默认输入链路、保持默认关闭。** 尽管 beam1
  推理本身约 45–86 ms 且在原池缺词长尾上能补出 4/5 目标，但它的模型文件约 237 MB、
  常驻进程 RSS 增量约 +240–330 MB，绝大多数输出被原生池去重过滤（在同码场景增量
  为 0），而过滤后仍产生同音错词建议（`径向` 替代 `镜像`）；代价与误出风险高于在
  本轮将其默认开启的价值，故不链接 CT2 进交付二进制、不在生产中自动触发，仅保留
  默认关闭的显式建议位契约与离线结论。

### 8. A/B/C/D 正式验收实测与分平台启用结论（2026-12-23）

产品 C++/Lua 代码提交为 `ccb02a2`（其后 `d0d55e3` 仅修正 `run-plan025.ps1` 在保存 JSON 之后的
`Latency` 门控变量与门控判据，产品 C++/Lua 与全部受测二进制自 `ccb02a2` 起零改动，哈希完全一致）。
Windows 编排脚本 `windows/ime/tests/run-plan025.ps1` 在仓库外 scratch
根 `D:/autostack/plan-artifacts/plan-025/ab-025` 上运行
`Prepare`/`Replay`/`Commit`/`Fallback`/`Boundary`/`Latency`，`Latency` 脚本哈希与运行回执
另记录于折叠证据 `win-latency-run-receipt.json`（`Latency` 输出 `identity_head` 同为 `ccb02a2`）。
`-LatencyRuns` 默认 3
（另完整跑了第 2 批 3 轮共 24 轮共享探针）。Windows 二进制、15 个 bundle 哈希、资源
哈希、`neural-model.json` 与 `grammar-model.json` 摘要均记录于 `plan025-identity.json`：
A/C 无 `gram_db.cc` 加载日志，B/D 有加载日志；C/D `neural` 阶段 `NEURAL_MODEL_INIT`
为 `status=ready model_id=25m`，字节数 30834960 与 SHA-256 精确匹配清单。Linux 在
WSL2 Ubuntu-22.04 + Nix `librime 1.16.1` 上以同一产品 C++ 代码重建运行，探针输出
`pool` 字段提交 `ef01e12`：A `mapped_gram` 0/35，B `mapped_gram` 35/35 映射精确
`.gram` 路径，C/D `LINUX_NEURAL_MODEL` 为 `ready` 且 `sha256`/`bytes` 匹配清单。
原始完整矩阵留在 scratch 至 merge 清理，折叠紧凑摘要与全部原始 SHA-256 见
`docs/plans/evidence/025/manifest.json`。

#### 8.1 组定义与采集不变量

- A：不设 `grammar/language` 且神经关闭的原生池；B：同一构建+已核验 `zh-hant`
  `.gram`（固定上游 6 参数）且神经关闭；C = A + 同一本地重排器（`25m`）；D = B + 同一
  本地重排器。冷档从未被直接打开的 A/B 主档复制，学习档由冷档副本 `train` 后将
  `autoime_user.userdb` 覆盖到冷档得到，冷档学习计数全 -1、学习档精确等于
  `1/3/2/-1`（所有探针只在保留 mtime 的 `robocopy /COPY:DAT /DCOPY:DAT`（Windows）
  或 `cp -a`（Linux）副本上运行，跑后逐次核对删除）。
- 采集不变量两端均成立：C 原生池（`pool` 文本序列、`raw_scanned`、`termination`、
  `native_first`、`text_rank`、`rank`）与 A 完全一致，D 与 B 完全一致；A 本地 `pool`
  与远端 IPC `pool-remote` 完全一致；把一半用例 `target` 改成不存在字符串后，原池与
  重排 `view`/`view_first` 均逐项不变（目标盲成立）。Windows 目标只在收集和打分后
  比对，`page_preserved` 在全部非跳过行 35/35 为 true。

#### 8.2 Windows 质量矩阵（librime 1.13.1）

历史 `sentence` 阶段复核与 024 报告完全一致：主 17 `text_rank=1` 为 **12→13**，主 17
前五为 **12→13**，全冷 35 非跳过 `text_rank=1` 为 **28→29**，全冷前五为 **30→31**
（唯一新增首选命中为 `ls-disable-option`），`hist_match=true`。

冷档 35 非跳过行（括号外为主 17 例）：

| 指标 | A | B | C（A+重排） | D（B+重排） |
|---|---:|---:|---:|---:|
| 目标入收集池 / 35 | 30 | 31 | 30 | 31 |
| 池 `rerankable`（重排资格） / 35 | 3 | 3 | 3 | 3 |
| 主 17 `rerankable` / 17 | 0 | 0 | 0 | 0 |
| 视图 `order_changed` 数 | 0 | 0 | 2 | 2 |
| 原生 `text_rank==1` | 28 | 29 | 28（原池） | 29（原池） |
| 视图首项命中 `view_first` / 35（主 17） | 28（12） | 29（13） | 28（12） | 29（13） |
| 原生完整覆盖前五 `top5_cover` / 35 | 30 | 31 | 30 | 31 |
| 视图池内前五 `view_rank<=5` / 35（主 17） | 30（12） | 31（13） | 30（12） | 31（13） |
| 探针进程均值工作集 / 均值峰值 MB | 16.313 / 22.542 | 33.693 / 39.473 | 96.430 / 113.652 | 114.170 / 121.042 |
| 单案例探针行最大 `ms` | 799.570 | 1600.959 | 947.300 | 1101.062 |

- **C 对 A、D 对 B**：主 17 视图首选 **12→12、13→13（净 0/0）**，主 17 前五
  **12→12、13→13（净 0/0）**；全冷 35 视图首选 **28→28、29→29（净 0/0）**，视图前五
  **30→30、31→31（净 0/0）**；误改数均为 **0/28** 与 **0/29**（分母为原生首项正确的
  样本数）。C/D 仅 3 个池可重排案例（`syn-qita` 顺序未变；`prot-shide` 池内 20 项
  顺序变化但首选仍为「是的」且保护通过；`learn-mohe` 顺序变化但 `view_first` 未变、
  目标 `漠河` 在视图池内位置从第 4 提升到第 2），未产生任何首选得失。
- 实际调用模型打分的行 `score_ms`（打分后超时丢弃预算 `timeout_ms=50`）：冷 C 3 行 p50
  11.015 / 最大 15.858 ms，冷 D 3 行 p50 9.575 / 最大 17.766 ms，
  学习档 C/D 最大 18.124 / 15.057 ms，全部远低于 50 ms 预算；非重排行回
  `not_rerankable` 且保持原池视图。
- 学习档（35 非跳过）：原生学习使 A 视图/原池首项命中从 28 升至 29、B 从 29 升至 30
  （`learn-mohe` 学习收益）；学习档视图首选 A/C **29→29**、B/D **30→30**，前五
  **30→30、31→31**，误改 0/29 与 0/30；C/D `order_changed` 各 1 例。学习档 `rerankable`
  降为 2/35（另一个池可移位项 `learn-mohe` 因学习贡献被锚定），出现
  `protected_or_cannot_move` 1 例，保护规则按预期生效。
- 目标缺失分组（冷 35）：A/C 为 `protected_single=27`、`movable_in_pool=3`、
  `absent_exhausted=4`、`not_scanned_limit=1`；B/D 为 `protected_single=28`、
  `movable_in_pool=3`、`absent_exhausted=3`、`not_scanned_limit=1`。学习档多出
  `protected_or_cannot_move=1`（对应 `movable_in_pool` 由 3 降 2）。`not_scanned_limit=1`
  （`ls-longer-chain`）按规则不计入已遍历到底缺词。
- **提交成功与确认次数**（逐例独立可写副本，全部远端真实 owner）：
  - 024 原生 `Play`（`commit` 阶段，按语料策略翻页/选词找目标）：A、B 冷/学习档提交
    成功率均为 **39/39**，39 例确认次数总和冷 **64→57**、学习 **64→57**（与 024 一致）。
  - 统一「视图槽位 0 原生身份选词」政策（`neural-commit`，A/B 取原生收集池第 1 个覆盖
    候选，C/D 取重排视图第 1 项，经同一 `SelectNeuralCandidate` 按身份选词）：所有组
    `selected_failures=0`（视图首项身份选词 100% 成功，单次确认）。命中目标数：冷
    **A=28、C=28；B=29、D=29**，学习 **A=29、C=29；B=30、D=30**；确认次数总和等于成功数
    （每个成功 1 次确认）。C−A 与 D−B 差均为 0。该政策与 39/39 的原生 `Play` 差异来自
    政策定义不同（前者对所有码一律提交视图首项而不翻页寻找目标，后者按语料策略定位目标），
    如实并列报告，不混为一谈。逐例复制+探针+清理墙钟最大 **6.081s**（原生 `commit` 最大 4.167s，均 <10s）。
- **保护与 `match` 判据**：冷档保护（`cold_protected_ids` 中 15 个池判定项）与学习档保护
  （含 `learned_only_ids` 共 16 个池判定项）在原生池和视图槽位两种口径下新增失败均为
  **0**（C 对 A、D 对 B 及 024 `sentence` B 对 A 均 0）；4 个 `raw`/`segmented`/`cancel`
  形式保护项原生 `commit` 通过 4/4。非跳过 35 例 `match` 判据（`match=text` 看
  `text_rank` 1–5，否则看 `top5_cover`）通过数 A=30/35、B=31/35，C、D 视图槽位分别为
  30/35、31/35；未命中集合 A/C 完全相同（5 个原池缺目标长句：
  `ls-container-build`、`ls-disable-option`、`ls-longer-chain`、`ls-meeting-plan`、
  `ls-missing-rollback`），B/D 完全相同（4 个，去掉 `ls-disable-option`）——零新增
  `match` 失败。简拼/混输/别名保护：`abbr`（5 例）、`alias`（2 例）、`short-code`
  （2 例）的 `rerankable` 全为 0、`order_changed` 全为 0、视图首项与原生完全一致；
  `non_exact_code` 保护 `nh` 简拼等未被改序。

#### 8.3 Linux 质量矩阵（Nix librime 1.16.1）

Linux 探针 `pool`/`neural` 与默认 legacy 探针均跳过 4 个 `raw`/`segmented`/`cancel`
非候选行（35 行全部 `valid=true`）。B 全部 35 行 `/proc/self/maps` 映射精确 `.gram`
（A 0 行），模型真实加载。

| 指标（冷档 35 非跳过行） | A | B | C（A+重排） | D（B+重排） |
|---|---:|---:|---:|---:|
| 目标入池 / 35 | 31 | 31 | 31 | 31 |
| 池 `rerankable` / 主 17 | 3 / 0 | 3 / 0 | 3 / 0 | 3 / 0 |
| `view_rank==1` 命中（主 17） | 30（13） | 30（13） | 30（13） | 30（13） |
| 旧文字 `text_rank==1`（主 17） | 30（13） | 30（13） | 30（13） | 30（13） |
| 新完整覆盖前五 `cover_rank<=5` / 旧 `top5_hit` | 31 / 31 | 31 / 31 | 31 / 31 | 31 / 31 |
| 进程均值 `VmRSS` MB | 29.886 | 370.625 | 107.535 | 448.271 |
| 最大单行 `ms` / 实际打分 `score_ms` 最大值 | 27.823 / 0 | 22.591 / 0 | 16.196 / 5.122 | 26.404 / 5.413 |

- **C 对 A、D 对 B**：冷档主 17 视图首选 **13→13（净 0）**、前五 **13→13（净 0）**，
  全冷 35 首选 **30→30（净 0）**、前五 **31→31（净 0）**，误改 **0/13** 与 **0/30**；
  学习档同样净 0（学习档原生学习后 `view_rank1` A/C **31→31**、B/D **31→31**，`rerankable`
  由冷档 3 降为 **2/35**，`order_changed` 各 1 例）。冷 C/D 各 2 例 `order_changed`；其中 `learn-mohe`
  冷档视图首项由 A 的池首 `墨盒` 变为 `磨合`（`view_first` 改变 1 例），目标 `漠河` 的
  `view_rank` 从 4 提升到 2，但 `view_rank==1` 净命中不变。
- **024 历史口径对照**：legacy 探针（文字前五 `top5_hit`）主 17 为 **13→13**、前五
  **13→13**，与 024 完全一致；本次全新初始档案（预置 `custom_phrase` 种子行、`.gram`
  路径不同）的全冷 35 为 A 30/B 30 首选、31/31 前五，较 024 归档记录的 29→29 / 30→30
  整体多 1（A 与 B 之间差异仍为净 0），如实披露。保护新增失败（原生行与视图槽位、冷
  与学习、C 对 A 与 D 对 B）全部为 **0**。目标盲通过；主档学习计数在全部运行后未变；
  残留临时副本 0。Linux 打分实际 `score_ms` 最大 6.620 ms，远低于 50 ms。
- **Linux 环境既有个人侧表错误（四组完全一致）**：全新干净 `user-dir` 首次部署时，
  Nix librime 1.16.1 对随包模板占位行 `autoime_personal`（`AutoIME` + 32 个 `z` 音节）
  和 `autoime_user_terms` 均报 `table.cc:287 invalid metadata`、
  `deployment_tasks.cc:376 ... failed to compile` 与运行时
  `dictionary.cc:388 Error loading table for dictionary 'autoime_personal'`。A、B、C、D
  四组在未启用神经的 A 组也同样出现完全相同的报错，属本 Linux 模板/版本环境的共基线
  现象而非重排引入；主用户词库 `autoime_user.userdb` 学习不受影响（`LearnedCommitCount`
  精确验证冷 -1、学习 1/3/2）。受该环境限制的未验项：`autoime_personal` 侧表词条本身
  在 Linux 的加载召回未验证（组间对照因基线完全一致仍成立）。

#### 8.4 回退与边界（V-03 与 024 N3/N4）

- **Windows 重排回退**：在干净隔离副本上对 C、D 分别测关闭模型、缺模型目录、缺模型
  文件（元数据在位）、2048B 坏模型文件（元数据在位）、强制推理超时
  `AUTOIME_NEURAL_TIMEOUT_MS=0` 五种情况：全部 35 行 `view`/`view_first` 与对应原生
  池 A（C）或 B（D）逐项完全一致且 `page_preserved=true`。状态分布：关闭 `disabled`
  35/35；两类缺模型 `missing` 35/35（`NEURAL_MODEL_INIT status=missing`）；坏模型
  `corrupt` 35/35（`status=corrupt`）；强制超时 `timeout` 3 行 + `not_rerankable` 32 行
  （3 个可重排池全部在打分前/中判超时并回原生池）。真实共享 owner 异步故障经
  `autoime_fixture.exe --neural-fault timeout|corrupt` 验证：超时模式
  `poll_status=5 (kTimeout)` `detail=timeout` `page_unchanged=1`（墙钟 2.563s），坏模型
  `poll_status=7 (kMissingOrCorrupt)` `detail=model-sha256-or-size-mismatch`
  `page_unchanged=1`（1.960s）。语法包自身的缺包/坏模型回退沿用 PLAN-024 已交付证据。
- **Linux 重排回退**：同样在 A/B 上测上述五种模式，`view_first` 与原生池 `pool` 全部
  与 A（C）/B（D）一致且 `order_changed=false`、页保持，状态分类一致。
- **边界 N3/N4**：`Boundary` 对 A/B/C/D × 本地 `boundary` / 远程 `boundary-remote` 共
  **168 例**逐例独立复制运行，逐例 `复制+探针+清理` 墙钟最大 **2.3583s**（0 例 >10s），
  退格重输一致（`retype_matches_straight`）、无自动提交（`auto_commit_count==0`）、空格
  一次提交且无残余预编辑（`space_commit_count==1`、`space_remaining_preedit` 为空、
  非 composing）、分词 Esc 干净（`segment_cancel_clean`）全部通过（不变量失败 0）；
  本地 C 对 A、D 对 B 的 `top1` 与 `space_text` 差异均为 0。所有阶段临时档案副本清理后
  残留数为 0（`rd` 删除后验证路径不存在，路径必须位于本次 Root 之下才允许删除）。

#### 8.5 延迟、上下文与内存预算（AC-03）

- **Windows §7 `rime_shared_probe` 预热 key→snapshot IPC（n=200/轮）**：按 AC-03 合规批次
  判据与「争用/超预算批次保留不删」规则，共三次完整运行全部保留（每轮 24 轮含第 1、2 批）：
  - **正式通过轮（脚本 `d0d55e3`，退出码 0，`latency-ac03-gate.json` `lat_ok=true`，运行回执记录
    `git_head` `d0d55e3` 与脚本 SHA-256）**：启动前连续 10 秒全机重型编译器为 0，两批 24/24 轮
    `compilers_max_during` 均为 0，`latency_pass` 与 `suite_all_pass` 全 True，语法加载日志
    符合预期，TCP/UDP 采样全 0。第 1 批 P95：
    A `6.241 / 6.855 / 6.216` ms，B `5.633 / 6.078 / 8.515` ms，
    C `5.937 / 6.886 / 6.875` ms，D `5.943 / 6.197 / 6.145` ms；
    第 1 批 P50 见 `win-latency-memory.json`。第 2 批 P95：
    A `6.129 / 6.656 / 7.334` ms，B `6.320 / 5.949 / 8.211` ms，C `8.937 / 6.050 / 6.243` ms，
    D `5.672 / 6.097 / 5.602` ms。两批 24/24 轮 P95 均 ≤10 ms（最大 8.937 ms）。
  - **保留轮 1（产品代码 `ccb02a2` 上第一次运行）**：外部负载尖峰（该两轮 `startup_ms` 达
    ~19.1s、单轮墙钟 ~25s vs 正常 ~13s，除延迟阈值外的其余 688 项探针检查全部通过），第 1 批
    B 第 3 轮 P95 **17.590 ms**、C 第 1 轮 P95
    **18.873 ms** 超过 10 ms（C 第 2 轮 7.286 ms）；
    第 1 批 A 与 D 全过，第 2 批 12 轮全 ≤7.008 ms。原始文件保留为折叠的
    `win-latency-contention-round.json`。
  - **保留轮 2（脚本门控笔误修正后第一次运行，第 2 批门控尚未放宽前）**：第 1 批 12 轮 P95
    全 ≤7.238 ms（A `6.095 / 5.024 / 6.366`、B `5.379 / 5.627 / 6.333`、C `5.733 / 6.468 / 6.061`、
    D `7.238 / 6.660 / 6.290` ms，满足 AC-03 合规批次）；第 2 批 B 第 2 轮 P95 **10.492 ms** 尖峰
    被旧脚本按「两批全 ≤10」判退。该轮原始数据与回执保留为 `win-latency-round2-b2spike.json`，
    尖峰不删、不改判。
- **所有者峰值工作集（键路径共享探针）**：正式通过轮第 1 批四组最大峰值工作集分别为 A
  280.148、B 280.258、C
  278.547、D 279.742 MB，同口径峰值增量
  **C−A = -1.601 MB、D−B = -0.516 MB**。
  注意 `rime_shared_probe` 只发普通按键，后台 ORT 模型在首个重排请求到来前**懒加载**不驻留于该
  所有者，故键路径工作集主要反映配置增量。模型已加载并活跃打分时的进程内存：本地离线池进程
  均值工作集 **C−A = +80.117 MB**、
  **D−B = +80.477 MB**（均值峰值工作集增量
  C−A +91.110 MB、
  D−B +81.569 MB）；真实所有者在 30 次
  重排任务完成后的峰值工作集为 **279.633 MB**。均远低于 25m
  预算 **≤160 MB**（`memory_within_budget=true`）。
- **首帧与后台建议端到端延迟、上下文清除**：专用测量步骤
  `autoime_fixture.exe --neural-owner-lat`（显式测量步骤，正式轮进程墙钟
  21.033s，不计入 ≤10s 单用例约束）在真实共享所有者上测得：
  冷启动所有者首次请求（25m 模型冷加载）端到端 **1212.908 ms**（`job_ms`
  1204.676 ms、`score_ms` 22.746 ms），按预算返回
  `kSuggestionOnly`（状态 9）降级独立建议位、不改首屏；预热后 30 次请求端到端
  P50 **38.303 ms**、P95 **42.720 ms**（≤100 ms 后台预算，`job_ms` P95
  26.087 ms、模型 `score_ms` P95 25.698 ms），30/30 返回 `kReady`
  重排视图（`ready_count=30`、`sug_count=0`、`other_count=0`）。上下文清空+追加 IPC 耗时 P50
  **3.709 ms**、P95 **6.046 ms**，清空后追加请求亦正常完成
  （`ctx_clear_ok=1`）。另一次更早安静独立运行实测预热 e2e P95 18.823 ms（冷首请求 572.999 ms 落
  `kSuggestionOnly`），同样达标。
- **长串逐键延迟**：取自本次 `Boundary` 21 条长句边界例 `warm_key` 实测（`win-boundary.json`
  直接包含每行 `warm_key_p50_ms`/`warm_key_p95_ms`；本地/远程各 21 行/组，取 21 例最大值的汇总）：
  本地最大 P50 为 A 5.446、B 5.032、C 4.122、D 4.601 ms，本地最大 P95 为 A 9.340、B 8.455、
  C 9.338、D 9.754 ms（本地全部 ≤10 ms）；远程最大 P95 为 A 7.394、B **11.392**、C 8.917、
  D **11.423** ms（远程 B/D 极值超 10 ms，原样保留披露；`warm_key` 为单进程长串预热键辅助参考，
  AC-03 的 Windows ≤10 ms 门控以本节 `rime_shared_probe` 正式批次为准）。
- **Linux UDS 往返与内存**：`autoime-engine` 经 UDS 预热后 `ProcessKey`+`GetContext` 每轮 n=200
  共 3 轮：A 所有者（神经关闭）P95 为 `0.575 / 0.613 / 0.558` ms，开启神经
  配置的 C 所有者 P95 为 `0.505 / 0.492 / 0.668` ms，全部远低于 **≤15 ms** 预算；服务端
  采样最大 RSS 25.66 / 25.66 MB。本地
  `pool`/`neural` 进程均值 `VmRSS` 增量 **C−A = +77.649 MB**、
  **D−B = +77.646 MB**，均满足 25m 预算 **≤192 MB**。
- **网络检查**：Windows 全部共享延迟轮次、模型活跃所有者测量期间对所有者 PID 采样的 TCP/UDP
  端点数最大值均为 **0**；Linux 两个 UDS 所有者进程采样其 `fd` socket inode 对应的 INET TCP
  socket 数最大值均为 **0**。普通输入无网络请求成立。
- **D 对 C 的增量收益与总成本（AC-03）**：
  - Windows：D 比 C 多启用 `zh-hant` 语法。冷档主 17 视图首项命中从 C 的 12 增至 D 的
    **13**（`ls-disable-option`），全 35 视图首项从 28 增至 **29**、视图前五从 30 增至
    **31**（增益来自语法层，与 C−A 纯重排无关）；代价是本地池进程均值工作集 D−C 增加
    **+17.740 MB**（114.170 − 96.430），以及 384.97 MB 外部 `.gram` 文件依赖。
  - Linux：D 比 C 多启用同一语法。冷档主 17 与全 35 视图首项均无变化（主 17 **13→13**，
    全 35 **30→30**，净 0），而进程均值 `VmRSS` 从 C 的 107.535 MB 增至 D 的 **448.271 MB**
    （**D−C = +340.736 MB**，B−A 语法增量 +340.739 MB），语法收益仍为 0。

#### 8.6 `gongshi`/`gongsi` 单列与简繁/上下文行为边界

单列语料 `shared/tests/neural-homophone.json`（8 例冷档，不混入主集指标）在 Windows 与
Linux 上结果一致（打分 `score_ms` Windows C 6.505–15.919 ms / D 6.319–13.705 ms、Linux 2.719–5.423 ms）：

| 上下文 `context` | 输入码 | 目标 | 原生池首项（A/B 相同） | 重排视图首项（C/D 相同） | 说明 |
|---|---|---|---|---|---|
| 计算面积要用 | `gongshi` | 公式 | 公式 | 公式 | 下文适配的「公式」保住首选（池内下方次序有变化） |
| 计算面积要用 | `gongshi` | 公示 | 公式 | 公式 | 同一 (context, keys) 下模型选择「公式」，对「公示」标签自然不中 |
| 拟录用名单正在 | `gongshi` | 公式 | 公式 | 公示 | 模型在上文后把「公示」提至第 1：对「公示」为得、对原生首项「公式」为替换 |
| 拟录用名单正在 | `gongshi` | 公示 | 公式 | 公示 | 同上：同码成对标签在同一确定性重排下不可能同时视图首选命中 |
| （无上文） | `gongshi` | 公式 | 公式 | **公室** | **无上文误改**：模型把原生正确首选「公式」改成「公室」 |
| （无上文） | `gongshi` | 公示 | 公式 | **公室** | 同上，无上文模型先验差于原生词典先验 |
| （无上文） | `gongsi` | 公司 | 公司 | 公司 | 异码对照保持（池内下方次序变化但首选不变） |
| 拟录用名单正在 | `gongsi` | 公司 | 公司 | 公司 | 异码对照保持（顺序不变） |

这解释了为何独立选型集（21 条全为强上下文、目标可移位的同音词）上 `25m` 能净 +6 且
无误改，而在冻结长句语料上收益为 0、在无上下文 `gongshi` 上还会误改首选：模型分数在
有明确上文时对同音选择有效，但无上文时不应覆盖原生词典/学习先验。当前冻结的
`leader_trusted` 门只检查原首选是否属于保护类别（普通 `phrase` 首选属可移位类），
未强制要求「必须有已确认上文才重排」——按纪律不在验收集上临时改规则重测，而是将此
作为**默认关闭**结论的直接证据，供未来若重启启用讨论时修订门控设计参考。

#### 8.7 分平台启用结论（AC-03）

AC-03 规定「冷档主集首选净增、前五不降、保护通过且延迟和内存均达标才建议启用」：

- **Windows 1.13.1：不建议启用神经候选重排，保持默认关闭（出厂关闭）。**
  保护零回归、目标盲/采集不变量、回退与原页保持、24/24 轮 IPC P95 ≤4.703 ms、异步
  预热建议 e2e P95 19.468 ms、内存与零网络均达标；但冷档主集首选净增为 **0**（前五
  净增也是 0），不满足首选净增 >0 的必要条件，且存在无上文同音词误改首选风险。Windows
  可选 `zh-hant` 语法模型结论不变（仍按 PLAN-024 对已安装并核验模型的用户可选启用、出厂关闭）。
- **Linux 1.16.1：同样不建议启用神经候选重排，保持默认关闭。** 主 17 首选净增 0，
  且语法层在 D 对 C 上亦无收益而多耗约 +340.7 MB `VmRSS`（沿用 PLAN-024 的 Linux 不启用
  结论）。Linux 可选语法默认关闭亦不变。
- **停顿生成式预测：默认关闭且不接入交付链路**（见 §7：CT2 不链接进产品二进制，生产
  不启动生成任务；净增量有限且有同音错字与 +240–330 MB RSS 成本）。`F6` 独立建议位
  采用契约与身份绑定契约作为默认关闭的可选能力规范保留，不因本次未建议启用而修改
  TSF 注册 GUID、安装器 AppId、Rime 方案或用户数据格式。
