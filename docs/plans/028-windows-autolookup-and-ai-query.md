---
plan_id: PLAN-028
status: executing
feature_name: Windows AutoLookup 快查与有来源的 AI 查询
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-26
plan_revision: 2
current_step: 3
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/ai-assistant.md]
new_spec_components: [docs/specs/autoime/quick-lookup.md]
touched_goals: []
---

# PLAN-028 Windows AutoLookup 快查与有来源的 AI 查询

## 0. 变更摘要

实现 AutoInput 一侧的显式查词和资料查询，让选区、完整候选或用户输入的问题进入有出处的查询流程。

## 1. 目标

从普通编辑器查询英文词、生僻字或古文释义，查看来源并返回原位置。授权来源就绪后可查知识库、网页和带引用的 AI 解释。

## 2. 架构方案

AutoInput 控制入口、文本取值、焦点和取消。AutoLookup 提供共享面板与查询服务，AutoOS 处理发现、启动和授权。AutoAI 负责基于证据的解释。独立 Windows 与系统托管均需验证。

## 3. 技术栈

Windows TSF 只读编辑会话、现有宿主进程、AutoLookup quick-lookup FeaturePack、AutoOS 服务发现与按应用授权、AutoAI。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§4、§6](../design/09-intelligent-input.md) · 优先级 P1。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[AutoLookup PLAN-001](../../../auto-lookup/docs/plans/archived/001-offline-english-chinese-and-classical-lookup.md) 与 [AutoOS PLAN-087](../../../auto-os/docs/plans/archived/087-system-quick-lookup-featurepack.md) 均已归档。本计划承接 087 T-04 的 AutoInput 端改动，与 087 复用同一份宿主验证证据，系统装配和联合验收由 087 负责。按[快查设计](../../../auto-lookup/docs/design/auto-lookup.md)复核最终发布接口。知识库、网页和 AI 快查进度见[来源路线](../../../auto-lookup/docs/roadmap.md)和 §9 最新核对记录。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 选区直达快捷键与 087 T-01 共同冻结，避免与 F1–F5 冲突。显式动作只读当前获准选区。F4 查询动作也可传入用户确认的完整候选或手输问题。空选区直达不发送正文。禁止扫描整页、文件路径或跨应用历史。
2. 先协商接口和来源权限。草案 `quick-lookup.fpack/1` 包含 `capabilities` 和 `lookup`，单次单来源、请求 ID、最多 512 UTF-8 字节、结果最多 10 项。`en-zh` 和 `zh-reference` 先行，错误与未命中分开。真实来源未发布时仅做契约测试。关闭快查返回原有效焦点，用户另行切窗时不抢焦点。
3. 知识库需复核访问范围和文档定位。网页仅显式联网后查询。AI 解释只处理用户准许的文本和所选证据，显示引用与可访问原文，缺证据时明确提示。普通问答由 [PLAN-026](archived/026-windows-autoai-assistant.md) 负责。快查只读，可复制，若用户另选插入则走助手的独立确认事务。

### T-01 契约核对与消费端边界冻结（work，2026-12-24）

T-01 独立完成后即可开始，但上游交付依赖尚未就绪：本计划只交付 T-01 的消费端契约、候选快捷键谓词与可控响应/边界样例测试，**不以测试替身声明 T-02–T-04 真实交付**，不在兄弟仓越权实施 `001`/`087`。

- **上游身份与就绪事实**（只读核对）：
  - AutoLookup `D:/autostack/auto-lookup` main HEAD `dbae980c5ce3e2751425590c09c69eff60885626`：仓内仅有 `AGENTS.md`、`README.md`、`docs/`，尚无 `src/`、服务实现、发布索引或安装包；`docs/plans/001-offline-english-chinese-and-classical-lookup.md` 为 `plan_revision: 1`、`status: drafting`、`current_step: 0/7`，§9 `outcome: pass | next: work T-01`（尚未实施）。001 §10 明确「真实 AutoInput 快捷键、Reader 选区消费及系统托管由 AutoOS PLAN-087 冻结」。
  - AutoOS `D:/autostack/auto-os` main HEAD `f57d9eaae57432653bc051ab8672f5f7ff7b0dea`：`docs/plans/087-system-quick-lookup-featurepack.md` 为 `plan_revision: 2`、`status: drafting`、`current_step: 0/8`、`depends_on: ["auto-lookup/PLAN-001"]`，§9 最新回执为 `outcome: blocked · next: 消费 AutoLookup PLAN-001 的稳定发布件后进入 T-01`；主仓 grep 无已落地的 `quick-lookup` 服务或托管代码（`os-077`、`ui-278` worktree 与 087 无关）。
  - 结论：PLAN-028 §8 T-02 前置「已交付的 001、087 所需发现授权接口」、T-03 前置「配合 087 T-04 联合回放」、T-04 前置「各来源实际交付」均不满足。按 §10 跨仓服务改动由所属仓独立立项，本计划不为 028 越权在兄弟仓实施 001/087；T-02、T-03、T-04 保持未勾选并记录外部依赖阻塞条件。
