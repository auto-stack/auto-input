# Windows 输入法续作与隔离验证 · 2026-12-26

本次从 `D:/autostack/auto-input` 的 `main`、`4d39ac4` 继续。Git 仅列出该工作树。PLAN-020 的旧原型分支 `codex/plan-020-prototype` 保留在 `1ac7a5c`。没有切换用户档案、安装输入法、断网或启动讲述人。本文是阶段记录，正式复审和归档仍待条件满足。

## 个人编程词汇 · [PLAN-029](../plans/029-windows-programming-vocabulary.md)

针对[第 2 轮复审](../reviews/029-windows-programming-vocabulary.md)的修正在 `347f55b` 和 `5c2511b`。Windows x64 Debug，MSVC、Ninja、两路编译，增量构建 15.615 s，宿主助手 1.190 s。复用了本地既有管理工具，未构建 Release。测试使用暂存 Rime、独立 TEMP、临时设置与用户目录。本机证据根为 `D:/autostack/plan-artifacts/plan-029/auto-input/resume/`。

| 运行 | 所测内容 | 结果 |
|---|---|---|
| `test1`、`test2` | `run-plan029.ps1 -SkipLegacy`，各 23.597 / 22.646 s | 16 组原生用例各 798 个断言全部通过。WinForms 就绪失败，两次均已撤销临时注册。记事本和后续选择未运行 |
| `nonUI1` | `run-plan029.ps1 -SkipHost`，280.197 s | 管理工具新增英文词条时返回部署忙，导致 4 项关联失败 |
| `nonUI2` | 同一套二进制，脚本修订 `5c454f7`，507.699 s | 全部非桌面检查通过。仅初始建档收到返回码 7 才允许等 1.5 秒重试一次，本次直接成功。并发拒绝测试仍核对返回码 7 与目标不变 |

`nonUI2` 逐阶段墙钟如下。夹具汇总的 83 是注册总数，实际按 `CASE` 选中 16 项。下表各项均为 0 失败。

| 阶段 | 墙钟秒 | 断言数 |
|---|---:|---:|
| 原生夹具，含准备 4.965 s、用例 6.214 s | 11.212 | 798 |
| 设置回归 | 15.110 | 42 |
| 档案备份与恢复全套 | 470.661 | 134 |
| 写入协调与所有者恢复 | 5.404 | 10 |
| 过期确认 | 4.782 | 9 |

空闲后启动的 `test2` 原生新单例耗时为管道 2759.094 ms、档案 161.444 ms、旧端 18.731 ms、契约 8.388 ms、存储 45.674 ms、学习状态 0.210 ms。冷准备 5.415 s 另计。IPC 查询、观察、确认的 p50 / p95 分别为 1.001 / 1.052、3.965 / 4.887、4.962 / 5.242 ms。未取得本轮真实宿主的逐键延迟、选词延迟或按键节省量。

原生和 WinForms 证据分别见各目录下的 `native.log`、`summary.json` 及 `host-winforms-learn.log`。上述三份二进制 SHA-256 可在对应摘要核对。WinForms 前台与 TSF 激活检查后，`ros` 加数字 1 未得到 `ROS 2`。设置了 `ImeMode.Disable` 的测试框也未收到合成字母。尚未确定事件丢失的原因，未改动其他进程或桌面设置。程序赋值和直接投递窗口消息均不算真实手输通过。

合并笔画实现后的 `fbab117` 复测见 `test3`，主检出 Debug 增量编译 37.622 s，宿主助手重新准备 0.837 s。原生 16 组 798 个断言再次全过。WinForms 仍未就绪，三轮累计收到 9 个按下事件、0 个字符事件和 0 个松开事件。事件投递有变化，无法确认原因。后续三个宿主阶段均未运行。

12:16:24 再次确认空闲后，从 `7adc9df` 运行 `test4`，总墙钟 25.938 s。原生 16 组、798 个断言全部通过，准备 6.051 s，执行 7.058 s。六个新增单例中最长为管道 2.877 s。IPC 查询、观察与确认 p95 分别为 1.774、6.663、5.644 ms。WinForms 阶段 4.140 s，前台检查有效，但三次就绪尝试按下、字符、松开计数均为 0，编排失败退出并撤销覆盖。未到达跨宿主选择及新增加的过期操作阶段。主检出 DLL 的 SHA-256 为 `58F7FFC79563550F8C18A152D9E28BEE62CCD2CE59E07A43D49318BA8B05642C`。

