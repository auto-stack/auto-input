# PLAN-028 T-01 阶段复审（review_scope: phase）

第 1 轮 needs_fix → 修复 `105dfcc` → 第 2 轮受影响复审 **phase pass**（见 §9）。当前结论以 §9 为准。

## 第 1 轮

- **Plan / 修订**：PLAN-028 r2（`docs/plans/028-windows-autolookup-and-ai-query.md`），范围仅 T-01「契约核对与消费端边界冻结」；T-02–T-04 不在本轮范围。
- **结论（outcome）**：**needs_fix**（阻断 2 项 P2：F-1、F-2；1 项 P3：F-3；另 5 项非阻断观察 N-1–N-5）。Plan 保持 `status: executing`，T-01 勾选保持，不进入阶段落地门。
- **review_scope**：`phase`
- **Reviewer 身份与限制**：ZCode 主会话（模型 GLM-5.4），全新会话，未参与 T-01 实现；非独立子代理。复审期间对已审代码零写入；为取证在检出外做了独立 Debug 构建并运行只读探针（见 §3）。本轮未使用独立最终 reviewer——阶段复审不要求，T-02–T-04 最终交付时仍须指派。
- **工作区与分支**：`D:/autostack/auto-input` 主检出 `main`（按 Plan §8）。
- **基线与精确提交**：`base_commit` `6ec890b`（T-01 首个提交的父提交）；`code_commit` / `reviewed_commit` `e11cdb25a702786619f7bef7b22001a4e8c36962`；复审时树 HEAD `ad51c80`。`git diff --name-only e11cdb2..ad51c80` 仅 `.gitattributes`、`docs/ROADMAP.md`、Plan 与 `docs/plans/evidence/028/*`，产品与测试代码零改动。工作树唯一未提交项为用户既有的 `docs/plans/DEBTS.md`，本计划未触碰。
- **批准语义基线**：对照 `6ec890b`，§1–§4、§6、§7 的 AC-01–AC-03 与 V-01–V-03 未改动；§5 仅新增「T-01 契约核对与消费端边界冻结」块；§8 仅勾选 T-01。无语义修订，未写 `specs.json`，`docs/specs/` 无改动。
- **依赖身份**：上游只读复核（2026-12-24）与 work 快照一致——AutoLookup main `dbae980c`（`001` 为 r1、`drafting`、0/7，仓内无 `src/`）；AutoOS main `f57d9eaa`（`087` 为 r2、`drafting`、0/8）。`quick-lookup.fpack/1` 仍无正式 Schema。

## 1. 证据完整性

- `docs/plans/evidence/028/manifest.json` 4 个文件逐一重算 SHA-256 与字节数：**4/4** 与清单及 blob 一致。
- 交付边界核对通过：`lookup_contract.cpp` 仅由 `autoime_fixture` 链接，生产 `autoime_ime.dll` 的链接清单不含该目标文件；`textservice.cpp`、`ime.h` 与 `PreserveKey` 注册在 `6ec890b..ad51c80` 无 diff；候选键 `Ctrl+Shift+L` 未绑定到生产路径。与 §5「不在 PreserveKey 或 textservice.cpp 绑定生产快捷键」一致。
- §9 未虚报：T-01 回执明确 AC-01/AC-02 仅消费端本地规则、AC-03 不计通过，T-02–T-04 标为外部阻塞。与实际树相符。

## 2. 本轮实测（Debug，独立构建目录，非复用 work 日志）

- **机器占用门**：构建前 `tasklist` 检查 `cl.exe/cmake/cargo/rustc/link.exe/msbuild/ninja`，零占用，无等待。
- **构建**：`cmake -S windows/ime -B <scratch>/build -G Ninja -DCMAKE_BUILD_TYPE=Debug`，目标 `autoime_fixture` + `autoime_engine`，无语音 SDK，rc=0。
- **原生回放**（`autoime_fixture.exe lookup_contract lookup_selection lookup_stale sensitive_unready stale_focus shortcuts tsf_segment_commit`）：选中 7 / 执行 7 / 跳过 0，`checks=57`、`failures=0`，与 work 记录逐项一致。

