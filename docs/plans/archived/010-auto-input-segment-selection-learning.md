---
plan_id: PLAN-010
status: archived
completion_kind: delivered
feature_name: AutoInput 分段选词与整词学习
author: [Codex]
created_at: 2026-11-25
updated_at: 2026-11-30
plan_revision: 1
depends_on: [PLAN-071]
current_step: 8
total_steps: 8
supersedes_spec_components: []
new_spec_components: [docs/specs/autoime/segment-selection-learning.md]
touched_goals: []
---

# PLAN-010 · AutoInput 分段选词与整词学习

## 0. 变更摘要

为输入人名、地名和未收录词提供一次性的“分词选字”操作：从完整拼音候选切到当前首音节，确认该字后锁定前缀，自动恢复剩余拼音的整体预测；用户可以重复分词，也可以一次选完后缀。完整结果作为同一次组合上屏，并学习最终文字与读音，提高后续全拼、简拼和混输下的个人排名。

独立于 [073 拼音质量](073-autoime-pinyin-quality.md)，原因是本包增加交互状态、原生候选窗操作、TSF 提交与学习事务、误学撤销，不能用“已有学习选项开启”代替功能交付。073 的 Shift 修复、常用词排序及原有验收均保留，073 不等待本包。

## 1. 目标

- `shide` → 分词 → 只选 `shi` 的字 → 选「是」后显示 `是 de` → 选「的」→ 单次提交「是的」。选定「是」时没有独立正文提交。
- `zhangruolan` → 分词选「张」→ 自动给出 `ruolan` 的后缀候选；可以直接选「若兰」，也可以再次分词选「若」后继续选「兰」。两条路径最终结果一致。
- 最终确认后学习完整词及实际读音；新词可进入自然拼音候选，已有词个人权重提高，重开引擎仍有效。取消、错误提交和撤回的中间组合不增加本次整词学习。
- 学习数据与 `custom_phrase.txt` 显式短码分开；提供最小“忘记学习”入口，能撤销指定词和读音的个人学习而不删除系统词或其他读音。

本包交付 Windows x64 原生候选窗和离线输入流程。默认 Tab，支持配置为竖线字符 `|`；候选窗提供“分词”按钮。协议/状态/词条读音不绑定 Windows，供未来 Linux 复用，但 Linux 宿主不在本次验收范围。AI 专名词库、云同步、完整学习词库管理界面与整句模型升级留待后续；不依赖 AutoUI、AGE、新版 A2R 或旧 AutoVM/A2R。

## 2. 架构方案

现有 TSF KeyRouter/候选窗动作 → 引擎适配层中的分段会话 → librime 音节与词典候选 → 预编辑快照 → TSF 组合更新。只有最终结果成功提交后才确认本次完整词的学习。已确认前缀、未确认原始输入范围、候选页版本、焦点代次及本次学习状态都绑定同一组合，不能用多个相互无关的输入会话拼接结果。

优先使用锁定版本 librime 的音节导航、候选选择和原生用户词典。T-01 必须验证候选范围、选择后的自动恢复及学习时机；如果默认组件不足，在 AutoInput 的适配层或随包 Rime 扩展中补最小能力，并记录扩展接口与离线依赖。不得在 Win32 绘制层伪造词条、拿单字顺序直接拼出错误读音，或另写一套与 librime 不一致的权重库。

当前按键链沿既有 C++ 实现，配置和词库沿共享 Rime 资源。确需新增管理业务脚本时使用新版 ACE AV；核心选词和学习不引入管理进程调用或逐键 VM 启动。

## 3. 技术栈

现有 librime、Rime YAML、C++17 TSF/Win32、已有 probe/fixture、Inno Setup。仓库 auto-input，使用独立检出 `D:/autostack/auto-input`，在 `main` 上开发，work/review 顺序复用同一树。证据原件放 `D:/autostack/plan-artifacts/plan-010-auto-input/`，必要结论写回本计划。

硬依赖为 071 的独立输入法与安装基础。073 与本包的 KeyRouter、schema、probe 和安装文件有重叠，实际代码写入及合入串行协调，建议先落地 073 的 Shift 修复，再做本包按键集成；T-01 可先行，不要求 073 的全部质量任务先结束。最终交付需包含对应 Shift 修复，竖线绑定不得依赖尚有缺陷的符号映射。072/009 是显式短语管理关联项，不是本包执行前置。

## 4. 需求分析与背景调查

授权：用户于 2026-11-25 提出分词后逐段确认、恢复自动候选及学习最终词的需求，并明确要求按讨论更新或独立创建计划。本轮是计划交付，未执行产品实现、安装或上线。主检出读取基线 `979c6d1f374f35ee47f5bcb853664c1d464a09a0`；并行工作可能继续推进，work 须重新绑定实际起点。

| 已读来源 | 已观察事实与适用范围 |
|---|---|
| `docs/design/05-auto-input-windows.md` | 已有 TSF 组合取消、真实候选、原生用户学习、敏感输入隔离及离线部署设计。 |
| `shared/resources/autoime_pinyin.schema.yaml` | 启用 script translator 与 `autoime_user`，同时支持个人显式短语；并未定义本包完整交互合同。 |
| 安装资源 `data/luna_pinyin.schema.yaml`、`data/key_bindings.yaml` | 已有 navigator 与 Tab/Shift+Tab 音节移动相关配置；这不证明“一键缩到首音节，选后恢复”的实际效果。 |
| `windows/ime/key_router.cpp` | 已区分 Test/Down、组合/空闲、快捷键所有权；073 已定位 Shift 符号转换问题。 |
| `windows/ime/rime_engine.h/.cpp` | Snapshot 含 preedit 范围、候选页、版本和 commit preview，已有 ProcessKey/SelectCandidate/TakeCommit；尚无完整分段会话与学习确认接口。 |
| `windows/ime/candidate_window.h/.cpp` | 不激活窗口、鼠标选词带页版本保护；分词动作及明确区分锁定/当前/剩余内容需新增。 |
| `windows/ime/textservice.cpp` | 键盘与鼠标路径各自消费 commit 并调用 ApplyCompositionState；新增动作必须共用同一状态与提交约束。 |
| `windows/probe/rime_probe.cpp` 的 t10 | 验证 `nih` 半音节候选与提交，不等同于逐段造词及整词学习验证。 |

当前主检出 `docs/specs` 未找到本功能规范，拟新增 SD-01。原生学习究竟在候选确认、引擎 commit 还是宿主成功提交时发生，尚未以源码和真实回放闭合，归 T-01；不能假定现成 API 自动满足本包事务要求。

## 5. 详细设计

### 交互状态与按键

以下状态为设计语义，不强制实现类名。Confirmed prefix 始终在同一 TSF composition 中，预编辑文字不等于已提交正文。

