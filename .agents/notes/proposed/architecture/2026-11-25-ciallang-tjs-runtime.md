# Ciallang 可切换脚本后端接入与 TJS2 替换

Status: active

## 任务与边界

用 Ciallang 执行既有 TJS 游戏脚本，保持 TJS 原生接口、游戏与插件可观察行为；TJS2 保留为差分基线。
第一阶段只做“脚本后端可替换 + 真实游戏可运行”，不删除 TJS 类型、绑定层或旧插件 ABI。
平台替换（Cocos/OpenCV 精简）与本任务分开验收。

目标游戏『天神乱漫』（`~/Documents/tslm`）。素材只读：所有运行都在 `out/game-smoke/`
的隔离副本上做，游戏插装、解包目录与截图也只写 `out/`。

## 当前状态（2026-12-02）

- TJS2 与 Ciallang 编入同一二进制，运行时用 `--script-backend=tjs2|ciallang` 选择，
  不再需要为换后端重新配置或重建（见 `cpp/core/tjs2/CMakeLists.txt`、`cpp/core/script/ScriptMgnIntf.cpp`）。
- 真实游戏可从标题进入第 1 章：skip 快进下 Ciallang 已推进到 `１.ks:1568`（此前
  `１.ks:1285` 因 GC 池耗尽直接崩溃），画面差异从“97% 像素不同”收敛到“局部残差”
  （1.ks:103 平均差 0.79、15% 像素，差值集中在文字抗锯齿与一枚加法混合效果层）。
- 仍未完成：整局推进（第 1 章之后）、存读档、音视频、正常退出、非 macOS 平台、
  点击等待记号的图像尺寸、`src_*` 转场源层尺寸，以及下面的 GC 池/根环问题。

## 差异与修复索引

下表是 2026-11-25 到 11-29 的历史结论压缩版；每条都已在真实游戏或语料上验证过，
详细日志在 `out/`（不入库）。行列含义：症状 → 根因 → 修复位置。

| 阶段 | 症状 | 根因 | 修复 |
|---|---|---|---|
| 接入 | 桥接测试导出回调释放触发 CRT 报错 | 代理终结协议重复执行脚本 finalize | 代理构造时 `TJS_CII_SET_FINALIZE` 清空终结入口，终结权归 VM |
| 接入 | 原生继承用例访问空 `tTJSScriptBlock` 崩溃 | 异常桥用空指针构造 `eTJSScriptException` | `CreateDiagnostic` 持有源码/文件名/行表 |
| 接入 | 原生属性存在性检查 `TJS_E_INVALIDPARAM` | `PropGet` 传空输出指针 | 改用临时 Variant，保留 `TJS_IGNOREPROP` |
| 解析 | 73 个系统脚本中 25 个解析失败 | 类体语句、调用目标白名单、下标 `++/--`、限定名 `extends`、`default` 后 `case` | 逐项补齐，KAG 系统脚本加载数 48 → 50 → 56 |
| 语义 | `new I()` 实例化嵌套类失败 | 嵌套类寄存器写进了另一 chunk 的编号空间 | 初始化器分配自己的寄存器并自行加载 nestedMeta |
| 语义 | `isDefined` 误判导致数组未初始化 | 缺失成员与 void 槽被混为一谈，对象 `typeof` 返回类名 | 新增 TypeOfMember 指令，对齐 TJS2 的 undefined/void/Object |
| 语义 | 默认构造参数栈损坏（`FastRegisterPool` 断言） | `run/freeCallFrame` 回收参数后又 `pop(cnt)` | 去掉重复扣除，补构造回归 |
| 语义 | `super.setPos` 报 “Not found property” | 类成员查找没有回退原生 facet | `Super`/类成员查找增加 native facet 回退，接收者取实例 facet |
| 语义 | `bgm.tjs` 裸名调用原生基类构造器失败 | 构造器直接对应原生基类时未就地初始化 | `HostObject::call` 支持构造时就地初始化原生基类 |
| 语义 | `super.<间接祖先>(...)` 未初始化派生实例的原生基类 | 只识别“直接原生基类” | 新增 `MarkSuperCall` 指令 + 桥接对祖先原生类 `initializeNative` |
| 语义 | `e!`/`!` 即时求值不继承调用者 this | EvalStr 新建帧未绑定 thisObj | `VMState::EvalStr` 继承 thisObj/thisData |
| 语义 | `[p]` 的 with 语句求值失败 | EvalStr 一律按表达式编译 | 先按表达式、失败再按语句编译，同一 eval 帧执行 |
| 语义 | 循环后局部变量变成宿主对象 | 赋值表达式返回局部槽寄存器并被循环 step 释放 | 局部赋值返回临时寄存器，绝不释放局部槽 |
| 语义 | `ll.font - 8` 对对象做算术 | 同上（寄存器被复用）+ 原生属性 getter 返回 facet | 同上；原生属性读改用实例代理作 objthis |
| 语义 | `%s` 只接受 String，普通告警升级为致命错误 | `formatString` 对 `%s` 直接 `asString` | `%s/%c` 复制参数后 `toString()` |
| 语义 | `String.escape()` 把非 ASCII 按 UTF-8 转义 | `escapeBackSlash` 按字节遍历 | 按 UTF-16 码元遍历，只转义控制字符/引号/反斜线 |
| 语义 | 点击标题按钮后 `Scripts.eval` 抛 `Invalid type get as String` | `escape()` 破坏日文 SE 名（同一根因） | 同上 |
| 语义 | 字面量 `"true"` 作条件为假（标题黑屏） | 字符串真值走严格整数解析 | 字符串真值复用 `stringToNumber` |
| 语义 | `Array.erase` 清空命令队列 | 与 TJS2 的 erase/splice 语义不一致 | 按 `tjsArray.cpp` 对齐 |
| 语义 | 隐式 void 返回补不上 | `patchVoidRet` 只看最后一条指令 | 函数体结尾无条件补 void Ret |
| 语义 | 类静态成员不沿基类链解析 | 只查实例所属类对象 | `classStaticInBases` 沿 `meta->extends` 解析 |
| 语义 | `delete dict[obj]` 抛类型错误 | DelProp 直接 `asString` | 与 GetIndex/SetIndex 一致先 `toString` 再 intern |
| 语义 | 原生插件用 `IsValid` 探测脚本成员恒失败 | 桥接缺少 `ScriptObject::IsValid` | 桥接按 `findMember`/数组边界实现 |
| 语义 | ncbind 挂接阶段访问悬垂代理 | 全局槽只持有临时 dispatch proxy | 批次用 Variant 持有类代理，End 时释放 |
| 语义 | `extends` 基类求值时机与 TJS2 不同 | 定义期就求值，重复求值 | 只在构造时求值一次并缓存 |
| 生命周期 | native Layer `invalidate` 无效，旧层越积越多 | 桥接从未向宿主转发 `Invalidate` | 通用 `invalidate/isValid` 入口 + finalize 帧退出后失效 |
| 生命周期 | 只靠“丢引用”的层不回收 | Ciallang 是 mark-sweep，且 `DataObject→NativeFacet→proxy` 构成 Handle 根环 | 未修，属引用计数/循环收集的独立范围 |