| 用例 | 本轮 ms | work 记录 ms | ≤10s |
|---|---|---|---|
| stale_focus | 0.012 | 0.024 | 过 |
| shortcuts | 0.001 | 0.001 | 过 |
| sensitive_unready | 0.001 | 0.003 | 过 |
| tsf_segment_commit | 358.132 | 236.008 | 过 |
| lookup_selection | 0.290 | 0.221 | 过 |
| lookup_contract | 4.607 | 4.380 | 过 |
| lookup_stale | 0.033 | 0.029 | 过 |

例内求和 363.076ms；`PREPARE compiled_profile_base` 6935.637ms（非编译的词典 profile 准备，单列）；准备、发现、清理未分项计时。

- **Python 校验**：`python windows/ime/tests/validate_lookup_contract.py` → `checks=48 failures=0`。
- **隐私源码审计**：`ImeLog(.*(preedit|commit|vk=|selection)` 仅命中 `textservice.cpp:1685` 的既有字面量（符号面板密码拦截日志，无载荷），与 T-01 无关。
- **仓库内 `windows/ime/build` 不可用作证据**：产物日期 2026-12-01、Release、早于 T-01，且不含 `lookup_*` 用例。

## 3. 区分性反例探针

为检验用例未覆盖的边界，在检出外把 `probe.cpp` 与已提交的 `windows/engine/lookup_contract.cpp` 原样编译链接后运行。结果分两组。

**符合预期（已接受对照）**：

| 输入 | 实际 |
|---|---|
| 选区 170 个 CJK（510 字节）/ 171 个（513 字节） | ok / too_large |
| 选区 128 对代理对（512 字节）/ 129 对（516 字节） | ok / too_large |
| 响应尾随垃圾、根为数组、`status:"OK"` 大写、未知状态 `error` | invalid_response |
| `not_found` 带 1 项、`ok` 但项为字符串、项缺 `headword`、`source` 为字符串、数组尾逗号 | invalid_response |
| 响应体 >2MiB、嵌套深度 17 与 200000 | invalid_response（无栈溢出） |
| `version` 为数字 | version_mismatch |
| `ok` 恰 10 项 | ok |
| 门禁：焦点代次 1→2 后旧回包；`Close` 后回包 | drop |

**暴露缺口**：见 F-1、F-2 及 N-1–N-3。

## 4. Findings

### F-1（P2，阻断）空白选区与非 ASCII 空白正文会放行，且两份参考模型结论相反

- **违反的准则**：§5.1「空选区直达不发送正文」与 AC-01「仅获准的显式动作携带最小文字」；V-02 列明须观察「空白」。§5 声称请求校验「空或全 ASCII 空白 → kEmptyInput」，但同一提交的 `validate_lookup_contract.py` 用 `str.strip()`（Unicode 空白），两者对同一输入结论相反。
- **复现输入与期望/实际**：

| 入口 | 输入 | 期望 | 实际 |
|---|---|---|---|
| `EvaluateDirectSelection` | `L"   "` | 非发送（零正文） | `kOk` |
| `EvaluateDirectSelection` | `L"\u3000\u3000"` | 非发送 | `kOk` |
| `ValidateLookupRequest` | `"   "` | `kEmptyInput` | `kEmptyInput`（对照，正确） |
| `ValidateLookupRequest` | `"\u3000"`（U+3000） | `kEmptyInput` | `kOk` |
| `ValidateLookupRequest` | `"\u00A0"`（NBSP） | `kEmptyInput` | `kOk` |
| Python `validate_request` | `"\u3000"` | `empty_input` | `empty_input` |

