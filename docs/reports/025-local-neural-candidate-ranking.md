# PLAN-025 本地神经候选重排与上下文预测 交付报告

2026-12-24，PLAN-025（`plan_revision: 2`，T-01–T-04 4/4）在 AutoInput `main` 主检出（`D:/autostack/auto-input`）交付归档，交付性质 `completion_kind: delivered`。**两端均交付默认关闭的本地神经候选重排基础设施与身份/学习合同，但按冻结收益门结论均不建议启用神经重排（保持默认关闭）。**

- [归档计划（含逐项 work/review/merge 记录）](../plans/archived/025-local-neural-candidate-ranking.md) · [正式 Review（含 `review_scope: final` pass 与内部复审历史）](../reviews/025-local-neural-candidate-ranking.md)
- 规范增量：SD-01 [长句与语法规范](../specs/autoime/sentence-models.md)（PLAN-025 增量 §1–§8） · SD-02 [分段选择与学习规范](../specs/autoime/segment-selection-learning.md)（PLAN-025 增量） · [智能输入设计](../design/09-intelligent-input.md) · [产品路线](../ROADMAP.md)
- [仓内折叠证据包索引（45 个数据文件：37 逐字副本 + 8 派生摘要，另有 manifest.json）](../plans/evidence/025/manifest.json)

## 1. 交付范围与提交身份

| 身份 | 提交 / 值 |
|---|---|
| `base_commit` | `324af9c8a9699768021e837b32a57079bb6e219d` |
| 模型与选型集冻结 | 进入 `executing` 冻结 `2e6ea51`、独立选型集 `d7eb81a`、锁定 `selected_model="25m"` `1539958` |
| 初始实现与线协议修复 | `369b0a7`、`443c7be`、`1cf75fb` |
| 最终产品 C++/Lua `code_commit` | `ccb02a2f4295babf5d6dadb838a1e15c9b9194e1`（Round 1 修复 cycle 1；自 `ccb02a2` 起产品 C++/Lua 零改动） |
| 测试断言收紧 / `test_evidence_commit` | `feef0b4`（仅测试断言收紧，产品二进制哈希不变）/ `cba4bff9915bb4a5091c14e6d1bc2eb3d407410f`（含最终宿主脚本与 45 文件证据） |
| `reviewed_commit` | `9ecb88355e0ef49e553db5d806e895d80c6feead`（final review `outcome: pass`，0 阻断 findings） |
| `review_landing_commit`（documentation-only） | `64dbe39ce78619ef37f30d48c817160d6fbc5e49`（此后仅路线/设计/报告/归档/债务台账链接与清理回执等文档变更，实现与二进制未变） |

依赖、模型与二进制身份：

