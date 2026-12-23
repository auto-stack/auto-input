# PLAN-026 Windows F4 助手与 AutoAI 文本处理 最终复审

## Round 1（`needs_fix`，2026-12-23，复审后进入 repair cycle 1/3）

- `review_scope`: `final`
- **Verdict**: `needs_fix`（独立复审子代理评 **0 blocking**、9 条 non-blocking F-01–F-09。主复审核对后确认其中 **F-02**（`OnPreservedKey` 路径 `Ctrl+Shift+F4` 不收起面板）与 **F-03**（非数组 `tool_calls` 被接受）与已批准 SD-01/SD-03 和 T-01 故障矩阵存在直接文字—行为偏差；其余 F-01/F-04/F-05/F-06/F-07/F-08/F-09 也均有小范围、低风险、预算内（远低于 10s）的闭合手段，故按严格合同验收返回一轮有界 work 修复，不以非阻断豁免规范偏差。）
- **Plan / revision**: `PLAN-026`，`plan_revision: 2`（复审进入时 `status: execution_done`、`current_step: 4`、`total_steps: 4`）。
- **Reviewer identity / limits**:
  - 独立最终静态复审由与实施会话隔离的 `explore` 子代理上下文（`agent-8`）执行：只读仓内文件与只读 `git` 命令，未创建/修改/删除任何文件，未运行构建、测试或联网进程。完整原始结论存于会话子代理输出日志，本文件由主会话核实并落盘。
  - 主会话独立执行动态复跑与代码复核（未写实现代码）：逐例独立进程原生用例、真实物理键 WinForms/记事本双宿主复跑、`findstr` 隐私审计、清理与安装版保护核验。
  - 局限：机器无 `.gram` 模型，`ls-disable-option` 语法核验启用态仍未验（V-01 明文允许单列未验）；受控提供方证明路由/计数/事务合同而非大模型真实改写质量；远程严格 OpenAI 兼容端点对 `thinking_level:"off"` 映射 `think:false` 字段的接受度未用真实外部远端实测。
- **Worktree / branch**: `D:/autostack/auto-input`，分支 `main`（按 AGENTS.md 与 Plan §8 在 `main` 主检出直接开发，无独立 worktree）。
- **Commits**:
  - `base_commit`: `36658578001261eb53ed45e80eae6de31ef1e667`
  - `code_commit`: `af783b2c6b83c3d8e425b94152bf122cbfd12d21`
  - `reviewed_commit`（Round 1）: `5533a361eb728a70819a68cadd9653e24d6a2de7`（`af783b2..5533a36` 程序核对仅改 Plan §9 work 证据与交接 front matter）。
