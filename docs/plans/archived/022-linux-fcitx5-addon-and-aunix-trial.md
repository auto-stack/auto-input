---
plan_id: PLAN-022
status: completed
feature_name: Linux Fcitx 5 插件与 Aunix COSMIC 实机试用
author: [Antigravity]
created_at: 2026-12-07
updated_at: 2026-12-08
plan_revision: 1
current_step: 6
total_steps: 6
supersedes_spec_components: []
new_spec_components: [docs/specs/autoime/linux-fcitx5-cosmic.md]
touched_goals: []
---

# PLAN-022 Linux Fcitx 5 插件与 Aunix COSMIC 实机试用

## 0. 变更摘要

依据 [Design 08](../design/08-auto-input-linux.md) 落实 Linux Phase L2（前置依赖 [PLAN-021](021-linux-shared-engine-and-nix-flake.md) 合入 `main`）：实现 Fcitx 5 插件 `fcitx5-autoinput`、扩展 `flake.nix` 输出 `nixosModules.autoinput`，并在 **Aunix**（`E:/AutoOS/src/auto-os-distro`，NixOS 26.05 + COSMIC Wayland）VMware 虚拟机中完成集成安装与实机试用验收。

## 1. 目标

让普通用户在 Aunix COSMIC Wayland 桌面开箱使用 AutoInput 中文拼音（全拼、简拼、混输、程序员模式、中英文切换与跨应用共享学习），并严格验证密码框直通与 COSMIC 锁屏解锁安全：

- 实现 Fcitx 5 `InputMethodEngineV2` 插件 `libautoinput.so` 与注册配置，复用 Fcitx 5 原生 Wayland 候选窗；
- 通过 UDS 连接 `autoime-engine`，支持按需拉起、空闲退出后重连及所有者异常时的透明按键直通；
- 在 `flake.nix` 提供 `packages.x86_64-linux.fcitx5-autoinput`、`packages.x86_64-linux.autoinput` 与 `nixosModules.autoinput`；
- 接入 Aunix（`auto-os-distro`）并在 VMware 虚拟机通过 `nixos-rebuild switch` 实机验收。

**非目标**：本计划不开发 Wayland 自绘候选窗、不包含 Linux 个人词库图形管理器/设置界面、不包含 `.aipb` 跨平台备份恢复或 Linux 端 F2/F4 独立面板（归 L3 后续计划）。

## 2. 架构方案

`linux/fcitx5/` 实现薄的 Fcitx 5 前端适配层，负责将 Fcitx 5 `KeyEvent`（XKB keysym / `KeyStates`）映射为共享按键路由语义、处理单击 `Shift` 切中英、维护每个 `InputContext` 对应的远端引擎会话与焦点代次、发布预编辑和候选列表至 Fcitx 5 `InputPanel`，并在 `commitString` 后回报引擎 `kConfirm`（或取消清理）。`nixosModules.autoinput` 通过 NixOS 26.05 `i18n.inputMethod.fcitx5` 挂载插件、包内资源路径与 COSMIC Wayland 环境变量。

## 3. 技术栈

C++17、Fcitx 5 `5.1.19`（`Fcitx5Core` / `Fcitx5Utils` / `InputMethodEngineV2`）、XKB keysym、NixOS 26.05 Flake（`i18n.inputMethod.fcitx5`、`waylandFrontend = true`）、COSMIC（Wayland / Smithay）、VMware Workstation Aunix 实机环境。

## 4. 需求分析与背景调查

- **前置依赖**：[PLAN-021](021-linux-shared-engine-and-nix-flake.md) 交付的 `core/`、`autoime-engine`、`autoime-deploy` 与 `flake.nix` 基础输出。
- **Aunix 现状**：`E:/AutoOS/src/auto-os-distro/modules/desktop-cosmic.nix` 已启用 `cosmic`、`cosmic-greeter`、`noto-fonts-cjk-sans` 与 `noto-fonts-color-emoji`，目前尚未配置输入法模块；NixOS 26.05 `i18n.inputMethod.fcitx5` 实测提供 `addons` 与 `waylandFrontend` 选项。
- **锁屏关联债务**：`auto-os` 债务台账 `OS-LINUX-COSMIC-LOCK-INPUT` 要求桌面输入与锁屏密码解锁保持正常、不得残留 Wayland 键盘 grab、不得误启 Orca。

## 5. 详细设计

- **Fcitx 5 插件（`linux/fcitx5/`）**：
  - 注册插件 `autoinput.conf.in` 与输入法描述 `autoinput-pinyin.conf.in`；
  - XKB 路由对齐 Windows 规则：单击 `Shift` 切中英（组合与重复不误切）；程序员模式默认开启，中文空闲 `/ ? - _ [ ] { } \ | < >` 放行宿主、`auto/shell` 原样、`--` 提供 `——` 候选；可见候选页数字键直接走 `kSelect`；`Tab` 局部分词；`Ctrl`/`Alt`/`Super` 快捷键放行；
  - `CapabilityFlag::Password` / `CapabilityFlag::Sensitive` 强制直通，不建会话、不写学习、不弹候选；
  - 失焦 / `reset` 清理预编辑且不发送确认学习；所有者未就绪或断开时透明放行，下次按键重连。
- **Flake 与 NixOS 模块**：
  - `packages.x86_64-linux.fcitx5-autoinput`、`packages.x86_64-linux.autoinput`（组合引擎与插件）；
  - `nixosModules.autoinput`：配置 `i18n.inputMethod.enable = true`、`type = "fcitx5"`、`fcitx5.waylandFrontend = true`、`fcitx5.addons = [ fcitx5-autoinput ]`，并注入默认资源与共享数据环境变量。
