---
plan_id: PLAN-014
status: archived
completion_kind: delivered
feature_name: 英文候选与个人短语简写
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 6
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/input-preferences.md, docs/specs/autoime/phrase-management.md, docs/specs/autoime/profile-backup.md]
new_spec_components: []
touched_goals: []
---

# PLAN-014 英文候选与个人短语简写

## 0. 变更摘要

为 Windows AutoInput 增加可选的离线英文候选。支持单词前缀补全，以及按个人词组的首字母简写选词。普通英文继续逐键上屏，候选由用户明确选择后才替换当前词。

## 1. 目标

- 输入 `enviro` 可选 `environment`。保存 `let me know` 后可用 `lmk` 召回并选词。
- 默认保持现有英文直输。开启候选后，日常空格、数字、符号、命令与路径也按原样输入。既有中文全拼、简拼和中英混输沿用当前规则。
- 首版覆盖 Windows 11 x64、随包离线英文词表和个人词组。候选窗美化独立立项。整句预测、自动纠错、翻译、搜索、AI 查询和跨平台接入另议。

## 2. 架构方案

TSF 继续把普通英文键交给宿主。英文候选仅查询当前编辑上下文里已经插入的字面前缀，显示在现有不激活候选窗。确认前重新校验光标、原文范围和候选版本，在同一编辑会话中只替换目标前缀。英文查询和持久化沿用现有所有者边界；英文候选使用专用查询入口，中文方案的词表准入保持独立。

T-01 先验证宿主文本变化通知、已上屏范围定位和显式键盘选词入口。落地方式以安装版两个编辑宿主都能重放为准。读写范围不可验证时候选安全关闭，原有宿主输入照常进行。

## 3. 技术栈

Windows TSF、Win32 候选窗、C++ 共享引擎与 IPC、现有设置和个人词条事务、Auto 管理器。使用仓内 C++ 夹具、librime 探针和 Windows 宿主脚本，测试使用隔离档案。

## 4. 需求分析与背景调查

- 基线 `d2a29bdff4f899bb30aee92c925892654283670a`。2026-12-01 用户授权为 AutoInput 首版起草本计划。当前交接范围为建档。验收限 AutoInput 仓；未指定外部服务或跨仓改动。
- `KeyRouter::Decide` 在英文空闲时放行字母，并优先放行敏感字段与宿主快捷键。`CTextService` 已有聚焦上下文、`RangeBeforeCaret`、`RunSyncEdit` 及候选页版本校验，可作为原文范围和显式替换的探针入口。现有带组合的候选键路会消费数字和标点，英文候选需要独立区分“候选可见”和“用户已进入选词”。 [键路](../../../windows/ime/key_router.cpp) · [TSF 宿主](../../../windows/ime/textservice.cpp)
- 中文方案把 `autoime_en` 和 `autoime_user_terms` 限为完整码。已有个人英文术语由 `autoime-config terms` 管理，编码区分大小写，个人同码可以覆盖内置别名。直接给这两层开前缀会破坏 `s` 等中文简拼。新增英文简写须限制在英文候选内，并保留既有短语、术语、档案恢复和更新语义。 [拼音质量规范](../../specs/autoime/pinyin-quality.md) · [个人短语与术语规范](../../specs/autoime/phrase-management.md) · [档案备份与恢复](../../specs/autoime/profile-backup.md)

- 用户通过本轮目标授权按 r1 草案完成 PLAN-014 的实施、独立复审、范围内修复、合入和归档。PLAN-015 留待后续。本次实施工作树已建立在 D:/autostack/.wt/input-014/auto-input。

## 5. 详细设计

### 英文候选与按键