- **责任分工核对**（对照 001 §2/§8、087 §2/§8 与[智能输入设计](../design/09-intelligent-input.md) §1/§6）：
  - AutoInput（本计划）：显式入口与触发键提案、TSF 只读编辑会话最小选区取值（产品接线归 T-02）、受限目标零调用、≤512 UTF-8 字节本地闸、单次单来源请求、关闭焦点返还（用户另行切窗不抢）、乱序/过期回包丢弃、不隐式写入或学习。本计划承接 087 T-04 的 AutoInput 侧改动并与其共享宿主证据（087 T-04 亦依赖 087 T-03）。
  - AutoLookup 001：两套离线数据源（`en-zh`、`zh-reference`）与只读索引、词条/码位/篇章定位、出处与资源版本、`capabilities`/`lookup` 服务、共享 `quick-lookup` 面板组件与离线发行包/署名。
  - AutoOS 087：系统发现、按需启动、按应用授权与对端身份核验（错误实例占端点时零文本递送，087 V-02）、共用面板打开/焦点通道、正式快捷键与独立安装启动通道冻结（087 T-01）、跨宿主联合验收（087 T-06，028 T-03 复用同一份宿主证据）。
  - AutoAI：仅在用户显式「问 AI」且来源授权就绪后解释用户准许文本，凭据/路由/用量归 AutoAI；本计划普通问答仍由 PLAN-026 F4 助手负责，快查不混同无来源回答（AC-03 后续阶段核验）。
- **草案契约尚未冻结的精确项（不得把本测试配置冒充正式上游 Schema）**：上游文档以散文描述字段，未发布正式 JSON Schema 或精确字段名/类别机器枚举 token（类别仅以「英汉词条、汉字或古文」中文类别描述）；未命中在 001 设计中要求与错误可区分的独立状态，而 087 §5 写「未命中以空结果返回」；跨进程传输通道、发现端点、受管凭据与对端身份协议均留待 087 T-01 冻结。因此 `shared/tests/quick-lookup-contract.json`（`schema: quick-lookup-consumer-contract-fixtures/v1`）显式声明为 **AutoInput 消费端草案测试配置**：请求字段取 `version`、`request_id`、`source`、`text`；响应字段取 `version`、`request_id`、`status`、`items`；结果项出处嵌套在 `source.{source_id,resource_id,resource_version,locator}`。上游 001 T-01/T-03 与 087 T-01 发布正式 Schema 后，T-02 实施前必须重新核对并映射字段名/枚举，不得直接假定一致。
- **消费端规范化规则（已由 `windows/engine/lookup_contract.h/.cpp` 实现并被原生用例绑定；`lookup_contract` 用例另逐例回放 `shared/tests/quick-lookup-contract.json` 的全部样例）**：
  - 请求本地校验：`version != "quick-lookup.fpack/1"` → `kVersionMismatch`；空 `request_id` → `kInvalidRequestId`；`text_utf8` 不是合法 UTF-8（截断、坏续字节、过长编码、代理项、超出 U+10FFFF）→ `kInvalidRequest`；空或全空白（空白集见下）→ `kEmptyInput`；来源不在协商允许来源列表（离线首版为 `en-zh`、`zh-reference`）→ `kUnknownSource`；`text_utf8` UTF-8 字节数 >512 → `kTooLarge`；其余 `kOk`。单次单来源由 `source` 单字符串且必须在允许集合保证；超限/空输入/未授权来源等拒绝在本地完成、零传输调用。
  - 空白集：`IsLookupWhitespace` 与 `validate_lookup_contract.py` 的 `WHITESPACE` 必须保持同一显式码位表——U+0009–U+000D、U+0020、U+0085、U+00A0、U+1680、U+2000–U+200A、U+2028、U+2029、U+202F、U+205F、U+3000（复审 F-1 后引入，不再用 ASCII 空白与 `str.strip()` 两套定义）。
  - 选区直达门 `EvaluateDirectSelection`：`restricted_target`（密码、PIN、只读、禁用等受限目标标志）优先于尺寸判断返回 `kRestrictedTarget`；空或全空白选区返回 `kEmptySelection`（选区直达零正文请求，区别于 F4 手动提问）；含未配对代理项返回 `kInvalidRequest`；UTF-8 字节数按 UTF-16 码元含代理对精确折算，>512 → `kTooLarge`；其余 `kOk`。
  - 响应校验 `ParseLookupResponse`：JSON 解析失败/非对象 → `kInvalidResponse`；`version` 不符 → `kVersionMismatch`；`request_id` 空或与当前期望不符 → `kInvalidResponse`；`unauthorized`/`timeout` 映射同名枚举，`invalid_input` → `kInvalidRequest`，`source_unavailable` → `kSourceUnavailable`（错误结果一律清空 `items`）；`status == "not_found"`（要求 `items` 为空数组）或 `status == "ok"` 且 `items` 为空数组统一归一为 `kNotFound`，与所有错误区分；`status == "ok"` 非空结果要求条数 `1..10`（>10 判 `kInvalidResponse`，不静默截断冒充原数据），且每项非空 `entry_id`、`category`、`headword` 与完整出处 `source_id`、`resource_id`、`resource_version`、`locator`，任一项缺出处/版本/定位即整包 `kInvalidResponse` 且空 items，绝不把无出处文本当检索证据显示。
  - 关联与过期门禁 `LookupRequestGate`：`Begin` 记录 `session`、`request_id`、`source` 并同时绑定 `query_generation` 与当前 `focus_generation`；`ShouldApply` 要求活动未消费且五元组全部匹配，成功应用即置 `consumed_`（重复回包拒绝）；新 `Begin` 替换旧关联；`Close` 关闭后全部拒绝；`SetFocusGeneration` 只更新当前焦点代次，使旧查询代次或旧焦点代次回包都不能通过。焦点返还 `ShouldReturnLookupFocus` 仅在原编辑目标仍有效、关闭时前台仍属快查面板且用户未另行切窗时为真。
