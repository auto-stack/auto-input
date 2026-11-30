---
plan_id: PLAN-001
status: archived
feature_name: AutoInput Windows x64 ACE AV librime 探针
author: [Codex]
created_at: 2026-11-26
updated_at: 2026-11-30
plan_revision: 1
current_step: 5
total_steps: 5
supersedes_spec_components: []
new_spec_components: [docs/specs/autoime/ace-av-librime-probe.md]
touched_goals: []
---

# PLAN-001 AutoInput Windows x64 ACE AV librime 探针

## 0. 变更摘要

在 Windows x64 下交付可复现的独立探针。ACE AV 执行 Auto 回放代码，通过薄 C provider 调用发行清单锁定的真实 librime 1.13.1。探针在隔离词库验证输入、候选、提交、资源释放和重开后的学习结果，为后续替换共享引擎所有者提供依据。 [Windows 优先设计](../../design/auto-input-native-integration.md)

## 1. 目标

交付一个薄 C provider、一个由 ACE AV 执行的 Auto 探针，以及可选单例的回放入口。执行结果能追溯到实际装载的 x64 DLL、Rime 资源、ACE 快照与隔离档案。保留现有 C++ 探针作为差分对照，预期文本和学习判据由现行规范及固定用例给出。

本期范围为本仓的探针、准备脚本、回放和探针使用规范。现有系统输入法仍使用已交付的 C++ TSF DLL 与共享引擎。AutoOS Windows 桌面直连由 [AutoOS PLAN-080](../../../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md) 负责，沿现有 C++ 引擎 v1 协议开工。生产所有者替换、系统安装、TSF 注册、桌面集成与 Linux/macOS 适配各有后续阶段。

## 2. 架构方案

```text
回放输入与断言 → Auto 探针源码 → ACE AV 运行入口
                                 → 受检 C provider → rime_get_api → 锁定 librime
                               ← UTF-8 快照/提交/状态 ← 原生资源由 provider 释放
```

Auto 驱动键序列和会话，比较候选、提交与重开后的结果。C provider 管理 DLL、原生会话和调用线程，封装函数表、缓冲与对象释放。准备入口复用已交付的 ACE C provider 路径以及随包资源锁定清单。回放入口只运行已经准备好的产物。

## 3. 技术栈

Windows 11 x64、MSVC x64 C ABI、当前 ACE AV、librime 1.13.1、`autoime_pinyin` 和版本锁定的共享资源。AutoLang 依次按 `AUTO_LANG_ROOT`、兄弟检出、主检出解析。实现与复审顺序使用 `D:/autostack/auto-input` 独立 clone 的 `main`。原始证据放 `D:/autostack/plan-artifacts/plan-001-auto-input/`。回放使用合成数据。

## 4. 需求分析与背景调查

用户要求新建第一阶段计划，并明确把 AutoOS 桌面路线单独立项。本次登记和文档验证在对应主检出完成。产品实现进入 work 后开展。

2026-11-30 用户授权在 AutoInput 独立仓继续完成 PLAN-001，包含实现、复核与归档。按该仓约定在独立 clone 的 `main` 顺序执行。

