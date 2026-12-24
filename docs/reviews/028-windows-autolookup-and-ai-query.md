# PLAN-028 T-01 阶段复审（review_scope: phase，第 1 轮）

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