## 2026-11-30 起的详细记录

## 2026-11-30 执行轨迹差分（函数入口/返回、内置调用、条件分支）

状态/截图差分只能发现“结果不同”。为定位“第几次调用、参数/返回值的类型与值、条件分支走向”，
两个后端都增加了开关式执行轨迹（默认关闭），并用统一工具按事件序对拍：

- Ciallang：`CIAL_TRACE_EXEC`（`CIAL_TRACE_EXEC_LIMIT` 默认 20000、
  `CIAL_TRACE_EXEC_SOURCE=<源码名子串>` 窗口过滤）。事件：
  `C <seq> <文件:行> n=<函数名> argc= this= args=[类型(值)...]`、
  `R <seq> v=...`、`N <seq> <文件:行> argc= args=[...]` + `N <seq> r=...`（native 前后）、
  `B <seq> <文件:行> taken= cond=`。实现于 `external/Ciallang/src/vm/VMState.cpp`
  （invokeCallV 脚本/native 路径、Function::call、Test/CompareTest/比较指令 + JmpE/JmpNE），
  CallFrame 增加 traceSeq 关联入口与返回。
- TJS2：`TJS_TRACE_EXEC`（同名 LIMIT/SOURCE）。`CallFunction/CallFunctionDirect/
  CallFunctionIndirect` 入口+返回、`VM_JF/VM_JNF` 分支，实现在
  `cpp/core/tjs2/tjsInterCodeExec.cpp`；TJS2 的原生调用也走 FuncCall，因此记为 C。
- 对比工具 `tools/game-smoke/diff_exec_trace.py`：归一化函数名/接收者，把 Ciallang 的
  N 事件并成 C/R 与 TJS2 对齐，输出前若干处分叉与上下文；退出码 0/1/2 分别表示一致/
  分叉/无事件。

验证：Ciallang TJS 语料 251/251（13594 断言）、SDK `[sdk]` 73 用例/300 断言、宿主
`ctest -R '^Ciallang'` 26/26、两边 clang-format 检查通过；TJS2 目标构建通过并对真实游戏
产出 C/R/B 事件。确定性子窗口（AfterStartup.tjs 内纯函数/类调用，SOURCE=afterstartup）
对拍显示两侧都产出 C/B/R，首处分叉是 Ciallang 未记录 `new TrBox(5)`（类对象回落路径）
与 `print`（宿主桥接 HostObject 调用），与已知覆盖缺口一致，不是脚本语义差异。

已知缺口/下一步：补 Ciallang 类对象/`new` 回落路径与宿主桥接 HostObject 调用的 C/N 事件；
游戏级轨迹受定时器/宿主回调时序影响，需用 `*_TRACE_EXEC_SOURCE` 或全局开关限定窗口；
首个真实参数差异（1.ks 约 129 行 `env.layers[effect]` 的 visible/left）仍待按此轨迹追到
`show_lef` action 的具体调用参数。

## 2026-11-30 续：执行轨迹窗口与 [effect show show_lef] 调用序列

给两个引擎加脚本窗口开关：Ciallang 读 `global.__traceExecActive`（`CIAL_TRACE_EXEC_ALWAYS`
可跳过），TJS2 默认全量、实验性 `TJS_TRACE_EXEC_GATE` 会读同一个全局——但直接经
`iTJSDispatch2::PropGet` 读全局会破坏 TJS2 执行状态（真实游戏在 1.ks:117 报
“Cannot convert (int)1 to Object”），因此 TJS2 端脚本窗口暂不可用，正式对拍用
`TJS_TRACE_EXEC_SOURCE`/LIMIT 或全量+归一化。

在 1.ks 118–152 窗口对 Ciallang 抓取 `[effect show show_lef sync]` 的完整调用序列：
`env.tagfunc` 拆成逐条 `doCommand` → `show`（kagenvimage.tjs:1381 设 disp=SHOW，随后
`updateSkip`/`beginTransActionShow`）→ `sync` → `show_lef`（doCommand 返回 0：
`env.actions["show_lef"]` 在 Ciallang 与 TJS2 探针里都为 undefined，落入 `setTrans` 的
空转场回退）→ `tagname`。因此 show_lef 不是动作表项，之前把 1.ks:129 的
`env.layers[effect]` 状态差异直接归因于 show_lef 动作是错误的假设；下一步应比较
`show` 命令引发的 transition（beginTransActionShow/getTrans/setTrans）与图层 update 时序，
而不是动作参数。