- 输入设置提供英文候选开关，默认关闭，旧档缺项回落为关闭。开启后仅在英文模式的可验证编辑范围内显示候选。Shift 单击与语言栏中英切换仍沿用原语义。
- 首版单词查询从两个 ASCII 字母起匹配随包词表前缀；同一个候选页同时可包含完整简写匹配的个人词组，同码不同文本可逐项选择。固定输入和同一档案应产生稳定顺序。T-01 记录词表来源、许可、版本、排序和大小写规则。
- 普通键保留宿主所有权。候选显示时，未进入选词的空格、Enter、Tab、数字、箭头、退格和符号都保持宿主语义。鼠标点击或显式键盘入口确认候选，键盘选择具体绑定由 T-01 用宿主快捷键对照确定。Esc 可退出本次候选交互；普通输入、移动光标或切焦后按当前上下文刷新或清除候选。
- 候选结果绑定文档上下文、触发范围原文及页版本。确认仅写入用户选中的候选文本。关窗、切焦、中英切换、改变选区、候选过期或范围不匹配时放弃替换。密码和禁用字段继续直通，无法读回或确认文本范围的宿主照常输入。

### 个人词组

- 管理器提供保存、编辑和删除英文词组的入口。以空白分隔且词首为 ASCII 字母的多词词组自动建议小写首字母编码，例如 `let me know` → `lmk`。支持手动修改，提交内容保留词组原有大小写、空格和标点。同码多条可独立选择和删除。
- 按现有唯一写者及档案写入事务发布；工作阶段先确定英文专用数据归属及旧档方案。显式短语、个人英文术语及其中的大小写触发规则按原格式工作。新词组持久化后在下一次查询可见，重开宿主可召回。备份恢复须覆盖新增个人数据，已有备份仍可读取。写入失败沿用上一份有效数据。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | [Windows 日用规范](../../specs/autoime/windows-daily-use.md) | 补英文候选的端到端行为、显式确认、范围与焦点失效边界 | 冻结普通输入与候选替换语义 | AC-01、AC-03、AC-04 |
| SD-02 | modify | [输入设置](../../specs/autoime/input-preferences.md) | 补开关、默认关闭、旧档回落及模式边界 | 保持升级与直输兼容 | AC-03 |
| SD-03 | modify | [短语管理](../../specs/autoime/phrase-management.md) | 补英文专用简写的管理、同码选择与持久化 | 保持与既有短语和术语的边界 | AC-02、AC-03 |
| SD-04 | modify | [个人档案备份](../../specs/autoime/profile-backup.md) | 补新增词组的备份恢复与旧包读入规则，格式以 T-01 设计为准 | 防止恢复丢失个人词组或破坏旧档 | AC-02、AC-03 |

## 6. 测试设计

以下是待执行验证。T-01 固定宿主回放动作与基线结果；T-02、T-03 补候选、路由和数据断言。日常夹具采用显式准备后的 Debug 产物，新增自动化用例逐例报告含准备与清理的耗时。

| 用例 | AC / 工作入口 | 观察点与预期 |
|---|---|---|
| V-01 前缀与确认 | AC-01、AC-04 · T-02 夹具及 T-04 记事本、WinForms | `enviro` 先原样上屏，候选含 `environment`。键盘明确选择后正文仅在该范围变为 `environment`；鼠标确认同候选时结果一致。无匹配控制保留原字面内容。 |
| V-02 首字母与持久化 | AC-02 · T-03 管理器、真实档案与候选查询 | 保存 `let me know` 自动建议 `lmk`，再以同码保存 `leave me keys`。两条均可分别选择。覆盖修改建议码、重开读回、单独删除、写入失败与备份恢复；旧档可读，既有术语文件与候选结果按原规则。 |
| V-03 字面量与中文 | AC-03、AC-04 · T-02 路由夹具、T-04 宿主回放及现有回归 | 关闭候选与开启后不选择两档都逐字符比较 `git status`、`--help`、`C:\src\main.cpp`、`auto/shell` 和 `x_2`。焦点处的宿主 Tab、Enter、数字和快捷键继续可达。中文冷档复测 `s` 首选「是」、`nh` 可选「你好」，以及 `ros` 原有别名。即使个人英文简写使用 `nh`，中文同输入的候选保持基线。 |
| V-04 过期与隔离 | AC-03、AC-04 · T-02 夹具及 T-04 双宿主 | 在有候选时取消、移动光标、切换字段、切中英、改选区或修改目标前缀，再重放旧候选选择。正文零改动，另一编辑框无串写，焦点保留在当前宿主。密码及禁用字段输入直通且无候选。 |
| V-05 设置与重开 | AC-03 · T-02 设置夹具及 T-04 双宿主 | 新档和旧档缺项均默认为直输。保存开关、重开宿主和切换中英，验证开关读回及正确的模式生效边界。 |