| 状态/输入 | 转换与候选 | 提交/学习 |
|---|---|---|
| 自动候选，剩余至少两个可解析音节；Tab 或分词按钮 | 聚焦剩余部分的首音节，显式高亮其范围，候选限定为该音节的字；保留剩余拼音 | 无 |
| 局部选字；数字/空格/鼠标选字 | 确认当前音节并锁定文字前缀，自动恢复剩余输入的正常整体候选 | 有剩余时无；无剩余时走最终确认 |
| 已有前缀，自动候选；选中后缀词 | 在已确认前缀后继续确认对应范围；未消费的输入仍参与自动候选 | 只有整个组合确认后提交一次 |
| 局部选字；再次分词 | 退出本次局部模式，恢复同一未确认输入的整体候选，未选字不推进音节 | 无 |
| 原始拼音内 Backspace/Delete | 保持正常拼写编辑，失效的候选和读音映射重新生成 | 无 |
| 光标移到锁定前缀与未确认输入的边界后 Backspace | 撤销上一段确认，将该段原始拼音恢复到待选区，并重算后缀 | 无；已撤销结果不学习 |
| Esc、失焦、宿主结束组合 | 沿既有取消合同撤销本次未提交组合、恢复原选区；无跨焦点残留 | 不学习本次完整词 |
| Enter 原文提交或其他既有非候选提交 | 保持原有含义，退出分段状态 | 原始拼写不作为新词学习 |
| 英文、无组合、敏感输入或引擎未就绪 | 分词绑定不截获宿主键；按钮不显示或不可操作 | 无 |

默认 Tab 只在适用的中文组合中执行本动作，局部状态再次 Tab 退出。单音节无需分词，维持既有按键规则，不丢失输入；无法确定有效音节时不篡改原串。Shift+Tab 维持既有导航含义；T-01 必须核验当前 Tab 配置的覆盖次序，不能叠加两次导航。

可选竖线绑定通过用户配置选择，按**转换后的字符与修饰键**识别；仅在适用组合中触发，其余按正常符号处理，默认 Tab 时竖线仍是普通符号。不劫持 Ctrl/Alt/Win/AltGr。两个绑定切换的配置键、允许值、错误值回退到 Tab 及加载时点由 T-02 固定在 shared 资源说明，并提供可复制配置示例；本次不要求设置 GUI。

按钮点击不能取得编辑器焦点。其事件与选词事件一样绑定组合/焦点代次及候选版本；旧页面的点击、重复 Test 回调或迟到的编辑请求不能推进新组合或重复学习。既有 UI Snapshot 补充需要的模式与范围，绘制层只展示引擎/会话状态。

### 音节与后缀预测

按音节图和已选候选的消耗范围定位，保留原始键串与实际读音的对应关系。`shi` 不拆成 `s/h/i`，`xian` 不无条件拆成 `xi/an`；显式 `xi'an` 必须保留边界。简拼 `sd`、混输 `shid/shde` 允许首段有多个读音解释，候选确认后才能确定消耗范围与完整读音，不能把用户码串直接充当词典的拼音键。

选定前缀后，后缀候选继续服从已确定的读音/文本约束；允许剩余词一次确认。本包要求可连续输入既有支持的组合长度，不额外引入“只支持两字/三字”的限制；测试覆盖二字、三字及更长组合。候选的文字、页内标签、选中消耗范围必须一致。

### 学习、排序与纠错

一次造词的身份是“最终文字＋实际规范音节序列”，包括多音字实际读音。普通短词/名字采用整次组合为学习单位；没有用词边界证据时，不把长句里的任意子串全部加入词库。T-01 核对现有引擎的词长与整句学习规则，记录适用范围；不得只学独立单字而遗漏本次完整结果。

| 阶段 | 必须满足的学习语义 |
|---|---|
| 查看候选、局部确认、撤回、取消 | 不增加本次完整词频；已有用户库内容不受破坏 |
| 最终候选确认，宿主提交待决 | 本次新增完整词学习处于待确认状态；TSF 同步或异步成功结果才允许确认 |
| 宿主成功接收最终文本 | 本次词频增加一次；新词进入用户词典，已有词沿原生权重模型提升；重复回调不重复计数 |
| 宿主拒绝/编辑请求失败或上下文过期 | 不生成成功学习；清理待确认状态，不在下一组合补写旧结果 |
| 正常退出并重开 | 已成功学习的完整词和读音可读取，全拼/简拼/混输均通过正常拼音索引召回 |
| 忘记学习 | 移除指定文字＋读音的个人学习贡献；系统词回归基础排名，新造词不再凭该学习记录出现；其他词/读音/显式短码保留 |

先验证原生学习行为；若引擎已经在宿主成功前更新词频，T-01 必须给出可实现的延迟确认或受限回滚方案，并测取消反例。不能再追加一次手工学习造成双计数，也不能为解决一个组合的取消而恢复整份用户库、覆盖其他会话的学习。这里只承诺正常进程生命周期内的确认/取消语义，不声称跨崩溃的宿主正文与词库具有分布式原子提交。

使用频率与近期使用权重优先沿现有引擎模型。首次成功造词后即能召回，重复选择应改善排名；不承诺所有歧义简拼一次造词就永久首选。用冻结的低频合成词和同码对照证明效果，不能通过固定置顶满足测试。

最小“忘记学习”入口放在候选操作中，对确实有个人学习记录的词及读音启用；来源或读音不明确时不能猜测删除。底层接口可供未来管理器复用。它不等同于删除系统词、永久屏蔽词或操作 `custom_phrase.txt`。全量浏览、编辑、导入学习词的 GUI 后续单独扩展 [PLAN-009](009-auto-input-av-phrase-ui.md)，不是本包前置。

### 实现决策与规范增量

T-01 在本节补齐：锁定引擎身份、原生导航/候选范围可用性、词条读音来源、学习写入时机、取消/提交失败与多会话隔离、误学删除接口、最终选择的最小实现路线。若需引擎插件，列出真实文件/构建/装载方式与许可证；若需要超出本仓的框架修改，先登记所属仓的最小依赖，不在 TSF 按键路径引入旧运行时。

#### T-01 实施决定（2026-11-30）