- **Approved semantic baseline**: 程序核对 `3665857` 与复审版 Plan 的 §0–§4（`## 0. 变更摘要` 至 `## 5. 详细设计`）及 §6–§7（`## 6. 测试设计` 至 `## 8. 执行步骤`）逐字一致；`## 5` 内的「T-01 实施冻结」为 work 阶段按 T-01 任务新增的实现冻结小节。`reviewed_commit` 工作树 `git status --short` 仅 ` M docs/plans/DEBTS.md`（用户既有未提交改动，`git log 3665857..HEAD -- docs/plans/DEBTS.md` 为空）。
- **Dependencies / identities**:
  - Windows librime `1.13.1`（Weasel 0.17.4，`rime.dll` SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`）；aaid `D:/autostack/auto-ai/target/debug/aaid.exe`（AutoAI 仓 rev `f1cac46`，只读对照未改动）。
  - 复审进入与动态复跑后实测 `build-debug` 二进制 SHA-256 与 Plan §9 一致：`autoime_ime.dll` `DB64A95B6DC810461D132DD36A1065CFC8442BE6699DE27D719D09B4DB95D928`、`autoime_engine.exe` `40B40A528CE953119AF6B72C1B277063E62252AE64A8A9CBE5EC1417641B17CF`、`autoime_fixture.exe` `FEE7DCD3972A141AE4FA7890C6F39B6238C92240F97B5B2617849D9F998CDF5F`、`autoime_deploy.exe` `2450C689FC0106B6BE24B50E8F384D6E58E8080B48F36C0C8B101A1A32F4AB96`。
  - 机器占用说明：复审期间其他仓 `plan-1419`（auto-lang `batch-all --prepare-only`）持续有 `cargo`/`rustc`（动态复跑前后采样 `rustc/cl/link` 编译器计数多为 0–1，另有 cargo 调度进程）。复审未做任何 C++/Cargo 构建；按 review skill 执行定向用例复跑而非统一测试 union，并逐项记录编译器计数。复审复跑结果与 work 在 `compiler_procs=0` 下的结果一致。

## R1.1 主会话本次动态复跑实测（非 work 复用数据）

命令入口：仓外脚本逐条 `ProcessStartInfo` 启动 `autoime_fixture.exe <单例>`（不重定向隐藏墙钟，每例独立进程含启动/内部 setup/断言/清理/退出），环境变量绑定上述预编译 Debug 二进制与外部已编译档案基座 `AUTOIME_FIXTURE_PROFILE_BASE`（基座由 work 以 `autoime_deploy.exe` 在测试外显式准备）。双宿主每次 phase 由独立 Bash 调用 `pwsh -NoProfile -File windows/ime/tests/run-plan026.ps1 -Phase <Phase> -Root .../review-host-state`。

| 检查范围（实际命令/过滤） | 结果与计数 | 准备 (s) | 测试/用例 (s) | 清理 (s) | 总墙钟 (s) |
|---|---|---|---|---|---|
| `autoime_fixture.exe ai_actions`（独立进程） | exit 0；252 checks，0 failures；12 次选区来源六动作 chat；`ls-disable-option` 默认关闭覆盖核验通过；启用态 `NOT_RUN` | 外部基座沿用（进程内接管 `PREPARE` 含于 CASE） | CASE `3.701176` | 含在进程墙钟（内部自清，未单独切分） | **3.7705**（≤10s） |
| `autoime_fixture.exe ai_routing`（独立进程） | exit 0；51 checks，0 failures；本地 503 远端 0、显式远程正负例、边界拒发、取消/超时/无服务；`submit_ms=0` | 沿用外部基座 | CASE `4.197294` | 含在进程墙钟 | **4.2615**（≤10s） |
| `autoime_fixture.exe ai_commit`（独立进程） | exit 0；54 checks，0 failures | 沿用外部基座 | CASE `3.648684` | 含在进程墙钟 | **3.7083**（≤10s） |
| `stale_focus` / `sensitive_unready` / `voice_panel` / `user_settings_store` / `tsf_segment_commit`（5 个计划点名例逐例独立进程） | 全部 exit 0、failures=0（checks 分别 6 / 5 / 24 / 64 / 1） | 沿用外部基座 | CASE 分别 `0.000020` / `0.000019` / `0.220012` / `0.171738` / `0.732687` | 含在各自进程墙钟 | 分别 **0.0388 / 0.0450 / 0.2590 / 0.2088 / 0.7819**（均 ≤10s） |
| 双宿主 `run-plan026.ps1 -Phase Prepare -Root …/review-host-state`（显式准备阶段） | `ok=true`，启动真实 aaid、Python 本地/远程提供方与隔离 staged owner | 隔离档案 `deploy_ms=14.106` | —（准备阶段非测试用例） | 准备内含 | **16.228**（外层墙钟） |
| 双宿主 `run-plan026.ps1 -Phase WinForms`（物理 `keybd_event`、HKCU 临时覆盖 staged DLL） | 23 checks，0 failures；`installed` 与 `build` DLL 均 `DB64A95B…`；17 项 AI 断言全 PASS；`staged HKCU override removed: True` | 复用 Prepare | `NATIVE_CASE WinForms` **6.335219**；`NATIVE_TOTAL` **7.564586** | 含在 `NATIVE_TOTAL` / `HOST_PHASE` 内 | `HOST_PHASE` **8.1125**（≤10s） |
| 双宿主 `run-plan026.ps1 -Phase Notepad`（`--multiInst` 独立实例） | 26 checks，0 failures；同一 DLL `DB64A95B…`；`staged HKCU override removed: True` | 复用 Prepare | `NATIVE_CASE Notepad` **7.646802**；`NATIVE_TOTAL` **8.933760** | 含在 `NATIVE_TOTAL` / `HOST_PHASE` 内 | `HOST_PHASE` **9.5108**（≤10s） |
| `run-plan026.ps1 -Phase Cleanup` + 清理后环境核验 + `test.cmd` `findstr` 隐私审计 | `remaining_profile=False remaining_hkcu_override=False`；`HKCU_OVERRIDE_ABSENT`；用户安装 owner PID 16968 存活；Program Files DLL SHA 仍 `085B69BA…`；`findstr` exit=1（0 匹配，通过）；遗留测试进程 0 | 无编译 | 未单独计时 | 毫秒级 | 未单独计时 |

复跑后 HEAD 仍为 `5533a361eb728a70819a68cadd9653e24d6a2de7`，工作树仅 `DEBTS.md` 用户改动未变。注意：复跑时向 `run-plan026.ps1 -Phase Cleanup` 在命令行显式传 `-Root 'D:\...\review-host-state'` 曾触发其按命令行匹配 `$Root` 的逻辑杀掉外层调用 Bash（`exit=4294967295`），随后改用脚本内变量调用并复核确认清理本身全部完成（已并入 F-08 加固）。

## R1.2 AC 与 SD 映射（独立静态复核 + 动态复跑）

### AC-01 — 主体成立（R1-F02、F-05 待修复/补断言）

- 六动作（`AiAction` 0–5）、候选裸 `F4` / 选区与空闲 `Ctrl+Shift+F4` / 工具栏 `AI`、非激活预览、空闲裸 `F4` 归宿主、面板内裸 `F4` 不递归均已在代码与双宿主断言验证。`kAiKeyId` preserved key 的 GUID 注册与注销存在。
- 只读候选判定（`engine_server.cpp:1228-1255`、`rime_engine.cpp:1700-1782`）经核实：协议号保持 3，`Op` 尾部追加；owner 在 `g_engine_mutex` 下 `native_session(id)`（默认 `resume=false`，不复活已失效会话）定位，核对 `snapshot_versions_`、快照版本、页内高亮、候选文本、`segment_local==false`、`segment_prefix_end==0`、`local_end==0 && parts.empty()`、`CandidateCoversInput` 及查询后版本未变。`SegmentQuery` 用 `Shift+Control+F13` 只读查询通道，`autoime_segment.lua` 对应分支不触发学习/选词，查询后清空自定义属性。旧端无能力位时 `EngineClient`（`engine_client.cpp:693`）本地返回 `kUnsupported`、不发 IPC。
- 偏差：preserved key 主路径 `OnPreservedKey`（`textservice.cpp:3298`）对已可见面板短路 `return true`，第二次 `Ctrl+Shift+F4` 不收起（F-02）；若干 V-01 补断言缺口（F-05）。

### AC-02 — 主体成立（R1-F03、F-04、F-06 待加固/修复）

- 本地边界核实顺序正确：先校验 aaid URL 强制 loopback HTTP 根路径、无 userinfo/query/fragment（`ai_assistant.cpp:405-458`），再核验 `.at` provider `kind ∈ {openai, ollama}` 与 loopback `base_url`、model 在 `models` 内，随后 `/v1/models` 含 `(P,M)`，任一失败不发 chat；WinHTTP `NO_PROXY`、禁重定向、从不直连 provider `base_url`。请求 JSON 字段（`model`/`messages` 数组 `type:text`/`max_tokens:768`/`temperature:0.2`/`system_prompt`/`tools:[]`/`stream:false`/`thinking_level:"off"`/单候选 `model_chain`）与 `ai-config/rust-ref/src/wire.rs` 及 `server.rs` `is_explicit_chain` 分支逐项核对一致；上游收到 system message（`openai.rs` 把 `system_prompt` 转为 system message）。本地 503 远端 0 在原生与双宿主均实测通过。
- 隐私：AI 路径 `diag::Event("ai", ...)` 全为固定字面量；`ai_assistant.cpp`/`ai_panel.cpp` 无日志输出；`findstr` 审计 0 匹配。密钥从不用于请求/日志/发送（解析器驻留问题见 F-04）。
- 偏差：非数组 `tool_calls` 被接受（F-03），与 T-01 故障矩阵「畸形 `tool_calls` → `InvalidResponse`」及 SD-03 §5 不符。

### AC-03 — 主体成立（R1-F01、F-07、F-08 待修复/加固）

- 候选改写走 `FinalizeComposition` + Rime `ClearComposition`，不 `SelectCandidateOnPage`、不 `ConfirmCommit`；选区走克隆 range `SetText` 或经典 `EM_REPLACESEL` 并核对原文快照；`ai_accepted_once_` 与 `emoji_confirm_vk_` 防重复写入；`learned_count` 改写不变与普通选词 +1 由真实共享 owner 验证。提问默认剪贴板只读，`Ctrl+Enter`/插入按钮显式写一次；语音 Preview 回填与 `F2` 恢复原转写链路完整。
- 偏差：后段写入失败提示可能误称「已保留原稿」（F-01）；面板未处理 Ctrl 组合可能关面板并把按键透传编辑器（F-02）。

### SD-01 / SD-02 / SD-03

- SD-01 主体一致，例外 F-02（`Ctrl+Shift+F4` 双路径不一致与未处理 Ctrl 键透传）。
- SD-02 完全一致（5 个 `ai_*` 字段、默认值、字符白名单、`SameSettingsValues`、`SettingsSave` 基于 `state->settings` 复制与 `kSettingsSet` 基于 `g_settings` 复制均核实，设置窗勾选增量高度 `row=30` 与窗口 +30 匹配）。
- SD-03 主体一致，文字偏差见 F-01/F-03/F-04/F-05 与 `is_composing` 文字细节（§3 写了直接检查 `is_composing`，代码以 `input_len != 0` + 非空候选及 `segment_*` 条件保证，需在文档同步为精确条件）。

## R1.3 Findings（F-01–F-09，均 non-blocking 严重度；R1 决定纳入一轮有界修复全部闭合）

1. **F-01（写入后段失败文案失实）**：`textservice.cpp:2626-2671` 经典 `EM_REPLACESEL` 回读不符或 TSF `span->SetText` 成功后 `SetSelection` 失败时，文档可能已被改写，却显示「写入未生效，已保留原稿」且未置 `ai_accepted_once_`。修复方向：已执行替换但回读异常时禁止二次写入并明确提示核对正文，`SetText` 成功后的光标折叠失败按已写入处理；同步 SD-03 §4 精确措辞并加测试断言。
2. **F-02（SD-01 双路径开关与 Ctrl 键透传）**：`OnPreservedKey`（`textservice.cpp:3298-3305`）对已可见面板只调幂等 `OpenAi`，不收起；`AiKey` ctrl 分支（`2277-2284`）对未处理 Ctrl 组合 `ClosePanel(true)` 且 `return false`，`focus_input_` 下 `Ctrl+V`/`Ctrl+A`/`Ctrl+Z` 会关面板并把按键打进编辑器。修复方向：`OnPreservedKey` 与 `AiKey` 同为 toggle；`focus_input_` 的 `Ctrl+V` 粘贴进面板输入框，未处理 Ctrl 组合消费不掉给编辑器（不关闭面板）；补 fixture 断言。
3. **F-03（非数组 `tool_calls` 放行）**：`ai_assistant.cpp:709-713` 只拒非空 `Arr`。修复方向：仅缺省/`Null`/空 `Arr` 通过，其余一律 `InvalidResponse`；在 `ai_routing` 补 `{}` 与字符串形态拒绝断言。
4. **F-04（`.at` 密钥字符串驻留与 `models` 字符串兼容）**：解析器把 `api_key` 拷入 `AtVal` 且配置文本与 DOM 存活至 chat 网络等待结束（`ai_assistant.cpp:756-764`）；`IsProviderBlock`/`ExtractProviders` 只认 `models` 数组，不支持 aaid `opt_models` 的逗号分隔字符串（`loader.rs` 支持，当前为失败关闭）。修复方向：`api_key` 值不入 DOM 存储、配置文本与 DOM 在提取 provider 元信息后立即离开作用域释放；支持 `models` 逗号分隔字符串并补测试。
5. **F-05（测试映射/假阳性分支）**：`ai_fixture_test.cpp:1538-1545` 设置 `AUTOIME_GRAMMAR_MODEL` 时只打印 `candidate_env_model_present=1` 不做启用态核验（未来复跑假阳性）；SD-03 §6 映射的问答 `learned_count` 不变与键盘 `Ctrl+Enter` 未落到直接断言；同形局部候选断言补充。修复方向：环境变量存在时若未做完整启用态核验仍输出明确 `NOT_RUN` 不冒充通过；补问答前后 `learned_count` 不变、键盘 `Ctrl+Enter` 插入、非 `segment_local` 覆盖不全候选拒绝断言，并核对单例仍远低于 10s。
6. **F-06（HKCU 覆盖删除失败不影响退出码）**：`host-acceptance.ps1:2108-2121` `finally` 用 `SilentlyContinue` 且不记失败；`run-plan026.ps1` 子进程后不独立复核 `HKCU` 键已消失。修复方向：删除残留即记失败/非零退出，父脚本复核 `Test-Path $clsidKey` 并在注释写明恢复命令。
7. **F-07（worker 生命周期与旧 job 驻留）**：`ai_assistant.cpp` 编入 `autoime_ime.dll`（`windows/ime/CMakeLists.txt:32`），detached worker 可能在 `CTextService` 释放、`DllCanUnloadNow` 返回 `S_OK` 后仍在运行；`RunAiAction` 连续触发后旧完成 job 条目留在 map 直到关面板。修复方向：导出活动 worker 计数并纳入 `dllmain.cpp` `DllCanUnloadNow` 条件；`Start` 后 `ForgetOther(ai_request_id_)` 及时清理旧条目。
8. **F-08（环境变量恢复与脚本清理健壮性）**：`ai_fixture_test.cpp` 测试结尾把 `AAID_URL`/`AUTOIME_AAID_CONFIG` 直接清空而非恢复原值；`run-plan026.ps1` `Prepare` 中途 `throw` 无孤儿进程清理；`Cleanup` 按 `$Root` 匹配命令行时会杀掉命令行含该路径的调用方 shell。修复方向：环境变量守卫恢复原值；`Prepare` 失败兜底清理；`Cleanup` 排除调用进程及其祖先链。
9. **F-09（文档数字与路线陈旧描述）**：Plan §9 合并批次写「24 例」而 `final-union.log` 实际 **23** 个 `CASE`（`SUMMARY cases:69` 是静态注册表大小）；「12 次 chat」实际为选区来源 6 动作 × 2 句子（另在候选/提问/语音做单动作覆盖），Plan §9 措辞有乘法歧义；`docs/ROADMAP.md:30` 残留符号面板 `F4 / Ctrl+Shift+F4`（实际早已是 F5），`:11/:21` 的 F4 草案/拟议状态由 merge 阶段按路线状态更新处理（第 30 行 F5 事实错误在本修复一并更正）。修复方向：更正 Plan §9 数字与措辞（重跑后填新实测数），修正 ROADMAP 第 30 行 F5 笔误，merge 更新路线 PLAN-026 状态。

## R1.4 下轮复审条件

- 保持 `code_commit`/`reviewed_commit` 历史可追溯：R1 结论作为 documentation-only 提交落在 `main` 后进入 work repair cycle 1，修复后重新增量 Debug 构建、复跑受影响新用例/回归用例与双宿主，并在新提交上绑定新的 `code_commit` 与 Round 2 `reviewed_commit`。
- 本文件在 R1 提交后保持 Round 1 原文不篡改，Round 2 复审结论追加新章节。