- **相关路径**：`windows/engine/lookup_contract.cpp:199-203`（`OnlyAsciiSpace`）、`:240-243`（选区门不判空白）；`windows/ime/tests/validate_lookup_contract.py:15`；`shared/tests/quick-lookup-contract.json` 的 `whitespace_only` 样例只含 ASCII 空格，选区样例无空白项。
- **影响**：T-02 接线后，选中一段空白再按直达键会向快查服务发出仅含空白的正文；纯空白是速查场景里最常见的误触。当前零生产调用方，无用户可见影响。
- **最小后续检查**：选区门与请求校验对 ASCII 空白、U+3000、NBSP、U+2028 一致返回非发送状态，且两份模型结论一致；非空白正文不受影响。

### F-2（P2，阻断）原生用例未绑定边界样例文件，校验计数含空断言

- **违反的准则**：§8 T-01「在 `windows/ime/tests/` 建立可控响应与边界样例」；§5「已由 lookup_contract.h/.cpp 实现并被原生用例绑定」。
- **复现输入与期望/实际**：`lookup_selection` 对 `shared/tests/quick-lookup-contract.json` 只断言两个子串存在（`lookup_fixture_test.cpp:97-99`）。期望：样例文件的 42 个用例（请求 10、响应 15、选区 8、门禁 6、焦点 3）由原生实现回放。实际：全部 42 例只经 Python 重写的第二份模型校验，C++ 实现对这 42 例零执行。F-1 正是这种结构放过的缺陷类别。
- **计数**：Python `checks=48` 中 6 项是 `ck(True, 'zero request implied ...')`（`validate_lookup_contract.py:137-138`），恒真，真实断言 42 项。§9 记录的「checks=48」未说明这一点。
- **最小后续检查**：原生用例回放样例文件中的请求、响应、选区、门禁、焦点用例并逐例比对期望；移除恒真断言或在 §9 如实注明。

### F-3（P3）可复现的构建与运行命令未沉淀

- **违反的准则**：work 技能「Keep durable commands … in the Plan」。
- **实际**：§9 只写「独立无语音构建目录」，未记录目录、`AUTOIME_RIME_DLL`、`AUTOIME_RIME_SHARED_DATA_DIR`、`AUTOIME_RESOURCES_DIR`、`AUTOIME_ENGINE_EXE` 等必需环境变量。复审首次按 README 的 `build.cmd` 路径回放时，运行器在 `compiled_profile_base` 以 `engine not found` 中止（rc=5），后 3 例未执行；补齐 4 个环境变量后才得 7/7。
- **最小后续检查**：§9 或证据目录记录完整命令与环境变量，使他人可一次复现。

## 5. 非阻断观察（记录，不要求本轮修复）

- **N-1** 请求校验不检查 UTF-8 合法性：`"\x80\xFF"` 返回 `kOk`。T-02 接 TSF 取值时须先做 UTF-16→UTF-8 合法转换。
- **N-2** `EvaluateDirectSelection` 对孤立代理项按 3 字节计并返回 `kOk`；512 个未配对代理项因超限被拒。与 N-1 同源。
- **N-3** JSON 解析器接受重复键，后者覆盖前者（`"status":"timeout","status":"ok"` → ok）。上游为受管对端，风险低；087 T-01 冻结传输后复核。
- **N-4** `not_found` 且无 `items` 键时返回 `kInvalidResponse` 而非 `kNotFound`。当前实现兼容 `not_found+[]` 与 `ok+[]` 两种散文写法；正式 Schema 发布后若第三种写法成立需调整。属 T-02 前的映射复核项。
- **N-5** `lookup_fixture_test.cpp:85` 循环覆盖 F1–F6，标签写「F1-F5」。多覆盖一键，无行为影响。

## 6. AC 与证据映射（仅 T-01 范围）

| AC | T-01 可验证部分 | 结论 |
|---|---|---|
| AC-01 | 受限目标优先、≤512 UTF-8 字节本地闸、单次单来源、未协商来源零请求 | 部分成立；空白正文闸缺失（F-1） |
| AC-02 | 错误与未命中可区分、无出处结果整包丢弃、乱序/过期回包丢弃、焦点返还谓词 | 成立 |
| AC-03 | 不在 T-01 范围 | 不计 |