- 延续 PLAN-078 的共享引擎所有者架构。Windows host 的键盘和候选窗动作经同一个会话送达 `windows/engine`，候选版本、原始输入范围和待确认整词由该会话持有。宿主继续负责焦点代次、编辑上下文和 TSF 正文提交。
- 以 Weasel 0.17.4 的 librime 1.13.1 和内置 `lua` 模块为基线。`Navigator` 从候选的 `Phrase` 音节图取边界，`Engine::OnSelect` 在未消耗完原串时前进并恢复尾段。默认 schema 的 `key_binder` 把 Tab 转发为 `Shift+Right`，把 Shift+Tab 转发为 `Shift+Left`。适用时由分段动作接管 plain Tab，只执行一次导航；否则按原规则处理。局部候选还需验证消耗范围、规范代码恰含一个音节和一个汉字。默认引擎的 `shde` 在首段 `sh` 会列出「时候」。
- 在共享资源增加 `lua/autoime_segment.lua`，用 schema 的命名模块加载，避免与用户的 `rime.lua` 冲突。隔离原型已经用随包 DLL 执行 Lua processor、原生 translator 包装和局部 filter。补充词、个人词和术语候选按原生 translator 来源解码 `Phrase.code`，主拼音用主词表解码。`autoime_words` 与主拼音同用 `autoime_user`，各 `Dictionary` 的音节编号解释不同。原型中 `shde` 首选「是的」带有补充词来源，规范读音为 `shi de`。正式实现须保持普通模式的候选及排序，部署、资源版本和离线安装与 Lua 文件一起验证。librime-lua 为 BSD-3-Clause，包内须核对现有声明覆盖。
- 分段会话关闭原生 `_auto_commit`，最终选择可取完整预览且仍无引擎 commit。`Memory::OnCommit` 在原生 commit 通知中写词频，不能以现有按文本删除的失败补偿代替。原生延迟 commit 可产生 `shi de` 整词，也实测有跨词表音节编号报错和句子零计数成分记录；选定的产品路线是先冻结最终正文和规范读音，宿主成功后由所有者仅调用一次 `Memory:update_userdict` 写入完整项，并清除未提交的原生组合。拒收、撤销、切焦和超时只清除会话待确认项。普通非分段输入仍遵循现有流程。整词确认要有独立的提交标识和会话校验；共享 DB 上不回滚普通输入的交易，完整项写入须刷新原生 tick 并确认已落出可撤销事务。
- 忘记入口先以候选的真实词条身份查询 `autoime_user`；精确匹配后调用同一原生接口，以 `commits=-1` 标记该词条。保留系统词、其他读音和显式短码。T-04/T-05 须验证简繁转换前后的词条身份、并行会话与重开；来源不明时只允许正常选词，禁用忘记。
- V-06 的失败注入放在生产 `ITfContext::RequestEditSession` 和实际正文编辑边界，分别制造同步拒绝、编辑会话执行失败和迟到回调时焦点代次失效。每组都检查正文、待确认标识、另一个会话的已学习记录和原生词库计数；隔离引擎回放只用于机制对照。

| delta_id | add/modify/retire | docs/specs 目标 | before/after rule | rationale | acceptance IDs |
|---|---|---|---|---|---|
| SD-01 | add | docs/specs/autoime/segment-selection-learning.md | 定义一次性分段操作、前缀/后缀、输入范围、统一提交、学习/撤销及兼容边界 | 将用户交互落实为引擎/宿主可共同验收的合同 | AC-01–05 |

## 6. 测试设计

产品用例待执行；T-01 的原生机制回放见 §9。work 负责实现和定向回归，review 复核真实路径与反例，merge 负责冻结后的受影响模块联合验证。独立上下文顺序复用同一树，不要求另起并行 agent。前期用源码与自动回放，最后集中做宿主体验验收。

复用 `windows/ime/tests/key_router_test.cpp` 与 `windows/probe/rime_probe.cpp`，新增合成事件语料 `shared/tests/segment-selection.json`（新文件）。现有 probe 没有该事件格式的执行入口，T-01/02 明确新增 `--segment-cases FILE` 与仅执行该组的选择能力，不能把未实现参数写为已可运行。补充范围快照、提交计数与测试用用户词频读取断言；学习证据不能只比较可能被元数据改动影响的目录哈希。

| Case | 行为/反例与独立判据 | AC |
|---|---|---|
| V-01 | `shide` 分词只列首音节字；选「是」后仍有 `de`，宿主 commit=0；最终「是的」仅提交一次。键盘与按钮两入口同义 | AC-02/03 |
| V-02 | `zhangruolan` 两条路径：张＋若兰、张＋若＋兰；每次局部选择后恢复自动预测，最终文字一致；补四音节合成词避免只支持三字 | AC-02/03 |
| V-03 | `sd/shid/shde` 的边界与完整读音；`xian` 与 `xi'an` 对照；单音节、无效拼写、空闲/英文/敏感输入、配置 Tab/竖线的有效与无效上下文 | AC-01/02 |
| V-04 | 首段误选后回到边界撤销并重选；局部模式重复分词退出、Esc/失焦取消、原选区恢复。被撤销的完整结果无学习增量 | AC-03/04 |
| V-05 | 新造二/三字合成词、已有低排名词、多音字词分别完整确认；读取学习记录与实际排名，首次可召回、重复选择有提升，正常重开后全拼/简拼/混输仍可见 | AC-04 |
| V-06 | 重复 Test→Down、Down-only、旧候选页点击、过期焦点、同步/异步 TSF 提交失败：成功仅一份正文和一次学习，失败/取消无本次完整词学习；不能只调用引擎 API 代替 TSF 失败注入 | AC-03/04 |
| V-07 | 忘记指定词＋读音后重开：个人贡献消失，系统词/其他读音/显式短语仍保留；两会话先后提交不同词，再取消其中一组合，另一会话成功学习保留 | AC-04/05 |
| V-08 | 原有普通输入与 073 修复控制、升级资源与个人数据保留；同构建在记事本/Edge 用按钮和快捷键完成两条造词路径，按钮不抢焦点 | AC-02/05 |

T-01 合成对照使用「事得」`shi de`，记录零个人贡献、首次自然候选召回及同文字 `shi dei` 独立保存。排名对照使用 PLAN-078 已记录的 `lixian`「李显」，实施时重新记录当前资源排名。四音节延长用「张若兰德」`zhangruolande`。`xian`、`shi` 为单音节对照，C API 注入原串 `123` 为无音节对照，`autostack` 为显式英文译码对照。

使用独立用户目录及固定引擎/资源，学习前后对照各自初始化，严禁 probe 指向日常输入数据。程序化分例不得暗中构建工具；先在实施树通过现有 `windows/ime/build.cmd -DCMAKE_BUILD_TYPE=Debug`、`windows/probe/build.cmd -DCMAKE_BUILD_TYPE=Debug` 或其等价受限目标准备产物，再执行针对本包的组。旧长套件不因单个反例修复重复全跑。

新增自动用例（含其 setup/cleanup）逐例 ≤10 秒并记录时间；首次词库准备独立计时，人工宿主走查记录操作与耗时，不假报为自动单测。若用例超时，修复准备/隔离机制，不减少所需断言。手动体验仅在功能与自动回归完成后统一进行。

## 7. 验收标准