| 来源 | 已观察事实 |
|---|---|
| AutoInput `f8b192f747a4133d7e054c98f15081a5cf2ebc14` | 现有探针与资源固定在这条设计基线上。 `windows/installer/bundle-manifest.json` 锁定 `rime.dll` 及共享数据，DLL SHA-256 为 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`。执行时重新绑定实际基线与全部材料。 |
| [Windows 日用规范](../../specs/autoime/windows-daily-use.md)与[拼音质量规范](../../specs/autoime/pinyin-quality.md) | 空档案用于自然召回，独立学习档案用于名次变化及重开验证。现有 C++ 探针的 `t12_learning_persist` 已定义 `lixian` →「李显」的对照。 |
| [英文准入语料](../../../shared/tests/en-admission.json) | `ctl-nihao` 锁定「你好」，`en-SQ-explicit` 锁定「SQLite」，`en-s-single` 锁定「是」首选及「SQLite」整表缺席。大写输入使用大写 keysym 与 Shift 修饰。 |
| AutoLang `8fd9a357ee5911d76f50fed3f595fdfe92823835` | 已有显式准备的 C provider、AV 真实调用和有界输出缓冲。librime 的函数表和实际资源行为由本期探针核验。 [ACE C FFI 规范](https://github.com/auto-stack/auto-lang/blob/master/docs/specs/ace-migration/m2-host.md) |
| [librime 1.13.1 API 实现](https://github.com/rime/librime/blob/1.13.1/src/rime_api_impl.h) | `get_commit` 读取后清空原生待提交文本，读取容量的重试需要由封装保留同一份结果。`get_context` 的预编辑偏移来自 UTF-8 字节位置。 [组合偏移实现](https://github.com/rime/librime/blob/1.13.1/src/rime/composition.cc) |

## 5. 详细设计

### C ABI 和所有权

显式绑定绝对 DLL 路径和已核对的共享数据，初始化时检查 `rime_get_api`、表大小和必需操作。最小操作包括初始化及维护、建销会话、处理按键、读取预编辑和候选、翻页、选词、取提交、清空和关闭。通过不透明句柄、定宽标量、显式状态及有界输出传输数据，原生指针及 `RimeApi` 结构留在 provider 内。资源获取与 `free_context`、`free_commit`、`free_status` 成对。关闭时释放会话，完成 librime 收尾后才能卸载。旧句柄在关闭或重开后失效。

预编辑文本、候选及提交复制为 UTF-8，由 Auto 持有。光标和选区为显式 UTF-8 字节偏移，验证边界后才能转换成 Windows UTF-16 单元。候选附页号、页内顺序、标签和高亮。容量查询或缓冲不足保留同一份待提交结果。首次成功取出后再次读取返回空。T-01 在现有 AV C provider 的可用帧内确定容量、单位和状态映射，将合法边界与超限回放写入执行记录。准备条件缺失、引擎初始化失败、句柄失效、容量不足和无待提交分别有可辨识结果。若现有 ABI 无法承载一个必要操作，记录已走通的真实调用、缺口与最小依赖后返回复议，禁止使用伪造结果冒充 AV 穿过 C ABI。

### 档案与准备

准备阶段复用 [资源锁定清单](../../../windows/installer/bundle-manifest.json) 和 [stage-engine.ps1](../../../windows/installer/stage-engine.ps1) 的来源校验。显式提供新测试根和经核对的资源目录。质量档从空用户目录初始化，学习档和未选词对照档各自独立。规范化实际路径，拒绝日常 `%LOCALAPPDATA%\AutoIME\rime`、其别名和指向档案外的重解析点。在初始化 DLL 前拒绝无效用户根，环境变量或注册表不能接管用户目录。清理只处理本次创建并通过目录边界检查的产物。

拟新增 `windows/av-probe/`（C provider、Auto 源与显式准备、运行脚本）及 `shared/tests/ace-av-librime.json`（独立行为回放）。T-01 固定 CLI 形态和依赖身份，T-03 提供按用例 ID 运行的入口。后续实现可复用等价、已交付的准备命令。

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | `docs/specs/autoime/ace-av-librime-probe.md` | 记录已验证的 Windows x64 AV 调用边界、隔离要求、准备及回放入口 | 向后续所有者迁移交付可重复取证的稳定基线 | AC-01–06 |

本期验证既有行为，不改变日用产品目标或规范中的排序合同，因此未关联新目标 ID。

## 6. 测试设计

以下为拟定用例，尚未执行。T-01 提供真实 ABI 烟测，T-02 提供会话与输出入口，T-03 接入完整回放。准备阶段刻录源码、绑定、provider、DLL、资源哈希和工具链身份；执行阶段报告每例断言、退出状态、实际耗时及资源释放结果。用独立脚本先准备 Debug 产物，测试中不构建。新增每例含自身准备、进程和清理控制在 10 秒以内，显式准备阶段另记时。

| 用例 | 入口与设置 | 可观察判据 | AC |
|---|---|---|---|
| V-01 真实库准入 | Auto 探针经 AV 装入已锁定 provider 和真实 x64 DLL，和缺库或改动哈希的材料对照 | 正例输出实际模块路径、版本、哈希和来自 `autoime_pinyin` 的候选。反例起不出会话，退出码非零且指出准备或 ABI 失败 | AC-01 |
| V-02 空档回放 | 案例选择入口，独立空用户档，沿用三条准入语料 | `nihao` 首选并提交「你好」，`SQ` 显式触发并提交「SQLite」，小写 `s` 的首选为「是」且整表无「SQLite」 | AC-02 |
| V-03 双会话与取消 | 同一所有者交错操作 A、B。A 输入 `nihao`，B 输入 `SQ` | A 的清空只影响 A 并且无提交，B 仍保有原候选与组合。销毁 A 后旧句柄拒绝，B 可以继续提交 | AC-02/03 |
| V-04 容量与单次提交 | 真选词后使用不足容量、足量、再次读取的顺序，另测关闭后的旧句柄 | 小容量得到明确状态且仍可取原文，足量结果是唯一一次提交，再取为空，关闭后无残留会话 | AC-03 |
| V-05 多字节预编辑 | 真 librime 产生带多字节前缀或软光标的预编辑，另有合成 `你😀ha` 边界对照 | 用独立字节切片验证真实的光标与选区。合成样本字节偏移 7 映射为 UTF-16 位置 3，跨字节中间位置明确拒绝 | AC-04 |
| V-06 学习重开 | 学习档与只查看和取消的对照档分别在 `lixian` 测基线。三次实际选择「李显」，正常关闭，再启动引擎读取 | 学习档候选名次比基线提高，对照档名次不变。每次确认都有对应提交文本，收据显示实际读取的是重开的同一学习档 | AC-05 |
| V-07 路径和恢复 | 用测试根内有效子目录对照日常根、别名或越界路径，另在异常退出后用正常档重开 | 违规根在 DLL 初始化前拒绝。隔离档关闭后可重新打开，探针不留下持有该档案的进程 | AC-05 |

V-06 覆盖同一学习档案关闭后重新打开的生命周期。Windows TSF 的编辑失败与学习补偿、生产多进程 IPC 和端到端 P95 归后续计划。

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 证明 Auto 源经过 ACE AV、真实 C provider 和锁定 DLL 完成一次 Rime 结果读取。源码、工具链、provider、DLL 和资源身份可复核。 |
| AC-02 | work | V-02、V-03 证明候选、提交、清空和双会话隔离。用同批锁定资源运行现有 C++ 探针作对应行为对照，并记录偏差来源。 |
| AC-03 | work | V-03、V-04 证明句柄失效、缓冲不足恢复和提交只消费一次。获取与释放序列可由正常与错误退出的证据复核。 |
| AC-04 | work | V-05 证明真实多字节预编辑位置和独立偏移换算断言，能够识别把字节误当码点的实现。 |
| AC-05 | work | V-06、V-07 证明隔离档案、重开学习、取消对照及可靠关闭，运行过程使用显式的测试档案身份。 |
| AC-06 | review | 独立复核冻结提交的真实调用链、正反例、单例耗时和 SD-01，能够用文档入口从新准备结果复验。 |

## 8. 执行步骤

实现前在可用的任务面板登记任务 ID。T-01 可直接开始，两个仓的计划互相链接但无实现依赖。

- [x] T-01 证明 AV 真实调用链
  - owner_stage=work。依 §4 锁定材料，运行准备后真实调用和缺库对照，记录候选输出、实际 ABI 帧和容量。AC-01。
- [x] T-02 实现会话与快照
  - owner_stage=work。依赖 T-01。实现 Auto 驱动、C 封装、缓冲和关闭行为，用目标回放做 V-03–05。AC-02–04。
- [x] T-03 建立隔离词库回放
  - owner_stage=work。依赖 T-02。落盘回放和显式准备、运行命令，加入 V-02、V-06、V-07 与 C++ 同材料对照。AC-02/05。
- [x] T-04 固定证据与规范草案
  - owner_stage=work。依赖 T-01–03。冻结产物来源，运行定向 oracle，记录每例时间并提交工作结果和 SD-01 草案。AC-01–05。
- [x] T-05 独立复核探针交付
  - owner_stage=review。依赖 T-04。在同一 clone 做独立复核，绑定提交、依赖哈希与实际回放。AC-06。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-001 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–05 | acceptance: AC-01–06

计划阶段完成合同和链接核对。产品探针及回放待执行。

### 2026-11-30 T-01 首次实测

stage: work | repository: auto-input | plan_id: PLAN-001 | plan_revision: 1 | outcome: partial | next: T-01 capability boundary | tasks: T-01 | acceptance: AC-01 partial

从 AutoInput `09ffaa2` 开始，使用 AutoLang `97a31b99aa3de84988f905010fd22068b135c7dd` 的准备工具和 Windows x64 AV worker。 [版本探针](../../../windows/av-probe/t01/run.ps1) 在 Auto 源中调用 `use.c autoime_rime_info` 的 `rime_version`。C provider 加载显式路径的 DLL，经 `rime_get_api` 检查表中 `get_version`，读取版本并释放模块。没有初始化用户档案。

| 检查 | 结果 |
|---|---|
| 锁定 DLL | `C:/Program Files/AutoIME/rime.dll`，SHA-256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`，与安装包清单匹配。 |
| `Version` | Auto 返回 `11301`，即真实库的 `1.13.1`。进程总用时 0.557 s，`Version.log`。 |
| `MissingDll` | Auto 得到 DLL 加载失败状态 `-2`，无搜索回退，进程总用时 0.486 s，`MissingDll.log`。 |
| C 结果缓冲对照 | 通用准备器成功构建带 `(ViewText, OutBytes)` 的 DLL。常规 `language-source-run-v1` 在调用前返回 `foreign.unsupported-shape`。原始 `outbytes-ordinary-av.json` 记录 admission 失败。 |