AC-01/AC-02 的真链路部分（真实离线词条一致性、真实编辑器焦点返还）仍不计通过。

## 7. 规范增量

无。`docs/specs/` 零改动，`supersedes_spec_components` 与 `new_spec_components` 保持登记值，留待完整交付时由 merge 复核。

## 8. 待办与后续门

1. **work**：修复 F-1、F-2、F-3（修复上限 3 轮，本轮计第 1 轮）。T-01 勾选在本轮不作回退——缺口属边界补全，不改已核对的责任分工与契约结论。
2. **review**：对修复做受影响复审，复现 F-1 的 6 个输入并确认对照不变。
3. **阶段落地门**：T-01 阶段复审通过后由用户确认是否将 T-01 作为独立增量落地（当前已在 `main`）。
4. **T-02–T-04**：仍被上游 `auto-lookup/PLAN-001` 与 `auto-os/PLAN-087` 阻塞，阻塞条件见 Plan §9。恢复时先重核 N-4 与正式 Schema。

---

## 9. 第 2 轮：受影响复审（review_scope: phase）

- **结论（outcome）**：**phase pass**。F-1、F-2、F-3 关闭；N-1、N-2、N-5 随修复关闭；N-3、N-4 仍为观察项。
- **复审对象**：`reviewed_commit` `105dfcceabc651256561696fe1a80be76c38bb06`（修复提交，父 `c149abd` 为纯文档）。`git diff --name-only c149abd..105dfcc` 仅 5 个文件：`windows/engine/lookup_contract.{h,cpp}`、`windows/ime/tests/lookup_fixture_test.cpp`、`windows/ime/tests/validate_lookup_contract.py`、`shared/tests/quick-lookup-contract.json`。`textservice.cpp`、`PreserveKey`、`docs/specs/`、CMake 仍未改动。
- **Reviewer 身份与限制**：与修复同一 ZCode 会话，非独立上下文——本轮只验证第 1 轮已书面记录的可复现 findings 是否关闭，不作新的全面审查。新增回放代码本身（约 150 行）由变异对照佐证其鉴别力，但未经第二人审读。
- **语义基线**：Plan §5 仅改写「请求本地校验」「选区直达门」两条并新增「空白集」一条，均为收紧而非放宽；§1–§4、§6–§8 未变。

### 9.1 Findings 关闭情况

| Finding | 复现输入 | 修复前 | 修复后 | 结论 |
|---|---|---|---|---|
| F-1 | 选区 `L"   "` | `kOk` | `kEmptySelection` | 关闭 |
| F-1 | 选区 `L"\u3000\u3000"` | `kOk` | `kEmptySelection` | 关闭 |
| F-1 | 请求 `"\u3000"` | `kOk`（Python 为 `empty_input`） | `kEmptyInput` | 关闭，两模型一致 |
| F-1 | 请求 `"\u00A0"` | `kOk` | `kEmptyInput` | 关闭 |
| F-2 | 样例的原生执行数 | 0 / 42 | 57 / 57（样例扩至 57 例） | 关闭 |
| F-2 | Python 恒真断言 | 6 | 0（57 断言 / 57 样例） | 关闭 |
| F-3 | 按记录命令复现 | 缺 4 个环境变量，rc=5 | Plan §9 与证据摘要记录完整命令 | 关闭 |

修复后输入—输出取自同一探针源在 `105dfcc` 上的重跑（`evidence/028/review-probe-after-fix.log`）。

### 9.2 受影响运行（Debug，`105dfcc`，检出外独立无语音构建，占用门控零等待）

| 用例 | ms | 失败 |
|---|---|---|
| stale_focus | 0.033 | 0 |
| shortcuts | 0.001 | 0 |
| sensitive_unready | 0.005 | 0 |
| tsf_segment_commit | 479.380 | 0 |
| lookup_selection | 0.397 | 0 |
| lookup_contract | 30.201 | 0 |
| lookup_stale | 0.036 | 0 |