- **候选快捷键与非冲突核对**：候选为 `Ctrl+Shift+L`（`VK_L = 0x4C`，`ctrl+shift` 且无 `alt`/`win`）。本仓现有键位核对：F1 语音（含 `Ctrl+Shift+F1` 保留键 `kEmojiKeyIds[1]` 语音分发）、F2 分词（`Ctrl+Shift+F2` 表情候选键位）、F3 表情（默认 `Ctrl+Shift+F3`）、F4 AI（裸候选/语音预览 `F4` 与 `Ctrl+Shift+F4`）、F5 符号（含 `Ctrl+Shift+F5`）、F6 神经建议（`NeuralSuggestionKey`，默认关闭态保留键义）、`Ctrl+Shift+Insert` 选词浏览、AI 面板内 `Ctrl+L`（无 Shift 切换位置）。`Ctrl+Shift+L` 不在上述键位中；不用 `Ctrl+Alt+...` 是因 Windows AltGr 等价 `Ctrl+Alt` 会误伤国际键盘排版输入。谓词 `IsLookupShortcutChord` 额外要求非 `alt`、非 `win` 且 `!repeat`；`OnTestKeyDown` 零动作/零请求语义留待 T-02 按 PLAN-026 同一 Test/Down 规则接入。本 T-01 **不在 `PreserveKey` 或 `textservice.cpp` 绑定生产快捷键**，避免把尚未与 087 T-01 联合冻结的候选键写成已交付行为；正式快捷键、宿主冲突（如编辑器多光标键冲突）与系统级占用由 087 T-01 与宿主联合测试确认。
- **规范增量处理（本 T-01 部分交付边界）**：按 §5「草案阶段不修改已交付的行为规范」，本阶段**不改动** `docs/specs/autoime/windows-daily-use.md` 与 `docs/specs/autoime/ai-assistant.md`（SD-01、SD-03 及新规范 `docs/specs/autoime/quick-lookup.md` 的正式行为契约均随 T-02–T-04 实际消费者链路实现与验收后由 merge 核验发布）。`supersedes_spec_components` 与 `new_spec_components` 暂保持登记值，完整交付 merge 时复核实际发布范围。

### 规范增量

- SD-01 `docs/specs/autoime/windows-daily-use.md` 新增选区直达入口、失效与焦点返还，保留预编辑、候选和学习。对应 AC-01、AC-02。
- SD-02 `docs/specs/autoime/quick-lookup.md` 新增本仓消费边界、来源选择、授权、状态和引用验证。服务格式由 AutoLookup 维护。对应 AC-01、AC-02、AC-03。
- SD-03 `docs/specs/autoime/ai-assistant.md` 在 [PLAN-026](archived/026-windows-autoai-assistant.md) 上新增显式快查动作，区分无来源回答、已检索证据和带引用解释。对应 AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

拟增 `autoime_fixture.exe lookup_selection lookup_contract lookup_stale`，复跑 `autoime_fixture.exe sensitive_unready stale_focus tsf_segment_commit`。使用 087 的固定服务包、真实记事本和 Reader 消费端做联合验证。模拟源和真实来源分别记结果。

- V-01（AC-01）断网查询同一英文词、补充平面的生僻汉字与收录古文，核对 AutoInput、Reader、查询 API 的条目标识、出处与版本。分别验证 AutoOS 桌面运行与未运行。
- V-02（AC-02）空白、512/513 字节、无权限、版本不符、超时、重复按键、密码、焦点改变、服务中断、旧结果后到。观察请求数、查询正文范围、编辑器原文、预编辑、词频与焦点。
- V-03（AC-03）测试授权库条目可回访、撤权后失效、网页未授权零请求、结果缺出处和引用失配。无命中不能自动转云端。用真实可用来源核对引用。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）仅获准的显式动作携带最小文字。断网离线词条、出处和数据版本与同源消费方一致。
- AC-02（work，V-02）正常关闭返回原有效编辑器，不抢新焦点。查询无隐式写入或学习，受限目标零调用，错误与未命中可区分。
- AC-03（work，V-03）F4 可按真实授权能力选择来源，AI 解释有可核对依据，引用失效可见。离线与在线分阶段验收，未就绪来源不计通过。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [x] T-01 核对 AutoLookup 001 及 AutoOS 087 契约、快捷键与责任分工，在 `windows/ime/tests/` 建立可控响应与边界样例。AC-01、AC-02。
- [x] T-02 依赖 T-01 与已交付的 001、087 所需发现授权接口。实现 `windows/ime/textservice.cpp` 只读取值与 `windows/engine/` 启动桥，接通共享面板。AC-01、AC-02。
- [x] T-03 依赖 T-02。配合 087 T-04 在独立 Windows 和系统环境联合回放，记录离线验收及宿主焦点，更新日用与快查规范。AC-01、AC-02。
- [ ] T-04 依赖 T-03、[PLAN-026](archived/026-windows-autoai-assistant.md) 和各来源实际交付。按来源接通 F4 查询、知识库、网页与 AI 解释，核对引用、撤权和复制／插入边界。AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-028 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

