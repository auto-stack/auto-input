# PLAN-027 最终复审（review_scope: final）

- **Plan / 修订**：PLAN-027 r2（`docs/plans/027-windows-voice-hotwords-and-streaming.md`，复审期间冻结版本 `status: execution_done`、`current_step: 4/4`、`total_steps: 4`）
- **结论（outcome）**：**pass**（0 项阻断 findings；5 项非阻断观察 N-1–N-5 记录在案，不改已审代码与规范）
- **review_scope**：`final`
- **Reviewer 身份与限制**：独立只读 `explore` 子代理 `agent-2`（全新独立上下文，未参与本计划实现，也未参与此前的 `agent-1` 内部静态审查 R1/R2）+ 主会话只读身份核对。复审全程严格只读：未改文件、未跑编译器、未弹窗或发物理键（保护用户已解锁桌面不被打扰）。动态测试证据采用在 `code_commit` 代码与测试未变前提下冻结提交的实测日志（与复审子代理逐项解析核对），符合 review/test 纪律对不变输入复用已验证证据的规则。
- **工作区与分支**：`D:/autostack/auto-input` 主检出 `main`（按 Plan §8 直接在主检出执行，无独立 Plan worktree/分支）
- **基线与精确提交**：
  - `base_commit`：`58cc8a25b691b02b7e559eba6c2203e07bc47867`
  - `code_commit`（全部产品代码、测试代码与测试脚本）：`f68695dfdba787a282a97a65759fc47e83d71111`
  - `test_evidence_commit`（最终折叠证据提交）：`d93798162ed5024cbe45c01733da1bac4bb9736d`
  - `reviewed_commit`（最终复审绑定提交）：`a5b4e54f5b1fc73d857d8e2f7a3833943a607ee4`
  - 代码不变证明：`git diff --name-only f68695d..a5b4e54` 仅包含 `docs/plans/` 下的 Plan 与 `evidence/027` 文件；`base_commit` 与 `code_commit` 均为 `reviewed_commit` 祖先。工作树唯一未提交项为用户既有的 `docs/plans/DEBTS.md` 两条无关债务（重复 `#` 标点轮换、单音节学习调频），本计划任何提交均未触碰 `DEBTS.md`。
- **批准语义基线**：对照 `58cc8a2` 原文，Plan §1–§4、§6、§7 逐字未变（目标、AC-01–AC-03、V-01–V-03 未放宽）；§5 仅新增 T-01 实施冻结块；§8 仅 `[ ]`→`[x]`（T-04 行除勾选外与原文逐字相同）；§9 仅追加进展、R1 修复、解锁后最终实测回执及计数更正（14 唯一选中例，前文 informal「16 例」已显式更正）。无 `needs_replan` 语义修订。从未写入 `specs.json`。
- **依赖与硬件身份**：sherpa-onnx SDK `v1.12.29`（tar.bz2 SHA-256 `6bc7c3d341b7ab2e277720d044150ced6cd20cbd3bde061872db9cff6140bff1`）；SenseVoice INT8 `2024-07-17`（`7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e`）、Fun-ASR-Nano-2512 INT8 `2025-12-30`（`eb43d7ccc2e86b243f6a03b7df361033dda66db9523d1a92bf6aca2b50c9476b`）、streaming Paraformer bilingual INT8（`5462a1fce42693deae572af1e8c4687124b12aa85fe61ff4d3168bb5280e205f`）四个 tar.bz2 固定摘要均由 `prepare.ps1` 强制校验，逐文件 SHA-256（`prepare.ps1` 内 12 项）与 `model-file-hashes.json` 及磁盘文件一致。硬件 Intel Core i5-13600KF、内存 31.82 GiB；对照统一 `num_threads=2`、CPU provider。受控 HTTP 提供方为仓内 `ai_controlled_provider.py`（本机 127.0.0.1 随机空闲端口，`ensure_ascii=False` 记录原始请求体）与本地 `aaid.exe`（PLAN-026 既有 Debug 二进制）。

## 1. 独立证据与身份核验