选中 7 / 执行 7 / 跳过 0；`checks=124`、`failures=0`；单例均 ≤10s。`PREPARE compiled_profile_base` 10127.798ms 单列；发现、清理、进程起止未分项计时。Python `checks=57 failures=0`。证据：`native-t01-fix.log`、`py-validate-fix.log`。本轮复审自身未重跑全套，复用的是 work 在同一提交上的这次运行；work 记录了一次因旧二进制而作废的运行，已如实排除。

### 9.3 变异对照（验证新断言不是恒过）

在检出外复制 `105dfcc` 的测试源，把实现中的 U+3000 从空白集移除后重编：

- **变异体**：`checks=99 failures=4`——2 处手写断言、2 处样例回放（`ws-u3000`、`ideographic_space_selection`）报错。
- **对照（未变异）**：`checks=99 failures=0`。

日志：`evidence/028/review-round2-mutation.log`。

### 9.4 证据完整性

`manifest.json` 9 个文件逐一重算 SHA-256 与字节数，全部相符且均为 LF。

### 9.5 仍开放

- **N-3** 重复 JSON 键后者覆盖；**N-4** `not_found` 无 `items` 键按 `kInvalidResponse`。两者留待 T-02 对照 087 T-01 正式 Schema 时处理。
- **AC 范围不变**：AC-01/AC-02 仍只有消费端本地规则部分成立；真链路部分与 AC-03 不计通过。
- **T-02–T-04** 上游阻塞未变（2026-12-24 复核：`001` 仍 `drafting` 0/7，`087` 仍 `drafting` 0/8）。

Plan 保持 `status: executing`。T-01 阶段复审通过；T-01 代码已在 `main`，是否作为独立增量落地由用户确认。整体计划不进入最终复审、合并或归档。

## 10. 第 3 轮：T-02/T-03 阶段复审（review_scope: phase）

stage: review | plan_id: PLAN-028 | plan_revision: r2 | review_scope: phase | round: 3 | status: executing | outcome: needs_fix | reviewed_commit: 1ec46f6f62c66d80cab0539bd4e830939a590ee2 | worktree_path: D:/autostack/auto-input | branch: main (与 origin/main 一致) | task_ids: T-02 T-03 (findings F-1 F-2 F-3 F-4); T-04 pending-blocked | acceptance_ids: AC-01 AC-02 联合范围有证据支持; AC-03 not claimed | next: work（文档与证据修复，轮次 1/3）后受影响复审 | next_responsible_role: work

### 10.1 基线与范围

- 2026-12-25。复审对象是 `68bec80..1ec46f6`（T-01 阶段落地之后的 18 个提交）：生产改动为 `windows/engine/lookup_bridge.{h,cpp}`（新增）与 `windows/ime/textservice.cpp`（`Ctrl+Shift+L` 三路处理与只读取值），其余为宿主探针、脚本与规范。工作树仅有用户未提交的 `docs/plans/DEBTS.md`，未触碰。
- 复审者为本会话上下文，未参与 T-02/T-03 实施；与 work 不是同一上下文。基线冻结时无编译或测试进程占用。
- 上游：AutoLookup `PLAN-001`、AutoOS `PLAN-087` 均已归档（AutoOS main `4c8fcf2`）。T-04 依赖的知识库、网页与 AI 解释来源在 AutoLookup 路线中仍为「待立项」，T-04 保持阻塞。

### 10.2 代码检查结论

未发现行为缺陷。逐项核对如下。

- **入口三路一致**：`LookupKey` 在 `OnTestKeyDown` 零副作用，`OnKeyDown` 与 `OnPreservedKey` 走同一 `OpenQuickLookupFromContext`；两条调用路径都先过 `CanUseFocusedEditor`（前台焦点、`IsSensitiveContext`、classic `ES_PASSWORD`/`ES_READONLY`、`TF_SD_READONLY`）与 `composition_`。
- **最小取值**：`TF_ES_READ` 同步只读锁内读选区，至多 4×512 码元；`>512` UTF-8 字节在本地拒绝，不截断。
- **零正文外泄**：正文只经匿名管道 stdin 进入 `ql-broker`，argv 只有固定字面量、句柄与时间戳；`CREATE_NO_WINDOW`，stdout/stderr 指向 NUL；worker 线程不阻塞 TSF 输入线程，管道缓冲 64 KiB 大于 512 字节上限，写入不会阻塞。
- **受限目标**：`PrepareLookupBridge` 对受限输入传空串，密码文本在进入转换前即丢弃。