## 2026-11-30 续：启动 → 标题的双后端差分（干净副本）

按用户要求对“开始游戏 → 游戏主页标题”做受控差分：同一份解包资源、同一份
`AfterStartup.tjs`、同一 `--game` 参数，跑到 `sysscn/title.ks:33`（`status=0`、
`mWait=2`）稳定 3 秒后抓状态与画面。两侧可执行文件为
`out/macos/ciallang/bin/krkr2`（SHA256 `cdba9c4e...`）与
`out/macos/tjs2-current/bin/krkr2`（`a0e29eab...`），macOS Debug、13:51 产物。
副本为 `out/game-smoke/diff-title-{cial,tjs2}-01`，均由同一
`out/game-smoke/tjs2-trace-09` 克隆，干净首跑前删除 `savedata/`；插装
SHA256 `01c7c06e...`，两侧逐字节相同。完整报告在
`out/inspect/diff-title-report.md`。

**一致的事实（干净首跑）：** 19 行标题状态逐行相同（`fore.base` 1280x960
vis=1；`fore.messages[0]` 1280x720 vis=1；`env.layers/characters` 均为 0）。
`fore.base`、`back.base`、`fore.messages[0/1]`、`back.messages[0]` 五张
无损 BMP 逐字节相同（`fore.messages[0]` SHA256 `f5982001...`）；
`snapshotLayer` 仅 max=1 的舍入差（mean 0.13），按既有说明不作为画面差异。
真实窗口标题/bounds 相同（`天神乱漫 LUCKY or UNLUCKY!?`，1280x724 @ (0,29)），
窗口截图只有 webp 编码噪声（mean 0.19、max 20）。启动日志除下述 5 行外逐行一致，
插件 `6 Success / 7 Failed` 相同。截图：
`out/inspect/diff-title-clean-{cial,tjs2}-window.webp`。

**差异 1（确定，语言语义）：`class X extends Base` 的基类表达式求值时机。**
Ciallang 在类定义时求值 `Base` 并触发全局 getter，TJS2 延迟到 `new`；Ciallang
在 `new` 时还会重复求值。真实游戏表现为 Ciallang 在 `DialogLayer.tjs` 加载期间
嵌套加载 `CheckBoxLayer/EditLayer/SliderLayer`，并把 `Plugin.tjs` 提前到
`world.tjs` 之前；TJS2 只在实例化时加载（`Plugin.tjs` 出现在 `Startup script
ended` 之后）。最小复现 `out/game-smoke/lazy-extends-probe/startup.tjs`（带
`getter` 的 `LazyBase` + `class Derived extends LazyBase`）实测：
Ciallang `LAZY-DEF hits=1`、`LAZY-NEW hits=3`；TJS2 `0`、`1`。

**差异 2（非端口差异）：`savestruct.dll` 依赖 savedata 状态。** 无 savedata 的
干净首跑两侧都加载；复用已有 `savedata/` 的后续运行两侧都不加载。差分测试必须
删除 savedata 或每轮用新副本，不能把它记成 Ciallang/TJS2 差异。

**差异 3（工具缺口）：启动窗口轨迹暂不可对拍。**
`CIAL_TRACE_EXEC=1 CIAL_TRACE_EXEC_ALWAYS=1 CIAL_TRACE_EXEC_SOURCE=initialize.tjs`
得到 296 个事件（B165/C61/R58/N12），TJS2 同源过滤 1070 个（C454/R454/B162）。
首处分叉是 Ciallang 未记录 `System.getArgument` 宿主桥接调用；仅比 B 事件仍为
165 vs 162，Ciallang 把函数内分支记成 `initialize.tjs:1`、`cond=void`，TJS2 为
`:125`、`Integer(0)`。这是轨迹覆盖/行号/条件值口径问题，不足以判定语义；
需先补宿主桥接 C/N、修正分支位置与条件值。既有 AfterStartup 8 事件窗口结论不变。

**启动耗时（干净首跑、无 trace、Debug）：** Ciallang vs TJS2：Startup script
ended 1.89s vs 1.15s；脚本加载 1350ms vs 672ms；KAGMainWindow 构造 206ms vs
158ms；到 title.ks:33 12.91s vs 11.93s；加载行数 64 vs 61。Ciallang 启动约慢
0.7-1.0s，主要来自脚本加载；开场固定等待一致。单机单次样本，不作性能结论。

证据：`out/inspect/cial-clean.log`、`tjs2-clean.log`、
`out/inspect/diff-title-{cial,tjs2}-run1-{run,trace}.log`、
`out/game-smoke/lazy-extends-probe/{cial2,tjs2b}.log`。未验证：点击 START 后的
正文、存读档、音视频、正常退出，以及非 macOS 平台。

## 2026-11-30 续：修复 extends 基类求值时机（差异 1）

**改动**

- `external/Ciallang/src/gen/IRGenerator.cpp`：删除类定义期发射的
  `GGlobal(parentName)`。TJS2 只在实例化时求值 `extends` 表达式，定义期读取会
  提前触发 KAG 惰性 property getter/KAGLoadScript，是上一节日志差异的根因。
- `external/Ciallang/src/types/Class.cpp`：构造开始时对每个 `extends` 只求值一次，
  把结果同时用于基类字段初始化、super 链登记和 `super.<Ctor>()` 识别；
  `super` 构造分支优先复用已登记的基类，避免同一 getter 再执行一次。
  与 TJS2 的计数对齐：定义 0 次、每次 new 1 次、显式 super 构造再 1 次、
  `super` 成员访问再 1 次。