- `manifest.json['files']` **10 个文件条目**逐一经 Python 独立计算：工作树 SHA-256 匹配 **10/10**、`git cat-file blob HEAD:...` SHA-256 匹配 **10/10**、字节大小匹配 **10/10**。
- 二进制身份三方一致（manifest `identities` 正式字段 ↔ `build-debug` 实测文件 ↔ 两份宿主日志 `[host] installed=`）：
  - `autoime_ime.dll`：`53cd14f3799646985f67ab2475b779845c565f4b2f9a9766ac8699f34d2a563f`（staged DLL 同哈希）。
  - `autoime_fixture.exe`：`8a4aab8199101720a979a4c0864f3f995852a2e0f791319a875b99b4d830fe7b`。
  - `autoime_voice.exe`：`9dd0d1adef9a1e73ecffe09ea4e9103d8d42bc0a31086b6f68a11567472fbb12`。
- 安装版现场未受影响只读复核：`C:\Program Files\AutoIME\autoime_ime.dll` SHA-256 仍为原值（与 `state.json` 基线一致），HKCU `{02E1E367-...}` InprocServer 覆盖键当前确认不存在。无关 `D:/autostack/plan-artifacts/plan-027/auto-forge` 未触碰。
- `shared/tests/voice-eval.json` 20 项评测样音 SHA-256 与字节大小对照评测目录文件核验 **20/20** 通过；门槛冻结提交 `7c7ab89` 早于实现提交 `b16b510`。Python `voice_capture_driver.py` 的 `MAP_SIZE=8772` 及全部 19 个字段偏移经独立 `ctypes.Structure` 重建比对 **0 处不一致**。

## 2. AC 与证据映射

### AC-01（V-01 同源模型比较与事先冻结门槛）——通过

实测对照（20 样音，冷进程 2 轮 + 单进程 4 次暖重复）与冻结门槛判定：

| 配置 | 术语召回（冷/暖） | 非术语热词误插入 | 非术语语音 CER | 冷加载 p50 | 解码 p50/p95（冷进程 / 暖重复） | 峰值 WS 最大 | 纯静音 / 纯噪声 |
|---|---|---|---|---|---|---|---|
| SenseVoice 标准 | 77.78%（14/18） | 0 | 3.53% | 945.5ms | 94.0/174.2ms / 94.0/172.0ms | 547.73MB | 空（rc=2） / `그.` |
| FunASR 无热词 | 88.89%（16/18） | 0 | 1.94% | 3265.5ms | 1507.5/3015.7ms / 1438.0/3728.6ms | 1617.11MB | 空 / `嗯。` |
| FunASR + 4 热词 | 88.89%（16/18） | 0 | 3.34% | 2890.5ms | 1492.0/2587.0ms / 1719.0/3340.4ms | 1616.82MB | 空 / `/sil` |

- 门槛结论严格按冻结规则执行：热词相对无热词净增 **0pp**（要求 ≥20pp）→ **不推荐增强配置、保持 SenseVoice 标准默认**（`voice_enhanced_offline=0`）。误插入、通用 CER、解码延迟（≤3000/4500ms）与内存（≤2600MB）门槛虽过，不抵消术语收益门槛未过。
- Paraformer 流式：36/40 子进程有非空预览（纯静音/纯噪声无预览 rc=2），首预览模拟位置 p50=700ms（≤800 过）、p95=1450ms（超 1200ms 门槛），墙钟首预览 p50/p95=31/62ms，峰值 WS 382.40MB（≤1200 过）→ 流式预览作为可选能力交付、默认 `voice_stream_preview=0`（预览仅参考，定稿走离线整句）。
- 产品设置默认值（`core/user_settings.h`、`voice_panel.h`）与 SD-01 完全一致；模型版本/大小/许可/最小硬件已登记于 `prepare.ps1`、`voice-model-manifest.json` 逻辑与 `THIRD-PARTY-NOTICES.md`。

### AC-02（V-02 本机流式预览、可恢复整句与设备/会话释放）——通过

