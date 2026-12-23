---
plan_id: PLAN-026
status: execution_done
feature_name: Windows F4 助手与 AutoAI 文本处理
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-23
plan_revision: 2
current_step: 1
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/input-preferences.md]
new_spec_components: [docs/specs/autoime/ai-assistant.md]
touched_goals: []
---

# PLAN-026 Windows F4 助手与 AutoAI 文本处理

## 0. 变更摘要

为 Windows 候选窗增加 F4 助手。用户主动选择纠错、精简、润色、翻译、续写或自由提问，结果先预览。

## 1. 目标

让用户在光标处对照原稿和建议、选择复制或采用。普通拼音、F1 听写与表情不依赖 AutoAI。F1 转写整理与有出处的检索分别由后续计划消费本入口。

## 2. 架构方案

TSF 持有不可跨线程使用的编辑目标，非激活面板保存本轮文本与状态。后台适配器通过 AutoAI 的规范请求访问本地或经允许的远程服务，只返回纯文本和状态。

## 3. 技术栈

Windows x64、TSF、原生候选窗、C++17、既有 IPC、aaid 的 CompletionRequest 与可控测试服务。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§4、§6](../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[候选窗与键位](../specs/autoime/windows-daily-use.md)当前 F1 语音、F2 分词、F3 表情、F5 符号。`windows/ime/textservice.cpp` 提供 OpenPanel、OnPreservedKey、选区校验与 SubmitEmoji，后者的拼音追加语义不适用于替换。核对 [AutoAI 服务路由](../../../auto-ai/crates/auto-ai-daemon/src/server.rs)与 [Ollama 提供方](../../../auto-ai/crates/auto-ai-daemon/src/provider/ollama.rs)，当前无专用语音或网页搜索入口。

[PLAN-024 交付报告 §1](../reports/024-rime-grammar-and-long-sentences.md) 的 `sentence` 观测使用本地引擎。[`CandidateCoversInput`](../../windows/ime/rime_engine.cpp#L1684) 在远程适配器固定返回 false，[`kSelectCompleteCandidate`](../../windows/engine/engine_server.cpp#L829) 成功时会选词。F4 需要由共享所有者在选词前提供只读判定，可独立于 [PLAN-025](025-local-neural-candidate-ranking.md) 实现。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 候选态 F4／工具栏按钮，空闲和选区拟用 Ctrl+Shift+F4。空闲裸 F4 留给宿主。打开不发送。完整候选、选区、空白提问和后续语音预览按设计 §4 取值，面板内提问使用独立的本地拼音会话，不挤占原拼音或递归调用助手。局部组合提示先完成选字。
   - 取候选时由所有者按会话、快照版本和当前高亮候选身份只读返回原文与完整覆盖判定。执行动作前复核，禁止以试选再撤销、文字相同或页内序号推断完整性。旧端不支持、候选过期或覆盖不明时保留组合，禁止发送该候选。独立选区、手输问题及语音定稿仍各按自身条件处理。后续 F4 快查复用此取值路径。
2. 默认限定本地，明确展示实际处理位置与输入文字。使用明确的 `model_chain` 并验证本地端点及处理边界。`preferred_provider` 不能保证不跨供应方回退。允许远程时仅发送本次用户选择的文本和动作指令。输入法不保存供应商密钥，模型返回内容仅供展示或确认写入。无服务、无授权、取消、超时均保留原稿。
3. 用请求 ID、代次、组合版本、选区及原文快照复核结果。Enter 接受一次，Esc 撤销。提问默认只读。改写不能先提交原候选再覆盖。当前高亮原词与改写稿的学习路径分开。为语音回填和快查保留动作接口。

### T-01 实施冻结（work，2026-12-23）

- 键位：候选页（无展开面板）裸 `F4` 与工具栏 `AI` 按钮打开候选助手；`Ctrl+Shift+F4`（含 preserved key）在候选、选区、空闲均可用，选区非空取选区，空选取面板独立提问。空闲裸 `F4` 归宿主。面板已展开时裸 `F4` 只吃掉不动作（不递归开助手），`Ctrl+Shift+F4` 收起还原。F1/F2/F3/F5 与 `emoji_shortcut` 自定义优先级不变。
- 只读候选判定：`kProtocolVersion` 保持 3，`Op` 尾部追加 `kReadAiCandidate`，`HELLO` 追加能力位 `kCapabilityAiCandidateRead = 1u << 4`。客户端按 `(session, snapshot_version, highlighted, expected_text)` 请求，owner 在 `g_engine_mutex` 下以 `native_session(id, false)` 定位（不复活会话），核对版本、页内高亮、候选文本、非分段局部/非已锁分段（`segment_local=false`、`segment_prefix_end=0`），并以 `CandidateCoversInput` 判定 `_end == input 长度`。只走 Lua `Shift+Control+F13` 属性查询与 `LearnedCommitCount` 查询，不选词、不清组合、不动 `last_selected`/`last_code`。返回 `{status: complete/incomplete/stale/unavailable, text, version, highlighted, page_no, learned_count, reading}`。无能力位为旧端不支持：保留组合、不发候选、服务请求为零。
- 编辑目标：UI 线程独占保存 `ITfContext`、`emoji_selection_` 克隆、经典 Edit 起止、焦点代次 `generation_`、候选快照版本、`request_id`/`ai_epoch_`、原文快照。确认写入前在同步 edit session（或经典 Edit 原子核对后）复核同一选区且范围文本等于原文快照（防同长替换）、版本与请求 ID 一致且未接受过。候选改写走 `FinalizeComposition`（直接改 TSF 组合 range 并 `EndComposition`）后 `ClearComposition`，不调 `SelectCandidateOnPage`、不 `ConfirmCommit`；选区改写走克隆 range `SetText`；提问默认只读，Enter/`复制` 只进剪贴板，`Ctrl+Enter`/「插入」才显式写入一次。语音预览来源经 `VoicePanel` 回填接口返回预览，`F2` 恢复原转写，用户再在语音预览确认上屏。
- 独立提问会话：面板提问拼音使用 `engine_.CreateSession()` 新建共享本地所有者上的独立 Rime 会话（非主会话 `rime_session_`），候选预编辑与提交只进面板输入缓冲，不写编辑器、不碰主组合，关闭面板即销毁该会话。
- AutoAI 发现与超时：默认 `http://127.0.0.1:17654`（`ai_daemon_url` 或 `AAID_URL` 覆盖，但强制 loopback HTTP 且无 userinfo/子路径/query，未知端点拒发）。aaid 配置按 `AUTOIME_AAID_CONFIG` 或 `%USERPROFILE%\.config\autoos\ai-daemon.at`（回退 `HOME`）读取。TSF 不自动拉起 aaid，未运行/未安装在后台健康探测（IO 500ms、connect 重试 0、禁重定向；本机实测端口拒绝约 1.47s）返回 `Unavailable`，按键回调零等待。后台 detached worker + `AiJobCenter` 轮询（面板定时器 80ms），按键回调零网络等待；WinHTTP `NO_PROXY`，connect 800ms、健康/模型列表 receive 500ms、chat receive 默认 8000ms（测试可缩短），总预算 `deadline` 逐块读检查。取消设置原子标志，worker 落库状态 `Cancelled` 且清空文本（可观察取消终态），UI 以 request ID/epoch 丢弃迟到结果。
- 规范请求样例（本地与远程同构，仅 provider/model 不同）：
  `POST {aaid}/v1/chat/completions`，header `Content-Type: application/json`、`x-app-name: auto-input`（AutoInput 不发 Authorization、不读/存供应方密钥）。body：
  `{"model":"<M>","messages":[{"role":"user","content":[{"type":"text","text":"<本次输入或问题原文>"}]}],"max_tokens":768,"temperature":0.2,"system_prompt":"<固定动作指令>","tools":[],"stream":false,"thinking_level":"off","model_chain":[{"provider":"<P>","model":"<M>"}]}`（T-02 实施冻结为 `max_tokens=768`）。
  发送 `system_prompt` 固定指令、`messages` 仅含本条用户选择文本（无整页上下文、历史键流、音频）；单候选 `model_chain` 使 aaid `is_explicit_chain` 分支绕过 TierRouter 与 `preferred_provider` 且链内无第二候选可回退。
- 本地边界核验（发送 chat 前）：aaid URL loopback → `GET /v1/models` 200 且含 `(P,M)` → 解析 aaid 配置文件，`daemon` 下 `P` 块存在、`kind ∈ {openai, ollama}`、`base_url` 为 loopback（`127.0.0.1`/`localhost`/`[::1]`）http(s) URL 且无 userinfo、`M` 在该块 `models` 的 `id` 内。任一失败关闭本次动作（`BoundaryUnverified`），aaid chat 调用为零。远程另须 `settings.ai_remote_enabled=1` 且用户在面板显式切到「远程」，显式 `ai_remote_provider`/`ai_remote_model` 在配置与 `/v1/models` 中均存在且 `base_url` 为合法 http(s)；本地失败绝不自动切远程。回包要求 HTTP 200、`error` 为空、`tool_calls` 为空、`content` 去空白后非空且 ≤32KiB。
- 故障矩阵：未运行 aaid→`Unavailable`；provider/model 不在配置或 `/v1/models`→`Denied` 且零 chat；本地模式 provider base_url 非 loopback/非 openai/ollama→`BoundaryUnverified` 且零 aaid chat；非 loopback aaid URL→`Denied` 且零连接；本地 503/502→`HttpError` 且远端提供方计数 0；超时→`Timeout`、取消→`Cancelled`，均保留原稿零写入；畸形 JSON/`error`/`tool_calls`/空文本→`InvalidResponse` 零写入；密码/PIN（inputscope 与 compartment、经典 `ES_PASSWORD`）、只读、失焦、同长改文、版本过期、重复 Enter→确认时拒绝或零写/零学。日志只记状态码/错误码/耗时/计数，不记正文与提示词。
- 实测 aaid 基线：本机 `D:/autostack/auto-ai/target/debug/aaid.exe`（`f1cac46`），双提供方配置冷启 `/v1/status` 就绪 131.6ms；`model_chain=[local]` + `preferred_provider="remote"` + `default_provider="remote"` 在本地返回 503 时 HTTP 502（21ms），本地调用 2 次、远端 0 次；上游收到 `model/messages/stream/max_tokens/temperature`（system + user 纯文本）。显式 `model_chain=[remote]` 才打到远端。024 收尾已删除本地 `.gram` 缓存，快速路径核查无模型；V-01 的 `ls-disable-option` 默认关闭态照常实测，核验启用态若执行前仍无模型按 V-01 约定单列未验。
- 提交学习观测：只读接口本地/远程均返回高亮项 `learned_count`（owner 本地 `LearnedCommitCount`），供夹具直接断言取值/取消/改写计数不变、普通原词选词计数 +1（阳性对照）。

### 规范增量

- SD-01 `docs/specs/autoime/windows-daily-use.md` 在 F1/F2/F3/F5 基础上新增 F4 及非激活预览，不改变空闲裸键和旧快捷键。对应 AC-01。
- SD-02 `docs/specs/autoime/input-preferences.md` 新增本地限定、远程许可和处理位置可见性，缺字段旧档默认关闭远程。对应 AC-02。
- SD-03 `docs/specs/autoime/ai-assistant.md` 新增动作范围、只读候选判定与旧端降级、只读问答、取消失效、明确替换与学习规则。对应 AC-01、AC-02、AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

拟增 `autoime_fixture.exe ai_actions ai_routing ai_commit`。复跑 `autoime_fixture.exe voice_panel user_settings_store stale_focus sensitive_unready tsf_segment_commit`。用两个可控提供方分别统计合成请求次数，至少一次经真实 aaid 到受控提供方。使用记事本、WinForms 和本仓 `windows/ime/tests/host-acceptance.ps1` 的隔离方法验证真实 TSF。

- V-01（AC-01）候选、选区及空问题分别打开，探测、长按、取消无多余请求。覆盖面板狭窄工作区、100% / 200% DPI、键盘与鼠标一致性。合成错句「我觉的我们因该从新考虑」和含 AutoLang、1.2.3、路径的句子对照各动作。在空白面板用拼音输入中文问题，验证原编辑器无预写、无递归。
  - 在真实共享所有者下，用 024 的 `ls-disable-option` 分别跑默认关闭和核验启用态，对照各自当前高亮原文。另测同形局部候选、F2 分段、翻页后旧版本和不支持判定的旧端。检查打开、取消前后页号、高亮、预编辑、正文与学习计数，核对被拒候选的服务调用为零。缺模型时单列启用态未验。
- V-02（AC-02）本地服务故障并配有远程备用时，远端计数仍为零。明确启用后核对最小请求，拒绝、未知端点、密码、PIN、只读和失效目标不外发。
- V-03（AC-03）连续发两次并让旧请求后返回。覆盖选区同长替换、切焦、组合变动、提交失败、重复 Enter、问答复制和 Esc，检查正文与词频。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）六类动作、目标选择、预览与键位可复现，原有 F1/F2/F3/F5 可用。只有核实完整的当前高亮候选可作候选输入，取值不选词、不学习。打开与普通输入不触发模型请求。
- AC-02（work，V-02）本地限定和显式远程的正负例通过。故障和未安装服务不阻塞输入，日志无正文与凭据。
- AC-03（work，V-03）当前目标确认仅一次，取消或过期写入零次。改写和回答不写学习，普通原词学习不变。真实双宿主验证通过。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [x] T-01 冻结快捷键、编辑目标、AutoAI 请求样例与故障矩阵。核对 `core/protocol.h` 和 `windows/engine/` 只读判定与版本兼容，核实当前 aaid 在独立 Windows 的发现与可用路由。AC-01、AC-02。
- [ ] T-02 依赖 T-01。新增 `windows/engine/` 后台适配器和可控服务夹具，接通设置、取消及路由计数。AC-02。（Round 1 复审重开：F-03/F-04/F-07/F-08 修复）
- [ ] T-03 依赖 T-01/02。接通共享所有者的只读候选判定，扩展 `windows/ime/candidate_window.cpp`、`textservice.cpp` 和面板键路，完成预览、确认、恢复及回填接口。AC-01、AC-03。（Round 1 复审重开：F-01/F-02/F-07 修复）
- [ ] T-04 依赖 T-03。跑隔离回放与双宿主，复核旧设置、故障降级和协议，更新三份规范。AC-01 至 AC-03。（Round 1 复审重开：F-05/F-06/F-08/F-09 与复验）

## 9. 复审记录

stage: new | plan_id: PLAN-026 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

stage: new | plan_id: PLAN-026 | plan_revision: r2 | outcome: pass | next: work（待单独启动） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-23 依据 `3e5ac97` 所含 024 交付报告 §1、§5 和共享引擎实现修订 §4–8，明确完整候选的只读取值与验证。尚未实施，不增加候选模型依赖。

2026-12-23 work 启动（goal：完成计划026；单负责人单会话顺序执行 work→review→merge，无分派独立复审人，最终复审将注明限制并优先用独立上下文复核）。按 §8 与 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行（基线 `3665857`）；`DEBTS.md` 既存用户改动保留且不纳入本计划提交。临时构建/探针/日志根使用 `D:/autostack/plan-artifacts/plan-026/`（注意 `plan-024` 属无关仓未触碰）。T-01 完成并冻结于 §5「T-01 实施冻结」，实测 aaid 只读/链路由符合预期。

2026-12-23 T-01 后进展（中间态记录）：已完成只读 `kReadAiCandidate` IPC 与能力位、`ai_assistant` 后台适配器与 `AiJobCenter`、`ai_panel` 几何/绘制、`CandidateWindow`/`VoicePanel`/`CTextService` 接线、设置 `ai_*` 字段与设置窗「允许 F4 助手远程处理」勾选，以及三份规范变更（`ai-assistant.md` 新建）与 `run-plan026.ps1` / `host-acceptance.ps1 -AiAssistant -StagedInstallDir` 双宿主脚本。仓外 Debug 目录 `D:/autostack/plan-artifacts/plan-026/build-debug` 初次编译中 `autoime_ime.dll`、`autoime_engine.exe` 已编译通过，随后按测试纪律做全机编译占用门控：自 10:05 起机器被 `plan-1418`（merge-union prep，`cargo nextest archive` / `--prepare-only`，PID 74040/81248）、`.wt/lang-1418`（`ace-av`、`ace-a2x-worker --release` 等 cargo/rustc，PID 69132/31000 等）及 `.wt/ape-wave8`（`auto-parser`/`auto-ui` `cargo test`，PID 74708、32240 等）持续交替编译占用，未在并发 cargo/rustc 编译期抢占启动本仓编译；等待进程 `wait-and-build.ps1` 每 20–30s 有界检查，连续两轮零编译进程才启动增量 Debug 构建。双宿主方案不改动 Program Files：通过每用户 `HKCU\Software\Classes\CLSID\{02E1...}\InprocServer32` 临时覆盖指向 staged DLL，脚本 `finally` 强制恢复并校验清理。

#### work 实施与验证证据（2026-12-23，T-02–T-04 完成）

- 实现要点（相对 T-01 冻结的等价局部细化与双宿主兼容修正）：
  - `CTextService` 去掉 `final`，在 `IKeyTarget` 全部 override 之后追加两个私有虚函数 `HasEditorForegroundFocus()` 与 `ClassicEditWindowForTarget()`（默认实现即原生产前台/经典 Edit 逻辑，v 表槽位在 COM 接口槽之后）。原生夹具子类 `AiTestAccess::SimFocusService` 只覆盖 OS 前台 HWND 匹配与经典 Edit HWND 来源这两个接缝（起因 10:38–10:45 桌面锁屏 `LockApp` 前台），密码/PIN scope 与 keyboard-disabled compartment、只读、`EM_GETSEL`/经典切片/TSF 文本、共享 owner Rime 会话、HTTP/aaid/受控提供方链路全部为真实生产代码路径。桌面解锁后又以**无任何测试接缝**的真实物理键事件（`keybd_event`）在 WinForms CUAS 经典 Edit 与记事本（Win11 Notepad）跑通双宿主。
  - 双宿主实测修复两处真实产品问题：① WinForms CUAS 经典 Edit 上 TSF `ReadRangeText` 选区文本返回空串或滞后值，非组合来源改按经典 `EM_GETSEL`+`WM_GETTEXT` 切片取值，`AiTargetValid` 经典分支核对经典 HWND/起止/切片文本与 `IsSensitiveContext`，不再叠加 `SymbolScopeAllowed` 的 `GetAppProperty`（记事本普通选区上该调用返回 `E_FAIL 0x80004005` 曾误拒；`OpenPanel` 恢复只对 `Voice` 调 `SymbolScopeAllowed`）。② 面板非输入焦点下数字键 `1`–`6` 长按 repeat 曾穿透关闭面板，改为恒消费按键、仅 `!key.repeat` 触发动作。
  - `CandidateWindow` 工具栏槽位顺序 symbol/emoji/ai/forget/segment/voice，旧 `candidate_layout` 默认参数保持既有 5 钮布局测试不变；窗口属性 `AutoInputAiExpanded`（可见性）与 `AutoInputAiState`（0..4 对应 Hidden/Ready/Running/Preview/Error）供外部宿主探针确定性轮询。`CandidateWindow` 与 `AiPanel` 均无激活（`WS_EX_NOACTIVATE`/`MA_NOACTIVATE`）。
- 身份与占用快照：
  - 基线 `base_commit=36658578001261eb53ed45e80eae6de31ef1e667`（`main`）。依赖身份：Windows librime `1.13.1`（Weasel 0.17.4，`rime.dll` SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`）；aaid `D:/autostack/auto-ai/target/debug/aaid.exe`（仓 rev `f1cac46`，只读使用未改 AutoAI）。AutoAI 上游收到 `model/messages(system 固定指令+user 原文)/stream:false/max_tokens/temperature`（`thinking_level:"off"` 映射 `think:false`）。
  - Debug 增量构建命令：`build-when-light.ps1`（门控 rustc/cl/link ≤2）调 `run-cmake-low.cmd`（vcvars64 + Ninja `Debug`，`cmake --build ... --target autoime_engine autoime_ime autoime_fixture autoime_deploy -- -j 2`），每次 2–10s 完成；最后一次增量构建（仅改测试 oracle 并重链 fixture）耗时 2.98s（`key_router_test.cpp` 有既存 C4456 警告，非本次引入；`windows/ime/key_router.cpp` 零差异）。日常测试体内不编译（外部预编译基座 `autoime_deploy.exe` 显式准备 `profile-base`，`DEPLOY_BASE exit=0 wall_s=7.689`，测试进程内 `PREPARE compiled_profile_base ms=0.018–0.192`）。
  - 最终四二进制 SHA-256（仓外 `build-debug`）：`autoime_ime.dll = DB64A95B6DC810461D132DD36A1065CFC8442BE6699DE27D719D09B4DB95D928`（宿主双验证后未变）、`autoime_engine.exe = 40B40A528CE953119AF6B72C1B277063E62252AE64A8A9CBE5EC1417641B17CF`、`autoime_fixture.exe = FEE7DCD3972A141AE4FA7890C6F39B6238C92240F97B5B2617849D9F998CDF5F`、`autoime_deploy.exe = 2450C689FC0106B6BE24B50E8F384D6E58E8080B48F36C0C8B101A1A32F4AB96`。外部基座目录经 `AUTOIME_FIXTURE_PROFILE_BASE` 注入（测试不删除外部基座）。
  - 合并批次前 `UNION_OCCUPANCY compiler_procs=0`；双宿主运行期间未并发本仓编译。10:05–10:35 曾等待其它仓 `cargo/rustc` 占用约 25 分钟（仅准备前等待，未计入用例耗时）。测试结束无本计划遗留 `autoime_fixture.exe` / 测试 owner 进程；用户原安装 owner PID 16968（`C:\Program Files\AutoIME\autoime_engine.exe`）与 Program Files DLL（SHA-256 `085B69BA…EB9A9`）全程未变，`HKCU` CLSID 覆盖已删除，宿主临时用户目录已清理（`remaining_profile=False`）。

| 运行项（命令/范围） | 结果 | 准备（单列） | 用例内计时（含各自内部 setup/断言/清理） | 清理与进程总墙钟 | 总墙钟 |
|---|---|---|---|---|---|
| `autoime_fixture.exe ai_actions`（独立单进程，`run-native-final.ps1`） | 1/1 过，252 checks，0 failures，exit 0；六动作×两类句子在选区来源经真实 aaid 到受控提供方共 12 次 chat（候选/提问/语音来源另有各自单动作覆盖）；键盘鼠标同请求；DPI/窄宽几何；`ls-disable-option` 默认关闭态覆盖核验；分段/过期/身份不符/旧端零请求拒绝 | 外部 `autoime_deploy` 基座准备 7.689s（单列）；进程内基座接管 0.192ms；aaid 就绪 78ms（含于 CASE） | CASE `2833.989 ms` | 含在全进程墙钟（未单独切分内部清理） | `wall_ms=2869.4`（2.869s ≤10s） |
| `autoime_fixture.exe ai_routing`（独立单进程） | 1/1 过，51 checks，0 failures，exit 0；本地 503 远端 0；显式远程正负例；非 loopback/未知模型拒发 chat=0；密码/PIN/只读/经典密码/失效目标零外发；取消/超时/无服务/畸形 JSON；旧档默认关远程 | 复用基座/编译档案 | CASE `4197.662 ms`（含 aaid 启动 531ms；`AI_UNAVAILABLE submit_ms=0`） | 含在全进程墙钟 | `wall_ms=4233.8`（4.234s ≤10s） |
| `autoime_fixture.exe ai_commit`（独立单进程） | 1/1 过，54 checks，0 failures，exit 0；乱序旧结果不覆盖；改写/问答 `learned_count` 不变与普通选词 +1 对照；同长改文/版本变/写失败/重复 Enter/切焦取消/经典替换/语音回填与 F2 恢复 | 外部基座接管 0.028ms | CASE `3682.198 ms` | 含在全进程墙钟 | `wall_ms=3738`（3.738s ≤10s） |
| 定向受影响合并批次（同进程 23 例，含计划 §6 点名 5 例与全部候选/符号/设置/协议回归；`SUMMARY` 中 `cases:69` 为静态注册表总数而非本次执行数） | 23 例全过，`checks:1002 failures:0 total_ms=24576.447`（23 个 `CASE` ms 之和精确等于 24576.447），exit 0。点名 5 例：`stale_focus` 0.285ms、`sensitive_unready` 0.002ms、`voice_panel` 160.013ms、`user_settings_store` 55.940ms、`tsf_segment_commit` 743.450ms；另 `segment_pipe_binding` 9714.442ms（<10s）、`settings_owner_pipe` 1933.330ms、新三例 3516.595/4730.010/3482.040ms | 进程内基座 0.018ms | 23 例 `total_ms=24576.447`（合计值；批次为既有用例合并回放器而非单一 CTest 用例，内部最大单例 9714.442ms <10s） | 含在进程墙钟内（每例自清） | `wall_ms=24623.4` |
| 双宿主 `Prepare`（`run-plan026.ps1 -Phase Prepare`） | `PREPARE_SUMMARY ok` | 部署编译隔离 profile `deploy_ms=8970.9` | —（纯准备阶段） | 清理含在总准备 | `total_ms=11110.9`（准备阶段，非测试用例） |
| 双宿主 `WinForms`（独立 Bash `pwsh -File run-plan026.ps1 -Phase WinForms`；`--multiInst` 独立实例/隔离用户目录） | 23 checks，0 failures，exit 0；`staged HKCU override removed: True`；`installed` 与 `build` DLL 哈希均 `DB64A95B…` | 复用 Prepare 与运行中 staged owner/aaid（aaid 由 Prepare 启动） | `NATIVE_CASE WinForms ms=6082.540`（≤10s PASS）；`NATIVE_TOTAL ms=7348.004` | 含于阶段包装墙钟（finally 内删 HKCU 覆盖） | `HOST_PHASE WinForms exit=0 wall_ms=7871.1`（≤10s） |
| 双宿主 `Notepad`（独立 Bash `pwsh -File run-plan026.ps1 -Phase Notepad`；`notepad.exe --multiInst` + 唯一文件名） | 26 checks，0 failures，exit 0；同一 DLL `DB64A95B…`；HKCU 覆盖清理 True | 复用 Prepare | `NATIVE_CASE Notepad ms=7572.890`（≤10s PASS）；`NATIVE_TOTAL ms=8647.120` | 含于阶段包装墙钟 | `HOST_PHASE Notepad exit=0 wall_ms=9393.8`（≤10s） |
| 收尾 `Cleanup` + `test.cmd` 隐私源审计（`findstr`） | `remaining_profile=False remaining_hkcu_override=False`；`installed_unchanged=True hkcu_absent=True user_owner_alive=True`；`findstr` exit=1（0 匹配，通过） | 无编译 | 未单独计时（脚本命令级） | 含在命令内 | 毫秒级（未单独计时） |

- 双宿主 17 项 AI 断言（WinForms 与记事本各全部 PASS）：探测 `ros→ROS 2` 激活；空闲裸 F4 直通且请求 0；候选页 F4 非激活打开且请求 0、焦点留编辑器；动作 1 预览恰 1 次本地请求；Enter 恰一次写入改写；随后再按 Enter 不重复写不重复请求；选区 `Ctrl+Shift+F4` 打开请求 0 与 Esc 零写；本地 503 时本地请求 +1 且远端计数 0、原稿不变；空白提问面板内 `nihao`+Space 输入中文无编辑器预写无递归；提问 Enter 只复制到剪贴板正文不变；`ai_remote_enabled=0` 时 `Ctrl+L` 不切远程；开启 `ai_remote_enabled=1` 后 `Ctrl+L` 切远程恰 1 次远程请求一次上屏且请求仅含选中文本；结束时焦点回编辑器。
- 隐私审计：AI 代码路径 `diag::Event("ai", ...)` 全部为固定字符串字面量（状态/原因码），`ai_assistant.cpp` 与 `ai_panel.cpp` 无任何日志/输出调用；`test.cmd` 的 `findstr` 审计（`ImeLog(.*preedit/commit/vk=/selection`）exit=1（零匹配）。日志只含状态码/错误码/耗时/计数/provider/model/端点元信息。
- 协议兼容：协议号保持 3；新客户端对无 `kCapabilityAiCandidateRead` 的假命名管道旧 owner 本地返回 `kUnsupported`，`PeekNamedPipe` 核实旧管道收到 **0 字节**新 op；旧客户端忽略尾部追加枚举与新增能力位；`segment_pipe_binding` 实测 9.714s 通过。
- 未执行/已知边界（如实披露）：
  1. `ls-disable-option` 语法模型核验启用态未验：本机无 `.gram` 模型（024 收尾已清理缓存，且模型 384MB 外部不入包、未临时下载），夹具输出 `AI_GRAMMAR_ENABLED status=NOT_RUN reason=grammar_model_not_present_on_machine`。V-01 明文允许「缺模型时单列启用态未验」。默认关闭态在真实共享所有者下已验证当前高亮原文「用户可以在设置礼冠比这个选项」完整覆盖且只读前后计数不变；核验启用态留待有模型环境补测。
  2. 额外加跑（不在计划 §6 点名或定向清单内）的既有用例 `remote_engine_session` 在 `key_router_test.cpp:1908`（`sd` 忘记学习后首选断言「是的」，实际「是」）失败。该现象与 `docs/plans/DEBTS.md` 开放债务 `AUTOIME-FORGET-SIMPLIFIED-RANK-CHECK` 完全一致（台账已记录 PLAN-015 基线 `82970ee` 与 PLAN-019 基线 `7b343ab` 均复现），属既存基线债务，本计划不修无关缺陷、未改动该用例。
  3. `F4` 六动作均依赖文本模型生成；原生矩阵用受控本地提供方（经真实 aaid）固定回包验证链路、计数、预览/确认与学习边界，不声称大模型真实纠错/翻译质量。真实宿主覆盖 F1/F2/F3/F5 中原有 F2/F3 键位回归由原生 `emoji_*`/`tsf_segment_commit`/`shortcuts` 等用例覆盖，未在双宿主逐键重打 F1 麦克风录音（F1 语音回填接口在 `ai_commit` 内验证）。

stage: work | plan_id: PLAN-026 | plan_revision: r2 | status: execution_done | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 36658578001261eb53ed45e80eae6de31ef1e667 | code_commit: af783b2c6b83c3d8e425b94152bf122cbfd12d21 | dependency_revisions: librime 1.13.1 Weasel 0.17.4 rime.dll sha256 2D8F1BC3…C45B, aaid f1cac46 (Windows debug binary) | task_ids: T-01–T-04 done (current_step=4/4) | acceptance_ids: AC-01 AC-02 AC-03 (work-owned evidenced; review/merge pending) | unverified_scope: ls-disable-option grammar-enabled state NOT_RUN (no local .gram model, allowed by V-01) | test_times: ai_actions 2833.989ms (wall 2869.4ms), ai_routing 4197.662ms (wall 4233.8ms), ai_commit 3682.198ms (wall 3738ms), host WinForms NATIVE_CASE 6082.540ms / phase wall 7871.1ms, host Notepad NATIVE_CASE 7572.890ms / phase wall 9393.8ms | next: review (最终复审；单会话无分派独立复审人时按规约标注限制，并优先使用独立上下文复核) | next_responsible_role: review

stage: review | plan_id: PLAN-026 | plan_revision: r2 | review_scope: final | outcome: needs_fix | reviewed_commit: 5533a361eb728a70819a68cadd9653e24d6a2de7 | code_commit: af783b2c6b83c3d8e425b94152bf122cbfd12d21 | base_commit: 36658578001261eb53ed45e80eae6de31ef1e667 | reviewer: 独立 explore 子代理上下文（只读静态）+ 主会话动态复跑 | task_ids: T-02 T-03 T-04 reopened for R1 repair (T-01 retained done, current_step=1/4) | acceptance_ids: AC-01 AC-02 AC-03 (re-verification pending after repair) | findings: 0 blocking, 9 non-blocking F-01..F-09 (F-02/F-03 contract/fault-matrix mismatches plus low-cost closures elect bounded repair cycle 1/3) | review: [../reviews/026-windows-autoai-assistant.md](../reviews/026-windows-autoai-assistant.md) | next: work (repair cycle 1) | next_responsible_role: work

2026-12-23 Round 1 复审（详见上链 Review）：独立子代理评 0 blocking / 9 non-blocking；主会话另做动态复跑（3 个新用例独立进程 3.7705s/4.2615s/3.7083s、点名 5 回归全过、真实 WinForms 23 checks 阶段 8.1125s、Notepad 26 checks 阶段 9.5108s、隐私与安装版保护全过）。因 F-02（preserved key 第二次 Ctrl+Shift+F4 不收起、面板 Ctrl 组合透传编辑器）与 F-03（非数组 `tool_calls` 放行）直接偏离已批准 SD-01/故障矩阵，且 F-01/F-04–F-09 均可小范围闭合，决定返回 work repair cycle 1 一并修复。Round 1 数字勘误（合并批次实为 23 例、`12 chat` 为选区来源矩阵）已同步更正于上文表格。

## 10. 待澄清事项

T-01 负责人用实际守护进程冻结独立安装发现方式和超时预算。若无法验证仅本地路由，关闭相应动作并记录 AutoAI 依赖，禁止无提示切到远程。