- 回归 `external/Ciallang/tests/tjs/class-extends/lazy-base-getter.tjs`（6 断言）。
- 文档 `external/Ciallang/doc/syntax.md` 类与属性小节记录求值时机。

**验证**：新用例 `__TJS_TEST_PASS__:6`；全量 TJS `252/252 files passed, 13600 assertions`；
SDK 73 用例 / 300 断言；宿主 `ctest -R '^Ciallang'` 26/26；`clang-format --dry-run -Werror`
与 `git diff --check` 通过。实机干净首跑差分：启动日志归一化后 **0 行差异**（159 vs 159 行），
`title.ks:33` 状态 22 行 0 行差异，五张无损 BMP 逐字节相同，窗口截图仅 webp 噪声。
构建身份：宿主 `out/macos/ciallang/bin/krkr2/krkr2.app/Contents/MacOS/krkr2`
SHA256 `50472b0697c9cc6f2d49d4793db609a28388e444ff9461faa798d3f4e847ec2a`，
CLI `out/macos/ciallang-sdk/cial` SHA256 `fceb04b42e...`。

**剩余**：启动窗口执行轨迹的工具缺口（宿主桥接 C/N 事件、函数内分支行号与
`cond=void`）未修；点击 START 后的正文、存读档、音视频、正常退出及非 macOS 未验证。

## 2026-11-30 续：KAG 场景切换/背景差分——native Layer invalidate 不生效

用户报告 Ciallang 在 KAG 场景切换与场景背景上异常。用同一份解包副本、同一
`AfterStartup.tjs`、同一原始 `system/MainWindow.tjs`，从标题自动进入 START，
在 `１.ks` 的 24/103/105/120/125/135/147/151 行稳定 1.2s 后 dump KAG 状态、
transition/camera、`env.layers`、`kag.fore.base`/`back.base` 的 native Layer 树，
并保存 `snapshotLayer`。完整报告在 `out/inspect/scene-bg-diff-report.md`。

**脚本可见数据完全一致**：`curStorage/curLine/status`、`env.trans`/`transMode`、
camera、`env.layers` 的 key 与 pairs 数、`env.characters`、base/messages 状态在 8 个
目标行逐行相同。问题不在 KAG 状态或 transition 参数。

**宿主 Layer 树不一致**（fore/back 的 children 数，Ciallang 随转场增长、TJS2 回稳），
多出的 child 是仍挂在 base 下、多数 visible=1 的旧 native Layer，因此
`snapshotLayer` 从 1.ks:24 起就分叉。**最小复现**：对 `kag.fore.base.children` 最后一个
child 执行 `invalidate`：Ciallang `before=16 after=16 isvalid-after=1`，TJS2 `10 → 9 → 0`。
根因：`invalidate` 只处理 `DataObject`；native Layer 在桥接里是 `HostObject`/`NativeFacet`，
从未收到宿主 `iTJSDispatch2::Invalidate`。

## 2026-11-30 续：native Layer invalidate 生命周期修复

- `external/Ciallang/src/types/Object.hpp`、`Class.hpp`：新增通用 `invalidate()`/
  `invalidateNative()`/`isValid()`；`DataObject::invalidate` 标记失效并按基类链找真实
  `finalize`；`invalidateNative` 在脚本 finalize 之后失效 `_nativeBase`。
- `VMState.cpp`/`CallFrame.hpp`：`Inv` 对任意对象调用 `invalidate()`；native 失效挂到
  `CallFrame::pendingNativeInvalidation`，由 `freeCallFrame` 在帧退出后执行（不能同步失效：
  KAG 的 `GraphicLayerEx.finalize` 在 finalize 里仍读 `window.stopAction(this)`）。
- `Class.cpp`：`findClassMethod` 优先返回基类真实方法，只有找不到时才回退合成空 finalize。
- `cpp/core/tjs2/CiallangRuntime.cpp`：`HostObject::invalidate/isValid` 转发宿主
  `Invalidate/IsValid`；`NativeFacet` 转发到 proxy。
- 回归：宿主“直接 native 实例”与“脚本派生类的 native 基类”两条 invalidate 用例；
  `tests/tjs/class-extends/inherited-finalize.tjs`。

**验证**：宿主 `ctest -R '^Ciallang'` 28/28；Ciallang 全量 542 tests / 253 个 TJS 文件；
scene 差分 child 数 L24 9/10、L103 13/8、L105 14/8、L120 14/8、L125 14/8、L147 13/8、
L151 13/8 与 TJS2 逐行相同；L135 仍多一个转场源层；`snapshotLayer` L24 mean 0.06。
**剩余**：L103 起 `abs=300` 背景层 `w/h=0x0`（TJS2 749x720）属独立 `assign`/图像路径问题；
只靠丢引用的层仍不会被回收（Handle 根环），需引用计数或桥接侧句柄计数。

## 2026-12-01 后端选择改为运行时切换（构建保留两者）

**动机**：此前 TJS2/Ciallang 用构建期宏 `KRKR2_SCRIPT_BACKEND`/`KRKR2_ENABLE_CIALLANG`
二选一，换后端必须重新配置并重建，同一份素材无法在一次会话里直接对拍。

**改动**

- 根 `CMakeLists.txt`：删除 `KRKR2_SCRIPT_BACKEND`；新增 `KRKR2_ENABLE_CIALLLANG`
  （桌面默认 ON，Android 默认 OFF —— 该后端在 Android 尚未验证）。它只决定
  “构建里有没有 Ciallang”，不再决定“用哪个后端”。