| ID | owner_stage | 条件 |
|---|---|---|
| AC-01 | work | T-01 以锁定源码/真实引擎证据确定分段范围、实际读音、学习和取消机制，消除 §5 的关键实现假设；V-03 有合法/非法对照 |
| AC-02 | work | V-01/02/03/08 证明一次分词、选择后自动恢复、可重复分词，按钮与两种可配置按键符合约定且不侵占其他输入 |
| AC-03 | work | V-01/02/04/06 证明锁定前缀仍在同一组合，撤销/取消/拒收正确，键盘和鼠标共享一次最终提交 |
| AC-04 | work | V-04/05/06/07 证明完整词及实际读音只在成功提交后学习一次、排名收益与跨实例持久化；取消/失败/重复回调不误学，多会话互不覆盖 |
| AC-05 | work | V-07/08 通过，最小忘记学习入口可用，升级保留个人数据；说明配置及使用方式，交付离线所需全部材料 |
| AC-06 | review | 同一实施树复核 AC-01–05、规范增量、测试时长和未覆盖边界；关键机制未闭合不得以开关存在或 fake target 通过代替 |
| AC-07 | merge | 合入经复审代码/规范，记录冻结的受影响模块联合验证、交付包及与 073 的集成身份，归档计划 |

## 8. 执行步骤

如 harness 有 TODO 工具，实施前登记下列稳定 ID。T-01 可独立开始；实现写入前创建/核验专属工作树，先协调与 073 的共享文件。尚未完成项均保持未勾选。

- [x] T-01 核实原生分段与学习机制

  owner_stage=work。读取锁定版本 navigator、script translator、user dictionary 及本仓适配/TSF 路径；用已有 probe 的最小扩展检验范围变化、完整读音和学习时机，冻结 §5 决策及合成语料、失败注入方式。AC-01。取消或 TSF 拒收仍会误学时不得进入完整实现前宣称方案已可用。

- [x] T-02 实现分段状态与可配置按键

  owner_stage=work，依赖 T-01。修改 `windows/ime/key_router.*`、`rime_engine.*`、必要 shared schema 及新会话组件，接入自动/局部切换、原始范围与后缀恢复、Tab/竖线配置。实现事件语料入口，跑 V-02/03。AC-02。

- [x] T-03 接通候选窗与 TSF 组合操作

  owner_stage=work，依赖 T-02。修改 `candidate_window.*`、`textservice.*`、必要 `edit_model.*` 与现有 fixtures，接通分词按钮、高亮、锁定前缀、撤销、焦点/版本保护及最终提交确认。跑 V-01/02/04/06 的编辑部分。AC-02/03。

- [x] T-04 实现整词学习与持久化

  owner_stage=work，依赖 T-01、T-03。按已验证方案接入最终文字/规范读音和学习确认，避免原生学习双计数；保持正常候选排序、取消清理与多会话隔离。跑 V-04/05/06/07 的学习部分，记录真实词频与前后名次。AC-04。

- [x] T-05 提供误学撤销与配置说明

  owner_stage=work，依赖 T-04。添加候选的最小“忘记学习”操作及准确词条身份校验，更新 `windows/README.md`、`shared/resources/README.md` 和 SD-01 草稿；跑 V-07。AC-05。完整管理 GUI 不在此任务内。

- [x] T-06 集成离线包并集中验收

  owner_stage=work，依赖 T-05。沿 `windows/installer/build.cmd`、`autoime-setup.iss` 打包实际新增材料、更新资源版本，核对 073 的修复已集成，定向执行升级/回归与 V-08 集中宿主走查；记录版本、场景、输入体验和剩余问题。AC-02/05。

- [x] T-07 最终复审

  owner_stage=review，依赖 T-06。同树复核真实提交/学习路径和取消反例、SD-01、各项可复现证据与每例时长。AC-06。

- [x] T-08 合入与归档

  owner_stage=merge，依赖 T-07。冻结后验证受影响模块联合范围，交付规范/源码/包，归档并按工作树和证据规约清理。AC-07。

## 9. 复审记录

2026-11-30 按用户确认，在 AutoInput 独立仓由 PLAN-076 改号为 PLAN-010。计划修订与任务状态沿用，以下记录保留当时的编号。

2026-11-25：本轮建立 r1，并向 073 增加范围互链。此前 073 的“部分提交与普通学习验证”保留，本包新增显式分段入口、统一组合与完整词学习事务，不以拆包撤销原验收。全部产品用例 NOT_RUN；未修改源码、运行产品构建、变更用户词库或安装版本。

取号：在 main 调用 `scripts/new-plan.sh autoime-segment-selection-learning`，Git Bash 启动返回 `-1073741502`，未产生文件，计数仍为 076。随后以原生 PowerShell 独占打开 `.next-id`，复核活跃/归档编号、以 CreateNew 创建本文件并推进至 077；锁内分配完成，无覆盖现有计划。此回退只涉及可写的计划文件，不改 Git 元数据或脚本。

stage: new | plan_id: PLAN-076 | plan_revision: 1 | outcome: pass | next: work/T-01（实施环境就绪后） | tasks: T-01–08 | acceptance: AC-01–07 | implementation/tests: NOT_RUN

文档验证：迁移前首次路径检查发现 AutoOS 实验目录的 `experimental/autoime/README.md` 不存在，已更正为实际 `windows/README.md` 并补充 installer 入口。修订后 41 项结构、任务数/唯一 ID、Markdown 链接、源文件路径及编号检查通过，耗时 0.283 s；`.next-id` 的 `git diff --check` 通过。产品测试未运行，没有新增已执行的产品用例。

保存/提交：076、073 r3 与 `.next-id=077` 已写入主检出。按取号纪律尝试只暂存这三份文件，`git add -- ...` 返回 exit 1：无法创建 `.git/index.lock`（Permission denied），因此未提交。没有重试、改动其他暂存内容或操作已有工作树。

2026-11-30 `/goal 实现计划010` 启动 r1，授权当前计划范围内的实施、复审和归档。基线 `ba9db4eeb5b2bc52f7def321efdc00aaa87fa0d5`，librime 1.13.1 源码提交 `1c23358157934bd6e6d6981f0c0164f05393b497`，Windows DLL SHA256 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`。T-01 单独用临时 ctypes 探针加载同一锁定 DLL 与仓库 schema，替代对主检出 probe 源码的改动。仅使用独立档案和暂存共享数据。`--segment-cases` 尚待 T-02 实现。

| T-01 调研回放 | 判据与实测 | 准备 / 实测 / 总耗时（秒） |
|---|---|---|
| `python native-segment.py navigation-3 navigation` | 退出 0。`shide`、`sd`、`shid`、`shde`、`xi'an` 的首范围分别结束于 3、1、3、2、3，`shi` 与 `xian` 均无缩短。 | 2.097 / 0.011 / 2.243 |
| `native-segment.py` 的 `cancel-3` / `early-3` / `deferred-3` / `accepted-3` | 4/4 退出 0。局部确认后取消及最终预览后拒收，用户库各 0 行。原生自动提交与延迟后显式 commit 各写 `shi de`「是的」`c=1`。原生自动或显式 commit 同时提示补充译码器的数字音节解释错误。 | 准备 1.914–1.991 / 实测 0.001–0.002 / 各总计 2.104、2.307、2.144、2.084 |
| `native-segment.py` 的 `mixed-3` / `name-3` | 2/2 退出 0。`shde` 学到 `shi de`，张＋若兰的原生学习记录为 `zhang ruo lan`「張若蘭」`c=1`，另有两条 `c=0` 成分。 | 准备 1.947–2.072 / 实测 0.002–0.004 / 各总计 2.197、2.079 |
| `python tag-probe.py tagged-2 tagged` | 退出 0。Lua 按译码来源解码，`shde` 局部过滤掉「时候」，保留原生单字排序，`123` 原串不变。 | 3.386 / 0.033 / 3.936 |
| `python lua-controls.py lua-2 lua` | 退出 0。`sd/shid/shde` 中「是」均解码为 `shi`。另一会话在 `shide/sd/shid/shde` 均能自然召回「事得」。忘记后原生导出 `shi de` 为 `c=-1`，同文字 `shi dei` 仍是 `c=1`。 | 2.616 / 0.012 / 3.018 |