### 按键投递排查与验收约束

本机证据位于 `D:/autostack/plan-artifacts/plan-029/auto-input/delivery/`。12:20 和 12:23 的对照发生在锁屏前，12:25 后才出现 `LockApp` 和同会话的 `LogonUI`。锁屏能解释此后未运行的阶段，无法解释此前的丢键。

12:23:49 的 `d1.log` 记录了 4 组 B 键按下与松开，探针墙钟 1.418 s，进程墙钟 1.929 s，退出 1。每次都核对前台、活动窗口、编辑框焦点和修饰键。四次专用 `WM_APP` 消息均能入队并取出，四次最近输入时间都有变化。两次 `SendInput` 各返回 2，另外两次走宿主使用的 `keybd_event`。每组等待 40 ms 后均未观察到 `QS_KEY`，继续泵消息 160 ms 后，按下、字符和松开计数仍均为 0。仅凭一次队列采样无法确定事件在哪一层消失。

**对照的局限**　旧探针只设置了编辑框的 `ImeMode.Disable`。`autoime-host.log` 和 `autoime.log` 显示两个诊断进程都加载了已安装的 TSF DLL，连接到常用档案的共享引擎。未观察到测试文字上屏或词库写入。该对照不能排除输入法影响，也不足以归因到任何第三方程序。未停用其他应用、切换输入配置或更改系统键盘设置。

**后续修正**　`10c599d`、`3c603f2`、`f8393b9` 在独立探针建窗前调用 [ImmDisableIME](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immdisableime) 限定到当前线程，另设临时档案与设置路径。若已加载 `autoime_ime.dll`、无法隔离、丢焦或已有待处理键，停止发送。探针和正式编排检查桌面可用性。正式宿主仍加载被测 DLL，使用同一隔离档案和真实逐键输入。候选窗仅在 Debug 暴露非文本的首槽按下标志和页面版本，过期释放用例同时核对新页版本、正文、选区、焦点和三个词条计数。短轮询按请求时间泵消息，各阶段仍按含准备和清理的 10 秒墙钟验收。

| 本机记录 | 命令或范围 | 结果 |
|---|---|---|
| `click2.log` | x64 Debug 增量构建 2.135 s，宿主助手 0.695 s，七组定向夹具进程 0.052 s | 120 个断言，零失败。候选窗绘制和点击 13.860 ms，七组合计 25.186 ms |
| `native2/summary.json` | `3c603f2` 上运行 `run-plan029.ps1 -SkipHost -SkipLegacy`，进程 12.866 s，冷准备 5.565 s，用例 6.462 s | 16 组，798 个断言，零失败。六个词库单例按管道、档案、旧端、契约、存储、学习状态依次为 2893.222、161.933、19.760、9.249、49.822、0.268 ms。并行构建期间仅作功能检查 |
| `guard-check.log`、`wait-unit.log` | `f8393b9` 只改测试脚本，助手重新准备 0.934 s。核对源文件、助手和三份二进制哈希 | 二进制与 `native2` 相同。三份脚本解析和五个模拟页等待检查均通过，耗时 1.364 s。建窗前线程隔离返回成功，未加载 AutoInput，桌面不可用。未发送按键 |

下一次在解锁且可独占前台时，用新的 `pwsh -NoProfile -File windows/ime/tests/test-key-delivery.ps1` 进程对照，核对 `autoInputLoaded=False` 和按键计数。若无法隔离，单独记录探针无效。机器空闲后在新输出目录运行正式编排，顺序为 WinForms 收词、记事本选词并收词、WinForms 选词、WinForms 过期释放。只有真实宿主结果能用于 AC-01、AC-03、AC-05 和 F-09。完成独立复审和归档前暂缓接入 PLAN-030。