- `cpp/core/tjs2/CMakeLists.txt`：子模块存在时始终 `add_subdirectory` 并构建
  `core_ciallang_bridge`，`tjs2` 以 `PUBLIC KRKR2_HAS_CIALLLANG=1` 暴露可用性；
  子模块未检出时给出一条 `WARNING` 并退化为 TJS2-only 构建。
- `tjs2/tjs.h`：新增 `tTJSScriptBackend{TJS2,Ciallang}`、`TJSCiallangBackendCompiled`；
  `tTJS` 构造函数增加带默认值的 `backend` 参数（`new tTJS()` 调用点不变）。
- `tjs2/tjs.cpp`：原 `#if KRKR2_ENABLE_CIALLANG` 改为可用性宏 `#if KRKR2_HAS_CIALLLANG`；
  构造时按 `backend` 决定是否 `AttachCiallangRuntime`；要求 Ciallang 但未编入时
  `TJS_eTJSError` 明确报错，不静默回退。
- `script/ScriptMgnIntf.cpp`：`TVPInitScriptEngine` 解析 `-scriptbackend`，建引擎前决定
  后端，未知值抛错；启动日志输出 `Script backend: <name>`。
- `environ/launch/LaunchOptions.cpp`：新增 `--script-backend=NAME`（也接受空格形式），
  转成引擎参数 `-scriptbackend`；无效值按启动参数错误返回 2。
- 测试：`ciallang_runtime_test.cpp` 的 28 处 `new tTJS()` 显式改用 Ciallang 后端；新增
  “both script backends run from one binary by the caller's choice”；
  `launch_options_test.cpp` 新增 `--script-backend` 转发/拒绝用例；
  `tests/unit-tests/core/tjs2/CMakeLists.txt` 改为按目标 `core_ciallang_bridge` 登记。
- 文档：`docs/architecture.md`、`docs/guides/building.md`、`docs/subsystems/desktop-cli.md`、
  `docs/subsystems/headless-host.md`、`vcpkg/ports/ciallang/README.md` 同步。

**验证**：`cmake --build out/macos/ciallang --target krkr2 ciallang_runtime_tests launch_tests`
退出 0；`ctest -R '^Ciallang'` 28/28；有窗口实跑两个后端都推进到 `title.ks:33`，日志分别出现
`Script backend: ciallang` / `Script backend: tjs2`；无头 600 帧两侧 `passed=true`、剧情位置
同为 `custom.ks:53 → custom.ks:97`、`script_errors` 为空（帧哈希不同，属既有渲染差异）；
`--script-backend=java` 返回 2。

## 2026-12-02 无误差信号下的图像/数据差分与三处成员语义修复

用户要求不再等异常，改用图像与数据差分。新增工具：

- `tools/game-smoke/headless_compare.py`：把同一份素材分别跑在两个后端，按
  `--at STORAGE:LINE` 逐检查点截图并抓宿主图层树与脚本探针，输出像素差
  （mean/max/差异像素/包围盒）、图层差与数据差。
- `tools/game-smoke/headless_playthrough.py`：`play` 用 skip 键快进，遇到选择层点击，
  记录每步命令 + 剧情位置 + 帧哈希；`replay` 用同一脚本回放并先比剧情位置、再比像素。
- `krkr2_headless/client.py` 的 `RecordingStep` 增加 `position` 字段；
  `headless_diff.py` 增加 `--left-arg/--right-arg/--right-game`。

**测量结果（同一 exe，SHA256 `095b23ba...`，隔离副本 `out/game-smoke/headless-backend-*`）**

| 检查点 | 修复前 | 修复后 |
|---|---|---|
| １.ks:24 | mean 0.071，1650 px，图层 2 处 | 同左（仅剩点击等待记号与浮游行层实例顺序） |
| １.ks:103 | mean 91.6，898554 px（97.5%） | mean 0.79，140266 px（15.2%） |
| １.ks:151 | — | mean 0.50，63890 px（6.9%） |

**根因一：下标访问绕过成员语义（KAG 动画不动、图层位置全错）。**
`system/Action.tjs` 的 `MoveAction.doAction` 用 `target[propName] = ...` 逐帧写 `left`/`top`；
`VMState` 的 `GetIndex`/`SetIndex` 对普通对象直接 `Object::getProp/setProp`，既不会执行类
property 的 getter（读回的是 `Property` 对象本体），也把写入直接落进原生基类同名成员。
修复：`GetIndex`/`SetIndex` 改走与 `obj.member` 相同的 `propGetMember`/`propSetMember`。
验证：脚本 `super.x`/`l["left"]` 的最小复现与 TJS2 一致；`yuzu` 标题动画从 0 次写恢复为
与 TJS2 同序（此前 4-5 倍的重复 tick 也已对齐）。

**根因二：类字段被原生基类同名成员截获（整幅背景偏移）。**
`DataObject::setProp` 只要原生基类有同名成员就写进原生层，于是 KAG 构造期把
`AffineLayer.property left` 的 `Property` 对象写进了原生 `Layer.left`，实例从此不再执行
property setter。修复：新增 `findClassProperty`/`classDeclaresField`（沿 `extends` 链），
类声明的字段/property 一律留在脚本侧。验证：`env`、`event`、`フレア右` 的宿主坐标从
`709,384`/`640,360`/`1280,0` 回到 `0,0`，与 TJS2 一致；1.ks:103 像素差随之从 97.5% 降到 15.2%。

**根因三：`super.property` 读写未绑定实例。**
`propSetMember`/`propGetMember` 对类对象（`super` 目标）先查原生 facet，属性 setter/getter
被跳过或拿到 `thisObj=nullptr` 的 `Property`（getter 读到 0）。修复：先沿 `super` 目标的类链
找 property 并以当前实例为 `this` 调用；类对象兜底分支不再覆盖已解析结果。
验证：`class B extends A { function readSuper(){return super.x;} function writeSuper(v){super.x=v;} }`
的读写结果与 TJS2 完全一致。