耗时为本次隔离调研，未运行产品回归或 TSF 夹具。首次导出调用的函数槽定位错误，随后以 DLL 的原生词库快照接口重跑并核对真实词条。原始证据位于 `D:/autostack/plan-artifacts/plan-010-auto-input/`，`tagged-2.log` SHA256 `9D970438C6FAE438FA7C67CFA7DC1A8DB8CBEAECFE608FF8FB870ABF959CCBD1`，`lua-2.log` SHA256 `1B64ADD9BEBB80AB0022B6A8CC09617D4475898B7D6979563C1D2BDF508C7AD1`。AC-01 由上述原生机制回放闭合，AC-02–07 待执行。

stage: work | plan_id: PLAN-010 | plan_revision: r1 | outcome: blocked | worktree_path: pending | base_commit: ba9db4eeb5b2bc52f7def321efdc00aaa87fa0d5 | task_ids: T-01 verified, T-02–T-06 pending | blockers: unowned overlapping main checkout changes | next_responsible_role: user then work/T-02

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 1 | from: work | to: work | status: executing | outcome: waiting | worktree: pending | commit: ba9db4e | next: user

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 2 | from: work | to: work | status: executing | outcome: waiting | worktree: pending | commit: ba9db4e | next: user

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 3 | from: work | to: work | status: executing | outcome: blocked | worktree: pending | commit: ba9db4e | next: user

2026-11-30 用户恢复目标后，从 `01659c0acb07574c739c0a4f165233ea1e8e8a8e` 建立 `D:/autostack/.wt/input-010/auto-input`，分支 `codex/plan-010-dev`。PLAN-002 句点修复 `ce1ad13` 已纳入基线。T-02–T-05 的源码、跨平台事件语料和规范草稿提交为 `710070cd451bcfb8a8fb8844b97508209871c84b`。原有主检出未提交债务记录未纳入计划。

| 自动验证 | 退出与覆盖 | 计时 |
|---|---|---|
| Debug `rime_probe --segment-cases shared/tests/segment-selection.json` | 0。14/14，覆盖全拼、简拼、两种混输、显式边界、四音节、两种人名流程、撤销、后缀编辑、非候选提交、取消和确认。固定词「李显」排名 2→1。 | 词库准备 3.847 s，各例 0.025–0.086 s。 |
| Debug `autoime_fixture` 定向组 | 0。9 例、3695 项断言，47 例本轮未选。真实引擎分段、竖线、非法配置回退、学习重开、TSF 请求/写入/迟到回调、候选窗鼠标事件、真管道加解码及原 Shift/标点回归。 | `segment_selection_real_engine` 1.803 s、`tsf_segment_commit` 0.772 s、`segment_pipe_binding` 6.007 s、`segment_invalid_binding` 5.565 s、`segment_learning_reopen` 1.895 s；候选窗 0.023 s、真管道 4.933 s、标点 2.375 s、Shift 3.754 s；用例合计 27.127 s。 |

TSF 夹具用生产编辑路径向 `ITfContext::RequestEditSession` 注入同步拒绝、正文写入失败和切焦后迟到回调，读取同一原生词库确认均无计数增加，并核对原选区恢复。同步和异步接受各写一次正文、增加一次学习。独立重开先调用原生 finalize，验证另一个会话成功学习不受取消影响，指定读音准确忘记，其他读音、系统词和显式短语保留。早期夹具的 librime 未关闭，混跑时全量部署曾读到上一个档案路径；补关闭后混跑通过。测试现场耗时按程序上报，日志见 `D:/autostack/plan-artifacts/plan-010-auto-input/`。夹具日志 `t03-fixture-verified2.log` SHA256 `E5B3844C0FB922D604918A05652726FE89B94015CDE481D69E632673288E2828`，事件日志 `t02-probe-verified2.log` SHA256 `1E32EDF948E203BE900A96FB0468817BAEAE804C04200FE98856035A829ED294`。

2026-11-30 T-06 离线包已构建。源码树 HEAD `ee92aabddb4e27d09f9da64c7d5b454f9e65ebb6`，候选包 `windows/installer/dist/AutoInput-PLAN-010-Setup-x64.exe` 为 34,199,745 字节，SHA256 `545D62927A3D6C7191E8B9CEF5EA48EA2B7EE20AA3A2341195C6E1AD541F132E`。安装 EXE 解包后 48 个安装文件逐一与暂存文件哈希相同，包含 Lua 分词资源。Inno 编译 31.781 s，保留管理员模式使用本地用户目录的构建告警。暂存验收 29/29，隔离安装布局部署 8.220 s、冻结候选探针含字典准备 9.864 s，算上升级及校验整组 22.0 s。包内资源分词语料 14/14，准备 3.243 s，单例 0.025–0.081 s。分别用解包产物为记事本和 Edge 预部署了空白隔离档案，准备 10.114 s 和 4.549 s。

包证据 `t06-installer-build.log` SHA256 `8FEC440E8386F3EA9892A5C0EA607E81EEB7770A3D07BF8475F6C1660BC9689C`，`t06-package-gate.log` SHA256 `5F6F1BF0E28A685AF59DD8CAB83F1A1D942260E7FCA389D27C03D75849AE9B3A`，`t06-package-segment.log` SHA256 `CDF5C26189D87753249A62ABF524B5CCB44B2D57686F9C31A065187939C7EC57`，`t06-package-extract-payload.sha256` SHA256 `B54A1A2F71CF2759BA2E1BE0963BE7F8A5D1379457C679E287BA0BD4138CA7DE`。V-08 的真实宿主结果待记录。

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 4 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-010/auto-input | commit: ee92aab | next: user/T-06 Windows host environment

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 5 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-010/auto-input | commit: ee92aab | next: user/T-06 Windows host environment

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 6 | from: work | to: work | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-010/auto-input | commit: ee92aab | next: user/T-06 Windows host environment

2026-11-30 用户同意本机升级并通过系统 UAC。离线包安装退出 0，TSF 同一 GUID 已启用，注册路径匹配，文件版本为 0.3.15.0，无需重启。已安装的 DLL、引擎、部署工具和 Lua 均与解包哈希一致。宿主使用各自预部署的隔离档案及实际包的共享资源，通过引擎进程命令行确认隔离目录。记事本使用空白验收文档，Edge 使用本地 textarea 和独立浏览器档案，均以真实键鼠操作。