准备工具 SHA-256 `BDB1E7A9F79D48ECC35E07129ED6D1ED263D88E1381A6248ECAB7CBBD15F8631`，运行 worker `CD5CCC3820E925F74918C95C5762D0C25FD9976DB829B945F6CA1A43CDDE162B`，版本探针 provider `C96A4EB98860DF5DFC0B6D810D2A14B87DAAD44F226DB66F7108162EEBF40FF2`。原始证据位于 `D:/autostack/plan-artifacts/plan-001-auto-input/`。

复验入口（PowerShell 7，在 AutoInput 根执行）

```powershell
$out = 'D:/autostack/plan-artifacts/plan-001-auto-input'
pwsh -NoProfile -File windows/av-probe/t01/run.ps1 -Prepare -Artifacts $out
pwsh -NoProfile -File windows/av-probe/t01/run.ps1 -Case Version -Artifacts $out
pwsh -NoProfile -File windows/av-probe/t01/run.ps1 -Case MissingDll -Artifacts $out
```

准备入口消费 AutoLang `experimental/ace` 已构建的 `prepare_foreign` 示例。可从该目录使用 `cargo build --locked -p ace-aac-bridge --example prepare_foreign` 准备工具，用 `cargo build --locked -p ace-av --bin av-worker` 准备运行器。测试每次启动独立 AV worker，构建和 C provider 准备单独执行。

