# AutoInput Windows F4 AI 助手与 AutoAI 文本处理（PLAN-026）

适用范围：Windows x64 TSF 候选窗与共享引擎所有者，通过本机 loopback `aaid` 的规范 `CompletionRequest` 处理用户显式选择的文本或问题。普通拼音、长句组词、F1 离线语音、F2 分词、F3 表情、F5 符号都不依赖 AutoAI；AutoAI、本地模型或网络缺席、失败、超时或被取消时，基础输入与原稿照常保留。供应商密钥由 AutoAI 管理，输入法不把密钥用作凭据、不写入日志也不随请求发送（解析本地配置时跳过 `api_key` 值入解析树，并在发起任何 HTTP 前释放配置原文与解析树）。

## 1. 入口、键位与动作（SD-01）

- 候选页（无展开面板）裸 `F4` 或工具栏 `AI` 按钮：以当前高亮且经共享所有者只读核实覆盖完整输入的候选为输入打开助手。候选页分段局部态、`F2` 分段进行中、覆盖不明、版本过期、高亮身份变化或旧端不支持只读判定时，候选来源被拒：保留原组合与候选页，提示「请先完成选字」或升级引擎，服务请求为零。
- `Ctrl+Shift+F4`（TSF preserved key 与按键 sink 双路径）：候选、非空选区、空闲光标均可打开。非空且通过作用域核验的选区取选区原文；空选取面板内独立提问。空闲裸 `F4` 在无候选页、无助手面板、无语音预览时归宿主。
- 已打开助手面板时：裸 `F4` 只被吃掉、不递归新建助手或发送请求；`Ctrl+Shift+F4`（preserved key 与按键 sink 双路径一致）收起并还原候选页。面板内 `Ctrl+Enter` 显式插入、`Ctrl+C` 复制答案；提问输入焦点下 `Ctrl+V` 把剪贴板文本粘贴进面板输入框（不关闭面板、不写入编辑器），其余未处理 `Ctrl+组合键` 被消费，既不关闭面板也不透传给底层编辑器。面板内 `Esc` 取消在途请求并关闭面板（`ClosePanel(true)` 还原候选页），`Tab` 切换提问输入焦点，`↑↓`/`滚轮` 翻页浏览长结果。位置按钮或 `Ctrl+L` 在许可允许时切换「本地 / 远程」位置；远程未在设置中许可时按 `Ctrl+L` 保持本地并提示。
- 六个显式动作（面板按钮或输入焦点外数字键 `1`–`6`）：`1` 纠错、`2` 精简、`3` 润色、`4` 翻译、`5` 续写、`6` 提问。续写与改写均约定模型返回可直接对照的完整文本（续写提示要求原文部分不改写）。打开面板、探测键（`OnTestKeyDown`）、重复 Test、长按自动重复、移动高亮或取消本身均不发起模型请求；一次非重复显式动作只发起一次请求。
- 非激活与命中一致性：助手复用候选弹出窗（`WS_EX_NOACTIVATE`，`WM_MOUSEACTIVATE` 返回 `MA_NOACTIVATE`），不取得编辑器前台/键盘焦点。测量、绘制与点击命中共用 `ComputeAiPanelLayout` 矩形，窄工作区与高 DPI（100% / 200% 等）按比例缩放，按钮互不重叠；键盘与鼠标触发同一 `ActivateHit` 回调入口，产生同一动作与同一请求字节。

## 2. 四种输入来源与回填接口（SD-03）

| 来源 | 输入取值 | 确认结果的效果 |
|---|---|---|
| 完整高亮候选（`kCandidate`） | 共享所有者按 `(session, snapshot_version, highlighted, expected_text)` 只读返回的候选文本 | Enter/「采用」将结果写入 TSF 组合 range 并 `EndComposition`，随后清空 Rime 会话组合；不先选原候选 |
| 编辑器选区（`kSelection`） | 打开时选区内文本快照 | 仅当原选区仍有效且选区文本等于原快照（防同长替换）时替换一次，光标停在结果末尾 |
| 空白/显式提问（`kQuestion`） | 面板独立编辑的输入文本（可经独立 Rime 拼音会话输入中文） | 提问默认只读：Enter/「复制答案」只复制到剪贴板，零编辑器写入；`Ctrl+Enter` 或「插入(Ctrl+Enter)」按钮才在复核目标后显式插入一次 |
| 语音最终预览（`kVoicePreview`） | F1 语音 Preview 态的当前转写 | Enter 把结果回填到语音 Preview（`VoicePanel::ShowPreview`），不直接写编辑器；语音 Preview 内 `F2` 恢复原转写；用户随后按语音预览原有 Enter 确认上屏，Esc 仍可放弃 |

