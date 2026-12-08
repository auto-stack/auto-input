# AutoInput Linux 版详细设计（Aunix / COSMIC Wayland 首发）

2026-12-07 · 设计 08 · r1

本设计确立 AutoInput Linux 版的首发架构与 Aunix 实机验收边界，承接 [共用核心与平台接入设计](auto-input-native-integration.md) 与 [早期跨平台设计](cross-platform-input.md) 的 Linux 目标，保持与 [Windows 日用规范](../specs/autoime/windows-daily-use.md) 相同的词库、方案、程序员模式与个人学习语义。

## 1. 目标与锁定平台基线

首发目标为 **Aunix**（`E:/AutoOS/src/auto-os-distro`，NixOS 26.05，`x86_64-linux`）+ **COSMIC（Wayland / Smithay）**，运行于 VMware Workstation UEFI/NAT 实机环境。

2026-12-07 通过 WSL Nix 2.35.3 对 Aunix 锁定 `nixpkgs`（`cd4ea8d57de1`）实测确认以下上游组件：

| 组件 | 锁定版本 / 选项 | 实测关键细节 |
|---|---|---|
| `fcitx5` | `5.1.19` | NixOS 26.05 `i18n.inputMethod.fcitx5` 原生支持 `addons`、`waylandFrontend`、`settings`、`enableRimeData`、`ignoreUserConfig` |
| `librime` | `1.16.1` | 默认构建已内置 `librime-lua`、`librime-octagram`、`opencc`、`leveldb`、`marisa`、`yaml-cpp`、`boost`、`glog` |
| `rime-data` | `0.38.20231116` | 提供 `luna_pinyin`、`pinyin`、`essay`、`opencc/t2s.json`、`symbols.yaml` 等基础方案与数据 |

**版本差异约束**：Windows 发行基线锁定 `librime 1.13.1`（Weasel 0.17.4），Aunix 锁定 `librime 1.16.1` + `rime-data 0.38.20231116`。`autoime_pinyin`、`lua/autoime_segment.lua` 与 `shared/tests/` 全部核心语料必须在 Linux `librime 1.16.1` 下重新实测，不得假定行为零差异。

## 2. 已确认架构选型

1. **系统框架：Fcitx 5 插件路线**。实现 Fcitx 5 `InputMethodEngineV2` 插件（`fcitx5-autoinput`），经 Wayland `input-method-v2` / `text-input-v3` 与 XWayland 兼容层接入 COSMIC（Iced）、GTK、Qt 及浏览器（Firefox 等）；不选 IBus。
2. **共享引擎实现（Phase 1）：跨平台复用 C++17 `autoime_engine`**。从现有 `windows/engine/` 与 `windows/ime/` 抽取平台无关核心，以 POSIX Unix Domain Socket（UDS）替代 Windows 命名管道，继续通过 `librime` + `shared/resources/` 提供全拼、简拼、混输、程序员模式、`settings.ini` 与跨应用学习，确保与 Windows 语义 100% 同源；不阻断后续向 Auto 语言所有者的演进。
3. **候选窗 UI（Phase 1）：复用 Fcitx 5 原生 Wayland 候选窗**。首发阶段优先保证 COSMIC 焦点、光标跟随、高 DPI、快捷键不冲突以及锁屏安全，不引入 Wayland layer-shell / popup 自绘风险；自绘 UI 与 F2 表情 / F4 符号面板留作后续阶段按需评估。
4. **Aunix 打包与试用：`flake.nix` 输出 + Aunix 模块挂载**。在 `auto-input` 仓库根目录提供 `flake.nix`（输出 `autoinput-engine`、`fcitx5-autoinput`、`autoinput` 及 `nixosModules.autoinput`），在 `auto-os-distro` 中作为 flake input 接入并新增 `modules/input-method.nix`，通过 `nixos-rebuild switch` 在现有 VMware Aunix 虚拟机实机安装试用（后续与 `auto-os` PLAN-088 对接并替代占位 `fcitx5-chinese-addons`）。

## 3. 目录结构与跨平台源码边界

```text
auto-input/
├── shared/
│   ├── resources/          # Windows/Linux 共用 Rime 方案、词表、Lua 脚本与离线词表
│   └── tests/              # 跨平台共享拼音、术语、分词与单字排序语料
├── core/                   # 新增：跨平台 C++17 静态库 autoime_core（零 <windows.h>）
│   ├── protocol.h          # 保留 24B Header (kMagic='AIME', version=3) 与 Op 枚举
│   ├── user_settings.{h,cpp}
│   ├── deployment.{h,cpp}
│   ├── rime_engine.{h,cpp}
│   └── offline_lookup.{h,cpp}
├── linux/
│   ├── engine/             # autoime-engine（UDS 单实例所有者）+ autoime-deploy CLI
│   ├── fcitx5/             # libautoinput.so（InputMethodEngineV2）+ autoinput.conf + XKB 路由
│   └── tests/              # Linux 语料夹具、UDS 双进程探针与 XKB 路由单测
├── windows/                # 保留全部 TSF DLL、Win32 候选窗、安装器与回归夹具
└── flake.nix               # Linux 包、devShell、checks 与 nixosModules.autoinput
```