现有回归入口包括 `autoime_fixture.exe shortcuts programmer_mode_punctuation candidate_click_version candidate_digit_selection`、[英文别名语料](../../../shared/tests/en-admission.json)、[拼音质量语料](../../../shared/tests/pinyin-quality.json) 和 [英文术语整链](../../../windows/ime/tests/run-t05.ps1)。复审在同一冻结工作树顺序复放，比较实际宿主正文、候选与焦点。

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | 可选英文候选在两种 Windows 编辑宿主完成前缀检索、键盘和鼠标确认。以实际正文验证精确替换。V-01 通过。 |
| AC-02 | work | 个人词组可生成及调整简写，同码可选，改删可持久，重开和备份恢复后可召回，失败写入保留旧数据。V-02 通过。 |
| AC-03 | work | 默认与关闭档直输、开启后普通键直输、命令路径、中文简拼、既有英文别名及敏感字段沿用基线。V-03 至 V-05 通过。 |
| AC-04 | review | 独立复放双宿主候选、字面输入、同码与过期反例，核对选中候选、实际正文、编辑焦点和冻结提交身份。 |
| AC-05 | merge | 受影响回归通过，规范增量随合入提交验证，完成归档及安全清理。 |

## 8. 执行步骤

实施前若提供原生 TODO 面板，登记下列任务 ID。

- [x] T-01 冻结宿主键路、词表与个人数据方案
  - owner_stage: work。当前可执行。按第 2、4 节的入口验证两宿主已上屏范围的读取、重核与显式选词，保留字面量与中文基线。记录普通键和快捷键、词表许可及版本、排序、拟用数据归属和旧档恢复方案。以可重放的宿主输入、原文和焦点观测关闭设计验证。对应 AC-01 至 AC-04。
- [x] T-02 实现英文词前缀候选和选词
  - owner_stage: work。依赖 T-01。通过现有设置入口、TSF 和候选窗接通英文查询，覆盖 V-01、V-03 至 V-05 的输入、版本和编辑范围。构建后运行新增夹具及上述路由和候选版本检查。对应 AC-01、AC-03。
- [x] T-03 实现个人英文词组简写
  - owner_stage: work。依赖 T-01、T-02。接通管理器、简写生成、同码排序和隔离档案写入与恢复。用 V-02 的保存、重开、删除、失败及恢复验证实际召回，复测现有个人英文术语。对应 AC-02、AC-03。
- [x] T-04 走查 Windows 实际编辑宿主
  - owner_stage: work。依赖 T-02、T-03。用隔离档案、记事本和 WinForms 重放 V-01 至 V-05 的宿主断言。命令与路径样本只作为键入文本，核对最终字面值及焦点。绑定 Windows、产物和代码版本。对应 AC-01 至 AC-03。
- [x] T-05 独立复审候选与直输
  - owner_stage: review。依赖 T-04。以冻结提交独立复放 V-01 至 V-05 的代表性正反例，复核规范增量。对应 AC-04。
- [x] T-06 合入、归档与清理
  - owner_stage: merge。依赖 T-05。合入 reviewed 提交与规范，完成影响范围回归、归档和工作树安全清理。对应 AC-05。

## 9. 复审记录

stage: new | plan_id: PLAN-014 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-06 | acceptance_ids: AC-01–AC-05

本次静态核对现有键路、规格和验证入口。仓内产品用例待实施。拟用工作树 `D:/autostack/.wt/input-014/auto-input`，分支 `codex/plan-014-dev`，开工时核对实际基线和工作树归属。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: native-focused | base_commit: d2a29bdff4f899bb30aee92c925892654283670a | branch: codex/plan-014-dev | next: host validation and integration checks

