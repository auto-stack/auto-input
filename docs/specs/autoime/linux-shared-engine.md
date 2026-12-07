# AutoInput Linux 共享引擎与核心契约（PLAN-021）

## 1. 路径与权限边界

Linux 版复用 `core/`（`protocol.h`、`diag`、`user_settings`、`offline_lookup`、`deploy_manifest`），按 XDG 规范解析运行与数据路径：

| 项 | 默认路径 | 环境变量覆盖 | 权限 / 约束 |
|---|---|---|---|
| 用户数据根 | `${XDG_DATA_HOME:-~/.local/share}/auto-input/rime` | `AUTOIME_USER_DATA_DIR` / `AUTOIME_RIME_USER_DATA_DIR` | 仅由单实例 `autoime-engine` 写入；`custom_phrase.txt`、`autoime_user_terms.dict.yaml`、`autoime_personal.dict.yaml` 仅缺失时复制模板，不覆盖用户修改 |
| 输入设置 | `${XDG_CONFIG_HOME:-~/.config}/auto-input/settings.ini` | `AUTOIME_SETTINGS_FILE` | `version=1` key=value 原子写入，`generation` 递增，`programmer_mode` 默认开启 |
| 共享资源 | `<pkg>/share/auto-input/resources` | `AUTOIME_RESOURCES_DIR` | 随包部署 `shared/resources/`（10 个受管文件 + 3 个用户模板） |
| 上游 Rime 数据 | `${rime-data}/share/rime-data` | `AUTOIME_RIME_SHARED_DATA_DIR` | 对齐 Aunix 锁定 `rime-data 0.38.20231116` |
| 运行时目录 | `${XDG_RUNTIME_DIR}/auto-input`（缺失回退 `/tmp/auto-input-<uid>`） | `AUTOIME_RUNTIME_DIR` | 启动强制 `chmod 0700` |
| UDS Socket | `<runtime>/engine.sock` 或 `engine-<instance>.sock` | — | POSIX `AF_UNIX` `SOCK_STREAM`，权限强制 `0600`，按 UID 隔离 |
| 单实例锁 | `<runtime>/engine[-<instance>].lock` | — | `flock(LOCK_EX \| LOCK_NB)` 独占；冲突实例退出码 `8` |

## 2. 协议与生命周期

- **协议复用**：沿用 24 字节长度前缀帧（`kMagic = 0x41494D45`、`kProtocolVersion = 3`）与 `Op` 枚举；Linux UDS 快照与离线符号查询字符串均使用 UTF-8（`Str`）。
- **无 GUI 对话框**：`Op::kOpenUi` 在 Phase L1 固定返回 `ok=0`，不拉起图形弹窗。
- **部署与回退**：`autoime-deploy` 优先经 UDS 向运行中所有者发送 `Op::kDeploy`（输出 `via=owner`），无在线所有者时执行本地部署（输出 `via=local`）。首启通过 `default.custom.yaml` 固定 `autoime_pinyin` 与 `luna_pinyin_simp` 回退列表；资源编译/校验失败时自动回滚至 `.autoime-backup` 或 `luna_pinyin_simp`，仍不可用时置为直通。
- **空闲退出与学习隔离**：默认空闲 10 分钟（`--idle-exit-ms 600000`）先 finalize `librime` 用户库再退出；诊断日志不记录按键、预编辑或提交正文。

## 3. Aunix 锁定基线（`librime 1.16.1` + `rime-data 0.38.20231116`）

- `autoime_pinyin.schema.yaml` 中 `autoime_en/initial_quality` 设为 `1.0`（`enable_completion: false` 保持仅完整英文别名精确命中，`ros` → `ROS 2` 稳定首位，`s`/`sq`/`sql` 保持中文）。
- 上游 `rime-data 0.38.20231116` 的 `essay.txt` 不含「李顯」与「若蘭」（Windows 随包小狼毫 `essay.txt` 分别含权重 887 与 35），故分段选词回归在 Linux 基线记录「李顯」预学习名次差异并保留学习后首位断言，同时用 `woshide` → `我` + `是的` 验证等价的 1+2 后缀分段路径。
- 保留 `autoime_user_terms.dict.yaml` 与 `autoime_personal.dict.yaml` 占位行，兼容 Windows 管理器与既有备份格式。

## 4. Flake 输出

根目录 [flake.nix](../../../flake.nix) 锁定 `nixpkgs`（`cd4ea8d57de1`，`x86_64-linux`）并提供：

- `packages.x86_64-linux.autoinput-engine`（及 `default`）：安装 `bin/autoime-engine`、`bin/autoime-deploy` 与 `share/auto-input/resources/`；
- `devShells.x86_64-linux.default`：C++17 / CMake / Ninja / `librime` / `rime-data` / `fcitx5` 开发环境；
- `checks.x86_64-linux.engine-tests`：运行 `linux_core_test`、`linux_uds_probe` 与 `linux_corpus_test`。