| V-08 宿主 | 结果 | 实测用时（秒） |
|---|---|---|
| 记事本 11.2609.11.0 | Tab 路径「张＋若兰」，两次点击分词按钮走「张＋若＋兰」。两条路径保留后缀预编辑，最终只显示一份「张若兰」。两次物理点击前后宿主和编辑元素焦点相同，按钮路径按一次 Ctrl+Z 即回到空文档。普通输入及 Shift 标点输出「你好；：+」。 | 快捷键从首段快照至结果 18.548，按钮从分词前快照至结果 32.517（含查看候选）。 |
| Edge | 同样两条路径，两个 DOM 记录均为一次 compositionstart、一次 compositionend、零 blur，最终值「张若兰」。两次按钮点击前后原生编辑焦点相同。普通输入及 Shift 标点同样通过。 | 快捷键 2.747，按钮 3.411（各含驱动启动与记录读取）。 |

宿主首次脚本分别遇到记事本用子进程承载窗口、Edge 调试端返回数组。调整身份检查与记录读取后重新执行，通过。Edge 快捷键初次被外部切焦打断，驱动未继续发键，恢复后在干净输入框完整重跑。未增加产品测试用例。安装证据 `t06-live-install.log` SHA256 `3D1040BBDBF342951FB25037F53B274C7B19AC57E0C726F27A56AA65B9F1C92F`，宿主六项复核 `t06-live-host-acceptance.log` SHA256 `1D2DA162922E1B10758734BB3FF349B5D739019266E6DD1684E016921725000E`，Edge 快捷键/鼠标原始 DOM 分别为 `42F9D2945B2862413CEC8FD540E445A33FF7C3FFF941182CD522018F5E9978DB`、`948257E8E45F24DD0BC2D34212F494E36689A1CBB5CF43075CC6A20A3A400F21`。

stage: work | plan_id: PLAN-010 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-010/auto-input | branch: codex/plan-010-dev | base_commit: 01659c0acb07574c739c0a4f165233ea1e8e8a8e | code_commit: ee92aabddb4e27d09f9da64c7d5b454f9e65ebb6 | dependency_revisions: librime 1.13.1/1c233581, AutoLang 444d8917, AutoUI b436658a, AutoWeb 5d974063, AutoDown 456c86ac | task_ids: T-01–T-06 | evidence: AC-01–05/V-01–08, 包与两个注册宿主通过 | blockers: none | next_responsible_role: review/T-07

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 7 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-010/auto-input | commit: ee92aab | next: review

T-07/F-01（AC-02、V-03，归还 T-02/T-06）。原合同要求剩余至少两个可解析音节。使用同一 Debug `rime_probe --segment-cases` 和 0.3.15 原安装 EXE 解包的 DLL、词库及 Lua，在隔离空档逐个输入 `niuuuu`、`zhangv`、`zhangvruo`。三者应没有分词入口，实际均报告可分词。独立确认 `zhangv` 可进入局部、选「张」，组合变为「张 v」，最终未提交。Lua 边界判断只检查当前候选首个音节终点在原串末尾前，未要求该音节路径覆盖剩余拼写。合法的 `shide` 与单音节 `xian` 对照均通过。修复后用非法首/尾、中间非法和合法全拼、简拼、混输、显式边界、确认前缀后的后缀及原 Tab 路径复验，重封离线包并验证替换后的宿主路径。学习事务和 IPC 的已有证据可沿用到未改的代码。

复审反例准备 4.664 s，单例 0.013–0.097 s，整组 4.985 s，2/5 通过。反向观测准备 5.364 s，`zhangv` 明确复现 0.083 s，`niuuuu` 未命中选定的「你」候选，故只据首轮确认其入口错误。原始结果 SHA256 `A5A0C84E49F58BEA2D8C766B7DDBF84147937A90A09D53989089106D8596E400`、`629B610E92842579DE1232AA35FC0573D081FDE05E0B7662056D6CAE1D71AD54`。

stage: review | review_scope: final | reviewer_identity/limitations: 同一会话按冻结源码及原始证据复审，未指定独立审查人 | plan_id: PLAN-010 | plan_revision: r1 | outcome: needs_fix | worktree_path: D:/autostack/.wt/input-010/auto-input | branch: codex/plan-010-dev | reviewed_commit: ee92aabddb4e27d09f9da64c7d5b454f9e65ebb6 | base_commit: 01659c0acb07574c739c0a4f165233ea1e8e8a8e | dependency_revisions: librime 1.13.1/1c233581 | spec_inputs: SD-01 56689C71F521E6507DE0080B2706E06B92A04595F0547D104AB5EF4D81D06A45 | acceptance_results: AC-01/03/04 证据保留，AC-02 失败，AC-05 待新包和宿主补验 | pending_closeout_gates: T-08 | findings: F-01 | evidence: 两组独立现场反例 | next: work/T-02 and T-06

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 8 | from: review | to: work | status: executing | outcome: needs_fix | worktree: D:/autostack/.wt/input-010/auto-input | commit: ee92aab | next: work

F-01 修复 `c6d94a8d1eb53d4d9863e994fea8d3c710500807`。Lua 仅在 librime 原生候选的有效音节跨度覆盖完整待选拼写、且跨度包含至少两个音节时开放分词。当前高亮是较短的原生前缀时，首个候选可提供完整路径；短候选自身不再作为后缀有效的证据。对现有单音节、简拼、混输、分隔符及已锁定前缀的合法后缀回放。运行 Debug 事件语料 15/15，准备 4.238 s、各例 0.015–0.051 s、整次 4.602 s。新增 `invalid-spelling` 0.019 s，覆盖三个非法拼写、Tab 保持非分词及合法 `zhangnv` 对照。审查扩展四类非法位置和合法对照 6/6，准备 4.342 s、各例 0.014–0.016 s。

复验重新打包 39.551 s，安装包 SHA256 `BE43E5E4F583E1B8622BB89BE999C36114D4611A951D8006AE5A1CD46724E682`，解包 48/48 与暂存相同，和原 0.3.15 首候选比较仅 Lua 资源变化。Lua SHA256 `2AD7BEBBF99A7F606D9CCC2E9BDEB54738511242E7083C6FA5CB5198687DDD87`。隔离离线验收 29/29，部署 5.165 s、冻结回放含准备 9.722 s、总计 20.0 s。用户确认 UAC 后同版覆盖安装成功，无需重启。注册仍为 0.3.15.0，实际已安装 Lua、两个宿主隔离档案的部署资源均核对为以上哈希。