### T-01 完成与 T-02–T-04 上游阻塞交接（work，2026-12-24；Plan 保持 `status: executing`，不进入最终交付/归档）

- **T-01 完成证据**：按主检出 `main` 执行。T-01 代码与样例提交 `e11cdb25a702786619f7bef7b22001a4e8c36962`（含 CMake `lookup_contract.cpp` 源项修正与 Python 校验默认路径修正；原生 C++ 源与测试二进制自编译通过提交 `f675992` 起零改动，`f675992..e11cdb2` 仅 `validate_lookup_contract.py` 路径修正 1 行与 CMake 源项已编译验证）。原生 C++ 实现在 `windows/engine/lookup_contract.h/.cpp`（纯消费端契约校验、选区门、关联/焦点代次门禁与候选键谓词，无网络、无传输、不触碰 TSF 生产状态），原生用例 `windows/ime/tests/lookup_fixture_test.cpp` 与 `shared/tests/quick-lookup-contract.json`、`windows/ime/tests/validate_lookup_contract.py` 已登记进 `autoime_fixture`（仅测试目标链接 `lookup_contract.cpp`，生产 `autoime_ime.dll` 不链入）。详细契约核对与责任分工见 §5「T-01 契约核对与消费端边界冻结」。
- **T-01 实测结果（Debug，独立无语音构建目录，占用门控后构建）**：
  - 新增原生 `lookup_selection` **0.221ms**、`lookup_contract` **4.380ms**、`lookup_stale` **0.029ms**，均 `failures=0`（含 setup 与清理，远低于 10s）。
  - Plan §6 指定复跑与快捷键邻近回归：`sensitive_unready` 0.003ms、`stale_focus` 0.024ms、`tsf_segment_commit` 236.008ms、`shortcuts` 0.001ms，全部 0 失败。合计 **选中 7 / 执行 7 / 选中跳过 0 / 未选 69**（静态注册表 `cases=76` 含本计划新增 3 例），`checks=57`、`failures=0`、例内耗时求和 **240.666ms**；`PREPARE compiled_profile_base` **6429.300ms**（显式词典 profile 准备、非编译）单列，进程总墙钟 **6753.18ms**（= 准备 6429.300 + 例内 240.666 + 启动/收尾约 83ms）。编译 `build` 阶段墙钟 2299.88ms（rc=0）。
  - Python 契约样例交叉校验 `python windows/ime/tests/validate_lookup_contract.py`：`checks=48 failures=0`，进程墙钟 **35.58ms**（内部计时 0.101ms，含 Python 启动的进程墙钟亦远低于 10s）。首次运行因默认路径写成两级 `..` 报 `FileNotFoundError`（exit 1），已如实保留说明并在 `T1_CODE` 修正为三级 `..` 后复跑通过；原生二进制不受该脚本改动影响。
  - 编译与原生回归前均做机器级编译进程占用检查（2 轮零占用确认，样本间隔见 `t01-verification-summary.json`）；测试体内无编译器/CMake/Cargo 调用，无 `specs.json` 写入，用户 `DEBTS.md` 未提交改动未触碰。
- **AC 归属边界（T-01 部分完成，不虚报全计划 AC）**：T-01 仅交付「核对契约/快捷键与责任分工 + 在 `windows/ime/tests/` 建立可控响应与边界样例」及消费端纯校验/门禁边界。AC-01 中「断网离线词条、出处与数据版本与同源消费方一致」和 AC-02 中「正常关闭返还真实编辑器焦点/真实受限目标零调用」的真链路部分、以及 AC-03 各真实来源与引用核验，**均不计通过**。SD-01/SD-03 对已交付日用/助手规范的正文修改按 §5「草案阶段不修改已交付的行为规范」与 §10 推迟到真实消费者链路实现与验收后由 merge 发布；本 T-01 未改动 `docs/specs/` 下任何文件。
- **T-02、T-03、T-04 外部依赖阻塞（精确条件与恢复步骤）**：
  - **T-02 阻塞条件**：AutoLookup `PLAN-001`（当前 HEAD `dbae980`、r1、`drafting`、0/7、仓内无 `src/`）尚未交付离线词典/汉字古文发布件与服务接口；AutoOS `PLAN-087`（当前 HEAD `f57d9ea`、r2、`drafting`、0/8，§9 `outcome: blocked`）尚未交付发现、按需启动、按应用授权、对端身份核验与 087 T-01 传输/凭据/独立安装启动通道冻结；`quick-lookup.fpack/1` 正式 JSON Schema、精确字段名与类别机器枚举尚未发布。恢复条件：001 与 087 T-01–T-03 发布稳定接口/发现授权产物并给出精确 Schema，先重核 §5 测试配置字段映射与正式快捷键，再实施 `textservice.cpp` TSF 只读取值与 `windows/engine/` 启动桥。
  - **T-03 阻塞条件**：依赖 T-02 完成与 AutoOS 087 系统托管环境（087 T-03/T-04 就绪）做独立 Windows 与系统环境联合回放（复用同一宿主证据），当前无真实服务可联合，且按 §10 禁止以测试替身声明真实交付。SD-01/SD-02 规范正文在真实链路验收后发布。
  - **T-04 阻塞条件**：依赖 T-03、PLAN-026 及各真实来源（知识库、网页搜索、带引用 AI 解释）实际交付与授权能力；上游路线当前只有离线首版草案，知识库/网页/AI 快查来源未就绪。按 AC-03「未就绪来源不计通过」，不得把无来源模型回答或测试替身当作快查交付。
  - 若未来 001/087 在其所属仓独立交付，恢复时在同一 `main` 重核上游发布哈希与 Schema、重对齐正式快捷键与字段映射，勾选/继续 T-02→T-03→T-04 并补齐 SD-01/SD-02/SD-03 与最终验收后走完整 final review 与 merge 归档。当前 T-01 交付保留于 `main`，**本计划不归档、不报全量 `execution_done`、不报全量 final pass**。