### 2026-11-30 完整隔离回放

stage: work | repository: auto-input | plan_id: PLAN-001 | plan_revision: 1 | outcome: pass | checkout: D:/autostack/auto-input | branch: main | base_commit: 42702ce9fd12474b49b3b3ec944c0f29754e4534 | code_commit: 461c1495dc86c6dc45009d9b8a06d79fe6f5fd98 | auto_lang: cf81a500148268c78eb7c1c841332814310b5960 | tasks: T-01–04 | acceptance: AC-01–05 pass | next: review T-05

专用宿主复用 ACE 的 `compile_foreign_program` 和 `execute_foreign_program`，把已准入 C 签名绑定到现有 AV 受检缓冲。常规装载器拒绝 `(ViewText, OutBytes)` 的边界仍适用。C 负责 DLL、会话和上下文释放，Auto 执行按键并检查实际候选、提交、偏移与重开结果。计划目标与验收条件沿用修订 1。

冻结回放命令 `pwsh -NoProfile -File windows/av-probe/run.ps1 -Case <ID> -Artifacts <准备目录>`。显式 `-Prepare` 在 Debug 构建宿主和 C++ 对照，编译 C provider，校验 15 件发行材料，部署基线词库。准备阶段进程总耗时 23.073 秒。下表为每次 `pwsh` 进程的总耗时，含复制隔离档案、子进程及清理。三个负例的预期退出码为 2，其余为 0。

