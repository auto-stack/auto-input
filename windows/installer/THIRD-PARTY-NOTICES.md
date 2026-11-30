# AutoIME 第三方组件与数据声明（PLAN-071 T-02 离线安装包）

AutoIME 的方案资源（`autoime_pinyin`、术语/别名词表、用户短语模板）为
AutoIME 仓原创，随 AutoIME 分发。安装包同时随带以下第三方运行时与数据，
供无网络、无开发工具的干净 Windows 11 x64 系统使用；来源为已安装小狼毫
（Weasel）0.17.4 发行包，逐文件来源、版本与 SHA-256 见
`installer/bundle-manifest.json` 与 `shared/resources/README.md`。

## librime

- 文件：`rime.dll`（随包，安装于 `C:\Program Files\AutoIME\rime.dll`）
- 版本：1.13.1（文件版本 1.13.1.0，3,524,096 字节）
- 许可证：BSD-3-Clause（librime 上游）
- 来源：小狼毫 0.17.4 发行包内随附的 librime 构建版
- 版权：Copyright (c) 伤脑筋 (lotem) 等 librime 作者

## librime-lua

分词方案使用同一 `rime.dll` 内置的 librime-lua 模块。上游许可为
[BSD-3-Clause](https://github.com/hchunhui/librime-lua/blob/master/LICENSE)。

```text
Copyright (c) 2021, librime-lua Developers
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

  * Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
  * Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in
    the documentation and/or other materials provided with the
    distribution.

  * Neither the name of the copyright holder nor the names of its
    contributors may be used to endorse or promote products derived
    from this software without specific prior written permission.
THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## 朙月拼音词库与基础方案数据

- 文件：`data/luna_pinyin.dict.yaml`、`data/luna_pinyin.schema.yaml`、
  `data/luna_pinyin_simp.schema.yaml`、`data/stroke.dict.yaml`、
  `data/stroke.schema.yaml`、`data/pinyin.yaml`、`data/default.yaml`、
  `data/key_bindings.yaml`、`data/punctuation.yaml`、`data/symbols.yaml`、data/essay.txt（语言模型词频，随包锁定）
- 许可证：随小狼毫发行包分发（GPL-3.0）；其中词表上游源自 CC-CEDICT、
  开放词典网等开放资源，逐项署名以 Weasel 0.17.4 发行包与其文档为准
- 用途：`autoime_pinyin` 默认方案的通用字词（`dictionary: luna_pinyin`）、
  全简混输代数（`pinyin.yaml`）、按键/标点/符号预设，以及引擎禁用前的
  最后回退方案（`luna_pinyin_simp`）

## OpenCC 简繁转换数据

- 文件：`data/opencc/t2s.json`、`data/opencc/TSCharacters.ocd2`、
  `data/opencc/TSPhrases.ocd2`
- 许可证：随小狼毫发行包分发（OpenCC 为 Apache-2.0/LGPL 系，数据随
  Weasel 发行包许可为准）
- 用途：`autoime_pinyin` 的简体输出过滤（`simplifier: t2s.json`）

## 变更记录

- PLAN-072 T-04：`data/essay.txt` 由「不随带」改为随包锁定。071 曾记录
  「缺席不影响候选」；用打包材料复跑冻结用例发现 luna 自然候选排序改变
  （`nihao`/`nh`/`shuruf`/`regx` 的首选不再命中），故纳入随包集合。

## 许可证合规说明

随包的 librime 与 Rime 共享数据取自小狼毫（Weasel，GPL-3.0）发行包并
原样再分发，未作修改；本文件即对应声明。AutoIME 原创资源（方案、词表、
模板、宿主代码）的许可随 AutoIME 所在仓声明，不适用上述第三方许可。
安装包完全离线：构建时逐文件核对 SHA-256 后打包，安装与运行均不访问
网络，不调用任何在线服务。