stage: work | plan_id: PLAN-028 | plan_revision: r2 | status: executing (partial T-01 done; T-02–T-04 blocked on upstream delivery) | outcome: T-01 pass / T-02–T-04 external-blocked | worktree_path: D:/autostack/auto-input | branch: main | code_commit: e11cdb25a702786619f7bef7b22001a4e8c36962 | task_ids: T-01 done (current_step=1/4); T-02 T-03 T-04 pending-blocked | acceptance_ids: T-01 contract/boundary scope verified; AC-01 AC-02 partial local consumer rules only, real-source/transport ACs NOT claimed; AC-03 NOT claimed | evidence: [manifest.json](evidence/028/manifest.json) | next: T-01 scoped phase review (review_scope: phase)，T-02–T-04 等待上游 auto-lookup/PLAN-001 与 auto-os/PLAN-087 独立交付 | next_responsible_role: review (T-01 phase review); external upstream owners for T-02–T-04

### T-01 阶段复审第 1 轮（review，2026-12-24）

独立 Debug 构建回放 7/7（`checks=57 failures=0`）与 work 记录一致，证据清单 4/4 哈希相符，上游 `dbae980`／`f57d9ea` 未变。检出外反例探针查出：空白选区与非 ASCII 空白正文被本地闸放行且 C++ 与 Python 两份模型结论相反（F-1）；原生用例未回放样例文件、Python 计数含 6 项恒真断言（F-2）；可复现的构建与运行命令未沉淀（F-3）。结论 needs_fix，T-01 勾选不回退，T-02–T-04 仍为外部阻塞。详见[阶段复审](../reviews/028-windows-autolookup-and-ai-query.md)。

stage: review | plan_id: PLAN-028 | plan_revision: r2 | review_scope: phase | round: 1 | status: executing | outcome: needs_fix | reviewed_commit: e11cdb25a702786619f7bef7b22001a4e8c36962 | tree_head: ad51c80 | task_ids: T-01 (findings F-1 F-2 F-3); T-02 T-03 T-04 pending-blocked | acceptance_ids: AC-01 AC-02 partial, AC-03 not claimed | review: [docs/reviews/028-windows-autolookup-and-ai-query.md](../reviews/028-windows-autolookup-and-ai-query.md) | next: work（修复 F-1、F-2、F-3，修复轮次 1/3）后受影响复审 | next_responsible_role: work

### T-01 修复轮 1（work，2026-12-24；修复复审第 1 轮 F-1、F-2、F-3）

代码提交 `105dfcceabc651256561696fe1a80be76c38bb06`。Plan 保持 `status: executing`，T-01 勾选不变，T-02–T-04 仍为外部阻塞。

- **修复内容**：
  - F-1：新增 `IsLookupWhitespace` 显式空白码位表，`EvaluateDirectSelection` 对空或全空白选区返回 `kEmptySelection`，`ValidateLookupRequest` 对全空白正文返回 `kEmptyInput`；Python 模型改用同一集合，两份模型对同一输入结论一致。
  - 随 F-1 同源关闭：请求正文先严格解码 UTF-8，非法则 `kInvalidRequest`（关闭 N-1）；选区含未配对代理项返回 `kInvalidRequest`（关闭 N-2）。
  - F-2：JSON 树提为公开的 `ParseLookupJson`，`lookup_contract` 用例原生回放样例文件全部 57 例（请求 14、响应 21、选区 12、门禁 7、焦点 3），每例一项断言并打印 `LOOKUP_FIXTURE_REPLAY cases=57`。样例文件新增 15 例（空白请求与选区、复审探针确认的响应拒绝项、焦点代次门禁）。Python 删除 6 项恒真断言，现为 57 个断言对应 57 个样例。标签「F1-F5」更正为「F1-F6」（N-5）。
  - F-3：完整复现命令见下。