**回归**：Ciallang TJS 语料 253/253（13602 断言）、SDK 73 用例 / 300 断言、宿主
`ctest -R '^Ciallang'` 29/29 全部通过。

**剩余差异（已定位未修）**

- `ページ末クリック待ち記号` 尺寸 `0x0`（TJS2 35x34）：点击等待记号的动画图像没有把尺寸
  写回图层，属 `AnimationLayer.loadImages` 路径。
- `src_フレア右` 等转场源层 0x0，且 `フレア右`（`ltAdditive`）的加法混合结果仍与 TJS2 有
  局部亮斑差异。
- `行描画用浮遊メッセージレイヤ` 两个同名实例的 visible 正好互换，文字抗锯齿因此仍有残差
  （diffmask 中文字与窗口边缘为红色）。
- 整局推进、存读档、音视频、正常退出、Android 未验证。

## 2026-12-02 续：GC 池耗尽导致的硬崩溃

skip 快进推进到 `１.ks:1285` 时引擎必然退出，RPC 侧表现为 `engine closed the channel`，
退出码 `-10`。lldb attach 抓到的现场是 `EXC_BAD_ACCESS (code=2)`，PC 落在堆地址
（`0xc9a2f7200` 之类的垃圾指令），attach 时的线程停在 `cial::MarkSweep::find()`。
不带 RPC 的复现（隔离副本 `out/game-smoke/lldb-crash-01` + 自动 skip 钩子）给出了明确原因：

```text
[event] event: GC pool exhausted (out of memory): used 33554432/33554432 bytes
Segmentation fault: 11
```

`cial::MarkSweep` 是固定大小的节点链（`NODE_SIZE = 512` B），桥接在
`cpp/core/tjs2/CiallangRuntime.cpp` 里按 `cial::Runtime runtime_{ 65536 }` 构造，即 32 MB。
池耗尽后 `findIdleNode` 抛 `std::runtime_error`，但这条路径在 GC 内部被再次触发时以
SIGSEGV 结束，游戏直接退出而不是报脚本错误。

诊断结论：耗尽发生在“收集之后仍无空闲节点”，说明是**对象滞留**而不是单纯垃圾速率——
与 2026-11-30 记录的 `DataObject → NativeFacet → proxy` Handle 根环一致：脚本派生原生类的
实例永久被标记，mark-sweep 收不回来。真实游戏里 KAG 的每个图层包装都是这类实例，
于是对象数随时间单调增长。

本次处理：

- `CiallangRuntime.cpp` 的 GC 池默认值改为 524288 节点（256 MiB），并支持
  `CIAL_GC_NODES` 环境变量按进程调整，便于继续测真实泄漏量。
- 效果：同一份素材、同一 skip 流程，推进从 `１.ks:1285`（崩溃）变为
  `１.ks:1568` 之后仍在继续；进程 RSS 约 1.4 GB。
- 这是**缓解**不是修复：整局跑完仍会撞上同一上限，根治需要引用计数或循环收集
  （Handle 根环），属独立范围。

## 2026-12-02 续：GC 池容量、低水位回收与下一个功能阻塞点

**GC 数据（`CIAL_GC_STATS=1`）**：池满时打印存活类型直方图。实测在 `１.ks` 中途
“收集前 131072 全占用 / 收集后约 23000 存活”，即约 83% 是尚未回收的垃圾，真正的
存活集只有 2.3 万节点（11 MB）左右。类型分布（收集后）：Chunk 4259、FuncMeta 4259、
Dictionary 4094、Array 1731、Property 1563、Function 1324、DataObject 381。

结论：不是对象泄漏，而是**池满才回收**导致整池都在装垃圾；32 MB 的池在分配高峰下
必然顶到上限。之前的“GC pool exhausted”只是这个策略的必然结果。

**改动**

- `CiallangRuntime.cpp`：GC 池默认 524288 节点（256 MiB），支持 `CIAL_GC_NODES`
  按进程覆盖（调试泄漏/估算峰值用）。
- `external/Ciallang`：`MarkSweep` 记录空闲节点数，新增 `collectIfLow`；
  `Runtime::collectIfLowWatermark()` 只在**宿主执行脚本的安全点**（桥接的
  `Runtime::Execute` 入口）调用。不能放在分配路径：VM 内部存在跨分配持有裸指针的
  代码段，提前回收会打断它们（把 `collectIfLow` 放进 `Runtime::create` 实测立即
  SIGSEGV）。
- 低水位为池容量的 1/4；实测把 RSS 从 1.4 GB 拉回到约 300 MB 量级，且推进更远。

**诊断增强**：`HostObject::call` 失败时消息不再只有 `-1008`，而是带上调用形态
（CreateNew/FuncCall）、实参个数、类名与对象地址：

```text
TJS dispatch failed: -1008 in HostObject::call FuncCall argc=9 obj=50881337216
```

**下一个功能阻塞点（已定位未修）**：`１.ks:1569`

```text
[godbox zoom=50 xpos=0 ypos=350 filter=0xffffffff:ltPsExclusion]
```

KAG 在 `KAGEnvImage.tjs:1849` 的 filter 分支对目标层执行
`fillOperateRect(0,0, .imageWidth, .imageHeight, color, type)`，桥接侧返回
`TJS_E_NATIVECLASSCRASH (-1008)`，游戏进入致命错误路径。同一批症状里已经确认过
“层图像尺寸为 0x0”（点击等待记号 35x34 vs 0x0、`src_フレア右` 0x0），高度怀疑是
同一根因：该层在 Ciallang 中没有 bitmap（尺寸 0x0 / 原生实例已失效），原生
`fillOperateRect` 直接拒绝执行。下一步应先修“图像尺寸未回写”，再看 9 参数调用
的真实被调者（可用 `CIAL_TRACE_CALL` 与本次新增的上下文消息交叉确认）。