- 代码审读确认：`waveInOpen` 仅出现在 `Recorder::Capture`（显式录音）与只开即关的 `--probe-device`（从不 `waveInStart`）；`Recorder` 所有返回路径先 `CloseDevice`（`waveInReset`/unprepare/`waveInClose`、`device_held=0`、`recording=0`）后才进入离线定稿解码；无音频写盘 API、无网络 socket/HTTP 代码，stderr 仅无正文 `voice_metrics` 指标；每次听写 worker 退出后无残留进程。`Channel` 热词由面板侧与 worker 侧双擦除（worker 读取后立刻清零且实测 `hotwords_wiped_in_channel=True`）。
- 流式写端奇偶 seqlock、读端最多 4 次重试 seqlock + `FragmentGate`（会话/单调序号/定稿/关窗过滤）只写 `partial_preview_`；`text_` 仅在子进程退出码 `kOk` 后由离线定稿 `channel->text` 写入并清空中间预览；IME 仅在 `Preview` 态按 Enter 提交 `text()`。模拟注入只要环境变量非空即锁 sim 模式（`sim_active=1`），超长路径/不可读/非 16k 采样率一律 `ExitProcess(kInvalid)`，绝不回退打开真麦；文件尺寸按 T-01 冻结 11 项精确字节数预检，损坏 Paraformer 跳过预览不影响离线整句，增强失败回退标准 SenseVoice。
- 原生与 Worker 实测覆盖映射：乱序/重复/零序号/跨会话/定稿后/关窗片段（`FragmentGate` 断言），空闲 TTL≤30s 单实例不持麦策略与模拟时钟 30.000s/心跳 2500ms 边界，部分稿不入 `text()`、取消/重开/设备失败/模型失败/退出码 7（`voice_stream` 696.616ms），31.5s 输入精确截断 `samples=480000`（`sim_30s_limit_and_release` 1825.8ms）、预热取消释放实测 **27.512ms**（≤500ms 门，子例总墙钟 143.9ms）、旧包逐字回退（3155.3ms）、增强损坏回退（1996.1ms）、标准损坏 rc=3 零正文（139.1ms）、损坏 Paraformer 跳过预览离线正常（1413.6ms）、超长 sim 路径绝不开麦（133.9ms）、真实 WinMM `probe_rc=0` 与真麦会话立即取消释放（`released_ms≈101.9ms`、`sim_active=0`，388.7ms）。双宿主物理键切焦关闭会话零写入亦通过。

### AC-03（V-03 可选整理、恢复与单次确认写入）——通过

- 代码审读确认：语音 Preview 裸 `F4` 打开 `kVoicePreview` 零请求（组合态下 `composition_ && !from_voice_preview` 保证语音来源优先）；`kVoicePreview` 下 `focus_input_` 恒 false（拒绝 Tab、`HitInput`、`InsertText`/`Backspace`、非空剪贴板 `Ctrl+V`、`RouteAiImeKey`），裸 `7` 或 `整理(7)` 按钮（`HitTidy`）触发 `kVoiceTidy`（值 6，`kAiActionCount` 保持 6 不动原六键网格），`RunAiAction` 拒绝非 `kVoicePreview` 来源。`BuildAiCompletionJson` 只把 `panel.input()` 放进一条 user 文本块，动作指令在固定 `system_prompt`，`tools: []`，无音频/中间稿/热词/个人词字段。
- `panel.result()` 保持纯净整理文本，`SetDiffDisplay` 结果区显示整理稿+`BuildVoiceDiffSummary` 差异（getter 与绘制非白像素断言非空泛，`ShowResult`/运行/错误清空缓存）；Enter 只回填语音 Preview 不写编辑器，`F2` 经 `voice_preview_backup_original_` 恢复原转写（多次整理亦恢复最初原稿）；用户再次在语音 Preview 按 Enter 才经 `SubmitEmoji` 单次上屏（防重由 `ai_accepted_once_`/`ai_applying_`/`emoji_confirm_vk_` 保证，源文字与整理稿不重复写入）。
- 非组合与组合态实测：原生 `voice_cleanup` 实测 `CASE` **4296.767ms**（0 失败），含预算超时 `budget_ms=450` 实测约 1015ms 返回 `kTimeout` 空文本、503/无助手 `127.0.0.1:1`/Esc 回原预览再单次上屏、请求中切焦丢弃 800ms 迟到回包；`ai_actions` **3149.115ms** 内含组合上语音 `F4` 来源、执行 `kVoiceTidy` 预览、回填保持组合不预写、`F2` 恢复原稿全过。物理键双宿主（用户已解锁桌面实跑）：
  - **WinForms**：25 checks、0 FAIL（`SUMMARY` `checks:25 failures:0`），覆盖选区听写替换、流式/预览期不写编辑器、`F4` 零请求、`7` 单次请求且抓包体含定稿原文并无 `audio`/热词哨兵 `ZXHOSTHOT99`、回填不上屏、整理稿一次替换、额外 Enter 不重复、503 失败离线稿恢复并单次上屏、切焦关语音零写入并恢复焦点。
  - **Notepad**：28 checks、0 FAIL（`SUMMARY` `checks:28 failures:0`），同一真实 worker 模拟 WAV 注入链路（`sim_active=1`，不开真麦）经真实物理键在记事本全过。
  - 两者 HKCU 覆盖均在 `finally` 移除（`staged HKCU override removed: True` 且主会话/复审现场复核键不存在），预编 `HostAccept.dll` 路径下无运行期 C# 编译。