## 离线快查 · [PLAN-028](../plans/028-windows-autolookup-and-ai-query.md)

`a341e62` 修正独立安装时默认发现顺序。原生 8 项 140 个断言，含代理路径、选区、契约、过期页、未就绪、失焦、分段提交及快捷键，全部通过。总墙钟 13.092 s，其中冷准备 7.991 s，最长单例 5.015 s。Python 契约 57 个断言全部通过，进程 0.078 s。原始证据为 `D:/autostack/plan-artifacts/plan-028/auto-input/resume/check.log` 和 `contract.log`。本轮未重跑历史联合面板，旧的 087 隔离安装目录缺少安装描述与代理。T-04 的真实知识库授权、网页和带引用 AI 服务仍待上游，未替换为模拟来源。

## 离线笔画 · [PLAN-020](../plans/020-windows-offline-stroke-panel.md)

`0d65568` 实现笔画面板和测试。原型的协议值 1 仍拒绝接收，符号保留值 2，笔画使用值 3。用户仅授权隔离验证，未进行安装和实际断网。本机证据根为 `D:/autostack/plan-artifacts/plan-020/auto-input/`。实际候选窗口的 `WM_PRINTCLIENT` 图像在 `preview.png` 与各次原生输出的 `stroke-panel.bmp`，不含桌面内容。

- `edit1.log` 在并发部署时通过功能断言，耗时 26.408 s，超过 10 s。
- `native1` 在其他仓仍构建时执行功能验证。16 个选中用例共 689 个断言、0 失败。面板 25.338 ms，编辑 3546.812 ms。隔离编辑器核对「甲凹乙」、光标位置、重复确认、失焦、改选区、撤销权限、拒写与同页点击。原始学习备份在确认前后均为 0 行，普通拼音确认「你好」后恰有 1 行。暂存资源、异常资源及管道往返均通过。独立学习对照功能通过，冷准备在内的总墙钟 11.287 s 超过门槛，编排按失败退出。
- `recheck` 在相同的冷部署流程中再次通过 689 个原生断言和学习记录核对，学习对照耗时 13.241 s，编排按超时退出。定位到三个阶段分别冷部署同一套数据。
- `471bbd2` 使原生夹具和独立学习对照分别从本轮全新部署的空档案复制。目的目录必须全新，学习对照仍核对原始备份 0 → 1 → 1、每行内容完全一致及所有者退出。原独立冷启动模式保留。没有调整超时阈值。新编排 `compiled1` 总墙钟 19.368 s，独立准备 10.332 s，16 项原生 689 个断言全过。编辑 2.711 s，学习对照含复制、启动、三次快照与关闭共 1.929 s，暂存资源、异常输入和管道往返分别 0.583、0.076 和 1.359 s。退出码 0，临时目录均已清理。其他仓仍在编译，此轮只计功能验证。
- `ui2` 与 `np1` 使用主检出 Debug 构建，分别启动 WinForms 和独立记事本。WinForms 三次就绪尝试时前台检查有效，键按下、字符和松开事件计数均为 0。记事本也未得到 `ROS 2`。两端均在进入面板前退出，已撤销临时注册和停止隔离引擎。记事本的关闭快捷键同样未生效，按新进程身份和唯一空白文档名核对后关闭。后续 `fbab117` 增加了就绪失败时对独立窗口的清理。

第二轮记事本 `np2` 就绪失败后窗口显示修改标记。核对该隔离文档内容为空后关闭。两次测试的隔离 owner 都已停止，临时注册均撤销。两次清理后共剩下三份构建文件和一份空白测试文档，位于 `D:/autostack/plan-artifacts/plan-029/auto-input/resume/scratch/`。本机自动审批策略拒绝了后续清理命令。编排改为先等 owner 退出再清理，并把目录清理状态记入摘要。

12 月 26 日 11:57–12:11 先后两次等待全机空闲，共取得 201 次占用样本，未出现可启动计时复测的连续空闲窗口。见 `plan-020/auto-input/occupancy.log`。第三轮等待 199.329 s 后，12:15:43 和 12:15:47 连续两次确认空闲。见 `occupancy-final.log`。