- 提问输入的独立拼音会话由 `engine_.CreateSession()` 在共享本地所有者上另建（`ai_ime_session_`，不是编辑器主会话 `rime_session_`）。字母与候选键只发往该会话，预编辑与候选显示在助手面板输入框内，产出的中文提交追加到面板 `input_`，不写入编辑器、不挤占主会话拼音。关闭面板即销毁该会话。面板输入一经人工编辑，旧结果立即失效（清空预览结果、状态回到 Ready 并取消在途任务）。
- 动作接口解耦供后续 PLAN-027（听写整理）与 PLAN-028（快查）复用：只读候选取值接口为 `RimeEngine::ReadCompleteCandidate` / `kReadAiCandidate`，文本动作请求/结果类型与后台队列在 `windows/engine/ai_assistant.h`（`AiRequest` / `AiResponse` / `AiJobCenter`）。快查的检索与出处不属于本规范。
- **PLAN-027 定稿整理增量（SD-02）**：语音 Preview 按裸 `F4` 打开助手（来源仍为 `kVoicePreview`，`input_` 只取打开时已展示的最终转写 `voice.text()` 快照，`focus_input_` 为 `false` 不可在面板改字，打开零请求）。该来源 `focus_input_` 始终为 `false`：拒绝 `Tab` 切换、`HitInput` 点击切换、`InsertText`/`Backspace` 编辑与 `Ctrl+V` 粘贴，裸 `7` 始终保持为整理动作而非输入字符；有拼音组合时只要语音 Preview 可见，`F4` 也优先取语音 Preview 来源而非候选来源。该来源下 `Layout` 在顶栏位置按钮左侧给出独立 `tidy` 矩形（「整理(7)」按钮，非 `kVoicePreview` 来源恒为空矩形），点击 `HitTidy`（`16`）或输入焦点外裸数字键 `7` 触发追加枚举 `AiAction::kVoiceTidy`（值 `6`；`kAiActionCount` 仍为 `6`，原六动作按钮 `1`–`6` 与网格几何不变）。`RunAiAction` 拒绝非 `kVoicePreview` 来源调用 `kVoiceTidy`。
  - **发送边界**：`kVoiceTidy` 走既有 `AiRequest`/`AiJobCenter` 与路由核验（默认本地单候选 `model_chain` + loopback 端点与 `.at` 配置核验；远程仍须 `ai_remote_enabled=1` 且用户切到远程）。请求只把 `panel.input()`（已展示定稿）放入 `messages` 一条 user 文本块，动作指令在固定 `system_prompt`（去口头禅/语气重复、修正口误与断句标点、保留原意/数字/版本号/英文专有名词、不扩写、只输出纯文本），`tools: []`；绝不发送音频、流式中间稿（`partial_preview`）、热词、个人词库或上下文正文。
  - **对照与差异**：整理预览中 `panel.result()` 保持纯净整理后文本（供确认与复制使用）；`SetDiffDisplay` 另设结果区绘制文本为「整理稿全文 + `BuildVoiceDiffSummary` 差异块数与前后对照」，新动作运行、结果更新、错误、关闭或位置切换时清空差异绘制缓存。
  - **回填、恢复与单次写入**：Enter/「采用」仅回填到语音 Preview（`ReturnToVoicePreview`），零编辑器写入；语音 Preview 内 `F2` 恢复原转写（连续多次整理仍经 `voice_preview_backup_original_` 恢复到最初原转写）。用户随后再在语音 Preview 按 Enter 才走原有 `SubmitEmoji` 规则一次上屏（已有完整拼音候选时遵循语音面板原有组合规则；无组合时替换原选区或插入光标），源文字与整理稿不会重复写入，重复/长按 Enter 不产生第二次写入。
  - **可选与失败回退**：在 `kVoicePreview` 的 AI 面板按 `Esc`、点取消按钮、按 `Ctrl+Shift+F4` 或 `F2` 收起，只要编辑目标仍有效（同一上下文与焦点代次、`emoji_owner_ == GetFocus()`、`CanUseFocusedEditor`），一律返回打开助手前的语音预览（零请求），不销毁语音预览；目标已切走/失效或 `ClosePanel(false)` 则整体关闭，绝不向旧目标重开。无助手、aaid 不可达、HTTP 503/超时或返回空文本时 `panel` 进入 `Error`（原文未动），此时按 Enter 或 Esc 立即返回原语音预览，用户可继续离线确认上屏；重按 `7` 或点 `整理(7)` 可重试。切焦（`OnSetFocus(FALSE)`）、`ClosePanel(false)` 或目标复核失败取消在途任务并关闭全部面板，迟到回包因任务 ID/`ai_epoch_` 与不可见面板被丢弃，不写编辑器。