## 3. 实测时间与测试纪律

**原生回归（`native-regression.log`）**：静态注册表 `cases: 73`，实际筛选 **14 个唯一用例名**，执行 **14/14**、选中内跳过 **0**、未选 **59**；`checks=689`、`failures=0`；14 条 `CASE` 行求和独立复核 = **17181.476ms**（全部单例 ≤10s）：

| 用例 | 实测 ms | 结果 |
|---|---|---|
| `voice_stream`（新） | 696.616 | Pass |
| `voice_cleanup`（新） | 4296.767 | Pass |
| `ai_actions` | 3149.115 | Pass |
| `ai_routing` | 4798.314 | Pass |
| `ai_commit` | 3168.705 | Pass |
| `tsf_segment_commit` | 749.764 | Pass |
| `voice_panel` | 226.864 | Pass |
| `user_settings_store` | 73.884 | Pass |
| `candidate_window_render_click` | 20.647 | Pass |
| `candidate_layout_wrap_narrow` | 0.150 | Pass |
| `stale_focus` | 0.518 | Pass |
| `sensitive_unready` | 0.128 | Pass |
| `shortcuts` | 0.002 | Pass |
| `candidate_click_version` | 0.002 | Pass |

`PREPARE compiled_profile_base` **7798.836ms** 为显式 profile 准备（非编译）单列，不计入用例 10s 门。

- **新增用例计时**：`voice_stream` **696.616ms**、`voice_cleanup` **4296.767ms**（原生 `CASE` 计时包裹完整 `entry.run()` 含 `ScopeExit` 清理），Worker 10 子用例（墙钟含 setup/子进程/清理）实测 ms：1595.1、7636.1、3155.3、1996.1、139.1、1825.8、143.9、133.9、1413.6、388.7（最大 7636.1ms），全部 ≤10s。
- **双宿主计时**：WinForms `NATIVE_CASE=7010.785ms`、`NATIVE_TOTAL=7564.039ms`（外层 Python 阶段墙钟 8487.4ms）；Notepad `NATIVE_CASE=7870.088ms`、`NATIVE_TOTAL=8363.789ms`（外层阶段墙钟 9372.3ms）。内层 `NATIVE_CASE` 与 `NATIVE_TOTAL` 均 ≤10000ms，外层含子 `pwsh` 冷启动开销单列如实报告。
- **占用与准备隔离**：编排器在构建、Prepare、WorkerChecks、宿主与原生回归前做机器级编译进程（`cargo/rustc/cl/link/ninja/msbuild`）检查与两轮零占用确认，实测占用等待分别 5098.3、5157.9、5273.9、4885.7、24294.5、5036.2 ms，均记录在 `suite-orchestration-summary.json` 并与测试执行时间分开报告。
- **测试体内零隐式构建**：原生测试 C++ 源码无 `system(`/`popen(`/`cmake`/`cl.exe`/`cargo`/`Add-Type`；`autoime_fixture` 作为 `--capture` 子进程是运行时模拟 worker 非编译；`prepare.ps1` 与模型/词典准备、`HostAccept.dll` 预编均在显式准备/前置车道完成；宿主预编 DLL 路径只走 `Add-Type -AssemblyName` 与 `Add-Type -LiteralPath`。每日测试为 Debug 增量构建。

## 4. SD 与文档增量核验