- Windows librime `1.13.1`（Weasel 0.17.4，`rime.dll` SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`），方案 `autoime_pinyin` 未改名；Linux 为 WSL2 `Ubuntu-22.04` + Nix `librime 1.16.1` 与 `rime-data`。
- 模型锁定水杉 `rerank-v2` `25m`：`rerank-8x448.ort` 30,834,960 B，SHA-256 `827D9ECAE4FDFB8AC06D15FBCEF827705A55F72EA5E39C96F805F2F1350EE58F`（`shared/resources/neural-model.json` 清单 `selected_model="25m"`，`margin_nats_per_char=0.0`，`redistribute_in_installer=false`）。ONNX Runtime 1.22.0 动态加载（DLL SHA-256 `579B636403983254346A5C1D80BD28F1519CD1E284CD204F8D4FF41F8D711559`）。模型与 ORT 不入 git 与安装包；缺失/摘要/尺寸不符拒绝加载并记 `missing`/`corrupt`，不回退冒充启用。
- 正式二进制 SHA-256 自 `ccb02a2` 起全程不变并与 `manifest.identities.binary_sha256` 一致：`autoime_engine.exe` `60980B0D067047FBFE3A4F2A395F6E19AFAB69B25BCA406593E62A28212BCEFC`、`autoime_deploy.exe` `D5CD0DE4F0B34702A2B3002CDD55BF20DCA9C2157FEAAD9517C17E30D14E8D73`、`rime_probe.exe` `3C3BB9D69BB36BF2004BC5D76FBB260E8A28B2A2D9A9D6CBF7095317C2D709B8`、`rime_shared_probe.exe` `57120D92D0C7358A5506853D13D1D0F47EB14922D223D683C1C2104958829C81`、`lua/autoime_segment.lua` `6C54D231E9987B2BBEF3AD6241E1149A4FA5A596576C5F4A89F294834C271996`；宿主用 staged `autoime_ime.dll` 为 `CD4393A68BBD85E2460BC6587DDF7A832D084B5364417033D13EB74F21B39DA3`。

交付内容（详见归档 Plan 与 SD-01/SD-02）：

- **候选池与身份（T-01 / SD-01）**：所有者侧跨页只读枚举完整覆盖候选，池宽 `pool_width=20`、原始扫描上限 `max_scan=200`，记录 `abs_index`、来源 `genuine_type`、规范 `reading`、`learned_count`、`end_pos`、`version` 等身份。区分锚定/保护项（个人显式词库 `autoime_personal/`、项目术语 `autoime_terms/`、已有学习贡献 `learned_count>=0`、表来源/英文别名、单字、含 ASCII 字母数字、不可识别来源）与可移位项；整池保护态（`segment_local`、英文模式、空输入等）不启用重排。选择经 `version + abs_index + end_pos + text + genuine_text + reading` 复核后调全局菜单选择，绝不按界面显示下标调用页内选择。原 024 `sentence` 阶段保留用于 `hist_match` 复核。
- **本地打分、重排视图与预算门（T-02 / SD-01）**：`core/` 可选 ONNX 打分适配（`intra_op_num_threads=1`、纯 CPU、`timeout_ms=50` 打分返回丢弃超时预算）与上下文缓存。仅当非整池保护、首选信任（`!leader_trusted`）且可移位候选 ≥2 时才重排，锚定项位置不动；结果绑定会话、`version`、上下文代次等。超过首帧预算 `100ms` 的晚到结果降为独立建议位 `kSuggestionOnly`（不占当前数字键、不改已显示键位），预热达标返回 `kReady` 视图且不重复附建议行。预测建议仅由显式 `F6` 采用。
- **选择、学习、忘记与失效（T-03 / SD-02）**：视图、数字、空格、Enter、鼠标点击与忘记全部映射回原生身份（按原词 `select_candidate(abs_index)` 或受保护的定位），同形异源候选按身份区分；宿主写入失败不学习并失效视图，未选邻居计数不变。切焦、撤销、继续输入、翻页、F2、文档切换、跨服务或乱序响应均使旧视图/任务失效；`kReady` 视图不含重复建议项，`ForgetNeuralSlot` 按渲染行数 `native_display_count_` 判定建议行槽位（修掉 Round 1 `F-01` 误忘隐藏 `view[display_n]` 的缺陷）。协议新增能力位 `kCapabilityNeuralRank`（协议版本号保持 `3`），旧端无能力位时客户端返回 `kUnsupported` 且零新 IPC 字节，保持正常拼音。
- **Linux / Fcitx5 对应路径**：共享核心与 Linux 引擎实现本地与 UDS 池枚举、身份选词、上下文/任务代次隔离和预测门控接口；Fcitx5 路由与状态机通过单测/集成测试覆盖（Fcitx5 `is_pred` 预测采用分支未接生产供给，已如实列为未动态覆盖边界）。

兼容保护：TSF CLSID `{02E1E367-4389-429E-B13C-483EB5555D37}` 与 Profile GUID、安装器 AppId、Rime 方案名与数据格式、用户数据根与既有持久化设置格式全部保持不变；默认关闭。Program Files 安装版与用户默认档案全程未改写（安装版 DLL SHA-256 `085B69BABC2088835B7A0447B5CDC2AFDC09D79E272BFFE44DEE6D78A84EB9A9` 全程不变，当前安装版默认 owner 存活）。

## 2. 验收结果（AC-01–AC-03）与复审过程

### AC-01（V-01）A/B/C/D 可复跑与基线/保护/回退 — PASS

- Windows 正式矩阵经 `run-plan025.ps1` 硬门控在 `ccb02a2` 产品代码全过，`hist_match=true`：024 历史口径复核主 17 首选/前五 `12→13`、全冷 `text_rank=1` `28→29`、前五 `30→31` 完全一致。冷档 A/B/C/D 目标入池 `30/31/30/31`，主 17 例 `rerankable` 全 0（完整覆盖池仅 1 项 `sentence`）；C 对 A、D 对 B 主 17 首选/前五净增均为 0、误改 0；保护样本冷/学习新增失败均为 0；目标盲、C 原生池=A/D=B、本地池=远端 `pool-remote` 采集不变量全 True。
- 提交政策分列：原生 `Play` 在 A/B 冷与学习均 `39/39`、确认总和 `64→57`；统一 `neural-commit` 槽位 0 身份选词政策冷 A/C=28、B/D=29，学习 A/C=29、B/D=30，`selected_failures=0`，逐例复制+探针+清理最大 `6.081s`（原生 commit 最大 `4.167s`）。缺包/回退 5 模式 C=A、D=B 原页保持；异步 owner `timeout`/`corrupt` 故障 `poll_status` 分别为 5/7 且页不变。`Boundary` 168 例 `all_clean=true`（最大 2.3583s），N3/N4 不变量（副本清理、退格重输、无自动提交、空格一次提交无残留、分词 Esc）全过。
- 单列 `gongshi` 同码上下文对照：已提交上下文对 `gongshi` 有一定区分，但无上文 `gongshi` 存在把原生首选「公式」误改为「公室」的实测记录；因此不能作为启用依据。B/D 的 `.gram` 加载在 Windows 日志与 Linux 35/35 映射核验通过（A 为 0）。
- Linux 四组同样可复跑且目标盲/保护/回退/采集不变量全过，主 17 首选/前五 13→13（净 0），legacy 复核 13→13/13→13，主用户学习库 `autoime_user.userdb` 学习计数冷 `-1` 与学习后 `1/3/2` 已精确验证（两个个人侧表模板编译问题见 §4，四组含 A 一致出现，不影响组间差分）。§6 指定 Linux `ctest -R "linux_corpus_test|linux_uds_probe|linux_fcitx5"` 4/4 通过（102.67s），`linux_neural_test` 6.36s 通过。

### AC-02（V-02）身份绑定、学习与忘记/补偿/预测零学习 — PASS

- `neural_rank_identity`（51 项含预算检查）与 `neural_rank_stale`（65 项）覆盖同形异源 `MapSlot` 区分、非不动点互换下点击/空格/数字/Enter 精确身份提交一次、`abs_index>=page_size` 跨页视图点击与 `page_no>0` 选低位全局下标、忘记绑定精确原词（含建议行下标不误忘隐藏项、预测建议拒绝忘记）、切页/F2/失焦/文档切焦/跨服务/乱序 supersede 与 F6 视图按键等状态失效隔离。
- 学习补偿与预测零学习经关闭 owner 后本地只读磁盘级 `LearnedCommitCount` 核对：点击目标与失败重试目标 `-1→1` 恰好一次、失败写入目标与两个未选邻居严格不变；预测 F6 采用前后磁盘 `userdb` 计数 `-1→-1` 不变，重复/旧版本/宿主拒写不重写；首次冷加载落 `kSuggestionOnly`、预热 `kReady` 且 `!neural_has_sug_`；旧端无能力位 6 个新 op 本地 `kUnsupported` 且 0 新 IPC 字节。Linux `linux_neural_test` 覆盖跨会话 Poll 拒绝、跨页选词、4MB 上下文裁剪与 `pinyin_match` 正反例。
- 真实双宿主四组物理键 smoke 补充证明：在真实 `notepad.exe --multiInst` 与真实 WinForms 进程中，`ros`→`ROS 2` 专属激活、`nihao`+空格→`你好` 一次、`zcbh`+数字 1→`长句保护短语` 保护短语不变、上文种子提交后 `gongshi` 数字/鼠标点击提交一次干净中文、Esc 恢复打字前原文且候选窗关闭，在 `neural=on`（owner 加载 `onnxruntime.dll`）与 `off`（未加载）下均无回归。宿主口径与 PLAN-026 相同：临时 HKCU CLSID 覆盖指向 staged 同构建 Debug DLL，不替换 Program Files 安装版 DLL。

### AC-03（V-03）延迟内存、回退、无网络与生成式预测 — PASS（结论为两端保持默认关闭、不建议启用）

- **普通输入无网络与晚到隔离**：开启增强运行期 TCP/UDP 网络连接采样最大值均为 0；首帧超过 100ms 预算落 `kSuggestionOnly` 且不改当前显示键位，晚到/旧版本结果丢弃。
- **Windows 按键往返（`rime_shared_probe` 预热 key→snapshot IPC，n=200×3 轮/组）**：正式合规批次两批 24/24 轮 P95 全 ≤8.937ms（第 1 批 P95：A `6.241/6.855/6.216`、B `5.633/6.078/8.515`、C `5.937/6.886/6.875`、D `5.943/6.197/6.145`ms），编译器计数全 0（正式通过轮经 `d0d55e3` 门控脚本 `latency-ac03-gate.json` 全 true，`identity_head=ccb02a2`）。争用批次保留：轮 1 B3 `17.590ms` / C1 `18.873ms`、轮 2 B2 `10.492ms` 原样披露于折叠证据。补充 `warm_key` 本地最大 P95 ≤9.754ms，远程 B/D 有 `11.392/11.423ms`（SD-01 已如实注明其为辅助参考非门控项）。
- **owner 异步建议端到端与上下文**：正式轮冷首请求端到端 `1212.908ms` 正确落 `kSuggestionOnly`（`poll_status=9`）；预热 `kReady` e2e P50/P95 `38.303/42.720ms`（≤100ms，30/30 `kReady`），安静补充轮 e2e P95 `18.823ms`；上下文清空+追加 P95 `6.046ms`。
- **内存与 Linux UDS**：Windows 本地活跃打分池进程均值 WS 增量 C−A `+80.117MB`、D−B `+80.477MB`（≤25m 预算 160MB），所有者键路径峰值增量 `-1.601MB`/`-0.516MB`；Linux UDS 往返 P95（A/C 各三轮）A `0.575/0.613/0.558ms`、C `0.505/0.492/0.668ms`（≤15ms），`VmRSS` 均值增量 C−A `+77.649MB`、D−B `+77.646MB`（≤192MB）。
- **D 对 C 收益与总成本**：Windows 语法叠加在 `neural` 已默认关闭基础上主 17 仅 `ls-disable-option` 净 +1（相对 024 B 对 A 同幅），需加载约 385MB 的 `.gram`（`384,967,724` B）并使本地池进程均值 WS 再增 `+17.740MB`；Linux 语法模型在现有词库基线上对主集无额外收益（净 0），而 D 相对 C `VmRSS` 增加 `+340.736MB`。两端均无综合启用理由。
- **停顿生成预测（CT2 INT8）离线结论（SD-01 §7）**：模型加载约 `189ms`、RSS 增加约 `240MB`，beam1 延迟 P50 `44.6ms` / P95 `85.8ms`；同码词去重后新增预测为 0；原池缺失的 5 例经冻结门控生成 5 条建议命中 4 个目标，但 `ls-container-build` 生成了精确拼音核对也无法拦截的同音错词「配置容器径向加速变异」（`径向` vs `镜像`），保护输入预测为 0。结论：不建议集成默认链路；交付二进制不链接 CT2，生产路径无定时器供给预测（`OfferNeuralPrediction` 仅保留门控与建议位接口）。
- **分平台启用结论**：**Windows 与 Linux 均保持默认关闭且不建议启用神经重排**（冻结主集首选净增 0 未达启用必要条件，且无上文 `gongshi` 有误改首选证据；`sentence-models` 与出厂配置默认均不设增强）。

### 测试纪律、复跑耗时与复审过程

- 复审过程：内部 Round 1（`internal`，`needs_fix`，`reviewed_commit=db1c197`）提出 `F-01`–`F-03` 与 `N-01`–`N-08`，Repair cycle 1 在 `ccb02a2` 修复并经测试验证（过程中亦修掉 `vi` 指针失效生命周期与测试误学首选触发 `leader_trusted` 两处测试问题）；Round 2 内部聚焦复审（`980e9b4` + `feef0b4` 测试 oracle 收紧）评 `internal pass`（明确未授 final pass）。锁屏与外部输入过滤解除后补全前台与双宿主证据，随后正式最终复审（`review_scope: final`）由独立只读 `explore` 子代理 `agent-9`（延续同一独立上下文）评审，给出 **`outcome: pass`（0 blocking findings）**，绑定 `reviewed_commit=9ecb883`；主会话在 `9ecb883` 上独立做定向动态复跑全过，非阻塞注记 N-1–N-5 已在 Review 与 merge 中闭环。

| 范围（均含清理；准备单列） | Work 最终实测 | Final review 主会话独立复跑（`reviewed_commit=9ecb883`） |
|---|---|---|
| `neural_rank_identity`（51 项） | 两轮 `CASE` 6.603s / 6.472s（0 失败） | `CASE` **5.863352s**（独立进程墙钟 6.3865s，0 失败） |
| `neural_rank_stale`（65 项） | 两轮 `CASE` 5.498s / 5.829s（0 失败） | `CASE` **4.789139s**（独立进程墙钟 5.3022s，0 失败） |
| §6 点名 `tsf_segment_commit` / `candidate_click_version` / `stale_focus` | 1.219s 等全过（0 失败） | `0.693487s` / `0.000009s` / `0.000018s`（0 失败） |
| 前台 `ai_actions` / `ai_commit`（既有前台用例补跑） | `CASE` 4.406859s / 4.692663s（合计 316 checks，0 失败） | `CASE` 4.220897s / 3.726154s（合计 316 checks，0 失败；批进程墙钟 8.3964s） |
| 宿主 WinForms `neural=on`（11 checks） | `NATIVE_CASE` 5557.337ms / `NATIVE_TOTAL` 6448.880ms / 外层 wrapper 7049ms，0 失败；Prepare `deploy_ms` 5557.3ms 单列 | `NATIVE_CASE` 5539.148ms / `NATIVE_TOTAL` 6503.385ms / 外层 wrapper 7133.9ms，0 失败 |
| 宿主 WinForms `neural=off`（11 checks） | `NATIVE_CASE` 5701.038ms / `NATIVE_TOTAL` 6608.221ms / 外层 7204.5ms，0 失败；`deploy_ms` 6062.3ms 单列 | `NATIVE_CASE` 5533.592ms / `NATIVE_TOTAL` 6490.828ms / 外层 7112.0ms，0 失败 |
| 宿主 Notepad `neural=on`（8 checks） | `NATIVE_CASE` 4238.689ms / `NATIVE_TOTAL` 5273.300ms / 外层 5861.2ms，0 失败；`deploy_ms` 6413ms 单列 | `NATIVE_CASE` 4281.339ms / `NATIVE_TOTAL` 5345.118ms / 外层 5974.6ms，0 失败 |
| 宿主 Notepad `neural=off`（8 checks） | `NATIVE_CASE` 4220.078ms / `NATIVE_TOTAL` 5270.659ms / 外层 5864.4ms，0 失败；`deploy_ms` 5813.8ms 单列 | `NATIVE_CASE` 4188.440ms / `NATIVE_TOTAL` 5220.243ms / 外层 5825.7ms，0 失败 |

- 上表复跑前后编译器计数（`cl`/`link`/`rustc`/`cargo`）均为 `0`（复用预编二进制，无测试体内编译 C#：C# 辅助 `HostAccept.dll` 在 `Prepare` 显式预编并记录哈希）。`--neural-owner-lat` 属显式离线测量步骤（正式墙钟 ~21s）已单列说明；多例回放套件进程总 `total_ms`（如 `12.10s`）非单用例口径，符合 026 先例。
- **透明保留的中间失败/争用与外部阻塞记录（不删不改写历史）**：
  - 既有非神经 `segment_pipe_binding` 全部 `0` 失败，外部并发负载下两批 `CASE ms` 达 `10.0409s` / `10.7322s`，同代码干净批次 `7.7865s`；多批原始日志均折叠保留，新增用例规则 `<10s` 不受影响。
  - `chain-receipt.log` 保留多次链运行，含 20:34 一次脚本变量未初始化导致 Latency `RC=1` 的中间失败；正式 Latency 通过门控以独立的 `win-latency-run-receipt.json`（`latency_exit_code=0`）与 `latency-ac03-gate.json`（`lat_ok=true`）为准。
  - 旧版宿主脚本在 21:53–22:04 解锁窗口及后续尝试的失败记录属于脚本准备/环境问题（`Prepare` 单一 owner 未带 `AUTOIME_NEURAL_ENABLE=1`、Notepad 未 `--multiInst`、固定盲等未等 250ms `PollNeural` 定时器、Notepad `TextPattern` 含内联拼音串导致 Esc 参考值错误）；修复仅改测试脚本，产品代码自 `ccb02a2` 未动。失败尝试的日志以改名前缀保留在 scratch 直至 merge 删除，不混入 `host-*` 折叠证据。
  - 工作站曾多次自动/外部锁屏（`LockApp`/`LogonUI`），并在外部桌面自动化期间出现低级钩子过滤 `LLKHF_INJECTED` 合成输入（`SendInput` 返回成功但光标不动）。本计划全程未绕过锁屏或外部输入过滤，锁屏时拒输退出码 3，待外部过滤解除后才完成真实物理键测试。

## 3. 折叠证据与规范增量

- 折叠证据：`docs/plans/evidence/025/` 共 **45 个数据文件**（37 个逐字副本 + 8 个派生摘要），另加 `manifest.json`。`.gitattributes`（`docs/plans/evidence/025/** -text`）保证 git blob、工作副本与源文件逐字节一致；37 个逐字文件哈希与 `manifest.json` 记录 100% 相符（在 `reviewed_commit` 与 review landing 中已核验）。`manifest.json` 的 `identities.reviewed_commit`（`9ecb883…`）与 `review_landing_commit`（`64dbe39…`）在归档提交中以最小 JSON 字段编辑回填，未重跑归约器，其余 45 个文件 blob 未变。
- SD-01（`docs/specs/autoime/sentence-models.md` PLAN-025 增量 §1–§8）与 SD-02（`docs/specs/autoime/segment-selection-learning.md` 重排视图选择绑定增量）均已存在于 `main` 规范正文；`supersedes_spec_components` 指向这两个文件，`new_spec_components: []`、`touched_goals: []`。

## 4. 未验范围、债务边界与清理边界

1. Linux Fcitx5 真实桌面会话手工逐键 UI 与 Fcitx5 `is_pred` 预测采用分支未动态执行（未接生产预测供给）；SD-02 已明文披露。共享视图模型、Fcitx5 路由与 UDS 集成测试已覆盖相关代码路径。
2. Linux Nix librime 1.16.1 全新档案下 `autoime_personal` 与 `autoime_user_terms` 侧表模板在 A/B/C/D 四组一致报 `table.cc invalid metadata` / `failed to compile` 与 `Error loading table`（A 未开神经亦同）；这两个侧表词条自身 Linux 召回未验证（主 `autoime_user` 学习库计数已精确验证）。按 AGENTS.md 已作为已知兼容债务新增登记于 `docs/plans/DEBTS.md`（条目 `AUTOIME-LINUX-PERSONAL-TERMS-SIDETABLE`；`DEBTS.md` 顶部用户两个未提交新条目保留未提交、未纳入本计划提交）。
3. 离线停顿预测批量拼音初筛用 `pypinyin` 正字法近似，不替代引擎核对（引擎内精确 `pinyin_match` 已由 TSF 与 Linux 正反例覆盖）。
4. 因冻结收益门未过，两端默认关闭且不建议启用，启用态日常推广体验未做验证。
5. 宿主「安装版记事本/WinForms」口径：运行真实系统 `notepad.exe` 与 WinForms 进程加载 staged 同构建 Debug DLL（临时 HKCU 覆盖），未改写 Program Files 安装目录 DLL。`DEBTS.md` 中原指向活动目录的 PLAN-025 链接已随归档改为指向 `archived/025-local-neural-candidate-ranking.md`。

归档检查点回执见[归档计划 §9](../plans/archived/025-local-neural-candidate-ranking.md)。merge 已执行受保护清理：删除 `D:/autostack/plan-artifacts/plan-025/` 下全部 6 个本计划自有子目录（8,568 文件 / 2,664,633,223 字节，含下载暂存的模型与 ORT；保留无关既存 `auto-forge/` 与父目录）及 `%TEMP%` 中 2 个无进程引用的测试档案目录（`autoime-host-user-*` 为 0）；删除 WSL `/home/visus/plan-025`（258 文件 / 636,126,942 字节）。retention 注册表中 `auto-input-plan-025-lockapp-hold` 持有已释放并标记 `deleted-at-merge (no holds)`，无遗留本计划未解决持有项。最终环境复核：HKCU CLSID 覆盖不存在、Program Files 安装版 DLL 哈希未变、安装版默认 owner 正常存活、用户 `DEBTS.md` 未提交改动完整保留。