- **可复现命令**（`<repo>` = `D:/autostack/auto-input`，`<build>` = 检出外任意空目录；须在 x64 Native Tools 命令行或先调用 `vcvars64.bat`；构建与运行前确认机器上无其他 `cl.exe`/`cmake`/`cargo`/`rustc`/`link.exe`/`msbuild`/`ninja` 作业）：
  1. `cmake -S windows\ime -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Debug`
  2. `cmake --build <build> --target autoime_fixture autoime_engine`（不需要 `AUTOIME_VOICE_ROOT`；仓内 `windows/ime/build` 是 2026-12-01 的旧 Release 缓存，不可作证据）
  3. 设置四个环境变量，缺任一项运行器会在 `PREPARE compiled_profile_base` 以 rc=5 中止，`lookup_*` 三例不执行：`AUTOIME_RIME_DLL=<repo>\windows\installer\stage\rime\rime.dll`、`AUTOIME_RIME_SHARED_DATA_DIR=<repo>\windows\installer\stage\rime\data`、`AUTOIME_RESOURCES_DIR=<repo>\shared\resources`、`AUTOIME_ENGINE_EXE=<build>\autoime_engine.exe`
  4. `<build>\autoime_fixture.exe lookup_contract lookup_selection lookup_stale sensitive_unready stale_focus shortcuts tsf_segment_commit`
  5. `python windows/ime/tests/validate_lookup_contract.py`
- **最终受影响运行（Debug，`105dfcc`，独立无语音构建目录，占用门控零等待）**：

| 用例 | ms | 结果 |
|---|---|---|
| stale_focus | 0.033 | 0 失败 |
| shortcuts | 0.001 | 0 失败 |
| sensitive_unready | 0.005 | 0 失败 |
| tsf_segment_commit | 479.380 | 0 失败 |
| lookup_selection | 0.397 | 0 失败 |
| lookup_contract | 30.201 | 0 失败（含 57 例回放） |
| lookup_stale | 0.036 | 0 失败 |

  选中 7 / 执行 7 / 选中跳过 0 / 未选 69（静态注册表 `cases=76`），`checks=124`、`failures=0`，例内求和 **510.053ms**，单例均 ≤10s；`PREPARE compiled_profile_base` **10127.798ms**（非编译的词典 profile 准备，单列）；发现、清理、进程起止未分项计时，增量构建墙钟未单独计量。Python `checks=57 failures=0`，内部计时 0.227ms。作废一次运行：同一工作树上的一次运行因临时脚本只构建了 `autoime_engine` 而跑的是旧夹具二进制（`checks=57`、无回放行），未计入证据。
- **复审反例复现**：同一探针源在修复后重跑，F-1 的输入 `L"   "`、`L"\u3000\u3000"` → `kEmptySelection`，`"\u3000"`、`"\u00A0"` → `kEmptyInput`；对照项（170/171 CJK、128/129 代理对、响应拒绝各例、门禁丢弃、10 项命中）行为不变。日志见 `evidence/028/review-probe-after-fix.log`。
- **仍未关闭**：N-3（重复 JSON 键后者覆盖）、N-4（`not_found` 无 `items` 键按 `kInvalidResponse`），均为 T-02 映射复核项。

stage: work | plan_id: PLAN-028 | plan_revision: r2 | status: executing (T-01 repaired; T-02–T-04 blocked on upstream delivery) | outcome: repair pass for F-1 F-2 F-3 | worktree_path: D:/autostack/auto-input | branch: main | code_commit: 105dfcceabc651256561696fe1a80be76c38bb06 | repair_round: 1/3 | task_ids: T-01 done (current_step=1/4); T-02 T-03 T-04 pending-blocked | acceptance_ids: T-01 contract/boundary scope verified; AC-01 AC-02 partial local consumer rules only, real-source/transport ACs NOT claimed; AC-03 NOT claimed | evidence: [manifest.json](evidence/028/manifest.json) · [t01-fix-verification-summary.json](evidence/028/t01-fix-verification-summary.json) | next: review（受影响复审，复现 F-1–F-3） | next_responsible_role: review

### T-01 阶段复审第 2 轮：受影响复审（review，2026-12-24）

在修复提交 `105dfcc` 上逐一复现：F-1 的四个输入均转为非发送状态且 C++ 与 Python 结论一致；样例 57 例全部由原生用例回放，Python 无恒真断言；复现命令已沉淀。变异对照（移除 U+3000）报 4 处失败、未变异对照 0 失败，新断言具备鉴别力。结论 **phase pass**。N-3、N-4 仍开放。复审与修复同一会话，非独立上下文。详见[阶段复审 §9](../reviews/028-windows-autolookup-and-ai-query.md)。

stage: review | plan_id: PLAN-028 | plan_revision: r2 | review_scope: phase | round: 2 | status: executing | outcome: phase pass | reviewed_commit: 105dfcceabc651256561696fe1a80be76c38bb06 | task_ids: T-01 phase-passed (current_step=1/4); T-02 T-03 T-04 pending-blocked | acceptance_ids: AC-01 AC-02 partial local consumer rules only, real-source/transport ACs NOT claimed; AC-03 NOT claimed | review: [docs/reviews/028-windows-autolookup-and-ai-query.md](../reviews/028-windows-autolookup-and-ai-query.md) | next: T-01 阶段落地门（代码已在 main，是否作为独立增量落地由用户确认）；T-02–T-04 等待上游 auto-lookup/PLAN-001 与 auto-os/PLAN-087 独立交付 | next_responsible_role: user (phase gate); external upstream owners for T-02–T-04