### 10.3 本轮实测

检出外 Debug 构建（`D:/autostack/plan-artifacts/plan-028/review-t03/b1`，57 步全量，构建墙钟未单独计量），占用门控零等待，8 组原生回放：

| 用例 | ms | 结果 |
|---|---|---|
| stale_focus | 0.025 | 0 失败 |
| shortcuts | 0.002 | 0 失败 |
| sensitive_unready | 0.005 | 0 失败 |
| tsf_segment_commit | 716.801 | 0 失败 |
| lookup_selection | 0.979 | 0 失败 |
| lookup_contract | 24.448 | 0 失败（含 57 例回放） |
| lookup_bridge | 0.270 | 0 失败（12 项断言） |
| lookup_stale | 0.028 | 0 失败 |

`cases=77 checks=136 failures=0`，例内合计 742.558ms，单例均 ≤10s；`PREPARE compiled_profile_base` 8177.381ms 单列。与 work 记录一致。

**未在本轮重放**：四个真实宿主阶段（WinFormsA/B、NotepadA/B）与 T-06 联合 5 例。它们会接管桌面焦点并临时改写 HKCU CLSID，正是此前让本机输入法失效的那类操作，未经用户同意不在其工作桌面上重跑。这部分沿用 work 记录与 AutoOS 已提交证据（`auto-os` `cc4243c` 起 `docs/plans/evidence/087/t04-host-verification.json`、`t06-joint-live-verification.json`），后者用例 ID、耗时、broker SHA `63dff541…` 与本仓记录逐项一致，属另一会话的独立产物。

**变异对照**（检出外 `git archive HEAD` 副本，`lookup_bridge` 12 项断言）：

| 变异 | 结果 |
|---|---|
| 未变异对照 | 0 失败 |
| M1b 丢弃 `restricted_target` 标志 | 1 失败（restricted target rejects） |
| M2 忽略 `QL_BROKER_EXE` 环境变量 | 1 失败（env discovery overrides） |
| M1 只去掉空串替换（标志仍传入） | 0 失败，等价变异 |
| M3 `WC_ERR_INVALID_CHARS` 改 0 | 0 失败，等价变异（未配对代理项已被上游 `EvaluateDirectSelection` 拦截） |
| 恢复后对照 | 0 失败 |

`LaunchLookupBridgeAsync` 的实际派生与管道写入没有原生用例，只由真实宿主阶段覆盖（本轮未重放）。

### 10.4 Findings

- **F-1（P2）T-03 证据未绑定**。`evidence/028/manifest.json` 仍是 `plan-028-t01-evidence/v1`：`task_verified: T-01`、`tasks_not_delivered_blocked_upstream: [T-02, T-03, T-04]`，`files` 未登记 `t03-host-joint-verification.json`（无字节数与哈希）。该文件 `evidence_refs` 记录的 AutoOS 证据哈希 `5bd6d4c4…`、`11f95e95…` 与已提交文件（`4e406228…`、`3ba437ee…`）不符，遍历两文件在 AutoOS 的全部历史提交也无匹配，应为提交前草稿版的哈希。文件与 §9 回执均未记录本仓 `code_commit`。复现：`sha256sum ../auto-os/docs/plans/evidence/087/{t04-host-verification,t06-joint-live-verification}.json`。
- **F-2（P2）§9 回执不合模板**。T-02 回执是一段无 `stage:` 前缀的自由文本；T-03 回执写在 §10「待澄清事项」而非 §9，缺 `code_commit`、`branch`、`reviewed` 基线。
- **F-3（P3）§4 陈旧且链接失效**。仍写两上游「均为草案」，链接指向 `auto-lookup/docs/plans/001-…` 与 `auto-os/docs/plans/087-…`，两者已移入 `archived/`。
- **F-4（P3）规范与实现有两处偏差**。`docs/specs/autoime/quick-lookup.md` §1 写「同上下文重复触发去重」，实现 `lookup_last_launch_tick_` 是 `CTextService` 实例级，不区分上下文；§2 写「禁止读取整篇文档」，classic 回退的 `ReadClassicTextSlice` 用 `WM_GETTEXT` 整读控件文本（上限 4 MiB）后本地切片，只有选区离开宿主进程。两处都应改规范措辞以匹配实现（实现本身可接受）。