- T-01 已核对词表与放行机制。离线用 SCOWL/Hunspell en_US 2026.02.25，包摘要 ac8e73310e951d88c52c2cf2ba54ceaca34f8486a81630ac8a75dc5f931179f9。生成 36,190 个单词，保留原许可证。词组按全简写查询并先于字母序补全返回，不进入中文译码器。TSF 已上屏读范围与本线程 WinForms Edit 回读使用同样的边界判断，明确选词前再核对前缀、光标和版本。暂定 Ctrl+Alt+Shift+空格进入选词，待新构建双宿主验证。
- T-02、T-03 已实现候选 IPC、TSF 预览和确认、默认关闭的设置、管理器入口与独立词组文件。词组文件写入使用档案所有者的互斥和原子替换。含词组文件时写入 2 版备份，继续接受 1 版旧备份。产品完整验收待做。
- Debug 增量构建 3.902 秒。定向夹具执行 8 例、154 个断言，失败 0，夹具 249.612 毫秒，外层 0.440 秒。新增用例 english_prefix_lookup 0.121 毫秒、english_initials_records 0.026 毫秒、english_phrase_profile 127.381 毫秒。实际覆盖字面前缀准入、同码返回、首字母建议、拒绝坏行、改删、失败保留和备份提取后重新召回。其余夹具覆盖快捷键、页版本、选项保存及默认回落和绘制命中。
- 已安装旧版宿主探查保留在 baseline-hosts.log / baseline-hosts-pwsh.log。WinForms 的旧版路径、技术别名和单键简拼正例通过。安装版与本仓中文方案哈希不同，首轮记事本受 PowerShell 5.1 重载不兼容影响，下一轮检测到该轮留下的测试记事本进程。两轮均未作为双宿主验收通过。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: host-profile-prepared | code_commit: 8d68ad2530253281cd57fc92e4ac0a81490cf726 | next: package and real hosts

- 原生定向验证 native-acceptance.log 通过 11 例、204 项断言。Rime 编译档案准备 5.731 秒，执行 1.328 秒，外层 7.140 秒。新增测试英文字面前缀和匹配 0.001670 秒、首字母与记录 0.000023 秒、档案写入与备份回读 0.079932 秒、实际短语管理窗 0.100492 秒、隔离共享引擎 1.051861 秒。真实共享引擎回显 environment、两条 lmk，并保留中文 nh 的「你好」、排除只属于英文模式的 never hesitate。
- 第一次将共享引擎断言加到 settings_owner_pipe 时，整例 19.480 秒（含构建字典及无关设置操作）。已将英文回放分成上述有独立数据准备和计时的 english_owner_candidates，保留旧用例原范围。
- 15 个锁定 librime 发布文件逐一通过哈希验证。WinForms 与记事本各自隔离建档，分别用时 6.233、5.529 秒，均就绪且无回退，资源版本 r09445fd4af8c8b06。双宿主回放脚本已写入工作树；待同构建安装后执行，T-01 宿主部分与 T-04 保持待验证。
- 准备安装包所需 Auto 管理器 release。依赖自动解析为 AutoLang 36f19bdbe958129310a5253779db2ec251d466fa 和 AutoUI 28203cea88b1637052b8616b6e105cdc656d0eda，启动状态以外部构建日志和进程为准。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: compatibility-passed | code_commit: 1dfe2c3305a2fe94ec3f7b8f57c84998bf4bac04 | next: installed host replay