| AC | 用例及实测断言 | 总耗时（秒） |
|---|---|---:|
| 01 | `admission` 读到真实模块路径、1.13.1、`autoime_pinyin`、首选「你好」 | 1.742 |
| 01 | `missing-dll` 返回 `-2`，没有会话 | 1.246 |
| 02 | `chinese` 首选、标签、上下翻页和提交「你好」通过 | 1.189 |
| 02 | `alias` 用大写 `SQ` 召回并提交 `SQLite` | 2.095 |
| 02 | `short` 小写 `s` 首选「是」，整表无 `SQLite` | 1.843 |
| 02/03 | `dual` 清空并销毁 A，无提交。B 的 `SQ` 组合保留并提交 `SQLite` | 1.712 |
| 03 | `capacity` 查询需要 6 字节，2 字节缓冲返回 `-5` 且未发布。足量恰好取一次 | 1.849 |
| 04 | `offsets` 真库「你‘hao」的字节位置 `9,6,9` 独立切片为 UTF-16 `5,2,5`。合成 `你😀ha` 偏移 7 得到 3，跨字节中间位置被拒绝 | 1.560 |
| 05 | `learning` 「李显」实际提交三次，重开同档后排名 2 → 1，旧句柄失效 | 1.606 |
| 05 | `cancel-learning` 仅查看及取消，重开独立对照档排名 2 → 2 | 1.748 |
| 05 | `unsafe-profile` 日常档在 DLL 初始化前拒绝，状态 `-7` | 0.863 |
| 05 | `profile-escape` 越界路径在 DLL 初始化前拒绝，状态 `-7` | 1.272 |
| 05 | `recovery` 打开真实会话后以 73 提前退出，新进程用同一临时档案成功提交「你好」 | 1.834 |
| 02 | `cpp-control` 同一锁定材料和 `autoime_pinyin`，三个候选对照 3/3，部署戳匹配并跳过维护 | 1.959 |

首次冻结验证为 13/14。C++ 探针默认使用朙月简化字，`SQ` 未召回。修复提交显式绑定 `autoime_pinyin`，新增 `--require-prepared` 防止对照端在测试体里重建资源。直接对照编译 3.378 秒，已编译档案用例 0.361 秒并通过 3/3，改动构建戳的对照 0.099 秒，退出 4 且未调用维护。首次基线日志、修复记录与最终 14/14 汇总在本计划暂存区。真实确认时 librime 有 `Error translating syllable_id` 日志，候选、实际提交及重开排名断言通过。

| 冻结材料 | SHA-256 |
|---|---|
| librime DLL | `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B` |
| AV 宿主 | `B3CF29EA8893C8D24926C1296A8FE80B5553998867D3B779419895911E2A273A` |
| C provider | `7E06D298CDF847A1AA3812C4B93F60DD5F259561765B4CF9334D97884A6EDA5B` |
| C++ 对照 | `E56ACFE01AEF120925635384625961260E7088288BCF04A3AC16F32D8F7A3735` |
| 回放清单 | `2713C98D10FD23ACBEDD6FD976C6DE5613436994A51FC29D6013CE1A54207176` |
| 最终 14 例汇总 `final-frozen-summary.log` | `185E15C4C2FF623645F1A601A6431480307866B3B9C8C25E1B571AAECD518A9A` |

