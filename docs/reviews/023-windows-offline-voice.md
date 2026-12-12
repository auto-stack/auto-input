# PLAN-023 r1 离线语音复审

- review_scope: final。2026-12-13，Codex 在同一实施会话复核，未另行指定独立评审人。结论为开发版通过。安装与实际麦克风效果未验。
- D:/autostack/auto-input main，基线 fd8f1bd，契约 38a4250 §1–8，reviewed_commit: a7641538ad8984a44c259e6a42fbb2c470289ac9。无其他产品源码改动。已有 DEBTS.md 改动未纳入。
- AC-01 核对 windows/voice/main.cpp 的 WinMM 生命周期、限时与共享内存。设备在解码前关闭，错误码区分安静、设备与模型。使用 sherpa-onnx 1.12.29 与 SenseVoice INT8 2024-07-17，中文样音最终 2.678308 s，静音 1.348861 s。通过样音不能推断麦克风体验。
- AC-02 核对 CandidateWindow::ResetPanels、VoicePanel::Release、CTextService::VoiceTargetValid、EmojiKey、OnPreservedKey 与 SubmitEmoji。结果到达只进入预览。Enter 路径复核原目标，沿用表情提交与按键去重。关注过期点击、切焦和旧表情配置。修正工具栏遗漏和测试中错误的零写入假设后，复用同版 15 例（0.610095 s）及独立 TSF 回放（例内 4.715538 s），包括模拟采集与真实拼音，未验证真实宿主中听写正文的写入。
- AC-03 复核可选组件白名单，基础 DLL 可独立构建，ISCC 无输出检查通过。SD-01 至 SD-03 涉及的语音、分词、表情、符号、设置及日用规范与入口一致，路线与 Windows 设计标明待实测。语音规范对象 3f140360cf4142532544e14b5f84ed3ae9abe07d。
- 计时与失败重放见[计划 §9](../plans/archived/023-windows-offline-voice.md)。归档仅覆盖本地开发版。发布前验证模型和运行库分发条款、真实麦克风、WinForms 与记事本（权限、切焦、选区、长句、确认一次）。