## 3. 只读候选判定与协议兼容

- 共享 IPC 协议号保持 `kProtocolVersion = 3`，`Op` 尾部追加 `kReadAiCandidate`，`HELLO` 追加 `kCapabilityAiCandidateRead = 1u << 4`。旧客户端忽略新能力位与追加枚举；新客户端遇到无此能力位的旧 owner 时在客户端本地直接返回 `kUnsupported`，不向旧 owner 发送新 op（旧端管道上零 `kReadAiCandidate` 字节）。
- 服务端在 `g_engine_mutex` 下以 `native_session(id, false)` 查找会话（不复活已失效会话），在 `RimeEngine` 本地路径核对快照版本、页内高亮、候选文本、输入非空且候选非空、非 `segment_local`、`segment_prefix_end == 0`、无已锁分段 parts，并用 `CandidateCoversInput`（Lua `candidate_end` 与输入长度比较）判定完整覆盖；回传高亮候选的 `learned_count` 供只读核验。全过程只使用 Lua `Shift+Control+F13` 属性查询通道与 `LearnedCommitCount`，不调用 `select_candidate_on_current_page`、不清组合、不更新 `last_selected`/`last_code`、不触碰学习。

## 4. 目标复核、单次写入与学习边界（SD-03）

- UI 线程独占持有 `ITfContext`、`ITfRange` 克隆、经典 Edit 起止、焦点代次 `generation_`、候选版本 `emoji_candidate_version_`、请求任务 ID `ai_request_id_`、轮次代次 `ai_epoch_` 和结果对应输入快照 `ai_result_input_`；这些对象绝不跨线程传给网络 worker。
- 结果返回与确认写入前均复核：面板仍可见、目标上下文与 `emoji_owner_` 仍是当前焦点、`CanUseFocusedEditor`（非密码 compartment、非敏感 input scope、非经典 `ES_PASSWORD`、非只读、非宿主禁用、`HasEditorForegroundFocus` 前台一致），以及选区/范围文本与原文快照一致（防同长改字）、候选快照版本与高亮候选文本未变；候选确认写入前还会再次调用只读 `ReadCompleteCandidate` 复核完整覆盖与文本一致。经典 Edit 来源额外核对同一经典 HWND、非 `ES_PASSWORD`、`EM_GETSEL` 起止不变及经典切片文本（`WM_GETTEXT` 切片）等于原快照，非候选来源不依赖 CUAS 下可能滞后或返回 `E_FAIL` 的 `GetAppProperty` 属性读取。选区变化、切焦（`OnSetFocus(FALSE)`、文档焦点切换）、外部 `OnEndEdit` 选区/文本变更或确认前核对失败都会取消任务或丢弃结果，绝不写入。
- 写入失败按实际发生阶段如实反馈：写入前复核或写前守卫拒绝（宿主拒绝 `RequestEditSession`、`SameEmojiSelection`/原文快照核对失败）时不调用写入 API，保留原稿/原组合并提示未生效，原词学习计数不变。TSF `SetText` 一旦成功，随后光标 `SetSelection` 失败仍按已写入处理（不再报「未写入」）。经典 `EM_REPLACESEL` 已执行但回读不一致时视为可能已写入：立即置 `ai_accepted_once_` 禁止二次写入并提示「替换已执行但回读不一致，请核对正文」，不谎称保留原稿。确认成功即关闭面板并设置按键确认抑制，重复 Enter/长按不产生第二次 AI 写入或重复模型请求。
- 学习路径：候选改写经 `FinalizeComposition`（同步 edit session 写入 TSF 组合 range 并 `EndComposition`）后调 Rime `ClearComposition`，不调 `SelectCandidateOnPage`、不 `ConfirmCommit`；经典 Edit 非组合选区改写用原子核对后的 `EM_REPLACESEL` 并回读校验，非经典 TSF 选区改写用克隆 range `SetText`。原候选的 `learned_count` 与改写前完全相同；普通原词选择（如用户 Esc 回到候选页后按空格选原词）仍走原路径正常学习。AI 问答与显式插入同样不进入词频学习。