SD-01 写入 [Windows x64 ACE AV librime 探针](../../specs/autoime/ace-av-librime-probe.md)。按例入口、ABI 边界及隔离生命周期可从规范重现。

stage: goal | plan_id: PLAN-001 | plan_revision: 1 | round: 1 | from: work | to: review | status: execution_done | outcome: pass | checkout: D:/autostack/auto-input | commit: 461c1495dc86c6dc45009d9b8a06d79fe6f5fd98 | next: T-05

### T-05 最终复核

stage: review | repository: auto-input | plan_id: PLAN-001 | plan_revision: 1 | review_scope: final | outcome: pass | reviewed_commit: 461c1495dc86c6dc45009d9b8a06d79fe6f5fd98 | dependency: auto-lang@cf81a500148268c78eb7c1c841332814310b5960 | reviewer_limit: 本会话以冻结代码、独立重放档案及复制后修改的负例重新核对 | acceptance: AC-01–06 pass | next: merge

复核核对最终准备记录、源码和制品哈希、逐例日志及真实状态断言。按同一提交从已准备的干净基线创建新档案，执行真库准入 0.850 秒、缺库 0.664 秒、提交容量 0.717 秒、多字节偏移 0.771 秒、确认学习 0.845 秒、取消学习 0.827 秒、异常退出恢复 0.847 秒、C++ 对照 0.668 秒，均获得预期退出码与真实文本。对独立副本追加字节使 provider DLL 的摘要失配，0.046 秒内在加载前以 `foreign.artifact` 拒绝。其余六个最终用例复用上表的同一冻结提交证据。验收入口消费已准备材料，C++ 对照的改戳反例已验证无维护回退。

复核摘要 SHA-256 `8BF8413BB2929A44AAEEDFC895AFE34ED92538A625BCE9E9B50325C2CA153BD5`。SD-01 在 `docs/specs/autoime/ace-av-librime-probe.md`，SHA-256 `37FA7F622EC0EAAC15D1482550008269B6164B68767A916586D2417A6744B275`，与落地命令、ABI 与隔离语义相符。

stage: goal | plan_id: PLAN-001 | plan_revision: 1 | round: 2 | from: review | to: merge | status: reviewed | outcome: pass | checkout: D:/autostack/auto-input | commit: 461c1495dc86c6dc45009d9b8a06d79fe6f5fd98 | next: canonical verification and archive

stage: merge | repository: auto-input | plan_id: PLAN-001 | plan_revision: 1 | completion_kind: delivered | checkpoint: archived | delivery_commit: 461c1495dc86c6dc45009d9b8a06d79fe6f5fd98 | review_commit: 9e97eb7aecca5de56d2494b51b3815b36673cc7d | archive: docs/plans/archived/001-windows-ace-av-librime-probe.md

交付和规范在独立仓 `main` 的线性历史中。探针交付的规范 SHA-256 已核对。复用同一提交的 14 例最终回放及 T-05 新档案复核。产品安装、TSF 注册和 AutoOS 宿主集成由相应计划处理。AutoOS `89a0c85` 已将 PLAN-080 交叉链接指向本归档。

stage: merge | plan_id: PLAN-001 | plan_revision: 1 | checkpoint: cleaned | outcome: pass | archive_commit: 2525d26be5d9831d87569c23cc6b170966292387 | final_gate: 14/14 + T-05 pass

本案使用独立主检出。归档证据已汇总，核对准确归属与重解析边界后，将 `D:/autostack/plan-artifacts/plan-001-auto-input/` 暂存范围移入 Windows 回收站，复查原路径不存在，并更新本计划的本地保留登记。日常构建缓存沿仓库入口维护。

stage: goal | plan_id: PLAN-001 | plan_revision: 1 | round: 3 | from: merge | to: done | status: archived | outcome: pass | checkout: D:/autostack/auto-input | commit: 2525d26be5d9831d87569c23cc6b170966292387 | next: done

## 10. 待澄清事项

探针的实施、复核与归档完成。Windows 系统输入法的生产所有者替换另行立项。