| F-01 修复后宿主 | 结果 | 实测用时（秒） |
|---|---|---|
| 记事本 | `zhangv` 保留原文，候选窗仍可选字且没有分词按钮；「张＋若兰」和「张＋若＋兰」均得到「张若兰」，按钮路径两次物理点击时焦点不变。 | 无效拼写 3.090，快捷键 2.673，按钮 3.515，均含打开独立测试文档。 |
| Edge | `zhangv` 保留原文，原生候选窗没有分词入口；两条路径各获一次开始、一次结束、最终一份「张若兰」。按钮路径两次物理点击后保持焦点，有一次外部失焦发生在整词提交后。 | 无效拼写 3.001，快捷键 2.842，按钮 3.954，均含驱动与记录读取。 |

原始证据 SHA256：15 项事件 `5AEE77264E3D83CD5ED6887214C4E982D5E28EF1AE49C9FD2BF7FACC2A364506`，6 项相邻反例 `88264E75D856C8D975467C2193FA48AC4D676B317B6C99B940029E51B9B00B84`，包验收 `A5F7D060FF46A6E4F7743441266B87699F0957C97E3BD117DC277ECCC6E8468A`，实际安装 `F15801EAB95ADC696E36C696713FC70FAA53E7DB874DB0BEE85C8D11FC72DBEF`，实际宿主汇总 `CF54FD454D304C44A7FA7CB10A0F4DF963182B816B3680D440DEDCB0013A2A3F`。前台被外部切走的未完成操作已保留原日志，结果使用独立复验。

stage: work | plan_id: PLAN-010 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-010/auto-input | branch: codex/plan-010-dev | base_commit: 01659c0acb07574c739c0a4f165233ea1e8e8a8e | code_commit: c6d94a8d1eb53d4d9863e994fea8d3c710500807 | dependency_revisions: librime 1.13.1/1c233581；其余不变 | task_ids: T-02, T-06 | evidence: F-01 修复、15 项回放、双宿主和新版离线包 | blockers: none | next_responsible_role: review/T-07

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 9 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-010/auto-input | commit: c6d94a8 | next: review

T-07 复审使用最终 EXE 解包的锁定 DLL、共享词库和修正 Lua 重放首轮三项失败及两项原对照，5/5，准备 4.307 s、各例 0.017–0.021 s、整次 4.460 s；日志 SHA256 `5276438EA68C09D48BF23B0CF633481C186459AD518FDAB7BD82DCB8726A47FE`。确认完整候选跨度从原始音节图生成，`xian` 不因存在其他解释被无条件拆分；GL 目标未单独登记，SD-01 只新增 AutoInput 拼音规范，未替代其他规范，不改派生索引。

| 验收 | 结论与证据 |
|---|---|
| AC-01 | V-03/T-01 锁定 DLL 的原始调研及最终反例通过，宿主未改键盘/按钮入口的选择规则。 |
| AC-02 | V-01–04/08 通过。复审检查原生范围、快照版本检查、键盘及鼠标共同会话。F-01 两批完整替换包反例和双宿主通过。 |
| AC-03 | V-04/06 通过。检查 `FinalizeComposition`、同步/异步成功确认、请求/写入拒收、迟到回调、恢复原选区；沿用未改的 TSF 夹具及实测 DOM。 |
| AC-04 | V-05–07 通过。检查 owner 会话和 token 更替、锁定版原生词典只增一次、重复拒绝、同字不同读音独立；沿用并复核原生计数、关闭后重开数据与「李显」名次 2→1。 |
| AC-05 | V-07/08 通过。忘记入口按原生文字和读音、按版本验证；个人词表和短语的版本升级结果、最终包及宿主均有证据。 |

复审未新增长期测试，保留 work 新用例时长。合入前冻结联合回归仍由 T-08 执行。

stage: review | review_scope: final | reviewer_identity/limitations: 同一会话按冻结源码及原始证据复审，未指定独立审查人 | plan_id: PLAN-010 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-010/auto-input | branch: codex/plan-010-dev | reviewed_commit: c6d94a8d1eb53d4d9863e994fea8d3c710500807 | base_commit: 01659c0acb07574c739c0a4f165233ea1e8e8a8e | dependency_revisions: librime 1.13.1/1c233581, AutoLang 444d8917, AutoUI b436658a, AutoWeb 5d974063, AutoDown 456c86ac | spec_inputs: SD-01 56689C71F521E6507DE0080B2706E06B92A04595F0547D104AB5EF4D81D06A45 | acceptance_results: AC-01–06 pass | pending_closeout_gates: T-08 affected AutoInput union | findings: F-01 closed | evidence: reviewed package BE43E5E4, F-01 5/5, work readiness and real hosts | next: merge

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 10 | from: review | to: merge | status: reviewed | outcome: pass | worktree: D:/autostack/.wt/input-010/auto-input | commit: c6d94a8 | next: merge

stage: merge | plan_id: PLAN-010 | plan_revision: r1 | checkpoint: prepared | reviewed_commit: c6d94a8d1eb53d4d9863e994fea8d3c710500807 | delivery_commit: 28079815b9d9996f6e5d8d9eb18a58a9a8b56217 | canonical: docs/specs/autoime/segment-selection-learning.md SHA256 56689C71F521E6507DE0080B2706E06B92A04595F0547D104AB5EF4D81D06A45 | docs: 六处路线、规范及历史导航链接 | bundle: 0.3.15 BE43E5E4F583E1B8622BB89BE999C36114D4611A951D8006AE5A1CD46724E682 | retention: plan-010-auto-input registered in-flight | frozen_union: pending; occupied workstation

### T-08 冻结联合回归

构建与回归前观测同机其它工作，实际等待 516.408 + 2.328 s，与测试耗时分开。固定交付提交 `28079815b9d9996f6e5d8d9eb18a58a9a8b56217` 的实现与复审 `c6d94a8d1eb53d4d9863e994fea8d3c710500807` 一致，只增加导航文档。使用 0.3.15 包内锁定 librime 1.13.1、当前共享资源、全新隔离目录和 Debug 动态运行时。复用源文件未变的 Debug 探针和本修订已通过的离线安装包、实装双宿主证据。

| 模块与命令 | 结果 | 准备、测试及进程墙钟（秒） |
|---|---|---|
| `windows/ime/build.cmd -DCMAKE_BUILD_TYPE=Debug -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDebugDLL` | 显式构建退出 0 | 6.814，独立准备 |
| `windows/ime/build/autoime_fixture.exe` 全部 | 56/56，4713 项检查，退出 0 | 用例和所需部署 46.176，进程 46.269 |
| Debug `rime_probe --segment-cases shared/tests/segment-selection.json` | 15/15，退出 0 | 准备 2.980，单例 0.014–0.043，进程 3.346 |
| Debug `rime_probe --schema autoime_pinyin --cases shared/tests/pinyin-quality.json --cases-only` | 61/61，14 项强制召回通过，退出 0 | 部署 2.995，进程 6.868 |
| `pwsh -NoProfile -File windows/ime/tests/run-t04.ps1 -RimeDll <包内 DLL> -SharedDataDir <包内 data> -Keep` | 冷启动、热重载、缺引擎、回退、回滚、升级、并发 32/32，退出 0 | 各场景合计 19.984，进程 28.064 |

