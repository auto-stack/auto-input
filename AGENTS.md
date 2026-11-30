# AutoInput 开发规约

本仓维护输入法、词典、管理工具与发布。计划和架构入口见 [docs/ROADMAP.md](docs/ROADMAP.md)。

- 独立 Git clone 在 main 开发，按独立仓计划流程登记、执行、复审和归档。
- 独立仓新立项从 PLAN-001 起，按 `docs/plans/.next-id` 取号。在 main 主检出锁定取号流程，检查活动及归档目录中的编号冲突，建档后写入下一个可用的三位编号。从 AutoOS 迁入的旧归档沿用原编号。迁入的两个草案原为 PLAN-074 和 PLAN-076，现为独立仓 PLAN-009 和 PLAN-010。独立取号时跳过已占用的编号。
- 已知缺陷、兼容问题和技术债记入[债务台账](docs/plans/DEBTS.md)，记录复现、关闭条件和关联 Plan。待立项功能进入[产品路线](docs/ROADMAP.md#待立项功能)，立项后由对应 Plan 定义范围与验收。
- AutoLang 依赖按 `AUTO_LANG_ROOT`、兄弟 checkout、`D:/autostack/auto-lang` 解析。
- 保留 TSF 注册 GUID、安装器 AppId、Rime 方案、用户数据根和持久化格式的升级兼容。
- 测试使用隔离用户目录。构建产物、部署词典、日志和用户数据属于本地数据。
- 输入法验证使用本仓 fixture 和探针。单独修改输入法时无需运行 AutoLang 全量 Cargo 测试。