stage: work | plan_id: PLAN-028 | plan_revision: r2 | status: executing (T-02 delivered; T-03 pending) | task_ids: T-01 done, T-02 done (current_step=2/4); T-03 T-04 pending | outcome: T-02 pass | worktree_path: D:/autostack/auto-input | branch: main | code_commit: 928a32f | evidence: 原生增量构建 2.639s，`autoime_fixture` 8 组 `cases=77 checks=136 failures=0`（`lookup_bridge` 0.135ms）；`Ctrl+Shift+L` 已绑定 `PreserveKey`（`OnPreservedKey` 与 `OnTestKeyDown`/`OnKeyDown` 三路一致）与 TSF `TF_ES_READ` 最小选区 + classic `EM_GETSEL` 回退、受限/密码/空白/超限零交接、200ms 突发去重、`origin_hwnd` GA_ROOT 焦点记录；`windows/engine/lookup_bridge.{h,cpp}` 经 stdin 管道传 UTF-8 正文给 `ql-broker open --caller auto-input`（正文零 argv、CREATE_NO_WINDOW、后台线程非阻塞）；发现序 env→HKCU `Software\AutoOS\QuickLookup`→缺省 `install.json`；规范增量 SD-01（`windows-daily-use.md` §7）与 SD-02（`docs/specs/autoime/quick-lookup.md`）已按已交付消费契约落稿。 | next: T-03 host replay + 087 joint evidence | next_responsible_role: work

stage: work | plan_id: PLAN-028 | plan_revision: r2 | status: executing (T-03 host joint pass; T-04 blocked) | task_ids: T-01 done, T-02 done, T-03 done (current_step=3/4); T-04 pending-blocked | outcome: T-03 pass | worktree_path: D:/autostack/auto-input | branch: main | code_commit: 1ec46f6 | evidence: [t03-host-joint-verification.json](evidence/028/t03-host-joint-verification.json) · AutoOS `cc4243c` `docs/plans/evidence/087/t04-host-verification.json` 与 `t06-joint-live-verification.json`（broker SHA `63dff541c826…`） | T-04 宿主 4/4 全过且每例 ≤10s（WinFormsA 3.391s、WinFormsB 7.391s、NotepadA 4.5s、NotepadB 4.906s；Notepad 走 HKCU 发现无 `QL_*` env，用例内含启停与清理）；T-06 联合 5/5 全过（Notepad 与 Reader 真实书页在 `bank`、古文、`𠮷` 上同一面板 hwnd、同一服务 PID、同释义/出处/版本；Escape 关闭并焦点返还 `focus_returned=true`；双宿主并发冷启单服务 PID）。原生 8 组 `failures=0`、非 TSF 8/8 同 broker 通过。规范已更新 `quick-lookup.md` 与 `windows-daily-use.md` §7。T-04（F4/AI 来源）未在本次范围交付保持未勾选。 | next: T-02/T-03 phase review | next_responsible_role: review


### T-02/T-03 阶段复审第 3 轮（review，2026-12-25）

检出外 Debug 构建回放 8 组 `cases=77 checks=136 failures=0`，与 work 记录一致；变异对照 M1b（丢弃受限标志）、M2（忽略环境变量）各 1 失败，恢复后 0 失败。生产代码未发现行为缺陷。真实宿主四阶段与联合 5 例本轮未重放（会接管桌面焦点并改写 HKCU CLSID），沿用 work 记录与 AutoOS 已提交证据，后者用例、耗时与 broker SHA 逐项一致。查出 T-03 证据未登记进清单、跨仓哈希不匹配、§9 回执不合模板、§4 链接失效、规范与实现两处措辞偏差（F-1 至 F-4，均为文档与证据修复）。结论 **needs_fix**，T-02、T-03 勾选不变，T-04 仍阻塞。详见[阶段复审 §10](../reviews/028-windows-autolookup-and-ai-query.md)。

stage: review | plan_id: PLAN-028 | plan_revision: r2 | review_scope: phase | round: 3 | status: executing | outcome: needs_fix | reviewed_commit: 1ec46f6f62c66d80cab0539bd4e830939a590ee2 | task_ids: T-02 T-03 (findings F-1 F-2 F-3 F-4, docs/evidence only); T-04 pending-blocked | acceptance_ids: AC-01 AC-02 joint scope evidenced (host phases not replayed this round); AC-03 not claimed | review: [docs/reviews/028-windows-autolookup-and-ai-query.md](../reviews/028-windows-autolookup-and-ai-query.md) | next: work（修复 F-1 至 F-4，修复轮次 1/3）后受影响复审 | next_responsible_role: work

### T-02/T-03 修复轮 1 与受影响复审第 4 轮（work → review，2026-12-25）