- 补齐同码词组跨页选择。主动选词阶段支持 PageUp / PageDown，每次翻页产生新页版本。七个同码词组的定向对照覆盖第二页两个条目。日常键路继续由宿主处理。
- Debug 重新构建 11.937 秒。定向夹具 12 例、236 项断言通过，字典准备 5.759 秒，执行 1.261 秒，外层 7.153 秒。新增用例按顺序为前缀、简写记录、档案回读、管理窗、共享引擎，实测分别为 0.000186、0.000021、0.072462、0.073679、0.933391 秒。
- 现有英文准入语料 20/20，12 个内建探针通过，准备 0.121 秒、进程 7.248 秒。中文拼音语料 61/61，12 个内建探针通过，准备 0.095 秒、进程 8.947 秒。探针的 Debug 构建 5.826 秒。均使用隔离档及锁定 librime。
- 原生发布四组件构建 13.988 秒。发布版 Auto 短语管理器、同安装包身份的双宿主走查仍待完成。PowerShell 宿主脚本语法和内嵌 C# 辅助类已分别通过解析与编译。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: restore-proved | code_commit: 82c98f796355f99f3773ef34a63d32ae1dfd1d19 | next: installed host replay

- 使用同一发布组件在隔离目录实际执行 profile backup、preview、restore。带英文词组的新档写为 v2，目标恢复后短语文件 SHA-256 与源一致；再恢复旧 v1 档，缺失的英文词组层在目标中清除。两次预览各约 0.02 秒，两次真实恢复分别 10.783 和 6.316 秒。此为手动集成回放，例行新增档案夹具仍为 0.072 秒。
- 初次发布管理器编译耗时 11 分 54 秒，构建期间两个上游活动主检出发生提交变化，源码身份闸门拒绝了编译产物。已改用计划暂存目录中的只读固定版本：AutoLang 56aced261a7fb3ad0c47583be608ac41ceabf9ec、AutoUI 3db70f9dbc6da47d44d9e340280e9d72ce7becaf、AutoWeb 5d974063ba0d44c6052de0432c211595867f9d45、AutoDown 456c86ac886f9781e56f6153ce9aa41cd59e5c8e。依赖源码未修改。固定版本的安装包构建待回读产物。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: installed-host-repair | code_commit: 7b769cc67dbfdcc37a5ee7f3df61b9d2a21dca51 | next: installed host replay

- 固定依赖的发布版 UI 和 CLI 分别构建 608.908 和 223.144 秒，管理器源码与三项发布提供件通过身份闸门。首次 v0.3.16 离线包 SHA-256 为 5749306FE5667F63F735148C2951F7E004CBCB26C097368977ECD06D5C106249，暂存包 29 项断言通过，外层 37.837 秒。首次升级成功，记录 verify_registered 退出 0，核对 TSF DLL、引擎和部署程序与发布产物一致。
- 首次 WinForms 实机回放 23 项功能断言通过，单例 9.468 秒、脚本总计 10.395 秒，计时闸门退出 1。记事本出现候选且字面输入通过，但组合键加 Enter 保持 `enviro`，组合键加 2 保持 `lmk`。快节奏复现的鼠标选择实际替换为 `environment` 且保持焦点，点击旧页探针偶有候选尚未绘制，另有旧标签切换导致 UI Automation 文本范围短暂失效。旧回放日志 0316-WinForms.log、0316-Notepad.log、0316-fast-Notepad-direct.log。
- 修复提交通过 TSF PreserveKey 注册选词组合键，文档结束编辑时复查实际选区和范围，保留未变更的页。宿主探针等候候选出现并验证原编辑窗，记录键盘、鼠标实际正文。Debug 增量构建 4.882 秒，定向夹具 12 例、236 项断言、失败 0，准备 6.594 秒、夹具 1.302 秒、外层 8.026 秒。五项新例分别为 0.000186、0.000021、0.079448、0.043017、1.021478 秒。
- 修复版 v0.3.16 安装包 SHA-256 为 6E2A3D49D14376E1D751E18D501C7AD57CC10E059CD1182E4996E432B959D9A7，TSF DLL 为 03ECD68C7D193E23D57142CB91F29175604DF493E0D8FA77258550FE3B0FC61F。离线暂存检查 29/29 项通过，外层 37.2 秒，其中干净档部署 7.906 秒，候选回放 20.679 秒。这是既有发布集成检查。
- 修复版管理员安装未进入安装阶段。Windows 以「操作已被用户取消」结束 RunAs，无本轮安装日志，已安装 DLL 保持首次构建的时间及文件身份。待用户可确认 UAC 后安装，核对同构建身份并复跑双宿主。首轮键盘发现和全部依赖步骤继续保持待验证。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: host-matrix-prepared | code_commit: d503797572136ce24bc7ee7a2cbb8501b576ce64 | package_source_commit: 7b769cc67dbfdcc37a5ee7f3df61b9d2a21dca51 | next: repair-package installed replay