## 5. AutoAI 路由、本地边界与请求预算（SD-02）

- aaid 发现：`ai_daemon_url` / `AAID_URL` 覆盖或默认 `http://127.0.0.1:17654`；强制 loopback HTTP（`127.0.0.1`/`localhost`/`[::1]`）且无 userinfo、无子路径/query，否则拒发（零连接）。aaid 配置文件取 `AUTOIME_AAID_CONFIG` 或 `~/.config/autoos/ai-daemon.at`。输入法后台 worker 不自动拉起 `aaid`：未安装/未运行时返回 `Unavailable`（健康探测超时参数默认 `health_timeout_ms=500`，WinHTTP connect/send/receive 按超时与剩余预算分配、连接重试设为 0、禁用自动重定向；本机未监听端口实测 worker 约 1.47s 落库 `Unavailable`，全程在后台 detached 线程执行；实测 `AiJobCenter::Start` 提交耗时远小于 200ms（`AI_UNAVAILABLE submit_ms=0`）即返回，按键回调零网络等待）。
- 发送 `chat/completions` 前先通过 `GET /v1/models`（超时 ≤500ms）确认 `(provider, model)` 由该 aaid 提供；本地模式还解析 aaid `.at` 配置，核验所选 provider 存在、`kind ∈ {openai, ollama}`、`base_url` 是 loopback http(s)（无 userinfo）且模型在该 provider `models` 列表内。任一步失败则在向 aaid 发 chat 前终止（aaid chat 调用为零，上游提供方 chat 为零）。
- 请求使用非空显式单候选 `model_chain: [{"provider": P, "model": M}]`（aaid `is_explicit_chain` 分支绕过 TierRouter 与 `preferred_provider`，链内无第二候选可回退），`model` 与链头一致。`messages` 仅含一条 user 文本块（本次用户选择的输入/问题原文），动作指令放在固定 `system_prompt`；`tools: []`、`stream: false`、`thinking_level: "off"`、`max_tokens: 768`、`temperature: 0.2`，不带 `preferred_provider`。本地模式不做跨供应方回退；只有设置 `ai_remote_enabled=1` 且面板位置被用户切到「远程」时才以同样单候选 `model_chain` 发向显式配置的 `ai_remote_provider`/`ai_remote_model`（二者必须在配置与 `/v1/models` 中存在且 `base_url` 合法 http(s)）。
- WinHTTP 使用 `WINHTTP_ACCESS_TYPE_NO_PROXY`（防系统代理改变端点边界），AutoInput 只连 loopback aaid，从不直连 provider `base_url`。默认总预算 8000ms（连接 800ms，整体 deadline 逐块读检查；测试可设更小预算）。
- 后台异步与取消：任务在 detached worker 线程执行并捕获共享状态（无 TSF 指针），面板定时器每 80ms 非阻塞轮询 `AiJobCenter`。取消置原子标志，worker 终态落库 `Cancelled` 且 `text` 清空（取消状态本身可观察）；乱序旧任务结果因任务 ID/`ai_epoch_` 不符或已被 Forget 而绝不覆盖新预览。模型返回按纯文本展示与确认，要求 HTTP 200、`error` 为空、`tool_calls` 为空、`content` 非空且 ≤32 KiB；非空 `tool_calls` 或非数组/非 `Null` 的畸形 `tool_calls`（及带错误字段的部分文本）一律拒收丢弃，内容从不作为代码执行。返回结果头展示实际处理位置（`本地`/`远程` + 已核验 provider endpoint + provider/served_model）。
- 日志与诊断只记状态码、错误码、耗时、计数、provider/model/端点元信息，不记录输入正文、提示词、选区正文、模型输出或凭据。

## 6. 验收用例映射

