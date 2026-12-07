---
plan_id: PLAN-021
status: archived
feature_name: Linux 共享引擎、核心抽取与 Nix Flake 构建
author: [Antigravity]
created_at: 2026-12-07
updated_at: 2026-12-07
plan_revision: 1
current_step: 6
total_steps: 6
supersedes_spec_components: []
new_spec_components: [docs/specs/autoime/linux-shared-engine.md]
touched_goals: []
---

# PLAN-021 Linux 共享引擎、核心抽取与 Nix Flake 构建

## 0. 变更摘要

依据 [Design 08](../../design/08-auto-input-linux.md) 落实 Linux Phase L1：从现有 Windows C++17 源码抽取平台无关核心库 `core/`，在 Linux 实现基于 Unix Domain Socket 的单实例共享引擎 `autoime-engine` 与部署工具 `autoime-deploy`，以 `flake.nix` 对齐 Aunix 锁定 `nixpkgs`（`cd4ea8d57de1`，`librime 1.16.1` + `rime-data 0.38.20231116`），通过全部共享拼音/学习语料与双进程探针验证，并保证 Windows 零回归。

## 1. 目标

在 Linux（WSL `Ubuntu-22.04` Nix 环境，对齐 Aunix NixOS 26.05 锁定依赖）上交付可独立构建、测试并通过共享语料的 AutoInput 共享引擎所有者：

- 每用户/每数据根单实例 `autoime-engine`，通过权限 `0600` 的 Unix Domain Socket 与 `flock` 锁保证唯一可写词库所有权；
- 完整复用 `shared/resources/`（`autoime_pinyin`、`lua/autoime_segment.lua`、术语/英文/个人词表模板）与 `settings.ini` 语义；
- 通过 `shared/tests/` 核心语料与双进程学习探针；
- 通过 `flake.nix` 产出 `autoinput-engine` 与 `checks`，且 Windows 端 `windows\ime\build.cmd` 与定向夹具保持零回归。

**非目标**：本计划不实现 Fcitx 5 插件、不引入 Wayland 候选窗、不修改 `auto-os-distro` 或 VMware 虚拟机。上述前端与实机试用归 [PLAN-022](../022-linux-fcitx5-addon-and-aunix-trial.md)。

## 2. 架构方案

将 `windows/engine/` 与 `windows/ime/` 中与 Win32/TSF 无关的协议、设置、部署、离线查询及 Rime 会话逻辑抽离为平台无关静态库 `core/`（`autoime_core`），通过薄抽象接口隔离传输层（命名管道 vs UDS）、文件锁（Mutex vs `flock`）与 Rime 加载方式（动态 `rime.dll` + UTF-16 vs 静态/动态链接 `librime.so` + UTF-8）。Linux 端由 `linux/engine/` 提供 `autoime-engine` 与 `autoime-deploy`，根目录 `flake.nix` 锁定与 Aunix 一致的 `nixpkgs` 并提供可复现构建与校验。

## 3. 技术栈

C++17、CMake、POSIX Unix Domain Socket / `flock`、Nix 2.35.3（WSL `Ubuntu-22.04`）、Aunix 锁定 `nixpkgs` `cd4ea8d57de1`（`librime 1.16.1` 含 `librime-lua`、`rime-data 0.38.20231116`）、Windows MSVC 回归基线。

## 4. 需求分析与背景调查