冻结夹具新增原生用例逐例为 `segment_selection_real_engine` 0.573 s、`tsf_segment_commit` 0.469 s、`segment_pipe_binding` 3.611 s、`segment_invalid_binding` 3.120 s、`segment_learning_reopen` 0.751 s；全部通过 10 s 限制。`invalid-spelling` 本轮 0.019 s。没有新增 T-08 产品用例，清理、发现阶段未分别计时。首次拼音回放漏传 `--schema`，实际使用朙月简体，48/61、退出 5，6.233 s；指定正确方案复跑通过，不改语料或产品。原日志 SHA256 `947938AC8372006DDC31A5D65DE3FFC61D48A12BDB42D74C50E1FC33D374A277`。通过结果分别为夹具 `FDC2F870C5C2622E8D8E35E803BBC61172A3DBCD0FB74D1804E9F3C9E50009F2`、分词 `C0A7D7719AA6ED7C44F25DB379748E03FCCEF0096D54D89058996CC59877D6F2`、拼音语料 `C5224C21105873F69411015616C1D3F719DE889DA3CC1C9160389CDDFC08A0C9`、部署 `815B3BF11BBB51756E54D3728662CA93C5E37B1FA4596365D034659896F8C4AC`。

stage: merge | plan_id: PLAN-010 | plan_revision: r1 | checkpoint: landed | branch: main | from: 01659c0acb07574c739c0a4f165233ea1e8e8a8e | delivery_commit: 28079815b9d9996f6e5d8d9eb18a58a9a8b56217 | method: git rebase main（无需重写）及 git merge --ff-only | frozen_union: pass | main_smoke: pass

stage: merge | plan_id: PLAN-010 | plan_revision: r1 | checkpoint: canonical_verified | spec: docs/specs/autoime/segment-selection-learning.md | SHA256: 56689C71F521E6507DE0080B2706E06B92A04595F0547D104AB5EF4D81D06A45 | main: 28079815b9d9996f6e5d8d9eb18a58a9a8b56217 | package: 0.3.15 BE43E5E4F583E1B8622BB89BE999C36114D4611A951D8006AE5A1CD46724E682

主检出回放 `invalid-spelling` 1/1，准备 9.244 s、用例 0.155 s，连同已注册 DLL 版本与安装包核验共 12.086 s，退出 0。日志 SHA256 `2B7290AAB495D972C179063F27CC4073AA119080EED1E08C7A1FE67FDF7409EC`。当前合同见[分段选词与整词学习规范](../../specs/autoime/segment-selection-learning.md)。

stage: merge | plan_id: PLAN-010 | plan_revision: r1 | checkpoint: archived | path: docs/plans/archived/010-auto-input-segment-selection-learning.md | archive_commit: 8959562ce7096979e2fa821b61572712ede0e399 | completion_kind: delivered | evidence: 归档前 7/8，四条相对链接、六处入口链接和规范哈希通过；只剩清理

stage: merge | plan_id: PLAN-010 | plan_revision: r1 | checkpoint: cleaned | worktree_group: D:/autostack/.wt/input-010 removed | branch: codex/plan-010-dev removed | guarded: AutoInput、AutoLang、AutoUI、AutoWeb、AutoDown、证据目录均通过 reparse 检查 | evidence_scope: plan-010-auto-input deleted after fold; registry deleted-at-merge | holds: none

stage: merge | plan_id: PLAN-010 | plan_revision: r1 | outcome: pass | delivery_commit: 28079815b9d9996f6e5d8d9eb18a58a9a8b56217 | canonical: docs/specs/autoime/segment-selection-learning.md | archive: docs/plans/archived/010-auto-input-segment-selection-learning.md | release: AutoInput-PLAN-010-Setup-x64.exe, version 0.3.15, SHA256 BE43E5E4F583E1B8622BB89BE999C36114D4611A951D8006AE5A1CD46724E682 | tasks: 8/8 | acceptance: AC-01–07 pass | next: done

stage: goal | plan_id: PLAN-010 | plan_revision: r1 | round: 11 | from: merge | to: done | status: archived | outcome: pass | worktree: removed | commit: 2807981 | next: done

## 10. 待澄清事项

交互方向和计划拆分已经授权。T-01 已确定原生学习与宿主确认的衔接路线，T-02–T-06 按原验收实施。

2026-11-30 两项等待均已解除。句点翻页补修已单独提交并归档到 PLAN-002。本机升级获用户同意，复审发现的 F-01 已修复，记事本及 Edge 的隔离宿主验收通过。冻结回归通过，交付已合入 `main`，归档及临时工作树与证据清理已完成。

T-06 构建使用版本 `0.3.15`。PLAN-009 原包的 CLI 身份与当前源码相符，桌面管理器的已嵌入视图与当前工作树哈希不同，因此按发布配置重建桌面管理器。临时只读依赖检出位于 `D:/autostack/.wt/input-010/`，使用 AutoLang `444d8917`、AutoUI `b436658a`、AutoWeb `5d974063`、AutoDown `456c86ac`。离线 Cargo 元数据解析及构建通过，构建工作目录 `D:/autostack/plan-artifacts/plan-010-auto-input/manager-ui-release-build/`。

T-06 收紧分段后缀候选的原生读音约束，产品提交 `5703c2dabb5cceca3a89c4626aa95794c608d846`。在该代码上重放 14/14 事件，单例 0.090–0.302 s，词库准备 8.500 s。共享引擎、分段和 TSF 定向夹具 3/3、364 项断言，分别 9.565、1.006、2.332 s，词库准备 8.918 s。Release 静态 CRT 构建 14.438 s。`autoime_ime.dll` 文件版本 `0.3.15.0`，SHA256 `1152B9EFD3503B66598DE531B28D5FFF394F1AC58985440CEAC6153381AA689A`，所有者 SHA256 `3975137C311B4AF53B0DF254647EB181D4BAA92204184344428098C3B689B800`。

跨版本隔离回放从 PLAN-009 原包的 0.3.14 开始，先核对显式短语可召回，学习「李显」并正常退出，再用 0.3.15 Release 部署。三份个人文本文件哈希一致，旧学习 `li xian`「李顯」`c=1` 完整读回，正常候选和显式短语均可召回。原档和升级准备分别 19.271 s、10.135 s，最终读回用例 0.018 s。首轮发现原模板末尾无换行，追加测试条目会接在占位行后，已修复打包夹具 `ee92aab` 并用独立有效种子重跑通过。

后续方向：AI 辅助人名/地名词表可整理文字与多音字候选读音，用户确认后写入独立专名词库；完整学习词管理可在 009 基础上扩展，届时明确它与显式短码、系统词库的区别。两者均不阻塞本包，也不在本次验收中声称已实现。


### 迁入 AutoInput

迁入时保留当时的 drafting 状态。历史调研按原日期解读，实施前核对 078 交付和[共享引擎架构](../../design/07-auto-input-shared-engine.md)。后续计划在独立仓维护。