## 2026-12-02 续：`.member` 无 with 基座时回落到 global（图层参数丢失）

**症状**：点击等待记号尺寸 `0x0`（TJS2 35x34）、`src_フレア右` 0x0、`１.ks:1569`
的 `[godbox ... filter=...]` 触发 `fillOperateRect` 返回 `TJS_E_NATIVECLASSCRASH`。
脚本侧 `kag.pageBreak.imageWidth=35` 两侧一致，只有 `width/height` 是 0。

**最小复现**：KAG 的 `.asd` 动画脚本用 `;!` 行覆盖加载参数，`AnimationLayer.loadImages`
把它拼成 `with (this) .clipleft=0,.cliptop=0,.clipwidth=35,.clipheight=34;` 后用 `e!`
求值。复现里 TJS2 四个参数全部落到接收者，Ciallang 只落第一个，其余写到 global。

**根因**：`e!` 走的语句编译路径把 `with (this) <逗号表达式>` 只让第一个操作数进入
with 体（其余成为顶层语句），而 `.member` 在无 with 基座时 `GetWith` 回落到 **global**。
TJS2 的语义是无基座时等价于 `this.member`——顶层 `this` 恰好是 global，所以在函数/eval
之外看不出差别，KAG 的 eval 正好在接收者上下文里，于是参数被写到全局、图层尺寸丢失。

**修复**（`external/Ciallang/src/vm/VMState.cpp` 的 `GetWith`）：无 with 基座时先取当前
帧的 `thisObj`，只有它不存在才落 global。

**验证**：复现脚本（字典与 `.asd` 两种形态）两侧一致；真实游戏 `kag.pageBreak.width`
变成 35、height 34，与 TJS2 相同。图像/数据差分随之大幅改善（同一 exe、隔离副本、
`out/cap-03`）：

| 检查点 | 修复前 | 修复后 |
|---|---|---|
| １.ks:24 | mean 0.071 / 1650 px | **mean 0.013 / 1115 px（max 32）** |
| １.ks:103 | mean 0.79 / 140266 px | **mean 0.022 / 1892 px（max 32）** |
| １.ks:151 | mean 0.50 / 63890 px | **mean 0.056 / 4903 px（max 32）** |

剩余差异集中在文字抗锯齿（max 32）与不可见的 `src_*` 转场源层残留：
Ciallang 会累积同名 `src_表-背景`/`src_裏-背景`（均 invisible），TJS2 只有一个。

回归：Ciallang 语料 253/253（13602 断言）、SDK 73 用例 / 300 断言、宿主
`ctest -R '^Ciallang'` 29/29 全绿。

## 2026-12-02 续：用游戏自己的存档做检查点（迭代从 13 分钟降到 10 秒）

KAG 自带书签存档（`kag.saveBookMark(num, savehist)` / `kag.loadBookMark(num)`）。
新增 `tools/game-smoke/headless_checkpoint.py`：

```sh
# 跑到目标位置一次，用游戏自己的接口写书签
headless_checkpoint.py save <krkr2> <game> --at １.ks:1500 --bookmark 100 \
    --engine-arg=--script-backend=tjs2
# 之后每次直接读档到该位置（同一副本或另一个后端的副本）
headless_checkpoint.py load <krkr2> <game> --bookmark 100 --expect １.ks:1500 \
    --engine-arg=--script-backend=ciallang
```

`save` 逐帧逼近目标行（30 帧块会一次跨过几十行，接近时自动改为逐帧），
`load` 先等标题稳定再调 `kag.loadBookMark`，报告实际位置与是否命中期望值。
实测：TJS2 在 `１.ks:1504` 存档，把 `savedata/` 拷给另一个副本后，Ciallang
读档回到 `１.ks:1499` 只需 **10 秒**（此前从头推进约 13 分钟），存档跨后端可用。
后续复现 `１.ks:1569` 的失败因此变成“读档 + 推进 70 行”。

## 2026-12-02 续：类上下文原生方法调用的接收者

`system/LayerEx.tjs` 的 `Layer.fillOperateRect` 是**赋在原生类对象上**的函数，
内部用 `global.Layer.operateRect(x2, y, fillLayer, ...)`（9 实参）。TJS2 在这里把
闭包的 ObjThis 绑到**调用点的 this**（当前图层），Ciallang 之前绑到类对象/空，
原生方法里的 `TJS_GET_NATIVE_INSTANCE` 返回 `TJS_E_NATIVECLASSCRASH (-1008)`，
`[godbox ... filter=...]` 因此致命退出。

改动（`cpp/core/tjs2/CiallangRuntime.cpp`）：

- `HostObject::getProp`：在类对象上读成员时，若当前帧有对象接收者，用它做 PropGet
  的 objthis（TJS2 的类上下文语义）；`NativeFacet::getProp` 对没有 ObjThis 的闭包
  补绑到实例。
- `HostObject::memberReceiver`：类对象分支在 `thisData` 不可用时，回退到当前帧
  `thisObj` 的宿主包装（脚本从 TJS 回调进入时 this 是宿主包装而不是 DataObject）。
- `HostObject::call` 失败消息增加 obj/self/objthis 身份与脚本调用栈；`VMState`
  的 `GetWith` 无基座时先取当前帧 thisObj（见上一节）。