- 主检出基线 `cedd7b0`（PLAN-019 r3 已合入归档）。
- 已在 WSL `Ubuntu-22.04`（Nix 2.35.3）实测 `E:/AutoOS/src/auto-os-distro/flake.lock` 对应的 `nixpkgs`：`librime 1.16.1` 默认包含 `librime-lua`、`librime-octagram`、`opencc`、`leveldb`、`marisa`、`yaml-cpp`、`boost`、`glog`；`rime-data` 版本为 `0.38.20231116`。
- Windows 侧不变量：TSF CLSID / Profile GUID、安装器 AppId、`\\.\pipe\autoime-engine-*`、`%LOCALAPPDATA%\AutoIME\`、`windows\ime\build.cmd` 及现有夹具契约均不得破坏。
- 共享语料清单：`shared/tests/` 下 `cases.json`、`pinyin-quality.json`、`en-admission.json`、`word-sentence-quality.json`、`segment-selection.json`、`single-letter-ranking.json`、`user-terms.json`、`personal-lexicon.json`。

## 5. 详细设计

- **核心抽取（`core/`）**：
  - `protocol.h`：保留 24 字节 `Header`（`kMagic = 0x41494D45`、`kProtocolVersion = 3`）与全部 `Op` 枚举，将 Windows 管道/互斥前缀放到平台配置段。
  - `user_settings.{h,cpp}`：抽离 `<windows.h>`，平台路径与文件时间戳分别实现 Win32 与 POSIX 版本；保持 `version=1`、`programmer_mode=1` 默认值与 `generation` 递增。
  - `deployment.{h,cpp}`：抽离资源目录遍历、内容哈希、原子发布与回退逻辑，保留用户可编辑模板缺失才复制规则。
  - `rime_engine.{h,cpp}` & `offline_lookup.{h,cpp}`：分离传输后端（`IEngineTransport`：Win32 Pipe / POSIX UDS）与 UTF-8/UTF-16 转换边界，使 Linux 端直接使用原生 UTF-8 与 `librime.so`。
- **Linux 共享引擎（`linux/engine/`）**：
  - XDG 路径：`AUTOIME_USER_DATA_DIR`（默认 `${XDG_DATA_HOME:-~/.local/share}/auto-input/rime`）、`AUTOIME_SETTINGS_FILE`（默认 `${XDG_CONFIG_HOME:-~/.config}/auto-input/settings.ini`）、`AUTOIME_RESOURCES_DIR`、`AUTOIME_RIME_SHARED_DATA_DIR`、`AUTOIME_RUNTIME_DIR`（默认 `${XDG_RUNTIME_DIR}/auto-input/`，回退 `/tmp/auto-input-<uid>/`，权限 `0700`）。
  - UDS 通信：`engine.sock` / `engine-<instance>.sock`（权限 `0600`）与 `flock` 锁文件 `engine[-<instance>].lock`；空闲 10 分钟先 finalize 用户库再退出；`Op::kOpenUi` 明确返回 `ok=0`。
  - `autoime-deploy`：支持命令行部署、状态检查与重部署转发（命中运行中所有者时经 UDS `kDeploy` 转发）。
- **Nix Flake（`flake.nix`）**：
  - 锁定或跟随 `x86_64-linux` nixpkgs（兼容 Aunix 锁定源），导出 `packages.x86_64-linux.autoinput-engine`、`devShells.x86_64-linux.default` 与 `checks.x86_64-linux.engine-tests`。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | docs/specs/autoime/linux-shared-engine.md | 记录 Linux XDG 路径、UDS/flock 单实例契约、协议兼容边界及部署规则 | 为 L2 Fcitx 5 插件与 Aunix 集成提供稳定契约 | AC-01–AC-04 |

## 6. 测试设计

| ID | AC | 工作入口与可观察结果 |
|---|---|---|
| V-01 | AC-01 | Linux 核心单测：在隔离 XDG 临时目录验证 `settings.ini` 缺省/原子写/非法字段保留、`deployment` 首次部署/哈希跳过/坏方案回退/用户模板保留、`offline_lookup` 201 分类。 |
| V-02 | AC-02 | `librime 1.16.1` 语料回归：Linux 夹具重放 `shared/tests/` 核心语料（`cases.json`、`pinyin-quality.json`、`en-admission.json`、`word-sentence-quality.json`、`segment-selection.json`、`single-letter-ranking.json`），记录并核对任何 1.13.1 → 1.16.1 差异。 |
| V-03 | AC-03 | Linux 双进程 UDS 共享所有者探针：验证 `flock` 单实例守卫、`0600` socket 权限、两客户端双向学习立即可见、取消不学习、`Forget` 撤销、所有者被杀后直通与重连、隔离档案互不串扰、预热 P95 < 10 ms、日志无正文载荷。 |
| V-04 | AC-04 | WSL Nix 下 `nix build .#autoinput-engine` 与 `nix flake check` 通过；Windows 侧 `windows\ime\build.cmd` + 定向 `autoime_fixture.exe` 与 `autoime_offline_lookup_fixture.exe` 零回归通过。 |

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | `core/` 零 `<windows.h>` 依赖并完成抽取，V-01 隔离单测全通过。 |
| AC-02 | work | V-02 在 `librime 1.16.1` + `rime-data 0.38.20231116` 下完成全量核心语料回放与核对。 |
| AC-03 | work | V-03 双进程 UDS 探针全部通过，权限/隔离/性能与无载荷日志符合合同。 |
| AC-04 | work | V-04 Nix 构建校验与 Windows 既有回归双端全绿；SD-01 规范落地。 |
| AC-05 | review / merge | 独立复审通过后 `--ff-only` 合入 `main`，计划归档，工作树清理完成。 |

## 8. 执行步骤