- `host-acceptance.ps1 -EnglishCase -EnglishCoverage Selection|EnabledKeys|Disabled|Legacy` 按宿主分别运行，每个输入组使用准备好的隔离档。记事本若复用进程，另传 `-InstallVerifiedAt`，其值来自安装成功日志或安装后验证。进程须晚于该值，避免读取到相同路径的旧内存映像。读取及键盘动作都核对编辑焦点和唯一测试文件名。
- 首次已安装 DLL 仍为 376350A7AE996D72E5088D8AEDBD83198AA09E86B994166BD2B5CE09F30A58FE。该构建的 WinForms 基线，关闭和旧档缺项分别 18/18 项通过，单例 4.924 和 4.553 秒，脚本 5.655 和 5.084 秒。通过正确的隔离档案所有者启动原生「输入设置」，动作前选框为关，点击并保存后持久化为开，设置动作 0.232 秒。重开宿主显示候选，Tab、Enter、数字及命令和路径按字面到达；英文 `nh` 选 `never hesitate`，切回中文后 `s` 选「是」、`nh` 仍选「你好」。
- 扩展 WinForms 基线的 EnabledKeys 26/26 项通过，单例 5.179 秒，脚本 5.727 秒，验收脚本外层 6.160 秒。重新回放所提交脚本时，EnabledKeys 在第 15 项发现前台编辑焦点离开后中止。Selection 用所提交脚本 26/26 项通过，单例 5.581 秒，脚本 6.144 秒，验收脚本外层 7.137 秒。验证正文 `3 enviro 7` 鼠标确认后为 `3 environment 7`，同码两个词组逐一选中，光标、字段和模式变化后的旧按压失效，密码和只读字段没有候选。
- 前置验证捕获手工准备的 CRLF 词组文件并未被读取。改用产品写出的 LF 格式准备数据，以实际的英文 `nh` 命中后再验证中文 `nh`。运行机记事本基线另一次窗口激活未取得前台，脚本在键入前退出，该次无功能结论。这些旧版结果用于验证回放覆盖，修复版双宿主证据和复审仍待完成。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: notepad-focus-diagnosed | code_commit: 7c60e252e7c6beab1c7d5dbb468e753c747dea9c | next: updated selection chord replay

- 用户确认后，修复版安装于 2026-12-01 14:56 完成，注册验证退出 0，无需重启。已安装 DLL、引擎、部署程序均与发布产物摘要一致。WinForms Selection 26/26 项通过，单例 4.488 秒，脚本 4.969 秒，外层 5.370 秒。
- 记事本使用安装完成后的新进程。候选从预览进入显式选词；Windows UI Automation 复现按组合键前焦点在 `RichEditD2DPT` 正文，按键后移动到 XAML 的 File 菜单项，160 毫秒后仍在菜单，脚本未继续发送确认键。启用直输另回放 29/30 项通过，单例 8.148 秒、脚本 9.303 秒。唯一差异是记事本以 CR 公开 Enter，而 WinForms 以 CRLF 公开。原始 `"enviro\t\r2"` 保留在日志，验收按宿主换行规范比较。
- 选词键改为 Ctrl+Shift+Insert，去掉会触发菜单的 Alt。在设置、日用规范和实机脚本统一更新。只有存在有效候选且编辑上下文匹配时才接管。Debug 和 Release 原生增量构建分别 3.382 和 3.277 秒，待同构建安装回放。

stage: work | plan_id: PLAN-014 | plan_revision: r1 | outcome: execution_done | code_commit: 7c60e252e7c6beab1c7d5dbb468e753c747dea9c | tasks: T-01–T-04 | acceptance: AC-01–AC-03 | next: review/T-05

