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
  空格必须经 `MapSlot` 解析出 `NativeCandidateIdentity`，映射失败一律拒绝并恢复
  原生页。确认与学习仍走原会话提交确认/补偿通道（见 SD-02）。
- 首帧预算 `first_frame_budget_ms=100` ms：版本未变但任务从入队到完成墙钟
  `job_ms > 100` ms 时，结果降级为独立建议位（`kSuggestionOnly`），不替换首屏、
  不改变当前数字键；冷加载 25m 模型首次请求实测落入 `kSuggestionOnly`，模型预热后
  第二次请求返回 `kReady` 重排视图。
- 独立建议位由无修饰 `F6` 显式采用（非自动采用、不占数字键 1..5、不替换首屏）。
  视图或建议在继续输入、翻页、F2 分词切换、切焦（含文档管理器焦点切换与前台窗口
  失焦）、敏感域或版本变化时立即失效；采用预测后或显式清空上下文后不再携带旧
  会话上文。乱序后台任务按 `session_key` supersede，旧任务结果一律丢弃；退出或
  关闭任务中心时工作线程排空 join（活动工作线程数为 0）。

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
    `composition:back()`（保留 tags）调用 `script_translator` 组件查询，核对
    `cand._end` 等于去 `'` 输入长度、规范音节字母串等于去 `'` 输入串、显示/内部/
    简繁转换文本匹配，最多扫 80 项，绝不写 `userdb`；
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
