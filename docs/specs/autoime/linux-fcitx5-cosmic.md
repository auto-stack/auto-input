# Linux Fcitx 5 插件与 Aunix COSMIC 接入规范

状态：Active（PLAN-022 归档验收）
模块：`linux/fcitx5/`、`flake.nix`

## 1. 插件注册与生命周期

- 插件库：`libautoinput.so`（C++20 编译，`FCITX_ADDON_FACTORY_V2_BACKWARDS`），安装至 `lib/fcitx5/libautoinput.so`。
- Addon 描述：`share/fcitx5/addon/autoinput.conf`，设置 `Type=SharedLibrary`、`Library=libautoinput`、`Category=InputMethod`、`Configurable=False`、`OnDemand=True`，仅在激活 `autoinput` 输入法时按需加载。
- 输入法描述：`share/fcitx5/inputmethod/autoinput.conf`（`Addon=autoinput`、`LangCode=zh_CN`、`Label=中`、`Icon=autoinput-zh`）。随插件捆绑纯矢量图标 `autoinput-zh.svg` / `autoinput-en.svg` 至 `share/icons/hicolor/scalable/{apps,status}/`，由 `subModeIconImpl` 按 `ascii_mode` 动态切换状态栏图标。
- 引擎连接：`AutoInputEngine` 通过 `UdsEngineClient` 连接 `$XDG_RUNTIME_DIR/auto-input/engine.sock`（权限 `0600`），按需拉起 `autoime-engine`（优先 `$AUTOIME_ENGINE_BIN`，回退编译期 `AUTOIME_DEFAULT_ENGINE_BIN`）。
- 断开与冷却：连接失败后进入 2 秒冷却窗口；引擎异常退出或未就绪时所有按键透明放行，下次按键自动重连并重建会话，不阻塞宿主或桌面锁屏。

## 2. XKB 按键路由与输入语义

`XkbKeyRouter`（`linux/fcitx5/xkb_key_router.{h,cpp}`）结合 `keyEvent.key().sym()` 与 `keyEvent.rawKey().states()`（保留被 `Key::normalize()` 剥离的原始 `Shift` 状态）执行与 Windows 一致的路由合同：

1. **敏感与禁用上下文直通**：`CapabilityFlag::PasswordOrSensitive`、`CapabilityFlag::Disable` 或 `!engine_ready` 时立即重置路由器、清理已有预编辑（若正在组合），并透明放行，不建立或提交学习记录。
2. **修饰键快捷键放行**：`Ctrl`、`Alt`、`Super` 组合键始终放行给宿主。
3. **单击 Shift 切中英**：仅当按下且未伴随其他按键或组合修饰键、在释放时触发 `ascii_mode` 切换并更新 Fcitx 5 `StatusArea`（`中` / `英`）；长按重复不重复触发。
4. **程序员模式**：默认开启；中文空闲态下 `/ ? - _ [ ] { } \ | < >` 透明放行给宿主。中文组合中在未转换的纯 ASCII 码后输入 `-`、`/`、`.`（如 `auto/shell`）进入引擎内直通字面量组合，按空格或回车原样上屏。
5. **可见页数字选词**：候选窗可见且按下未加 `Shift` 的 `1`–`9` 且在当前页候选范围内时，直接走 `kSelect`（携带快照 `version`），避免 `SQ` + `1` 误拼接。
6. **局部分词切换**：组合中按 `Tab` 或 `|` 触发 `kToggleSegment`。

## 3. 预编辑、候选发布与学习闭环

- 预编辑同时更新 `panel.setPreedit` 与 `panel.setClientPreedit`（当宿主支持 `CapabilityFlag::Preedit` 时），复用 Fcitx 5 原生 Wayland 候选窗。为与 Windows 候选条保持一致，Linux 前端不透传 Rime `simplifier` 产生的繁体对照注释（`〔這裏〕`）。
- `AutoInputCandidateList` 实现 `PageableCandidateList` 与可点击 `AutoInputCandidateWord`。
- 上屏流程：`ic->commitString(text)` 成功后立即回报 `client_.Confirm(session, token, true)`；失焦、`deactivate` 或 `reset` 调用 `client_.Clear` 并清理面板，不发送确认学习。

## 4. Aunix（NixOS 26.05 + COSMIC Wayland）集成与锁屏守卫

- Flake 输出：
  - `packages.x86_64-linux.autoinput-engine`
  - `packages.x86_64-linux.fcitx5-autoinput`
  - `packages.x86_64-linux.autoinput`（组合包）
  - `nixosModules.autoinput`
- `nixosModules.autoinput` 配置：
  - `i18n.inputMethod = { enable = true; type = "fcitx5"; fcitx5.waylandFrontend = true; fcitx5.addons = [ fcitx5-autoinput ]; }`
  - 默认 profile 将 `autoinput` 加入 `Default` 分组并设为 `DefaultIM`；
  - 注入 `AUTOIME_RESOURCES_DIR`、`AUTOIME_RIME_SHARED_DATA_DIR`、`AUTOIME_ENGINE_BIN`。
- COSMIC Wayland 启动链：NixOS 26.05 `cosmic.nix` 将 `cosmic-session` 接入 `xdg-desktop-autostart.target`，通过 Fcitx 5 自带 `org.fcitx.Fcitx5.desktop` 启动守护进程；`waylandFrontend = true` 下原生 Wayland 应用走 `text-input-v3` / `input-method-v2`，XWayland 保留 `XMODIFIERS=@im=fcitx`。
- 锁屏守卫（`OS-LINUX-COSMIC-LOCK-INPUT`）：`PasswordOrSensitive` 直通保证锁屏密码框不触发输入法、不残留 Wayland 键盘 grab、不误启 Orca。

## 5. V-04 实机验收记录（VMware Aunix）

2026-12-08 于 VMware Aunix 实机（`192.168.29.131`，NixOS 26.05 + COSMIC Wayland，`fcitx5-with-addons-5.1.19` + `autoinput-0.3.18` + `autoime-engine`）完成整机验证，全部通过：

- **自动拉起与通信**：`app-org.fcitx.Fcitx5@autostart.service` 随 `cosmic-session` 自启，使用 Wayland 原生协议（`Using Wayland native input method protocol: 1`），`autoime-engine --serve` 按需启动并监听 `0600` UDS 套接字 `/run/user/1000/auto-input/engine.sock`。
- **宿主与候选窗体验**：COSMIC Terminal、COSMIC Edit、Firefox 下全拼、简拼、混输、数字选词与翻页正常；候选窗已隐藏 Rime `simplifier` 繁体括号注释，顶部状态栏显示纯矢量「中」/「A」图标。
- **路由与学习闭环**：单击 `Shift` 切换中英文、快捷键放行、程序员模式（`/` 直出、`auto/shell` 原样上屏、`SQ`+`1` → `SQLite`）及跨窗口共享学习均通过。
- **密码与锁屏守卫（`OS-LINUX-COSMIC-LOCK-INPUT`）**：密码框直通不弹候选窗；COSMIC 锁屏密码解锁无丢键、无 Wayland 键盘 grab 残留、未误启 Orca，解锁后桌面输入恢复正常。
