# Windows x64 ACE AV librime 探针

PLAN-001 在独立进程及隔离词库中运行 Auto 回放。Auto 经 ACE AV 的源编译与 ABI 校验，调用薄 C provider，再由 `rime_get_api` 访问安装清单锁定的 librime 1.13.1。C 持有原生会话及对象生命周期，Auto 驱动按键、选词、取消与重开，并检查实际 UTF-8 字节和状态。

## 运行边界

- AV 进程内载入一个 C provider。专用宿主复用 ACE 对已准入源码的编译、ABC 复验和执行接口，按签名绑定 `ViewText → i32` 与 `ViewText + OutBytes → i32`。AV 给输出帧分配容量并检查归属、代次、写权限与边界。C 将成功的 UTF-8 切片复制进受检帧，Auto 用只读字节访问检查同一份结果。
- 正常关闭时，C 先销毁全部会话，再清理 librime 并卸载 DLL。失败退出由宿主回收本进程打开的实例。重新打开会创建不同的会话编号，旧编号拒绝后续操作。
- 提交大小按 UTF-8 字节计算。查询大小和返回 `-5` 的小容量读取都会保留同一份提交。首次容量充足的读取取走提交，再读返回空。候选和预编辑的字节复制遵循同一容量；游标、选区的字节位置核对边界后换算为 UTF-16。
- 探针只使用 `-Prepare` 编译并部署的基线副本。每次回放在显式测试根下创建独立档案。准备与运行均校验随包文件身份。日常用户档、越界目录与重解析路径在初始化前拒绝。回放结束清理本次案例如需的临时目录。

## 准备与复验

在 AutoInput 主检出，用 Windows x64、PowerShell 7、MSVC 及 AutoLang 的 ACE 开发工具链。`-RuntimeRoot` 可指定一份符合 `windows/installer/bundle-manifest.json` 的已安装运行材料，默认 `%ProgramFiles%\AutoIME`。AutoLang 从 `-AutoLangRoot`、`AUTO_LANG_ROOT`、兄弟检出、`D:/autostack/auto-lang` 依序解析。

```powershell
$out = 'D:/autostack/plan-artifacts/plan-001-auto-input/check'
pwsh -NoProfile -File windows/av-probe/run.ps1 -Prepare -Artifacts $out
pwsh -NoProfile -File windows/av-probe/run.ps1 -Case admission -Artifacts $out
pwsh -NoProfile -File windows/av-probe/run.ps1 -Case capacity -Artifacts $out
pwsh -NoProfile -File windows/av-probe/run.ps1 -Case cpp-control -Artifacts $out
```

按例入口读取固定语料，输出真实 AV 帧、外部调用数和 DLL 身份。`missing-dll`、`unsafe-profile` 和 `profile-escape` 的成功拒绝退出码为 2。其他用例成功退出码为 0。`recovery` 在同一临时档案先启动一个省略 librime 正常关闭的进程，再用新进程重新打开并提交。C++ 对照显式选择 `autoime_pinyin`，并启用 `--require-prepared`，构建戳失效时退出。 [用例清单](../../../shared/tests/ace-av-librime.json) · [回放脚本](../../../windows/av-probe/run.ps1)