- 2026-12-01 15:03 安装最终验证包，注册验证退出 0，无需重启。v0.3.16 包 SHA-256 171A3227FC21B867519DB5C319ACCEB7A49EC21A451EAD1F58138FD17B4D9544，TSF DLL AB3B3C3C421E73C6521BD66663F0F8F03F8E2FEDECC753E146D6CED0AB0287AC，引擎 4B0E9A0B2DD6BC32A397F499D1E1CAEB6E3876269E2498E6DE6B7191310F427B，部署程序 AFB42A4AA27C365626E1240447C83E732B1929C279E20E1AD8EADA96AA4A27F0，与已安装文件逐一一致。离线重打包压缩 74.984 秒。Windows 11 26200 x64、Notepad 11.2609.11.0、Rime r09445fd4af8c8b06。
- 同包 WinForms 与记事本 8 个隔离宿主用例共 188 项断言，失败 0。每条回放核对实际进程已载入安装 DLL，新宿主写出实际原文字面值，记事本复用进程按安装完成时间核对。快捷键 Ctrl+Shift+Insert 进入选词，Enter 与鼠标精确替换，两个 `lmk` 均可分别选择。编辑焦点、原文边界、过期候选、读写受限字段、默认和旧档兼容均观察到预期结果。

| 同包宿主与覆盖 | 断言 | 单例秒 | 脚本秒 | 外层秒 |
|---|---:|---:|---:|---:|
| Notepad Selection | 26/26 | 5.289 | 6.140 | 6.606 |
| Notepad EnabledKeys | 30/30 | 7.546 | 7.990 | 8.565 |
| Notepad Disabled | 22/22 | 6.912 | 7.479 | 7.960 |
| Notepad Legacy | 22/22 | 6.920 | 7.257 | 7.703 |
| WinForms Selection | 26/26 | 4.401 | 4.773 | 5.238 |
| WinForms EnabledKeys | 26/26 | 5.089 | 5.472 | 5.918 |
| WinForms Disabled | 18/18 | 4.482 | 4.807 | 5.236 |
| WinForms Legacy | 18/18 | 4.478 | 5.011 | 5.436 |

- 原生定向 Debug 夹具 12 例、236 项断言，失败 0，显式准备 8.581 秒、执行 2.061 秒、外层 10.834 秒。新增前缀、首字母、档案、管理窗和所有者用例分别 0.000370、0.000040、0.159210、0.126598、1.493368 秒。词表、持久化、旧备份和既有中文与英文术语证据复用前述记录，候选窗视觉改动由 PLAN-015 单独管理。

stage: review | review_scope: final | plan_id: PLAN-014 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-014/auto-input | branch: codex/plan-014-dev | reviewed_commit: 7c60e252e7c6beab1c7d5dbb468e753c747dea9c | base_commit: d2a29bdff4f899bb30aee92c925892654283670a | tasks: T-05 | next: merge/T-06