### 10.5 非阻断观察

- `quick-lookup.md` §4 末段与 `windows-daily-use.md` §7 末条把实测耗时写进了行为规范正文，证据数字应留在 Plan 与证据文件；可在 merge 核验规范增量时精简。
- T-01 遗留的 N-3、N-4（响应 JSON 的重复键与 `not_found` 缺 `items`）在已交付路径上不可达：输入法只交接正文，不解析响应。可关闭或留作未来消费响应时处理。
- 已安装的 `C:\Program Files\AutoIME`（v0.3.18.0）不含 `Ctrl+Shift+L`，本功能目前只在 main 源码中。
- 宿主证据所用暂存 DLL 由 `3258df1` 之后的生产源码构建，此后生产改动仅 `textservice.cpp` 一行 `ImeLog`，行为等价。

### 10.6 待决事项（用户）

T-04 留在 PLAN-028 等来源交付，还是在其来源立项时拆成独立计划。`quick-lookup.md` 已写「PLAN-028 T-04，另行立项交付」，与 Plan §8 把 T-04 列为本计划第 4 步不一致，需在 T-04 恢复前定下来。

## 11. 第 4 轮：修复与受影响复审（review_scope: phase）

修复提交 `9a8cba6`（仅文档与证据，`windows/`、`shared/` 零改动）。复审者与修复者为同一会话上下文，非独立上下文。

### 11.1 Findings 关闭情况

- **F-1 已关闭**。`manifest.json` 升为 `plan-028-evidence/v1`，`task_verified: T-01 T-02 T-03`，阻塞项只剩 T-04，登记 `t03-host-joint-verification.json`、`review-r3-native-replay.log`、`review-r3-mutation.log`，共 12 个文件逐一重算 SHA-256 与字节数全部相符。T-03 证据中的跨仓哈希改为 AutoOS 已提交文件的值（`4e406228…`、`3ba437ee…`），本轮重算两文件均匹配；新增 `auto_input_reviewed_commit`（`1ec46f6`）、`auto_input_production_source_last_changed`（`3258df1`）与 `binding_note`，如实说明原值为已不存在的草稿版哈希。**注意**：这是对证据文件本身的更正，只改了绑定字段，用例结果、耗时与 broker/DLL 哈希未动。
- **F-2 已关闭**。T-02、T-03 回执改为模板格式并归入 §9，各自带 `code_commit`、`branch`、`evidence`、`next`；§10 不再夹带回执。T-03 回执的 `next` 由原文「overall Plan remains executing for T-04」改为实际发生的「T-02/T-03 phase review」。
- **F-3 已关闭**。§4 改为两上游已归档，链接指向 `archived/`。Plan、复审与两份规范共 39 个相对链接全部可达。
- **F-4 已关闭**。`quick-lookup.md` §1 改为「按输入法服务实例去重（不区分编辑上下文）」，§2 改为只有选区切片离开宿主进程、classic 回退在进程内整读后切片。实现未变。

### 11.2 结论

**phase pass**，绑定 `9a8cba6`（生产代码等同 `1ec46f6`）。T-02、T-03 阶段通过，整体 Plan 保持 `executing`：T-04 仍受来源未立项阻塞。§10.5 的观察与 §10.6 的待决事项不变，规范正文内的实测数字留待 merge 核验规范增量时精简。
