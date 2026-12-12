---
plan_id: PLAN-023
status: archived
feature_name: Windows 离线语音输入与候选快捷键顺延
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-13
plan_revision: 1
current_step: 3
total_steps: 3
supersedes_spec_components: [docs/specs/autoime/emoji-panel.md, docs/specs/autoime/segment-selection-learning.md, docs/specs/autoime/symbol-panel.md, docs/specs/autoime/input-preferences.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: [docs/specs/autoime/voice-panel.md]
touched_goals: []
---

# PLAN-023 Windows 离线语音输入

## 0. 变更摘要

2026-12-13 用户授权立项和实施。先验证离线效果，语音进入候选工具栏首位和 F1，原功能依次顺延。

## 1. 目标

Windows x64 上可从空闲或候选态录一段话，本机识别后预览、确认或撤销。保留原输入和注册格式。不接云、润色、常驻监听或 Linux 前端。

## 2. 架构方案

TSF 线程持有面板、选区和焦点。按次启动可选语音包内的独立进程，音频仅驻内存，超时、取消、进程退出和目标变化均丢弃未确认结果。沿用表情提交路径。

## 3. 技术栈

C++17、Win32、WinMM、sherpa-onnx C API、SenseVoice INT8 CPU、CMake、PowerShell。

## 4. 需求分析与背景调查

基线 main fd8f1bd，见 [路线](../../ROADMAP.md#待立项功能)、[设计](../../design/05-auto-input-windows.md)、[表情](../../specs/autoime/emoji-panel.md)。windows/ime/textservice.cpp 的 OpenPanel / SubmitEmoji 已检查敏感目标、选区与拼音版本。原分词 F1、表情 F2、符号 F4。020 是未执行草案，引用旧表情键时以本计划为准。本次仅改 auto-input，保留现有 DEBTS.md 工作区编辑，不发布、不替换用户已安装输入法。

## 5. 详细设计

录音期间显示时长与音量，F1 停止识别，Enter 确认，Esc 取消。限制时长。缺包或设备错误可退出，按键探测与重复按键不可重启录音。独立识别工具提供样音入口，下载固定版本并校验。路线和使用说明随交付更新。

### 规范增量

- SD-01 docs/specs/autoime/voice-panel.md 新增语音生命周期与隐私约束，AC-01/02。
- SD-02 docs/specs/autoime/segment-selection-learning.md 分词 F1 改 F2，docs/specs/autoime/emoji-panel.md 表情 F2 改 F3，docs/specs/autoime/symbol-panel.md 符号 F4 改 F5，AC-02。
- SD-03 docs/specs/autoime/input-preferences.md 和 docs/specs/autoime/windows-daily-use.md 说明空闲 Ctrl+Shift+F1 语音、表情新默认 F3 和旧配置优先、符号 F5，AC-02/03。

## 6. 测试设计

work 在隔离目录构建 Debug，运行语音工具对上游 zh.wav 做非空中文文本比对和静音负例，面板夹具验证停录、取消、缺包、键位与恢复，autoime_fixture 执行相关候选与分词回归。复审检查进程退出、焦点与安装路径。真实麦克风和安装版双宿主单列未验范围，不采集用户环境音。

## 7. 验收标准

- AC-01 离线样音可识别，错误无正文，录音、模型不进宿主线程，无音频落盘。
- AC-02 新快捷键及按钮一致，取消恢复、确认一次、敏感及失效目标不提交。
- AC-03 可选包可重建，基础包可独立构建，规范与入口一致。

## 8. 执行步骤

- [x] T-01 work 独立实现 windows/voice 语音包准备、采集和识别，验证 AC-01。
- [x] T-02 work 依赖 T-01，接入 windows/ime 候选窗、TSF、设置和夹具，验证 AC-02。
- [x] T-03 work 依赖 T-02，安装器、文档、构建回归和复审，验证 AC-03。

## 9. 复审记录

- stage: new | PLAN-023 r1 | outcome: pass | next: work。按 AGENTS.md 于 D:/autostack/auto-input main 执行，依据用户本轮指示和 §1–8。

- stage: work | r1 | outcome: pass | next: review。38a4250 登记，a7641538ad8984a44c259e6a42fbb2c470289ac9 实施，main。T-01 至 T-03 和 AC-01 至 AC-03 证据如下。

### 运行记录（2026-12-13，Windows x64 Debug）

MSVC 19.43、Ninja，仓内 shared/resources、windows/installer/stage/rime/{rime.dll,data}，TEMP、TMP、AUTOIME_SETTINGS_FILE、AUTOIME_RIME_USER_DATA_DIR 指向独立目录。已检查机器占用，存在其他仓 Cargo 工作，使用本仓定向构建和筛选，未跑跨仓统一测试。资源等待未单独计时。没有访问真实麦克风、修改注册、替换安装或发布。

- T-01 运行 windows/voice/prepare.ps1 -Directory <assets>，已有压缩包校验重解压用时 130.028 s。SDK v1.12.29、2024-07-17 INT8 均按脚本 SHA256 校验，模型 SHA256 c71f0ce00bec95b07744e116345e33d8cbbe08cef896382cf907bf4b51a2cd51。构建参数见 windows/README.md，产物在 D:/autostack/plan-artifacts/plan-023/auto-input/build。autoime_voice 首次准备总耗时未单独记录。
- AC-01 在 build/voice 运行 autoime_voice.exe --wav <上游 test_wavs/zh.wav>，输出「开放时间早上9点至下午5点。」返回 0，首测 2.310160 s，复验 2.678308 s。相同命令输入 16000 Hz 单声道 PCM16 一秒全零，返回 2 且无文本，0.016085 / 1.348861 s。均含子进程退出。用例不代表实时速度或通用准确率。
- T-02/03 首次 IME 编译 19.482 s 因 volatile 峰值类型不匹配失败，修正后 24.810 s 成功。工具栏增量 7.202 s。重解压占用模型时 CMake 复制失败 79.675 s，顺序准备后 autoime_voice_trial、autoime_fixture、autoime_ime、autoime_engine 构建通过 32.286 s，夹具最终增量 4.160 s。无 SDK 的全新 Debug 目标 autoime_ime 通过 51.500 s。ISCC /Q /O- windows/installer/autoime-setup.iss 通过 0.608 s。试用窗口隐藏启动、等待空闲、确认未启动采集子进程并关闭 0.492515 s。
- AC-02 首次面板 11 例中 voice_panel 失败（4.042401 s，工具栏缺麦克风槽位），修正独立语音回调与注册时机，重测 0.344902 s 通过。最终 autoime_fixture.exe voice_panel user_settings_store candidate_layout_horizontal candidate_layout_wrap_narrow candidate_window_render_click candidate_metrics_dpi candidate_click_version emoji_panel_catalog_keys symbol_panel_catalog_keys symbol_panel_window_render_click shortcuts sensitive_unready stale_focus emoji_conversion diagnostics_payload_free 实际 15/15，449 断言，进程 0.610095 s，例内合计 0.577125 s。新增 voice_panel 0.236912 s，匿名映射模拟录音、缺包、按钮停录、预览、切页取消、恢复原页与隐藏。设置兼容 user_settings_store 0.088023 s。
- autoime_fixture.exe tsf_segment_commit 初测 0.250122 s。加测语音后初次失败 8.674523 s，原断言将分词预编辑和失焦恢复误当成听写写入。改为比较开录前后写入数与原选区。最终 1/1，进程 29.541661 s，独立词典准备 23.187546 s，例内 4.715538 s，验证 F1 探测、长按、停止、Esc、切焦、F2/F3/F5 及原有提交。两次最终筛选合计 16/65，另 49 项未选，选中项无跳过。各用例均低于 10 s，发现和清理未单独计时。
- AC-03 已检查基础与可选构建、试用入口、安装器清单与规范。模型、运行库和试用窗口仅留本地，未生成新发行包。端到端语音确认实际插入、真实设备、敏感字段和安装版双宿主仍需手工实测。

- stage: review | r1 | review_scope: final | outcome: pass | next: merge。Codex 同会话复核 a764153，开发版检查通过。见[复审记录](../../reviews/023-windows-offline-voice.md)。

- stage: merge | r1 | outcome: pass。按本仓 main 直开发约定核验 a764153，79d0e22 仅复审文档。已核对 SD-01–03、路线与归档路径，无独立工作树。保留本地 plan-023/auto-input 供用户试用，由 AutoInput 维护者在试用结束后清理。见[交付报告](../../reports/023-windows-offline-voice.md)。

## 10. 待澄清事项

无。识别质量是否需要增加其他能力留待试用。