从 `7adc9df` 启动 `run-plan020.ps1 -Scope Native` 空闲复测，`native2/summary.json` 记录通过。整套墙钟 19.357 s，公共冷部署 10.596 s 单列。16 个原生用例 689 个断言零失败，面板 73.845 ms，含学习库备份与正控的编辑用例 3.148 s。独立学习对照 1.653 s，暂存资源 0.515 s，异常输入 0.091 s，管道 1.527 s。各受限单例均在 10 s 内。引擎实际写入学习行数顺序仍为 0、0、1，暂存目录与隔离档案均已移除。此结论仅覆盖 V-02 的隔离范围。

12:16 复核没有临时 CLSID 覆盖，两个测试记事本进程均已退出，没有残留隔离 owner。

## 复验顺序

在本仓根目录准备 x64 Debug 构建。选择新的独立输出目录，避免覆盖旧证据。先运行 `windows/ime/tests/prepare-host-helper.ps1`。PLAN-029 使用 `run-plan029.ps1` 一次编排原生、档案与四个连续桌面阶段。PLAN-020 使用 `run-plan020.ps1 -Scope Native`、`-Scope WinForms`、`-Scope Notepad` 串行验证。脚本均位于 `windows/ime/tests`。若桌面就绪失败，停止该组真实输入。按用户安排，安装和实际断网单独约定，PLAN-013 保持延后，PLAN-030 等 029 正式交付。

## 原生单例记录

各行均为真实输出的成功用例，单位为毫秒。共用的冷准备单列在上文，各组单独执行。020 数据来自 `native2`。

| 运行 | CASE | 耗时 |
|---|---|---:|
| 029 test2 | `sensitive_unready` | 0.014 |
| 029 test2 | `english_prefix_lookup` | 0.138 |
| 029 test2 | `english_initials_records` | 0.060 |
| 029 test2 | `english_phrase_profile` | 41.805 |
| 029 test2 | `english_phrase_manager` | 60.775 |
| 029 test2 | `english_owner_candidates` | 869.543 |
| 029 test2 | `programming_vocabulary_owner_pipe` | 2759.094 |
| 029 test2 | `programming_vocabulary_profile` | 161.444 |
| 029 test2 | `programming_vocabulary_legacy_gate` | 18.731 |
| 029 test2 | `programming_vocabulary_contract` | 8.388 |
| 029 test2 | `programming_vocabulary_store` | 45.674 |
| 029 test2 | `vocabulary_learning_state` | 0.210 |
| 029 test2 | `user_settings_store` | 62.867 |
| 029 test2 | `tsf_segment_commit` | 623.230 |
| 029 test2 | `settings_window_load_error` | 79.536 |
| 029 test2 | `settings_owner_pipe` | 1600.438 |
| 028 | `stale_focus` | 0.026 |
| 028 | `shortcuts` | 0.000 |
| 028 | `sensitive_unready` | 0.002 |
| 028 | `tsf_segment_commit` | 5015.192 |
| 028 | `lookup_selection` | 0.239 |
| 028 | `lookup_contract` | 12.786 |
| 028 | `lookup_bridge` | 0.194 |
| 028 | `lookup_stale` | 0.015 |
| 020 | `repeated_test` | 0.035 |
| 020 | `stale_focus` | 0.008 |
| 020 | `shortcuts` | 0.001 |
| 020 | `sensitive_unready` | 0.003 |
| 020 | `emoji_conversion` | 0.050 |
| 020 | `emoji_panel_catalog_keys` | 165.045 |
| 020 | `candidate_layout_wrap_narrow` | 0.063 |
| 020 | `candidate_click_version` | 0.000 |
| 020 | `candidate_metrics_dpi` | 0.024 |
| 020 | `candidate_window_render_click` | 53.038 |
| 020 | `stroke_panel` | 73.845 |
| 020 | `stroke_edit` | 3148.249 |
| 020 | `symbol_panel_catalog_keys` | 10.929 |
| 020 | `symbol_panel_window_render_click` | 27.911 |
| 020 | `programmer_mode_punctuation` | 0.260 |
| 020 | `tsf_segment_commit` | 725.571 |