进展：同一位置的错误从 `-1008 dispatch failed`（objthis 为空）变成
`Cannot convert the variable type (() to Object)`，仍是同一行 `layerex.tjs:197`，
但已不是“接收者丢失”形态；回归全绿（语料 253/253、SDK 73/300、宿主 29/29）。

## 构建与验证基线

```sh
cmake --build out/macos/ciallang --target krkr2 ciallang_runtime_tests --parallel 8
ctest --test-dir out/macos/ciallang -R '^Ciallang' --output-on-failure --no-tests=error
cmake --build out/macos/ciallang-sdk --target CiallangTests cial --parallel 8
out/macos/ciallang-sdk/tests/CiallangTests '[sdk]'
python3.13 external/Ciallang/tests/run_tjs_tests.py --engine out/macos/ciallang-sdk/cial external/Ciallang/tests/tjs
```

- 宿主构建目录 `out/macos/ciallang`：Debug、full scope、`ENABLE_TESTS=ON`、
  `KRKR2_ENABLE_CIALLLANG=ON`。SDK 构建目录 `out/macos/ciallang-sdk` 带 CLI 与测试。
- 无头对拍：`headless_playthrough.py play/replay`、`headless_compare.py`、
  `tools/game-smoke/headless_game_smoke.py prepare/run`。
- 真实游戏副本一律由 `prepare` 生成；原始 `~/Documents/tslm` 不改。

## 未验证与风险

- 主风险仍是 GC 与引用计数跨堆循环、原生数组/字典实例假设、Object/ObjThis、
  UTF-16/WTF-8 转换，以及存档/第三方插件兼容；性能须测真实帧率与 GC 停顿。
- CI 的 `actions/checkout` 未取子模块，因此 CI 构建是 TJS2-only（配置期会有 WARNING），
  Ciallang 路径只在本地构建验证；要让 CI 覆盖需在应用构建作业加 `submodules: true`。
- Android 默认不构建 Ciallang，未验证。

## 2026-12-02 续：`１.ks:1569` 的失败定位到 `LayerEx.tjs` 的类对象调用

失败的调用点已定位（宿主调用失败时现在会带上脚本侧调用栈）：

```text
TJS dispatch failed: -1008 in HostObject::call FuncCall argc=9
  obj=<Function> self=<Function> objthis=<none>
    frame0 <top> @layerex.tjs:198
```

即 `system/LayerEx.tjs:197`：

```tjs
global.Layer.operateRect(x2, y, fillLayer, 0, 0, tw, th, mode, opacity);
```

在**类对象**上调用原生实例方法（9 个实参，接不到实例）。最小对照：

| 调用形态 | TJS2 | Ciallang |
|---|---|---|
| `global.Layer.operateRect(0,0,l,0,0,32,32,omAlpha,255)` | 报 “Invalid object context”，脚本继续 | 报 `-1008 in HostObject::call ... objthis=<none>`，游戏按致命错误退出 |
| `l.operateRect(...)`（实例调用） | 正常 | 正常 |

两边的 `try/catch` 都没有截住这个错误——它是引擎层的错误而不是普通脚本异常。
差别在**错误之后**：TJS2 的这条错误走 KAG 的异常处理继续推进（此前 TJS2 基线能推进到
`１.ks:2655`），Ciallang 则直接变成致命错误。下一步要解决的是“宿主原生调用返回错误码时
如何升级成脚本可捕获异常”的通道，而不是这个具体方法。

## 下一步

1. `１.ks:1569` 目前的错误是 `Cannot convert the variable type (() to Object`
   （`layerex.tjs:197` 的 `global.Layer.operateRect(...)`，栈里有 `<native boundary>`
   → `conductor.tjs`）。已确认：
   - 读档后在 1568 直接对 `kag.fore.messages[0]` / 新建原生 `Layer` 调
     `fillOperateRect(...)` 都成功（两侧都正常）；
   - 调用链是 `BitmapAffineSourceLayer.fillOperateRect` → `_image.fillOperateRect`
     → 游戏给原生类对象加的 `Layer.fillOperateRect` → `global.Layer.operateRect(...)`；
   - `CIAL_TRACE_HOSTCALL=1` 显示失败前最后一批宿主调用都是 `argc=1`、接收者正常、
     `status=0`，说明这次不再是从 `HostObject::call` 返回错误码，而是 TJS 侧在
     PropGet/参数转换时抛出——优先怀疑 `memberReceiver` 新回退分支拿到的
     objthis 是一个「只有 ObjThis、没有 Object」的闭包，被 TJS 拒绝转换。
   A/B 实测（`KRKR2_NO_CLASS_RECEIVER` 临时开关，已移除）：关掉回退分支时回到
   `-1008/objthis=<none>`，打开时变成上面的类型转换错误——说明回退确实把接收者带上了，
   但 TJS 在把它转成 Object 时拒绝（很可能拿到的是「只有 ObjThis、没有 Object」的闭包）。
   下一步：在该分支里按 `frame->thisData`（DataObject → 宿主代理）优先、`thisObj` 次之
   重新取值，并优先复用 `DataObject::getProp` 的 facet 路径绑定，而不是直接 toHost。
2. 继续用 `headless_checkpoint.py` 给第 2 章及之后的关键位置建检查点，
   把每次回归从十分钟级压到秒级。
2. 清理 Ciallang 累积的同名 `src_*` 转场源层（不可见但持续增长）。
2. 修 `AnimationLayer.loadImages` 的尺寸回写，让点击等待记号与转场源层尺寸与 TJS2 一致。
3. 用 `headless_playthrough.py play/replay` 跑通整局（skip 快进 + 选择层点击），
   按“剧情位置 → 图层 → 像素”的顺序定位并修下一处差异。
4. 修好后重新对齐 1.ks:103/151 的像素残差（目标：diffmask 只剩抗锯齿噪声）。