**Windows 零破坏约束**：保留 `windows/` 的 TSF CLSID / Profile GUID、安装器 AppId、`\\.\pipe\autoime-engine-*`、`%LOCALAPPDATA%\AutoIME\` 路径、`rime.dll` 动态加载及现有 `windows\ime\build.cmd` / `autoime_fixture.exe` 全部回归；`core/` 的平台差异通过薄适配接口隔离（如管道 vs UDS、Windows Mutex vs POSIX `flock`、UTF-16 转换 vs 原生 UTF-8）。

## 4. Linux 运行时契约（路径、IPC、权限与生命周期）

| 项 | Linux 默认路径 | 环境变量覆盖 | 说明 |
|---|---|---|---|
| 用户数据根 | `${XDG_DATA_HOME:-~/.local/share}/auto-input/rime` | `AUTOIME_USER_DATA_DIR` | `librime` 用户词库、编译产物与用户模板（不覆盖 `custom_phrase.txt` 等） |
| 输入设置 | `${XDG_CONFIG_HOME:-~/.config}/auto-input/settings.ini` | `AUTOIME_SETTINGS_FILE` | 复用 Windows `version=1` key=value 契约与 `generation` 递增语义 |
| 共享资源 | `<pkg>/share/auto-input/resources` | `AUTOIME_RESOURCES_DIR` | 指向随包 `shared/resources` |
| 上游 Rime 数据 | `${rime-data}/share/rime-data` | `AUTOIME_RIME_SHARED_DATA_DIR` | 锁定 `rime-data` 共享目录 |
| 运行时目录 | `${XDG_RUNTIME_DIR}/auto-input/`（缺失回退 `/tmp/auto-input-<uid>/`） | `AUTOIME_RUNTIME_DIR` | 目录权限强制 `0700` |
| IPC Socket | `<runtime>/engine.sock` 或 `engine-<instance>.sock` | — | POSIX `AF_UNIX` 流式套接字，权限 `0600`，按 UID 天然隔离 |
| 单实例锁 | `<runtime>/engine[-<instance>].lock` | — | `flock(LOCK_EX \| LOCK_NB)` 保证每用户数据根仅有一个写者 |

- **协议复用**：沿用 `protocol.h` 的 24 字节长度前缀帧（`kMagic = 0x41494D45`、`kProtocolVersion = 3`）及 `Op` 枚举。Linux 端 `Op::kOpenUi` 暂返回 `ok=0`（明确无自带 GUI 窗口，留待后续阶段）。
- **生命周期**：由 `fcitx5-autoinput` 按需拉起 `autoime-engine`（或由 `systemd --user` 托管）；引擎空闲 10 分钟先 finalize `librime` 用户库再退出。所有者不可用、崩溃或重部署时，前端透明放行按键并在下次按键尝试重连，绝不退化为第二个进程内词库写者。

## 5. Fcitx 5 按键路由、候选发布与安全边界（COSMIC Wayland）

- **按键路由与 Windows 基线对齐**：
  - 单击 `Shift` 切换中英文模式（`ascii_mode`），`Shift` 组合键与键盘自动重复不得误切。
  - **程序员模式默认开启**：中文空闲态 `/ ? - _ [ ] { } \ | < >` 直接放行宿主输出 ASCII，`auto/shell` 保持原样；`--` 立即可见并提供 `——` 候选。
  - 可见候选页上数字选择键直接走 `kSelect`（防止 `SQ` + `1` 被引擎拼进表码）；`Tab` 触发局部分词；`Ctrl` / `Alt` / `Super` 快捷键放行宿主。
- **候选窗与预编辑发布**：通过 Fcitx 5 `InputPanel` 发布 `clientPreedit` / `preedit`、真实选择标签 `CandidateList`、高亮索引与翻页；选词确认通过 `commitString` 上屏并向引擎上报 `kConfirm`（写入学习），取消或失焦清理预编辑且不写入学习。
- **隐私与 COSMIC 锁屏安全**：
  - 识别 Fcitx 5 `CapabilityFlag::Password` / `CapabilityFlag::Sensitive` 上下文立即直通，不创建学习会话、不显示候选；诊断日志严格无正文/键码载荷。
  - **锁屏验收门禁**：纳入 `auto-os` 债务 `OS-LINUX-COSMIC-LOCK-INPUT` 的关闭前置验证——启用 AutoInput 后不得拦截 COSMIC 锁屏密码输入、不得残留 Wayland 键盘 grab、不得误启 Orca 屏幕阅读器。

## 6. 分阶段路线（L1 → L2 → L3）

1. **L1（[PLAN-021](../plans/archived/021-linux-shared-engine-and-nix-flake.md)，已归档）**：抽取跨平台 C++17 核心库 `core/`，实现 Linux 共享引擎 `autoime-engine`（UDS / `flock` / XDG）与 `autoime-deploy`，通过 `shared/tests/` 语料与双进程学习探针验证，并交付 `flake.nix`（保证 Windows 零回归）。
2. **L2（[PLAN-022](../plans/archived/022-linux-fcitx5-addon-and-aunix-trial.md)，已归档）**：实现 `fcitx5-autoinput` 插件与 `nixosModules.autoinput`，接入 Aunix（`auto-os-distro`）并在 VMware COSMIC Wayland 实机完成 Terminal / Edit / Firefox、跨窗口学习、程序员模式与锁屏解锁验收。
3. **L3（后续待立项）**：Linux 个人词库管理与设置入口、Windows ↔ Linux `.aipb` 备份恢复互通，以及按实机体验评估 Linux 端 F2 表情 / F4 符号扩展面板。