- **Aunix 集成（试验范围）**：
  - 在 `auto-os-distro` 独立工作树/分支接入 `auto-input` flake input 与 `modules/input-method.nix`，不破坏已有 ISO/VM 备份。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | docs/specs/autoime/linux-fcitx5-cosmic.md | 记录 Fcitx 5 按键路由、候选发布、敏感字段直通、Aunix 模块接入与锁屏守卫 | 固定 Linux 首个桌面前端合同 | AC-01–AC-04 |

## 6. 测试设计

| ID | AC | 工作入口与可观察结果 |
|---|---|---|
| V-01 | AC-01 | Linux C++ 单测：覆盖 XKB 按键路由（单击 `Shift`、重复防抖、程序员模式空闲符号、`auto/shell`、可见页数字选词、`Ctrl`/`Alt`/`Super` 放行、`Password`/`Sensitive` 直通）与无正文日志。 |
| V-02 | AC-02 | 模拟/隔离 Fcitx 5 插件集成测试：连接真实 UDS `autoime-engine`，验证会话隔离、预编辑、翻页选词、提交学习、失焦重置不学习，以及引擎被杀后按键直通与自动重连。 |
| V-03 | AC-03 | WSL Nix 下 `nix build .#autoinput`、`nix flake check` 及 `auto-os-distro` 配置求值（`check-config.sh`）全部通过。 |
| V-04 | AC-04 | VMware Aunix 实机 `nixos-rebuild switch` 后人工实测：COSMIC Terminal、COSMIC Edit、Firefox（Wayland 与 XWayland）中英文切换、全拼/简拼/混输、程序员模式、跨窗口学习、密码框直通及 COSMIC 锁屏密码解锁复验。 |

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | V-01 XKB 按键路由与敏感上下文单测全部通过。 |
| AC-02 | work | V-02 UDS 客户端生命周期与重连直通验证通过。 |
| AC-03 | work | V-03 Nix 插件包、`nixosModules.autoinput` 与 `auto-os-distro` 配置门通过。 |
| AC-04 | work | V-04 VMware Aunix 实机三宿主输入、跨窗口学习、密码直通与 COSMIC 锁屏解锁均通过；SD-01 落地。 |
| AC-05 | review / merge | 独立复审通过后分别合入/清理工作树并归档本计划。 |

## 8. 执行步骤

- [x] T-01 实现 `linux/fcitx5/` 插件骨架与 XKB 按键路由单测
  - owner_stage: work。依赖 PLAN-021 合入 `main`。完成插件注册、XKB 状态机与 V-01 单测。对应 AC-01。
- [x] T-02 对接 UDS 引擎会话、候选发布与密码/断开守卫
  - owner_stage: work。依赖 T-01。完成 `InputPanel` 发布、确认/取消学习与 V-02 集成测试。对应 AC-02。
- [x] T-03 扩展 `flake.nix` 输出 `fcitx5-autoinput` / `autoinput` 与 `nixosModules.autoinput`
  - owner_stage: work。依赖 T-02。通过 V-03 Nix 构建与配置校验。对应 AC-03。
- [x] T-04 接入 Aunix（`auto-os-distro`）并在 VMware COSMIC 实机完成安装试用与锁屏验收
  - owner_stage: work。依赖 T-03。执行 V-04 并落地 `docs/specs/autoime/linux-fcitx5-cosmic.md`。对应 AC-04。
- [x] T-05 独立复审
  - owner_stage: review。核查插件边界、锁屏/隐私守卫、无 workaround 与实机证据。对应 AC-05。
- [x] T-06 合入、同步路线与归档清理
  - owner_stage: merge。合入并归档本计划、更新 `ROADMAP.md` 与 `08-auto-input-linux.md`，清理工作树。对应 AC-05。

## 9. 复审记录

stage: new | plan_id: PLAN-022 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-06 | acceptance_ids: AC-01–AC-05

依赖 PLAN-021 合入 `main` 后再创建实施工作树。

stage: review | plan_id: PLAN-022 | plan_revision: r1 | outcome: pass | next: merge/T-06 | task_ids: T-01–T-05 | acceptance_ids: AC-01–AC-04

- **复审核查**：`git diff` 覆盖 `linux/fcitx5/`、`linux/engine/linux_rime_engine.{h,cpp}`、`linux/tests/`、`flake.nix` 与 `docs/specs/autoime/linux-fcitx5-cosmic.md`；零 `TODO`/`FIXME`/workaround/调试日志残留，Windows 端零改动、零回归。
- **V-01–V-03（WSL Nix）**：`nix flake check` 100% 通过（5/5 CTest：`linux_fcitx5_router_test`、`linux_core_test`、`linux_fcitx5_integration_test`、`linux_uds_probe`、`linux_corpus_test` + `nixos-module-eval`）；Aunix `check-config.py` 输出 `PASS`。
- **V-04（VMware Aunix 实机）**：`192.168.29.131`（NixOS 26.05 + COSMIC Wayland）`nixos-rebuild switch` 后完成三宿主、候选窗无繁体注释、顶部栏纯矢量「中」/「A」图标、程序员模式、跨窗口学习、密码框直通及 COSMIC 锁屏解锁验收。

## 10. 待澄清事项

- `nixosModules.autoinput` 在 COSMIC Wayland 下 `fcitx5` 进程自启方式（`i18n.inputMethod.fcitx5.waylandFrontend` 默认拉起 vs COSMIC 会话环境变量）需在 T-04 实机验证确认。
