---
plan_id: PLAN-023
status: executing
feature_name: Windows 离线语音输入与候选快捷键顺延
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-13
plan_revision: 1
current_step: 0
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

基线 main fd8f1bd，见 [路线](../ROADMAP.md#待立项功能)、[设计](../design/05-auto-input-windows.md)、[表情](../specs/autoime/emoji-panel.md)。windows/ime/textservice.cpp 的 OpenPanel / SubmitEmoji 已检查敏感目标、选区与拼音版本。原分词 F1、表情 F2、符号 F4。020 是未执行草案，引用旧表情键时以本计划为准。本次仅改 auto-input，保留现有 DEBTS.md 工作区编辑，不发布、不替换用户已安装输入法。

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

- [ ] T-01 work 独立实现 windows/voice 语音包准备、采集和识别，验证 AC-01。
- [ ] T-02 work 依赖 T-01，接入 windows/ime 候选窗、TSF、设置和夹具，验证 AC-02。
- [ ] T-03 work 依赖 T-02，安装器、文档、构建回归和复审，验证 AC-03。

## 9. 复审记录

- stage: new | PLAN-023 r1 | outcome: pass | next: work。按 AGENTS.md 于 D:/autostack/auto-input main 执行，依据用户本轮指示和 §1–8。

## 10. 待澄清事项

无。识别质量是否需要增加其他能力留待试用。