- [x] T-01 抽取跨平台核心库 `core/` 并确认 Windows 零回归
  - owner_stage: work。重构 `protocol.h`、`user_settings`、`deployment`、`offline_lookup` 与 `rime_engine` 的平台边界，接入 `windows/ime/CMakeLists.txt` 并跑通 Windows 构建与定向夹具。对应 AC-01、AC-04。
- [x] T-02 实现 Linux 共享引擎 `autoime-engine`（UDS / `flock` / XDG）与 `autoime-deploy`
  - owner_stage: work。依赖 T-01。完成 POSIX UDS 服务端/客户端传输、单实例锁、XDG 路径、空闲退出与 CLI 部署工具。对应 AC-01、AC-03。
- [x] T-03 实现 Linux 回归夹具与双进程 UDS 共享探针，完成 `librime 1.16.1` 语料校准
  - owner_stage: work。依赖 T-02。执行 V-01、V-02、V-03 并记录完整测试与版本对照结果。对应 AC-01–AC-03。
- [x] T-04 编写 `flake.nix`（`autoinput-engine` + `checks`），完成 Nix 构建校验、Windows 双端回归与 SD-01 规范
  - owner_stage: work。依赖 T-03。执行 V-04 并新增 `docs/specs/autoime/linux-shared-engine.md`。对应 AC-04。
- [x] T-05 独立复审
  - owner_stage: review。核查 `core/` 边界、权限/安全、无临时 workaround、双端实测证据与 SD-01 一致性。对应 AC-05。
- [x] T-06 合入 `main`、核验与归档清理
  - owner_stage: merge。合入 `main`、更新 `ROADMAP.md` 与设计状态、归档本计划并清理工作树 `D:/autostack/.wt/input-021/auto-input`。对应 AC-05。

## 9. 复审记录

stage: merge | plan_id: PLAN-021 | plan_revision: r1 | task_ids: T-06 | acceptance_ids: AC-05 | outcome: pass

- 已 `--ff-only` 合入 `main`（`5c2503e`、`9653660`），归档至 `docs/plans/archived/021-linux-shared-engine-and-nix-flake.md`，同步更新 `docs/ROADMAP.md` 与 `docs/design/08-auto-input-linux.md`，清理工作树 `D:/autostack/.wt/input-021/auto-input` 与分支 `codex/plan-021-dev`。

stage: review | plan_id: PLAN-021 | plan_revision: r1 | task_ids: T-05 | acceptance_ids: AC-04 | outcome: pass | commit: 9653660

- 核对 `core/` 在非 Windows 路径零 `<windows.h>` 依赖、`git diff --check 5da38de..HEAD` 无缺陷、无临时 workaround、双端实测证据与 `docs/specs/autoime/linux-shared-engine.md` 一致。

stage: work | plan_id: PLAN-021 | plan_revision: r1 | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-04 | outcome: pass | commit: 9653660

- WSL Nix（锁定 `nixpkgs cd4ea8d57de1`，`librime 1.16.1`、`rime-data 0.38.20231116`、GCC 15.3.0）：
  - `nix flake check`：`100% tests passed, 0 tests failed out of 3`（`linux_core_test` 0.07s、`linux_uds_probe` 9.32s、`linux_corpus_test` 101.23s）；
  - `nix build .#autoinput-engine`：`/nix/store/nbrkgia3szsjwc6j5cdfp4869f6sks1b-autoinput-engine-0.3.18`；
  - `autoime-deploy --local` 冒烟：`via=local ok=1 fallback=0 disabled=0 schema=autoime_pinyin version=r9ab9726fd9633efa`。
- Windows Release 回归（`windows\ime\build.cmd`，`MultiThreaded`）：
  - `autoime_fixture.exe`（10 组定向）：`64 cases, 334 checks, 0 failures, total_ms=199.241`；
  - `autoime_offline_lookup_fixture.exe`：`installed PASS`（6328 ms）、`failures PASS`（9359 ms）。

stage: new | plan_id: PLAN-021 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-06 | acceptance_ids: AC-01–AC-05

拟用实施工作树 `D:/autostack/.wt/input-021/auto-input`，分支 `codex/plan-021-dev`（基线 `cedd7b0` 之后）。

## 10. 待澄清事项

- 无。`librime 1.16.1` + `rime-data 0.38.20231116` 与 Windows 数据的基线差异（`autoime_en/initial_quality: 1.0`、上游 `essay.txt` 不含「李顯」「若蘭」）已校准并记录在 `docs/specs/autoime/linux-shared-engine.md`。