修复提交 `9a8cba6`（仅文档与证据）：T-03 证据登记进清单，跨仓哈希改为 AutoOS 已提交文件的值并记录本仓 `code_commit`（F-1）；T-02、T-03 回执按模板归入 §9（F-2）；§4 改为两上游已归档并修正链接（F-3）；`quick-lookup.md` 去重范围与 classic 回退读取两处措辞对齐实现（F-4）。受影响复审：清单 12 个文件哈希与字节数全部相符，两份 AutoOS 证据哈希匹配，39 个相对链接可达，`windows/`、`shared/` 零改动。结论 **phase pass**，T-02、T-03 阶段通过，Plan 保持 `executing`，T-04 仍阻塞。修复与复审同一会话上下文。详见[复审 §11](../reviews/028-windows-autolookup-and-ai-query.md)。

stage: review | plan_id: PLAN-028 | plan_revision: r2 | review_scope: phase | round: 4 | status: executing | outcome: phase pass | reviewed_commit: 9a8cba6 (production code identical to 1ec46f6) | task_ids: T-01 T-02 T-03 phase-passed (current_step=3/4); T-04 pending-blocked | acceptance_ids: AC-01 AC-02 joint scope (host phases evidenced by work + AutoOS, not replayed in review); AC-03 not claimed | review: [docs/reviews/028-windows-autolookup-and-ai-query.md](../reviews/028-windows-autolookup-and-ai-query.md) | next: T-02/T-03 阶段落地门由用户确认（代码已在 main 且已推送）；T-04 等待知识库、网页、AI 解释来源立项，恢复前需决定 T-04 留在本计划还是拆分 | next_responsible_role: user

### 2026-12-26 · T-04 来源与授权核对

在 AutoInput 主检出 `main` 的 `4d39ac4` 上复核已交付的离线入口，以及三个待接入来源。T-01 至 T-03 仍按第 4 轮阶段结论保留。下表依据本地仓库源码与已发布契约，未重跑宿主，也未发出知识库、网页或模型请求。

| 来源 | 现有能力 | T-04 / V-03 尚缺的验证 |
|---|---|---|
| AutoJade | AutoLookup `536787c` 已归档 [PLAN-002](../../../auto-lookup/docs/plans/archived/002-autojade-knowledge-lookup.md)。[知识库契约](../../../auto-lookup/docs/specs/quick-lookup-knowledge.md) 单独协商 `quick-lookup.knowledge/1`，主窗和已授权客户端可查询、回访原文。 | AutoOS 尚未对 `auto-input` 托管知识库权限。需通过获准的共享面板核对查询、点击回访可见原文、撤权、重授后旧引用仍失效。 |
| 网页 | [AutoLookup 阶段 4a](../../../auto-lookup/docs/roadmap.md) 待立项。 | 缺搜索提供方和独立 Windows 授权。需验证未经用户显式确认零联网、原始链接可核对、未命中不会切换来源。 |
| 带引用 AI 解释 | 同一路线阶段 4b 待立项。PLAN-026 只交付普通文本助手。 | 缺按选定证据解释与引用回访的快查能力。需核对引用错配或失效时的提示和拒绝行为，确认复制和插入各自独立。 |

AutoOS `6954e49` 与本地 `origin/main` `b6c54d8` 的 [安装策略](../../../auto-os/scripts/lookup_install.py) 只给 `auto-input` 授予词典 `capabilities` 和 `lookup`。[共享面板](../../../auto-os/host/quick-lookup/src/panelhost.rs) 的 `valid_source` 仅接受 `en-zh`、`zh-reference`，代理调用 `/api/fp/v1/*`。旧授权无法启用 `autojade`。沿用 `Ctrl+Shift+L` 离线入口，F4 不展示尚不可调用的来源。

stage: work | plan_id: PLAN-028 | plan_revision: r2 | outcome: blocked | worktree_path: D:/autostack/auto-input | branch: main | code_commit: 4d39ac4 | task_ids: T-01–T-03 phase-passed, T-04 blocked (3/4) | acceptance_ids: AC-03 NOT_RUN | next: 复核各来源发布版本及按应用授权，具备条件后接入 F4 并用真实来源执行 V-03

2026-12-26 · `a341e62` 修正独立安装版未指定安装根目录时的代理路径。先解析实际安装根，再定位共享面板。Debug x64 两路编译耗时 34.426 s。隔离运行 `autoime_fixture` 的 `lookup_selection lookup_contract lookup_bridge lookup_stale sensitive_unready stale_focus tsf_segment_commit shortcuts`，8 项共 140 个断言、0 失败。冷准备 7.991 s，执行 5.028 s，最长单例 5.015 s。原始记录 `D:/autostack/plan-artifacts/plan-028/auto-input/resume/check.log`。另跑 `validate_lookup_contract.py`，57 个断言、0 失败。见[续作与隔离验证](../reports/windows-resume-20261226.md)。本次覆盖路径推导与边界回归，未进行新一轮联合宿主验收，T-04 仍受上游阻塞。

## 10. 待澄清事项

保留 T-04 的现有范围。后续按各来源实际就绪情况核对托管与独立安装的授权通道，禁止以测试替身声明真实交付。跨仓服务改动由所属仓独立立项。