| 验收 | 原生用例（Debug `autoime_fixture.exe`） | 真实宿主验收 |
|---|---|---|
| AC-01（V-01） | `ai_actions`：六类动作 × 错句/含 AutoLang、1.2.3、路径句子在选区来源经真实 aaid 到受控提供方（共 12 次 chat）+ 候选/提问/语音来源单动作覆盖、探测与长按零请求、键盘与鼠标同请求字节、窄宽与 100%/200% DPI 几何、`ls-disable-option` 默认关闭态真实共享所有者高亮原文只读核验（`CandidateCoversInput`）、打开/Esc 前后页号/高亮/预编辑/正文/`learned_count` 不变、F2 分段与非分段局部覆盖不全候选（`kIncomplete`）/过期版本/候选身份不符/旧端无能力拒绝且零服务调用、提问中文拼音无编辑器预写无递归 | `run-plan026.ps1` + `host-acceptance.ps1 -AiAssistant`（显式 `Prepare` 预编隔离档案与 C# 辅助 DLL；记事本与 WinForms 隔离宿主，每宿主 `NATIVE_CASE` 与 `NATIVE_TOTAL` 均 ≤10s） |
| AC-02（V-02） | `ai_routing`：本地 503 且 aaid 配远程备用/`preferred_provider` 下远端计数为 0；显式远程正负例；非 loopback provider/aaid URL 拒发且 chat 为零；未知模型/provider/端点拒发；密码、PIN、只读、经典 `ES_PASSWORD`、失效目标零外发；取消到达 `Cancelled` 空文本终态；超时与无服务快速返回；畸形 JSON/`tool_calls`/`error` 拒收；旧档 `ai_remote_enabled` 缺省为 0 与持久化回读 | 同上：双宿主本地 503 远端零回退、远程关闭时 `Ctrl+L` 不外发、`ai_remote_enabled=1` + `Ctrl+L` 后远端恰好一次 |
| AC-03（V-03） | `ai_commit`：乱序两请求旧慢结果不覆盖新结果；候选改写、问答按钮插入与键盘 `Ctrl+Enter` 插入不写学习（原词 `learned_count` 不变）与普通原词学习正对照；问答复制零写入、preserved key `Ctrl+Shift+F4` 二次收起、`Ctrl+V`/`Ctrl+Z` 不关闭面板也不写编辑器；选区同长外部改文/候选版本变化/宿主写失败/重复 Enter/切焦取消/经典 Edit `EM_REPLACESEL`/只读经典控件/语音预览回填与 `F2` 恢复原稿 | 同上：双宿主真实键入、Enter 一次写入、Esc 零写、只读剪贴板复制与正文比对 |

复跑既有回归：`autoime_fixture.exe voice_panel user_settings_store stale_focus sensitive_unready tsf_segment_commit candidate_layout_wrap_narrow candidate_window_render_click candidate_click_version shortcuts`。

PLAN-027 验收映射补充：原生新增 `voice_stream`（流式片段会话/序号/定稿门禁、空闲缓存 TTL 边界、模拟时钟 30 秒与心跳边界、热词消毒上限、语音面板模拟子进程流式预览与取消/重开/三类失败）与 `voice_cleanup`（整理入口几何与 `7`/`HitTidy` 等价、真实共享面板模拟流式到定稿、受控请求体仅含定稿正文且零热词/部分稿/音频、差异展示绘制、回填与 F2 恢复、单次写入、Esc/503/无助手回语音预览、返回后切焦丢弃迟到结果与预算超时）。真实 worker 注入授权 WAV 与旧包回退/模型损坏/30 秒上限/预热取消设备释放/真实 WinMM 探测由 `windows/ime/tests/run-plan027.ps1` 的 `WorkerChecks` 阶段与 `voice_capture_driver.py` 记录；双宿主物理键听写替换、整理回填/恢复/确认与失焦由 `run-plan027.ps1` 的 `WinForms`/`Notepad` 阶段（`host-acceptance.ps1 -VoiceCleanup`）执行，强制 `NATIVE_CASE` 与 `NATIVE_TOTAL` 均 ≤10s。模拟 WAV 注入走真实 worker 解码但非真人对着麦克风说话，真人麦克风主观听写单列未验。语法模型启用态与 `.gram` 绑定：模型不入包；本机无已下载 `.gram` 且未在测试前提供核验模型时，`ls-disable-option` 启用态按 PLAN-026 V-01 约定单列未验，其余项正常验收。