- **SD-01** `docs/specs/autoime/voice-panel.md`（SHA-256 `a375d28a847633a1e3555ecd49022e21834e0ac125fea324f6c110980eacd67f`）：从按次整句扩展为可选热词（白名单上限 8/64B/CSV 512B 消毒）、可选增强离线（冻结尺寸预检与回退）、流式预览（seqlock+门禁、仅参考不上屏）与空闲释放/设备先释放/预热取消，保留标准包 SenseVoice、30 秒上限、Preview 确认一次与取消语义——与实际代码逐项一致。
- **SD-02** `docs/specs/autoime/ai-assistant.md`（SHA-256 `b9c5554c14e223a2690093226df1c5c539fe734380d7e1b0f8f98588bc4186be`）：在 PLAN-026 动作接口上追加 `kVoiceTidy` 定稿整理、`kVoicePreview` 不可改快照、差异显示、回填恢复与单次确认、失败/切焦离线回退——与实际代码一致，并明确音频/中间稿/热词/个人词不外发。
- Frontmatter `supersedes_spec_components: [docs/specs/autoime/voice-panel.md, docs/specs/autoime/ai-assistant.md]`、`new_spec_components: []`、`touched_goals: []` 与实际交付变更完全一致（Design/Roadmap 状态行按规约由 merge 更新，不属于本次 `reviewed_commit` 内容）。全仓无 `specs.json` 写入。

## 5. Findings 与未验范围

**阻断 findings**：0。

**非阻断观察与处置**（均不影响本次 final pass；为保持复审绑定不变，merge 不修改已审代码或已审规范正文）：
- **N-1**：`manifest.json` `identities` 内残留中间态备注字段 `staged_ime_dll_sha256_post_repair`/`fixture_exe_sha256_post_repair`，与最终正式字段不同；正式字段 `staged_ime_dll_sha256`/`fixture_exe_sha256`/`voice_worker_exe_sha256` 及日志三方完全一致，Plan 引用亦正确。merge 仅在 `identities` 最小回填 `reviewed_commit`/`review_landing_commit`（不动 N-1 历史字段，不重跑归约器，`files` 内 10 个其他文件 blob 与哈希不变）。
- **N-2**：`IdleModelCachePolicy` 与 `SimulatedCaptureClock` 作为纯策略类由单测直接验证；生产运行时通过「单次 worker 进程内单 `preheat_state->rec` 槽位 + 定稿后立即退出进程释放模型 + 原生 2500ms 心跳检查与 30s 上限」直接满足 ≤1 实例、TTL≤30s 与复用不持麦上限。SD-01 表述为策略上限，无矛盾；如实说明策略类非生产直接调用。
- **N-3**：worker 写最终 `text` 时置 `partial_is_final=1`，`VoicePanel::Poll` 读中间稿时向 `gate_.Apply` 传 `false` 不读该字段——当前安全（仅在 `State::Recording` 且进程存活时读，定稿后清空预览且进程已退出），`FragmentGate` 的 `is_final` 分支由单元断言覆盖。
- **N-4**：`run-plan027.ps1` 宿主分支内部仍用 `& pwsh.exe @hostArgs *> $logFile` 包装子宿主（本次两阶段均正常退出 `exit=0` 未挂起；外层编排若用 `*>` 包裹整个阶段脚本会因 Prepare 常驻孙进程句柄挂住，已在头注释说明外层应用直达文件重定向）。不影响已采证据有效性。
- **N-5**：`voice-panel.md` 末段关于 stdout 的描述未单列基准模式 `--stream-wav` 也输出单行 JSON（`--capture` 采集模式 stdout 完全静默，隐私/采集契约不受影响）；`LoadUserSettings`/`SaveUserSettings` 原始字符串未拒单引号但消费端 `SanitizeHotwordList` 会剔除单引号词项，与 spec 一致。

**未验范围披露**：真人对着物理麦克风说话的主观听写未录制（本机唯一采集设备为 `ToDesk Virtual Audio` 虚拟声卡；Plan §6 V-02 明文「真实录音只在用户主动试用时进行」且 T-01 冻结与 §10 要求不擅自采集用户环境音）。该未验范围已在 Plan §9 与 `manifest.json` 明确单列，且已通过真实 `waveInOpen`/`waveInClose` 探测、真实开录即取消释放测试与真实 worker 全链路 WAV 注入验证弥补除「人声主观听写」外的可验项。merge 门禁（canonical 规范 sha256 复核、Report、ROADMAP/Design 已验证范围、归档与链接、受控清理自有 scratch 并保护 `plan-027/auto-forge` 与用户 `DEBTS.md`）留归 merge 执行。