- 同一 Codex 会话在冻结提交上重新取证，无单独复审人。依据已安装模块身份、附加回放、处理键和原文范围的代码、原生用例及计划验收矩阵复核。依赖为前述四个固定提交，词表和 librime 资源未改。复审回放由同一宿主脚本替换为额外语料，脚本 SHA-256 A8DC93F9C4E099A28934E2F3735D82A0CBB0BE5426B7BCAEC472F47B610DFB18，未改产品或验收判定。
- AC-01 通过。两宿主同包基线相符。附加回放实测 Notepad 与 WinForms 键盘 `telepho` → `telephone`、鼠标 `3 telepho 7` → `3 telephone 7`，确认时保持原编辑焦点。
- AC-02 通过。原生管理窗覆盖自动建议、手改、保存、选中及删除。档案夹具与真实恢复对照覆盖同码顺序、失败保留、重开、v2 和旧 v1。额外同码 `omw` 在 WinForms 逐项确认 `on my way`、`offer more work`，在记事本确认第一项。记事本额外第二项被桌面焦点中断，未计为成功。记事本同包原始试例已完整确认两个 `lmk` 项。
- AC-03、AC-04 通过。附加 Notepad EnabledKeys 30/30，单例 7.639 秒、脚本 8.045 秒、外层 8.479 秒。WinForms Selection 26/26，单例 4.170 秒、脚本 4.533 秒、外层 4.946 秒。记事本附加选词的完整重放曾被外部 `Chrome_WidgetWin_1` 窗口抢走焦点，未向外部窗口继续发送合成键。保留焦点中断为回放环境记录。确认字段、菜单、中英和候选版本变化后的保护条件，以及空格、Tab、Enter、数字、命令和路径的实机字面结果。复用同包关闭/旧档和 236 项原生断言及原语料，不重复运行与本次修复无关的语料。
- 四项规范增量与已验证行为一致。封存 SHA-256：`windows-daily-use.md` 1A0F8F5331EE9311D172C7840E37FDE2F1B98185624D3AE6DDD3BE790393C32B，`input-preferences.md` 8905E9BFA3E253AF8A66A7E1F9BF9785A247C0B1EA4E82AB5C2764D6E99F3557，`phrase-management.md` CD750A93F036956C29E5DB870EAD293F54639B6839CB38AFA131815EF1B2882D，`profile-backup.md` 99A122EC84003BC7296B5975839CF795BF1BBB910F666D7328FF4D2CD081D95A。无独立仓产品 Goal ID 需更新。
- AC-05 待合入阶段运行 `windows/installer/run-t07.ps1` 校验最终安装与暂存包、线性合入、规范回读、归档和清理。未发现阻断项。

stage: merge | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: canonical_verified | delivery_commit: 7c60e252e7c6beab1c7d5dbb468e753c747dea9c | next: archive and cleanup

- 安装包门槛 `pwsh -NoProfile -File windows/installer/run-t07.ps1 -Keep` 33/33，31.6 秒、外层 31.879 秒。隔离部署从首次启动到就绪 7.414 秒，冻结候选回放 16.527 秒。升级保留既有个人短语和术语，安装 DLL、引擎、部署程序与包匹配，运行中的引擎无较旧映像。
- 工作树身份及 reparse point 守门通过，rebase 目标已经是基线，复审提交未重写。main 用 `git merge --ff-only codex/plan-014-dev` 前进到交付提交，四项规范 SHA-256 与复审记录一致，`git diff --check` 通过。复跑已安装 `verify_registered.exe`，以解析后的 Windows 路径验证 registered=1、enabled=1、path_matches_expected=1，版本 0.3.16.0，退出 0。第一次烟测传入正斜杠时路径字面比较退出 4，已改用 Windows 规范路径重验。

stage: merge | plan_id: PLAN-014 | plan_revision: r1 | checkpoint: archive prepared | completion_kind: delivered | next: verify archival and safely remove worktree and scratch

stage: merge | plan_id: PLAN-014 | plan_revision: r1 | outcome: pass | checkpoints: archived, cleaned | delivery_commit: 7c60e252e7c6beab1c7d5dbb468e753c747dea9c | archive_commit: 956ca45f3ad5c0529432a7ecb8b708d9c20d4a8a | acceptance: AC-05 | tasks: T-06 | next: complete

- 归档已在 main 提交，实际归档链接回读通过，路线中的 PLAN-014 行指向唯一归档文件。旧活动文件已移出活动目录。复核四项规范的来源摘要和已安装 DLL 摘要均一致。
- 已删除工作树登记和合入分支。Git 清理后剩余空目录曾因 Windows 文件占用无法删除，复核路径与目录内容后将空目录组送入回收站。独立计划暂存目录通过 reparse point 与归属检查，35,837 个文件、7,701,550,634 字节已送入回收站。留存注册表 `auto-input/PLAN-014` 回读为 `deleted-at-merge`。工作树和暂存目录均不在原路径。

## 10. 待澄清事项

T-01 负责确定通过宿主对照的显式选词键位、离线词表及档案表示。若现有 TSF 入口无法在两个目标宿主精确且安全地替换前缀，先记录反例和可行路径，再推进候选实现。
