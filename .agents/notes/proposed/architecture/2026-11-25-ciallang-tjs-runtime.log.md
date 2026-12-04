# Ciallang 后端接入日志（原始过程记录）

本文件是 [2026-11-25-ciallang-tjs-runtime.md](2026-11-25-ciallang-tjs-runtime.md) 的逐日原始记录。
默认不加载，仅在追溯具体轮次、构建命令、失败日志与修复过程时读取；结论与当前状态以主 note 为准。

## 2026-11-26 实施与 Windows CRT 问题

平台拆分已提交 `69368ab`。已拉取上游 Ciallang `1dfe555ef2ea81f066047b26e93e0aefad58b3eb`，
自定义 `vcpkg/ports/ciallang` 固定该提交及 SHA512，通过独立 vcpkg manifest 安装 Debug/Release SDK，
当前未修改上游。宿主使用目标级 C++20 适配，`KRKR2_SCRIPT_BACKEND=ciallang` 显式启用；
默认仍为 TJS2，现有桥接实现尚未完成游戏、原生继承、容器/分派全协议和字节码验收。

Windows 桥接测试初次 3/4 通过；导出回调释放触发 CRT 报错窗口。
CDB 第一机会异常栈定位：`cial::Object::hasProp` → `ScriptObject::FuncCall` →
`tTJSCustomObject::Finalize` → Variant 析构；析构中继续传播异常，最后
`terminate` → `abort` → `_CrtDbgReportW`。这是代理终结协议错误，未发现 CRT 缺失证据。

修复为在代理构造时通过 `TJS_CII_SET_FINALIZE` 清空代理的脚本终结入口；
VM 保持脚本值的终结所有权，宿主临时引用释放不执行第二套脚本 finalize。
TJS 原生实例的失效与成员释放仍沿用基类。
Windows TJS 测试入口把 CRT 报告转到 stderr，并保留断言、abort 和失败退出，避免弹窗阻塞。

重建命令见 `out/rebuild-ciallang-bridge.cmd`：
`cmake --build out/windows/ciallang-bridge-tests --target CiallangRuntimeTest --parallel 2` 成功；
`ctest --test-dir out/windows/ciallang-bridge-tests -N -R "^Ciallang"` 注册 5 项；
`ctest --test-dir out/windows/ciallang-bridge-tests -R "^Ciallang" --timeout 30 --output-on-failure --no-tests=error`
5/5 通过，0.13 秒。覆盖全局、宿主闭包接收者、GC 后回调、关闭后的回调失效及临时代理释放不提前终结存活脚本对象。
日志 `out/ciallang-bridge-*.log`；CRT 栈/原始 dump 为 `out/ciallang-crt-throws.log`、`out/ciallang-crt.dmp`。
这只证明最小桥接，不构成 TJS2 核心或 tslm 已替换的结论。

旧 TJS2 的 tslm 初轮基线只给 15 秒，启动脚本尚未执行到心跳；`passed=false`、`forced_stop=true`，
不能作为游戏通过证据。素材隔离于 `out/game-smoke/ciallang-tslm-tjs2-baseline-01`，原始目录未改。
下一步增加观测窗口重建有效基线，并接通真实原生类继承后运行同一资源的 Ciallang 场景。


### 后续桥接与包验证（2026-11-26）

- 上游工作副本 `out/ciallang-src` 的 `codex/krkr2-native-inheritance` 已本地提交
  `5f16565`，增加 GC 可见的原生基类成员面、无脚本字段初始化器的继承入口和基类身份查询。
  SDK 范围 6 个用例、38 个断言通过（复用已登记 `tests/sdk_test.cpp`，CTest 1/1）。
  未推送远端；补丁已导出到 `vcpkg/ports/ciallang/0001-native-base-facets.patch`。
- overlay port 版本为 `0.1.0-preview.2#1`，上游基线仍固定 `1dfe555`；
  独立 vcpkg 安装已实际应用补丁、编译 Debug/Release 并完成包校验；随后通过二进制缓存
  安装到完整宿主 SDK。日志分别为 `out/ciallang-port-patched-install.log` 与
  `out/ciallang-host-patched-install.log`。
- 首轮真实原生继承测试触发访问违规：异常桥用空 `tTJSScriptBlock*` 构造
  `eTJSScriptException`，在 `tTJSScriptBlock::AddRef` 空指针崩溃。
  CDB 栈保存在 `out/ciallang-native-bridge-stack.log`。补充 `CreateDiagnostic` 持有源码、
  文件名和行表，不解析或执行旧 VM，也不改变异常/源码块的对象布局。
- 修复诊断后，原始错误暴露为 `TJS_E_INVALIDPARAM (-1003)`：`NativeFacet::hasProp`
  给 `PropGet` 传空输出指针。栈见 `out/ciallang-native-first-throw.log`。
  两处属性存在性检查均改用临时 Variant，保留 `TJS_IGNOREPROP`。
- 修复后开发 SDK 的桥接验收实际注册 7 项，7/7 通过，0.87 秒；
  包含真实 NativeInstanceSupport 指针、继承属性读写、GC 后访问，以及抛出值 123 的
  文件名、偏移后第 8 行和源码文本。日志为 `out/ciallang-bridge-native-*.log`。
  此处使用工作副本安装的开发 SDK，正式包消费仍需重跑这 7 项。
- 编译清单确认 `tjs.cpp` 与 `SdlHost.cpp` 使用 C++17，适配实现使用 C++20。
  依赖检查首次拒绝未登记的适配目标；现将该对象目标纳入 foundation 审计并继续禁止
  domain/平台反向依赖，12 个目标的检查通过。
- 旧 TJS2 的第二轮 tslm 基线：90 秒到达 `title.ks:33`、144 个状态采样，
  心跳通过但按期限强停，不证明正常退出。证据在
  `out/game-smoke/ciallang-tslm-tjs2-baseline-02/smoke-report.json`。
- 已在忽略目录检查 data.xp3：startup 和当前抽出的 73 个 TJS 文件为 UTF-16 文本，
  startup 引用 `system/Initialize.tjs`。没有因此认定其他归档/插件不含字节码。

应用第一次链接属于较早适配修订，已停止该过时构建；正在使用正式补丁包和修正后的
异常/分派实现重建普通应用。Ciallang Window/Layer/Timer 场景与 tslm 尚无通过证据。
原生对象的完整失效/终结、跨堆循环、全部分派 flags/Operation/枚举/容器与存储、字节码仍需继续验收。

## 2026-11-26 真实 KAG 语料驱动的解析修复

正式链接完成后首次跑通最小宿主场景：`out/game-smoke/ciallang-host-bootstrap-03/startup.tjs`
创建 Window/Layer、Timer 回调触发、`System.exit()` 后进程退出码 0。日志
`out/ciallang-host-bootstrap-03.log`。这只证明最小原生宿主路径，不含 KAG。

用 `tools/game-smoke/core/game_smoke.py` 准备隔离副本 `out/game-smoke/ciallang-tslm-*`，
原始 `D:/krkr/tslm` 未改。逐轮把 Ciallang 后端推进到 `initialize.tjs` 更深位置，
每次失败点都换成上游回归用例并通过正式 vcpkg 包复核。上游本地提交（未推送）：

| 提交 | 修复 |
|---|---|
| `f1ab8d4` | `Function` 无命名成员时返回"未找到"而非 `Object::hasProp` 的 "Not support"，使宿主以函数对象为接收者回调时裸标识符能回退 global；补前缀成员 `++/--` 降糖 |
| `1ce517a` | 词法合并相邻同引号字符串（`'A' 'B'` → `'AB'`），与 `tjsLex.cpp` 一致 |
| `a4e5762` | `delete identifier` 降糖为 `this`/`global` 加 `DelPropC`，`GlobalObject` 支持删除槽位 |
| `0ff6aa5` | 字典下标未命中返回 void（`archive_exists[name]` 之类探测依赖） |
| `67e5814` | 全局成员未命中返回 void（`typeof global.x` 探测依赖） |
| `e3a943f` | 点号后的关键字按裸标识符处理（`uiinfo.class`） |
| `3fd09d5` | 三元两分支不吸收逗号表达式（`%[ a: c ? x : y, b: z ]`） |
| `f2119eb` | 后缀 `isvalid` 接受任意表达式（`this isvalid`） |
| `beb3ab3` | `lookAhead` 丢弃已缓冲的注释 token |
| `bb79f03` | 深前视时丢弃新读到的注释而非队首 token（codex CLI 定位；此前会误删已缓冲实参） |
| `18121ee` | 任意 `priority_expr` 作调用目标、下标 `++/--`、`default` 之后的 `case` |
| `509644f` | 守卫式 `invalidate x if ...` 与 `var x = void` 类成员的回归覆盖 |

port 版本随之推进到 `#14`，每轮均经 `cmake --preset "Windows Debug Config"` 重装并重建
`out/windows/debug/bin/krkr2/krkr2.exe`。上游 SDK 测试从 6 用例增至 25 用例，全部通过。

`out/codex-batch-run.log` 是全量语法调查结果：递归扫描 `out/ciallang-tslm-data/data`
下 73 个 `.tjs`（`system/` 49、`sysscn/` 22、顶层 2），48 通过、25 失败，
去重后 5 类解析根因：
P1 类体仅接受 var/function/property（15 个文件）、P2 调用目标白名单（14 个，含 startup）、
P3 下标 `++/--`（2 个）、P4 限定名 `extends`（1 个）、P5 `default` 后仍有 `case`（1 个）。
P2/P3/P5 已在 `18121ee` 修复；P1 与 P4 仍未实现。

P1 的根因由 codex CLI 定位为 `HistoryLayer.tjs:101` 的类体语句
`wwFollowing += wwFollowingWeak;`：类体被拒绝后解析恢复位置错乱，才产生后面那些
`expected token '('` 级联诊断。修复把类体语句收进 `ClassDeclNode::statements`，
与字段初始化同序在实例上执行（`7766ab3`）。P4 的 `extends global.Name` 已支持
（`b4cf755`，`ClassMeta::extends` 仍为 Atom，按最右侧成员名解析）。

随后 tslm 依次通过 `SelectLayer`/`MapSelectLayer`/`DialogLayer`/`HistoryLayer`/
`Conductor`/`AffineLayer` 等 17 个 KAG 系统脚本。期间修掉两处宿主桥接缺陷：
宿主成员读取未命中返回 void（不再抛 `-1001`），以及 `VMState::propClassMember` 在
无对象接收者时对 `thisObj.asObject().value()` 的失败访问（`Ret.hpp` 断言来源）。

`initialize.tjs:37` 的失败最终定位在宿主桥接：`ScriptObject::PropSet` 对
“替换已有成员”的默认 setter 探测返回了 `TJS_E_INVALIDPARAM`，按 TJS2
`tjsObject.cpp` 的回退契约应返回 `TJS_E_INVALIDTYPE`，否则 TJS 不再走普通替换。
修正后该行通过。

后续又修掉三处语言/生成缺口（都在 port 补丁里）：
- `delete dict[name]`（运行期键删除）降糖为 `DelProp`（`0020`）；
- `a <-> b, c <-> d;` 中 `swap` 在需要值时给出结果寄存器（`0021`）；
- 类体内的嵌套类登记为外层**类对象**的成员（`0019`，codex 实现）。

`MessageLayer`/`MainWindow` 等脚本随后通过，KAG 系统脚本加载数达 48 个。
当前阻塞在 `sysscn/Override.tjs:1` 的 `Plugins.link("csvParser.dll")`：
插件 `InitPlugin_CSVParser` 执行 `TVPExecuteExpression("Array")` 后对返回的对象
`PropGet("clear")`，桥接返回 -1001。Ciallang 的 `Array` 方法在原生成员表
（`Context::findNativeMember`）中，而 `ScriptObject::PropGet` 只查
`_prop_`/`ClassMeta`，因此宿主看不到内建类型的方法。
宿主单测 `Ciallang exposes Array class members to the host` 已稳定复现。

宿主弹窗问题同时处理：`ShowException` 与 `TVPShowSimpleMessageBox` 在
stderr 被重定向时改为写日志并直接返回/退出，不再弹模态框阻塞自动化运行。

内建类型方法可见性修好后，`Override.tjs` 继续暴露两处 Array 标准库缺口：
`Array.add(item)`（返回新元素索引，与 `push` 不同）与 `Array.find(item, start)`；
另补 `Array.clear` 作为 `erase` 的别名（`0022` 起，合并进 `0023`）。

随后 KAG 系统脚本加载数达 50，`sysscn/Override.tjs` 通过，当前阻塞在
`system/YesNoDialog.tjs`：`class YesNoDialogWindow extends Window` 的构造器里某个赋值
命中只读 `Property`，报 `property no have setter`（`Property.hpp:49`）。
需要判定是子类字段与原生 Window 成员同名遮蔽，还是 `super.Window()` 把脚本 property
装到了实例上；判定依据是 TJS2 `tjsObject.cpp` 的 `TJSDefaultPropSet` 回退规则。
该定位已交给 codex CLI。

只读 property 的赋值按 TJS2 `tjsObject.cpp:1397-1414` 改为回退到普通成员替换，
`YesNoDialog.tjs` 通过；`&identifier = v` 与 `&obj[key]` 两种 SPDS 形态补齐后
`sysscn/system.tjs` 的编译期错误全部清除。

当前进度：56 个 KAG 脚本加载，`sysscn/system.tjs` 已进入运行期。阻塞点是
`system.tjs:347` 的 `new _AliasItem_(...)`：`_AliasItem_` 是 `SystemRegistory`
的嵌套类，方法内按裸名实例化时抛 `TypeError("Invalid type get as Object")`。
已确认 `typeof this.I` 能读到实例上的嵌套类槽位，但 `new I()` 的实例化路径未打通。
SDK 用例 `SDK instantiates a nested class by its bare name` 以 `[!mayfail]`
标记记录该缺口；其余 39 个用例通过。

至此 Ciallang 后端仍无 KAG 心跳证据（未到 title.ks）。语言与标准库缺口已从
最初 25 个失败文件收敛到"方法内实例化嵌套类"这一处；原生类继承、宿主属性语义、
存储与字节码仍未系统验收。


## 2026-11-26 Ret 临时诊断与真实 KAG 首个失败点

本轮遵循 `out/ciallang-fail-fast-task.md`，仅诊断，不修复该 VM 语义。
保留开始时宿主接入改动及 Ciallang 工作副本已有的 `tests/sdk_test.cpp` 修改。

- Ciallang 工作副本 HEAD 为 `b4cf755499e459671a7de7f7b572776d03f56091`，
  port 上游仍固定 `1dfe555ef2ea81f066047b26e93e0aefad58b3eb`（MIT，
  Copyright (c) 2024 2468785842）；在既有 0001–0016 补丁上增加
  `vcpkg/ports/ciallang/0017-ret-fail-fast-diagnostics.patch`。
  使用 Python 的 `subprocess.check_output(["git","diff","--","CMakeLists.txt","src/common/Ret.hpp"], cwd="out/ciallang-src")`
  原样写出补丁，没有包含预先存在的 SDK 测试修改。
- 新 CMake 选项 `CIAL_RET_DIAGNOSTICS` 默认 OFF；开启后以 PUBLIC 宏统一库/SDK
  内联定义，`Ret<T>::value()` 使用默认参数 `std::source_location::current()` 捕获调用点，
  失败时保存 ErrCode、消息及 file:line/function，记录于加锁的 32 项静态环形缓冲区后
  抛出 `std::runtime_error`。`Ret<T>/Ret<void>::getErr()` 的非法访问同样抛出；
  宏关闭时仍保留原断言。访问器为 `cial::RetDebug::dumpFailures()`。
- overlay port 显式开启该临时选项，port-version 16 → 17。安装记录确认
  `0.1.0-preview.2#17`，ABI
  `9c665afc82db9182a1f47b5edca6e0dca82e60637b4ebd84e68c814da8d21df1`。
  安装日志明确应用 0017，编译并安装 Debug/Release；导出 target 含
  `INTERFACE_COMPILE_DEFINITIONS "CIAL_RET_DIAGNOSTICS=1"`。
- 按原工具链执行 `cmd /c out\reconfigure-ciallang-host.cmd`、
  `cmd /c out\reinstall-ciallang-host.cmd`。
  配置 full、ENABLE_TESTS=ON、UI_TEST_DRIVER=OFF、SCRIPT_BACKEND=ciallang。
  日志 `out/ciallang-host-reconfigure2.log`、`out/ciallang-host-rebuild2.log`。
- 首轮 fresh 副本 `ciallang-assert-20` 已将 abort 变为异常，但 KAG 的异常处理器又触发
  `TJS dispatch failed: -1003 in HostObject::setProp @line(37) initialize.tjs`，
  遮蔽原始异常。宿主 `CiallangRuntime.cpp` 的两类异常出口增加宏控制的 stderr
  缓冲区输出，重建后改用 fresh 副本 `ciallang-assert-21`。
- 两轮均从原始 `D:/krkr/tslm` 经
  `python tools/game-smoke/core/game_smoke.py prepare D:/krkr/tslm out/game-smoke/ciallang-assert-<20或21>`
  建立，不修改原始游戏；运行
  `python tools/game-smoke/core/game_smoke.py run out/windows/debug/bin/krkr2/krkr2.exe out/game-smoke/ciallang-assert-<20或21> --seconds 150 --launch-style game`。

实际第一个诊断（21 的 smoke-process.log）：

```text
[CIAL_RET_DIAGNOSTICS] animationlayer.tjs
Ret::value at D:\cpp_tool\vcpkg\buildtrees\ciallang\src\efad58b3eb-e5b1e21394.clean\src\vm\VMState.cpp:367
cial::vm::propGetMember
ErrCode=1 message=Invalid type get as Object
```

具体出错调用为 `fun->thisObj = cur->thisObj.asObject().value();`。
读取 ClassObject 上的 Function 时无条件将当前执行接收者当作 Object；
失败 Ret 来自 `cur->thisObj.asObject()`，ErrCode 1 即 TypeError。
这是 VM 类成员读取路径，不是宿主 bridge，也不是某个 stdlib 函数。

触发 KAG 代码是 `data.xp3>system/AnimationLayer.tjs:1227–1231` 的
`AnimationLayer.Anim_reconstructHandlers = %[pimage: AnimationLayer.loadPartialImage, ptext: AnimationLayer.drawReconstructibleText];`。
第一个方法读取位于 1229 行。正式 SDK 独立复现程序以三个空基类替代
BaseConductor/AffineLayer/KAGLayer，然后执行抽出的完整 AnimationLayer.tjs，
复现同一 C++ 位置；VM 故障映射指向整条赋值起点 `animationlayer.tjs:1227:1`，
不是方法子表达式的 1229 行。无需实例化这些 Layer，也不依赖 stdlib 方法调用。
最初测试误预期 VM 会映射到 1229，实际为 1227；原始失败记录保留
`out/ret-probe-first-kag-fault.log`，校正语句起点断言后实际注册/执行 2/2 通过。

验证程序与命令：
`out/ret-diagnostics-test/{main.cpp,kag_fault.cpp,CMakeLists.txt}`，
`cmd /c out\run-ret-probe.cmd`（同一 VsDevCmd/MSVC、Ninja、Debug、
CMAKE_PREFIX_PATH 指向宿主正式安装 SDK，没有新工具链）。
`ctest --test-dir out/ret-diagnostics-test/build -N` 注册 2 项；
`ctest --test-dir out/ret-diagnostics-test/build -V --output-on-failure --no-tests=error`
2/2 通过。覆盖调用行号/错误消息、成功访问、两类 getErr 保护、32 项缓冲回绕，
以及上述完整脚本故障定位。日志 `out/ret-probe-{configure,build,list,test}.log`。

21 轮 exe SHA256：
`2b144267487ea30af152dcd828f17f195a9e48b7042ef5117c2565cdf034bce4`。
游戏 42.91 秒退出，exit_code=0、forced_stop=false，但 passed=false、sample_count=0，
没有 KAG 心跳；退出码 0 是引擎错误处理后的退出，不能记为兼容通过。
证据为 `out/game-smoke/ciallang-assert-21/smoke-process.log`、
`smoke-report.json`。20 轮报告和日志独立保留。

后续应独立修复类方法提取时对顶层非对象接收者的处理，补方法身份/绑定接收者回归，
再推进真实 KAG。此次诊断不改变该语义；跨平台、完整宿主单测、剧情、音视频、
存读档仍未验证，整体任务保持 proposed。


## 2026-11-27 接续：嵌套类实例槽与 typeof 成员探测

接续时保留宿主桥接、port #26 等全部 dirty 改动，PowerShell 可正常执行。
按 `krkr-game-debug` / `krkr-verify` 使用隔离副本，不修改 `D:/krkr/tslm`。

- 嵌套类故障的直接原因：`IRGenerator::generateClass` 定义期的 `nestedReg`
  被直接写入另一个 `gen`（实例字段初始化器）的字节码。寄存器编号只在所属 chunk
  有效，实例帧里同编号读到的不是 ClassObject。修复让初始化器分配自己的寄存器，
  并从自己的常量表加载 nestedMeta 后写入实例。正式补丁 `0027`，来源工作副本
  本地提交 `b75b465`（基于原固定上游及既有补丁，保留 MIT/Copyright 来源）。
- 移除裸名嵌套类用例的 `[!mayfail]`；SDK 40 个用例 / 181 断言通过。
- 对照 `cpp/core/tjs2/tjsInterCodeExec.cpp` 的 TypeOfMemberDirect/Indirect 和 TypeOf，
  发现 Ciallang 将缺失成员与 void 槽位混为一谈，且对象返回类名。TJS2 的成员缺失
  为 `undefined`、已有 void 为 `void`、对象统一为 `Object`。真实 system.tjs:353
  的 `isDefined` 因此误判，导致 add() 跳过初始化数组，在 493 行访问 void。
- `0028` 增加 TypeOfMember 指令（AST/SSA/编码/VM），保留属性 getter 执行与异常传播，
  并修正对象 typeof。补充缺失/void/对象/getter 与 SystemRegistory/派生 Hooks/嵌套 Alias
  的组合回归。当前本地 SDK 42 个用例 / 185 断言全通过。
  `cmd /c out/build-ciallang-sdk-tests.cmd` 构建和 CTest 退出码 0；
  `out/ciallang-native-probe/build/ciallang_sdk_tests.exe "[sdk]" --reporter compact`
  报告上述实际数量。正式应用尚在重建，本节不宣称游戏通过。
- #27 首次重装失败是 SDK 测试补丁上下文与 port #26 内容不一致（本地测试比补丁包多），
  不是生产源码编译错误。已基于正式 #26 源文件重新生成完整测试 diff；修正后的
  #27 已完成补丁应用并进入 Debug/Release 编译。#28 在该正式源树上 `git apply --check`
  退出码 0。原始失败与后续日志见 `out/ciallang-host-reconfigure2.log`（后续轮会更新）。

下一步：完成 #28 正式包、普通 Ciallang 应用及桥接测试构建，运行 fresh 副本
`out/game-smoke/ciallang-resume-38`，逐个处理真实首错，直到标题及剧情实际输入证据成立。


正式 #28 SDK 已由 CLion 自动配置完成安装（status 为 `0.1.0-preview.2#28`）。
本地源提交 `54e437e` 对应 `0028`。独立程序以 CMAKE_PREFIX_PATH 指向普通应用的
`vcpkg_installed/x64-windows-static-md`，通过 find_package(Ciallang) 链接正式包，
没有 add_subdirectory 本地源。`cmd /c out/ciallang-resume-package-tests.cmd` 完成
配置/编译/实际 CTest 注册，`CiallangSDKPackage` 1 项执行 42 个 Catch2 用例、185 断言全通过。
证据 `out/ciallang-resume-package-{configure,build,list,test}.log`。
先前独立 port 安装尝试因全局 vcpkg lock 被 CLion 自动配置持有而退出 1，未停止其他进程；
后续直接复核 CLion 安装结果。普通应用的迭代构建目前显式使用
`out/ciallang-native-sdk/lib/cmake/Ciallang`（同一 #28 本地源），Ciallang 后端、full 范围、
UI_TEST_DRIVER=OFF，等待宿主及桥接测试链接后开展真实游戏验证。


## 2026-11-27 宿主文本流、原生回调与默认构造参数栈损坏

#28 应用首轮 `out/game-smoke/ciallang-resume-38` 的 exe SHA256 为
`51b3f573bd9f41efe986837c5ebfbac78676cc11bfe184052fe035f2c19ddaa5`。
脚本加载结束、Startup 返回，但无可见窗口、无心跳，150 秒左右由控制器结束。
`passed=false`，不能视为游戏启动通过。

- #39/#40 钩子诊断：`global.kag` 为 undefined；原始 AfterStartup 在 Array.save 时
  抛 `cannot open file`。Ciallang SerializeLib 直接访问文件系统，不支持 TVP `file://`
  路径和虚拟存储。宿主新增 Array.load/save 注册，委托原 TJS 文本流工厂处理路径、mode、
  编码和释放，拆行/返回当前数组行为对照 `cpp/core/tjs2/tjsArray.cpp`。内存流回归与
  真实 TJS Array.save 对照输出，含 Unicode、空行、mode 原样透传及写入失败关闭流。
- 自制 `ciallang-window-inherit-01` 完成 super.Window 和 new，但退出回调报
  `value is not callable`。原因是 ScriptObject::FuncCall 将原生 TJS 方法的 HostObject
  闭包交给仅支持 SDK Function/NativeFunction 的 VM::callValue。改为按原 TJS 闭包
  分派原生方法，保留 ObjThis/返回码；用派生 NativeCounter 的 C++ FuncCall 回归。
- 宿主测试原有两处 typeof 缺失成员预期仍为 void，改为 TJS2 的 undefined。
  第二轮实际注册并运行 `ctest --test-dir out/windows/debug -R '^Ciallang'
  --output-on-failure --no-tests=error`，15/15 全通过。证据
  `out/ciallang-resume-host-{list2,tests2}.log`；其中存储用例 16 断言。
- 首次增量链接失败 LNK1168 是诊断游戏持有 exe；已结束本任务启动的 #43/#44 进程后
  重试成功。没有运行失败构建的旧产物冒充修复验证。

调查记录：#41/#42 将归档 Initialize 散装执行后改变了相对搜索上下文，提前报
`Cannot find storage LayerEx.tjs`，这两轮只属于诊断失败。用旧 TJS2 exe 仅作为私有归档
文本读取工具，确认本样本启动/Initialize/MainWindow 实际由 TenshinChs.xp3 覆盖，Config
来自 main.xp3。抽出文件保存在 `out/game-smoke/ciallang-script-extract-0{1,2,3}/`，未提交素材。
#43/#44 用显式归档搜索路径和插装文件缩小到 KAGWindow_config 处 Invalid type get as Object，
没有把修改资源搜索后的诊断场景作为兼容通过证据。#40 起 XP3 在隔离副本之间使用硬链接，
源为已复制的 #38（不是原始游戏），引擎只读归档；脚本/存档/日志各自独立。

CLion 使用 `krkr2` 的一次性 programArguments/workingDirectory 覆盖启动全新 #45，原配置
`D:/krkr/tslm/data.xp3` 未更改。在 `out/ciallang-src/src/common/Ret.hpp:147` 的 unwrap throw
断下：首先暴露 initialize.tjs 的 KAGLoadScript 在 `getTickCount()-start` 处 Sub 类型错误，
start 本应为整数却变为带 crossfade 字段的 DataObject。栈与值保存于
`out/ciallang-default-ctor-debug-stack.json`。无参数/普通构造器 throw 的 SDK 对照用例通过，
因此撤回了未获证实的构造器异常边界改写。

真正最小复现：`C(a=1,b=2,c=3,d=4)` 默认构造器在函数内连续 new 两次，将局部 kept
从 sentinel 改为空；四次在 FastRegisterPool.hpp:37 `_sp >= n` 断言失败。命令为
`out/ciallang-resume-package-tests/build/ciallang_probe.exe out/ciallang-default-ctor-{1,2,4}.tjs`。
四次版本的 CRT 断言探针已结束，没有用于健康套件。源码证明 Class.cpp newClass 与 super
构造分支在 run/freeCallFrame 已回收参数后又 pop(cnt)，重复扣除缺省参数槽。当前移除两处
额外 pop，增加普通/派生构造的调用方寄存器保留回归，等待 SDK 重新构建及真实游戏复核。


## 2026-11-27 接入方式改为 git submodule 与 KAG 启动链推进

接入方式变更（用户决定）：Ciallang 不再通过 vcpkg 安装或源码目录 `out/ciallang-src`，
改为 `.gitmodules` 中的 `external/Ciallang` 子模块；`cpp/core/tjs2/CMakeLists.txt` 用
`add_subdirectory` 构建，默认 `CIAL_BUILD_*`/`JIT`/`SDK` 全部关闭、仅 `C++20` 适配层可见。
`vcpkg/ports/ciallang` 保留（端口文件与 vcpkg 清单仍在仓库内）但当前构建不走到它。
Ciallang 侧不再是 `out/` 下的本地补丁，而是上游提交：本地 25 个历史提交 + 本轮修复已
合入 `master` 并推送，HEAD `de4ee5c`（提交前用 clang-format 20 对改动行范围格式化）。
重装/更新依赖只需 `git submodule update --remote external/Ciallang` 后重新配置。

本轮真实游戏（`D:/krkr/tslm`，隔离副本 `out/game-smoke/ciallang-resume-*`）逐轮推进记录：

| 轮次 | 首错 | 修复 |
|---|---|---|
| 62 | `affinelayer.tjs:1072` `super.setPos` 报 `in class object Not found property` | `Super`/类成员查找增加 native facet 回退；接收者为多级祖先时取实例 facet 而不是实例自身（避免 `property type` 的 getter 自递归） |
| 63–64 | 栈溢出 `0xC00000FD` | 同上；确认 `super.type` 从实例读会取回同一个 Property |
| 65–66 | `bgm.tjs:195` 裸名调用原生基类构造器 | `HostObject::call` 支持「构造器直接原生基类」就地初始化 |
| 67–68 | `menus.tjs:267` `super.enabled`、`mainwindow:2111` `typeof x == "undefined"` | 原生属性读改用实例代理作 objthis；`||`/`&&` 改为真短路且返回操作数；非数字字符串真值不再 abort |
| 69–70 | `mainwindow.tjs:1603/1607` | 类对象成员读/调用的实例接收者与闭包重绑；仅在替换实例时 `ChangeClosureObjThis` |
| 71–73 | `0xC0000005` | receiver 代理统一 RAII（`ReceiverGuard`），修正 Release 顺序 |
| 74–79 | `menu[s].tjs:254` `object to int`、`world.tjs:425` | 前缀 `++`/`--` 与赋值表达式值寄存器不再提前 `freeRegister`；`extends` 定义期读取触发惰性类加载 |
| 80 | `world.tjs:425` `Not support` | 同上 + `DataObject::getProp` 未命中返回 void |
| 83–84 | `menus.tjs:254` | 实例需要看到类对象上的可调用成员覆盖（`with(global.Layer){ .loadImages=... }`）；先无条件优先导致 6 个 SDK 回归，改为只匹配 `Function/NativeFunction/Property` 且直查 `_props`（不走会抛异常的 `ClassObject::getProp`） |
| 85–95 | `diffimage.tjs` 首次通过，`custom.tjs` 失败 | `ChgThis` 改为克隆换绑、`Runtime::hostRebindHook`、`fromHost` 保留外部闭包 ObjThis、`ScriptObject::FuncCall` 也克隆脚本函数 |
| 96–99 | `custom.tjs` `f(...)` 被调者不可调用 | `resolveGlobalBase`：基类解析统一走 `loadGlobal`，触发惰性 `property` 的 getter（`Super`/`findClassMethod`/`initClassFields`/`ClassObject::call` 全部改用它） |
| 100 | 仍在 `custom.tjs` | 剩余缺口：`class KAGEnvCharacterForYuzu extends KAGEnvCharacterEx` 的定义期读取惰性基类仍抛异常 |

诊断改进（保留）：`Value::requireObject` 透传 `std::source_location`，失败时直接报调用点，
不再一律显示 `Value.cpp:26`；`CallOmit` 对非可调用被调者给出明确消息。

验证：Ciallang SDK 62 用例 / 247 断言，`ctest`/直接运行退出码 0，其中 1 例
`[!mayfail]` 记录上述惰性基类缺口；宿主 `CiallangRuntimeTest` 18/18 通过。
真实游戏仍未到 KAG 心跳（`sample_count=0`、`passed=false`），不构成替换验收；
`custom.tjs` 之后还有标题、剧情、存读档、音视频未验证。


## 2026-11-28 macOS nested SetIndex 首错与静态方法同名键

本轮基线：宿主 HEAD `1d61099e1f16df3e9444d262c26d30597c7475ef`、子模块 HEAD
`de4ee5c0c94c9eac0c4499916efcaebd8b44b015`，两侧均有既有 dirty 改动；保留全部原改动，
本轮未 commit/push。SDK 构建目录 `out/macos/ciallang-sdk` 的 source 为
`external/Ciallang`、Debug、`CIAL_BUILD_TESTS=ON`、JIT OFF；宿主
`out/macos/ciallang` 为 Debug、`KRKR2_SCRIPT_BACKEND=ciallang`、full scope、
`ENABLE_TESTS=ON`、普通 app、UI driver OFF、JIT OFF。

### 实际定位与修复

原首错为 `override.tjs:75`：`value is not indexable: void (void)`，已确认是
nested **SetIndex receiver** 为 void，目标属性 `enabled`、value 为 0；不是最终
GetIndex 自己抛缺键异常，也没有证据指向 TJS 原生 ObjThis。

先收敛 `external/Ciallang/tests/sdk_test.cpp` 的既有 nested postfix 用例：
`_fore[getName()][getProp()] = getValue() if guard()` 在全局容器和类字段两种形态下，
true 分支结果 42、三个操作数各一次、guard 一次；false 分支结果仍为 7、
三个操作数零次、仅 guard 一次。未修生产代码时即通过 1 用例 / 12 断言。
补入原脚本方法参数形态及非同名缺失键也通过，故没有依据改写
`IRGenerator.cpp` 的 AssignExprNode/IndexExprNode/TernaryExprNode 生命周期或 postfix-if 语义。

真实轨迹（仅 out 中保留日志，生产临时输出已删除）发现失败键实际为 `save`。
同一 Dictionary 地址在 guard 的 `typeof _fore[name]` 得到 `Object`，后续
GetIndex 却报告 missing `save` 并返回 void。原因是 `VMState.cpp::TypeOfMember`
在字典键不存在时继续匹配 Dictionary 的原生静态方法 `save`，把缺失键误判为存在。
这是**静态方法同名键的存在性探测错误**，不是一般 Dictionary 缺键读取错误或寄存器复用。

旧 TJS2 Release app 对自制 `out/game-smoke/ciallang-nested-reference/startup.tjs`
的实测输出为 `NESTED-REFERENCE:undefined:undefined:Object`（依次为
`typeof d["save"]`、`typeof d.save`、`typeof Dictionary.save`），守卫写入的 hits=0，
进程退出码 0；证据 `out/ciallang-nested-reference.log`。
源码也对应 `cpp/core/tjs2/tjsDictionary.cpp` 的静态方法登记与 `tjsNative.h` 的
`TJS_STATICMEMBER`。仅将 SDK 缺失键从 `absent` 改成 `save`，修复前即可稳定失败：
1 用例失败、14 断言中 2 失败，日志 `out/ciallang-nested-sdk-before-fix.log`。

实际改动：
- `external/Ciallang/src/types/Dictionary.hpp` 区分标准库类对象与普通字典；
  `src/stdlib/DictLib.cpp` 仅把注册的 Dictionary 类对象标为类对象。
- `src/vm/VMState.cpp::TypeOfMember` 对普通字典直接按键槽返回类型/undefined，
  与 GetIndex 一致，不再把静态方法误作实例键；保留类对象静态方法的类型探测。
- 同一个 SDK 正式回归还断言 missing `save` 的 guard 安全跳过，以及
  `undefined|undefined|Object` 的双实例/类对象探测结果。原有独立 missing/void
  回归保留；删除了旧 nested 测试中重复的 present-void 探针。
- 保留 SetIndex/GetIndex 的 receiver-rich 错误诊断、Application/ScriptMgnIntf 的
  Debug stderr 与 startup 首错日志；不吞运行期异常。全部临时 TYPE/INDEX/寄存器轨迹输出已移除。
- 标准库实例方法直接调用这一既有扩展未改；存在性探测以键槽为准。边界说明已同步
  `external/Ciallang/doc/compatibility.md`。IRGenerator 无本轮改动。

### 构建与测试证据

以下构建/测试均退出 0，日志前缀 `out/ciallang-nested-`：

```sh
cmake --build out/macos/ciallang-sdk --target CiallangTests --parallel 4
out/macos/ciallang-sdk/tests/CiallangTests 'SDK guards nested dictionary writes with postfix if'
out/macos/ciallang-sdk/tests/CiallangTests '[sdk]'
ctest --test-dir out/macos/ciallang-sdk -N
cmake --build out/macos/ciallang --target CiallangRuntimeTest krkr2 --parallel 4
ctest --test-dir out/macos/ciallang -N -R '^Ciallang'
ctest --test-dir out/macos/ciallang -R '^Ciallang' --output-on-failure --no-tests=error
```

最终新单例 **1 用例 / 18 断言**；SDK 全套 **67 用例 / 288 断言**，全部通过。
SDK CTest 实际总注册 **277 项**，新回归登记为 #54，已有 `sdk_test.cpp` 在
`external/Ciallang/tests/CMakeLists.txt` SOURCES 中，无需新增清单；277 项并非全跑通过。
宿主 `^Ciallang` 实际注册并运行 **19/19 通过**。
C++ 本轮修改范围经 `/usr/local/bin/clang-format` **20.1.0** 格式化；
父仓库与子模块 `git diff --check`、新增 note 引用路径检查通过。
无新增基础模块依赖，未触发全依赖重装；Windows/Linux 未验证。

### 全新真实游戏运行

Python 使用 `/opt/homebrew/bin/python3.13`（系统 python3 缺 `hashlib.file_digest`，
#20 只留下准备失败目录，未作为运行证据）。#21–25 均由 `game_smoke.py prepare`
从 `/Users/lidong/Documents/tslm` 准备全新副本；未改原始游戏、XP3、游戏脚本或存档。
#22–24 为临时 VM 轨迹版，只用于定位；#25 已删除全部临时轨迹，用最终 Debug app：

```sh
/opt/homebrew/bin/python3.13 tools/game-smoke/core/game_smoke.py prepare /Users/lidong/Documents/tslm out/game-smoke/macos-ciallang-25
/opt/homebrew/bin/python3.13 tools/game-smoke/core/game_smoke.py run out/macos/ciallang/bin/krkr2/krkr2.app/Contents/MacOS/krkr2 out/game-smoke/macos-ciallang-25 --seconds 30 --launch-style game
```

各轮 exe 均为 `out/macos/ciallang/bin/krkr2/krkr2.app/Contents/MacOS/krkr2`；
manifest SHA256 均为 `8cb1320daac1a5ae66d2a1ac1dff4c659a8b308e5c5824e9df247fa5b1ef3972`，
hook SHA256 为 `adcf88ff497804289bebeadc96dc6a7bbc6cc447efe3f9461a45c899ea2d2c09`。
每轮报告/原始日志为 `out/game-smoke/macos-ciallang-<轮次>/smoke-{report.json,process.log}`，
运行命令和 PID 在报告内，smoke 命令均因 passed=false 返回 1。

| 轮次 | exe SHA256 | 实测秒数 | 进程退出码 | forced_stop | heartbeat samples |
|---|---|---:|---|---|---:|
| 21 | `b77a7774691e12e320ccaaf9503938b478b3561a5f9db7f64531dec39ad7b40e` | 3.56 | `0` | false | 0 |
| 22 | `dd053719d1a8525463d2024214d4510fb8ba00a19c9ecf76b195bcd511fbb2f6` | 4.31 | `0` | false | 0 |
| 23 | `ccf3e15793402ff43e9f6360f4aecc32f6e8144204b500fa85b751956750e7c4` | 4.33 | `0` | false | 0 |
| 24 | `9300b6fde820e7b4e2fc0bade3ce77441c0e1704b76f7f1412e61c5318844327` | 4.31 | `0` | false | 0 |
| 25 | `d3390cbb0455efb106202649413d447667e0cb92428dbcb3a8fbec814dc4a100` | 4.92 | `-11` | false | 0 |

#21–24 首错仍为 override 的 nested SetIndex；#25 已越过原首错，加载到
`standview.tjs`、`particle.tjs`、`UILoader.tjs` 和 `AfterInit.tjs`。
新的首错为 `TJS dispatch failed: -1008 in HostObject::call`，栈首
`conductor.tjs:657` → `mainwindow.tjs:4270` → `initialize.tjs:425` → `startup.tjs:29`。
之后 startup fallback 重新初始化，最终 SIGSEGV（-11）；本轮没有把该崩溃归因于新首错，
也没有吞异常或改 fallback。无 heartbeat、passed=false、未强停，不构成启动兼容通过，
更不代表正常退出、剧情、音视频或存读档验收。

下一步：围绕 conductor 首错建立最小 HostObject::call 用例，核对实际被调者、参数与
TJS 分派返回码；另保留首次异常后 fallback/销毁期 SIGSEGV 的独立调查边界。
迁移目标仍未完成，note 保持 proposed。


## 2026-11-28 接续：Conductor 原生构造与首个 heartbeat（调查中）

用户要求持续推进直到游戏成功运行。保留全部既有 dirty 改动，未 commit/push。
已增加 `Ciallang exposes ancestor names before dynamic native construction` 宿主正式回归，
复现动态祖先类名查找、宿主返回的 TJS Array 经过 Ciallang Array.assign、缓存原生构造器
跨实例调用，以及 `{class,class}` 形式注册的原生类。普通显式 super 多层继承本来可通过；
加入实际动态路径后失败，证据 `out/ciallang-conductor-{before,array-before,cached-before}.log`。

当前已修：ScriptObject::ClassInstanceInfo(GET) 提供派生到基类的脚本/原生类名链；
Runtime.hostArrayAssignHook 在显式 Array.assign 时复制真实宿主 TJS Array 的元素，
不复制或替换宿主数组对象身份；HostObject::memberReceiver 允许原生类自绑定闭包
切换到当前脚本实例；原生 super 构造器回调在调用时取当前实例，避免全局缓存一直
初始化第一次读构造器的 AnimationConductor。实现位于
`cpp/core/tjs2/CiallangRuntime.cpp`、`external/Ciallang/src/runtime/Runtime.hpp`、
`external/Ciallang/src/stdlib/ArrayLib.cpp`。探针显示修复前 KAGParser 构造反复初始化
同一个 AnimationConductor 地址，loadScenario 方法则以原生方法自身为 receiver。
临时日志已删除，原诊断保留。

截至 #29：宿主 registered tests 20/20 通过；SDK 67 用例 / 288 断言通过。
#29 的正式 game_smoke 报告首次 passed=true，32 个 heartbeat 样本，场景 custom.ks:2；
exe SHA256 `143c11a8bf09bd70133c8ad2279e34bdc6448ef4560cdfaa6d2fd93343d1c056`，
30 秒期限强停，SIGTERM 未退出后 SIGKILL（-9），不代表正常退出。
#30 的 CUA 实际窗口与 AfterStartup snapshot 都是白屏，仍停 custom.ks:2；
不能因 heartbeat 通过就声称游戏运行兼容通过。CUA 第一次按 app 名获取超时，随后
用完整 app 路径成功；快照 `out/game-smoke/macos-ciallang-30/smoke-frame.{bmp,png}`。
#30 结束附近磁盘耗尽，报告缺失；#31 prepare 失败未运行，不能算 smoke 通过。
只对本任务新建 #20–30 中的完整只读 XP3 做哈希核对后改为硬链接到 #25，回收约
6.27 GB，保留全部各轮脚本/存档/日志；未改原始游戏。后续用忽略目录脚本
`out/prepare_shared_ciallang_game.py` 调用原 game_smoke.prepare，逐档核对原始素材、
#25 与 manifest 的 SHA256 再链接，其他文件照常复制。#32 为附加只读状态 Timer 的诊断副本。
下一步查 custom.ks:2 白屏时的 Conductor status/timer/队列，继续推进标题与实际交互。


### 后续推进检查点：数值转换、宿主字典与 ncbind（2026-11-28）

#32 只读 Timer 确认白屏时 Conductor `status=0`、`timerEnabled=0`、
`inProcessing=1`，停 custom.ks:2。临时 VM 异常轨迹（#33–35）暴露
SelectLayer.setOptions 的 `+elm.shadow` 对字符串 `"true"` 抛 `cannot convert string to number`。
旧 TJS2 自制对照输出 `NUMBER-REFERENCE:0|0|1|0|12|0.5`，对应空串、空白、true、abc、12foo、.5。
`external/Ciallang/src/types/TypeConverter.cpp::stringToNumber` 现接受词法数字/布尔关键字、
小数与符号后空白，失败文本按 TJS2 归零，保持整数/实数类型。只改一元 + 的数值规范化路径，
未扩大到 asInteger/asReal 的其他转换。新增 `tests/tjs/expression/unary/03.tjs`，
修复前失败，修复后 1 文件 / 10 断言通过；unary 目录注册 3 项，3/3 通过。
为实际运行语言回归，SDK 目录显式启用 `CIAL_BUILD_CLI=ON`，使用已有 argparse，
没有重装工具链；此后 CTest 总注册数须重新核对，不能沿用早先 277。

#36 passed=true，持续 heartbeat，但仍白屏，推进到 custom.ks:15。
#37 轨迹首错为 `Dictionary.assign expects a dictionary`（override.tjs:1453）：
原生 KAGParser 返回的 TJS Dictionary 不能被 Ciallang Dictionary.assign 复制。
已增 Runtime.hostEnumMembersHook，通过宿主 EnumMembers(TJS_IGNOREPROP) 忽略隐藏成员，
在显式 Dictionary.assign / Array.assign 时逐项转换；字典 `clear=false` 合并语义补齐，
嵌套对象仍为原宿主身份。正式宿主回归
`Ciallang assigns host dictionary members without losing aliases` 修复前抛该异常，
修复后 7 断言通过，含共享嵌套对象写回、GC 后访问、clear=false 保留与默认清除。
此时 registered host tests 21/21 通过。

#38 继而在启动后的 AsyncTrigger 事件里 SIGSEGV（-11），startup 已返回、仅一个样本，
未强停。LLDB #39/#40 匹配 exe SHA256
`e8a2c6410b591316478c8fe1c0a83aaf96656c46a178529820f06bdef48d2391`：
`ncbAttachTJS2Class<DictAdd>::RegistVariant` (`cpp/core/plugin/ncbind.hpp:2033`)
→ saveStruct.cpp:365 → Plugins.link → AsyncTrigger 回调。完整 35 层栈
`out/ciallang-event-crash-stack.log`。旧 ncbind GetGlobalObject 返回临时 Variant 的
AsObjectNoAddRef，旧全局槽通常持有同一 TJS 对象；Ciallang 全局只持有 VM 值，
不会持有这次导出的临时 dispatch proxy，因此挂接阶段访问悬垂代理。
新增 `Ciallang class attachment retains its exported dispatch` 单例在修复前稳定 SIGSEGV，
证据 `out/ciallang-ncbind-before.log`。修复为 ncbAttachTJS2Class 用 Variant 持有
整个 Regist/Unregist 批次的类代理，并在 End 释放，不把代理全局永久保活。
正在重建全部 ncbind 消费者及继续游戏验证。迁移仍 proposed，白屏不算游戏运行通过。


### 2026-11-28 标题黑屏：KAG 裸属性字符串真值（接续中）

TJS2 `macos-tjs2-current-98` 的同一份历史钩子记录 `custom.ks:107` 时
message0 子层由 1 变 7；Ciallang #97 到 `title.ks:33` 始终为 1。
直接核对 `cpp/core/kag/KAGParser.cpp:2067`，省略值的属性（`[syspage uiload]`）
存为字符串 `"true"`；`data/sysscn/system.tjs` 的 syspage 处理器用 `if(elm.uiload)`。
`Value::asBool` 调用严格的 stringToInteger，stripSign 拒绝非数字首字符，导致跳过加载。
现在字符串真值复用 stringToNumber，再取整数真值，保留小数字符串截断的 TJS2 行为。
修改仅在 `external/Ciallang/src/types/Value.cpp`；没有用游戏特例强制创建图层。

新增语言回归 `tests/tjs/expression/conversion/string-condition.tjs`：
修复前第 1 个断言失败（`out/ciallang-string-condition-before.log`）；修复后
13 个断言通过，包含 Dictionary.assign 后的真实 syspage 分支形态。
TJS2 同脚本自制 startup 对照 `ciallang-string-condition-reference-03` 输出
`__TJS_TEST_PASS__:13` 且退出 0。前两次对照因测试写法（前导空白假设、
无绑定字典回调里的裸 Dictionary 名）失败，保留原日志，不记为通过。

构建 SDK 的 cial/CiallangTests 及宿主 krkr2/CiallangRuntimeTest 成功。
SDK `[sdk]` 73 用例 / 300 断言通过；宿主 `^Ciallang` 26/26 通过；
CTest 实际登记并运行 conversion/judgment 14/14 通过，包含新回归 #349。
日志为 `out/ciallang-string-condition-{sdk-build,host-build,sdk-tests,host-tests,list,regressions}.log`。
macOS 本地 Debug/JIT OFF、工作区与子模块 dirty，Windows/Linux 未验证。

`ciallang-resume-002` 从原始素材准备全新副本，仅沿用 #97 既有历史/截图钩子。
修复后自然路径在 `title.ks:33` 记录 message0=7、message1=2；CUA 实际窗口
已从全黑变为神社标题背景，但 logo/按钮仍未显示，点击未推进。
该运行后来附加 LLDB，父控制器提前记录的退出 0 不能视为正常退出证据。
`macos-ciallang-98` 是本轮旧构建黑屏运行，为隔离同路径多进程主动强停；
`ciallang-resume-001` 是中断前的无效诊断副本，不作为验收。
后续用 `ciallang-resume-003` 的原脚本和 LLDB 检查显示回调与 fore/back/current，
不增加游戏插装。仍未达到游戏正常运行门槛。


### 2026-11-28 标题按钮无响应与开场 logo：String.escape / sprintf %s 两处 TJS2 差异

接续任务：Ciallang 后端能启动到标题，但 SYSTEM/EXIT（以及 START/LOAD）点击无反应，
开场 logo 动画异常。保留全部既有 dirty 改动，本轮未 commit/push。
macOS Debug、JIT OFF；TJS2 基线为 `out/macos/tjs2-current`（同一宿主、同资源副本）。

**按钮点击链路：事件确实到达脚本。** 在隔离副本 `out/game-smoke/ciallang-resume-009..012`
给标题按钮和 `DialogLayer` 加日志后，真实点击 SYSTEM 记录：
`BTN-EXEC system enabled=1 button=0 mbLeft=0 eq=1 down=1` →
`ON-BUTTON-CLICK n=4` → `PROCESS-LINK n=4 storage=custom.ks target=*tsel_option`，
随后 processLink 在 `Scripts.eval(ln.exp)` 抛 `Invalid type get as String`（trace:
`se.tjs:51 → mainwindow.tjs:10864 errorSound → mainwindow.tjs:10831 errorLine`），
所以 `kag.process` 从未执行，画面停 `title.ks:33`。直接调用 `kag.process("custom.ks","*tsel_option")`
可立即进入 `option.ks:5`，证明下游正常。

**根因一：`String.escape()` 把非 ASCII 按 UTF-8 字节转义。**
TJS2 对照：`"【システム】切替２".escape()` 返回原 9 字符；Ciallang 返回 108 字符的
`\xe3\x80\x90...`。KAG 用 `escape()` 生成按钮 SE 表达式再 `Scripts.eval`，日文 SE 名因此变乱码，
`Storages.isExistentStorage` 未命中 `.wav/.ogg/.tcw`，进入“效果音文件不存在”错误路径，
processLink 在 `window.process` 之前中断。宿主探针 `Storages.isExistentStorage("【システム】決
定２.ogg")=1`（两后端一致），只是 eval 后的名字被破坏。
修复 `external/Ciallang/src/types/String.cpp::escapeBackSlash`：按 UTF-16 码元遍历，
只转义控制字符/引号/反斜线，保留非 ASCII，并保留 TJS2 的 hexflag（`\xHH` 后十六进制字符
继续转义，避免词法器最多 4 位 hex 吞并）。回归 `tests/tjs/native-function/string/escape.tjs`。

**根因二：`sprintf` 的 `%s` 只接受 String。**
错误路径里 `"%s:%s: %s".sprintf(filename, curLine, msg)` 的 curLine 是整数，Ciallang
`formatString` 直接 `asString().unwrap()` → 再次抛 `Invalid type get as String`，
把普通的图像/声音告警升级成致命错误，开场 `custom.ks:103 [begintrans]` 处整个 logo/ATTENTION
序列被中止（`out/inspect/run-025.log`）。TJS2 `TJSFormatString` 对 `%s/%c` 使用
`tTJSVariant::AsString`，整数/实数/void 均转字符串。
修复同一文件 `formatString` 的 `%s`：复制参数并 `Value::toString()` 后取字符串；
octet 等不可转换值不输出。回归 `tests/tjs/native-function/string/sprintf-conversion.tjs`
（含 `"%5s" / "%-5s" / 1.5 / void` 形态和 KAG 错误行形态）。

**验证（全部实际执行）：**
- `cmake --build out/macos/ciallang-sdk --target cial CiallangTests --parallel 4` 成功；
  `out/macos/ciallang-sdk/tests/CiallangTests '[sdk]'`：73 用例 / 300 断言通过。
- `python3.13 external/Ciallang/tests/run_tjs_tests.py --engine out/macos/ciallang-sdk/cial
  external/Ciallang/tests/tjs/native-function/string`：13 文件 / 62 断言通过（含新增 2 文件）。
- `cmake --build out/macos/ciallang --target krkr2 --parallel 4` 成功；
  `ctest --test-dir out/macos/ciallang -R '^Ciallang'`：26/26 通过。
- 全新副本 `out/game-smoke/ciallang-resume-023`，实机点击 SYSTEM：
  点击前截图标题、点击后 smoke-state 从 `title.ks:33` 变为 `option.ks:5`，
  证明 SYSTEM 菜单按钮已响应。截图 `out/inspect/anim-ciallang/before-system.webp`、
  `after-system.webp`；构建 `7d172b9e...` 之后修复版未重算 exe SHA（以命令/状态为准）。
- TJS2 基线同一操作：`out/game-smoke/ciallang-resume-024` 点击 SYSTEM 后进入
  `custom.ks:158` 的选项菜单流程（`out/inspect/anim-tjs2/`）。

**开场 logo 仍未完全对齐（继续调查）：** 两处修复后 `custom.ks:103` 的致命错误不再出现
（`out/inspect/run-030.log` 无“致命的”），但 `out/inspect/anim-fixed/f000..f025`
仍只见白/灰/黑过渡，没有 TJS2 基线的 ATTENTION 文字与 YuzuSoft logo；
同期 TJS2 基线 `out/inspect/anim-tjs2/f000..f029` 完整显示两者。
资源存在性两后端一致（`諸注意.png`、`yuzu.png` 均为 1，探针日志
`out/inspect/open-probe-{ciallang,tjs2}.txt`），下一步从 KAG `[ev]/[syscover]/[begintrans]`
图层提升与前景更新回调查，而不是继续改存储路径。未把标题可点击当作完整启动/剧情验收。

## 2026-11-29 诊断补齐、两个语言/API 修复与游戏新阻塞

按用户要求先补齐运行期诊断，再回到游戏：

1. **super.<原生祖先类>(...) 未初始化派生实例的原生基类**（本次修复）
   - 现象：historyopt/HistoryLayer 加载时 SliderLayer 实例完全没有原生成员
     （visible/update/setPos 均 undefined），报 call target is not callable: void。
   - 根因：Ciallang 只对“直接原生基类”的裸名构造做就地初始化；SliderLayer 构造器
     写的是 super.Layer(...)（Layer 是间接祖先），宿主桥接因此 CreateNew 了一个
     新原生对象，派生实例仍无 native base。
   - 修复：新增 MarkSuperCall TAC/VM 指令，IR 对 super.<Name>(...) 调用前发射；
     宿主桥接在标记调用且原生类是实例类祖先时，对当前实例 initializeNative。
     新增指令同步 Instruction.hpp/Bytecode.hpp/Instruction.cpp/Bytecode.cpp/VMState.cpp。
   - 验证：隔离副本 037 探针 slider typeof update=Object visible=Integer setPos=Object；
     038 点击 START 已越过 historyopt 进入 １.ks。

2. **! 即时求值（EvalStr）不继承调用者 this**（本次修复）
   - 现象：window.func 的 eval,pre,exp,this.partremove=... 报 dprop obj is not object。
   - 根因：EvalStr 新建 tmp/eval 帧时没有把调用帧的 thisObj/thisData 绑定到 eval 帧。
   - 修复：src/vm/VMState.cpp 的 EvalStr 在压 eval 帧后 inheritThisObj(callerThis, callerThisData)。
   - 回归：tests/tjs/native-function/eval/05.tjs（直接 incontextof、嵌套成员、数组方法）。

3. **运行期诊断补齐**（2026-11-29）
   - Debug 默认 CIAL_RET_DIAGNOSTICS=1；二元运算错误带左右操作数实际类型/值；
   - Exception 统一 message/trace/cause/file/line，trace 含调用链、出错行文本、列号 caret；
   - CIAL_TRACE_DISPATCH=1 可选 dispatch/回调追踪（调用与 caught 异常栈）；
   - 宿主桥接保留 message、追加 [stack]、补齐 trace/file/line；
   - krkr2 事件分发宏统一 TVPAddLog + Debug stderr 记录事件名/message/trace，不静默吞；
   - 回归：tests/tjs/exceptions/exception-diagnostics.tjs。

**验证（实际执行）**：TJS 246/246 文件、13575 断言通过；宿主 ctest 26/26 通过；
SDK 全量 4312 断言中 4311 通过，唯一失败为既有 decompile M2 - function body recovers
locals...（已用改动前 stash 基线确认同样 3/4 失败，非本批改动引入）。

**当前游戏阻塞（按用户指示只从 Ciallang 语言/API 行为查）：**
- START 已进入 １.ks:23，消息窗口与按钮绘制成功；第 24 行 [ch] 首段正文绘制报
  unsupported operand types for '-' : Object(typeId=3) - 8（MessageLayer.tjs:2427
  GdiPlusFontApp.drawText 的 lay.update(...) 参数路径）。
- 确定性复现：副本 047 中 new global.MessageLayer.GdiPlusFontApp().drawText(msg, ll, 10,10,"A",0)
  必现；同样语句在探针里按源码重放可成功（副本 044/049），说明是编译后执行路径/成员解析差异。
- 已确认 lay.font（ll = MessageLayer.lineLayer 的原生 Layer 属性）返回的是
  NativeFacet（typeId=3）而不是 Font 宿主对象；ll.font.height 得到 Integer(27)，
  但 ll.font - 8 直接以对象参与运算。下一步按“API 行为不一致”方向核对：
  1) 原生属性 getter 返回宿主对象时应包装成 HostObject/Font，而不是 native facet 本体；
  2) 检查 GdiPlusFontApp.drawText 编译后的 bare 字段 padding 解析与 super/this
     成员查找是否与 TJS2 语义一致（重放证明源码语义本身没问题）。
- 复现资产：out/game-smoke/ciallang-resume-047/line-probe.txt、-049/llbody-probe.txt、
  out/inspect/run-047.log、run-049.log（日志/副本均在被忽略的 out/ 下）。

## 2026-11-29 续：GdiPlusFontApp.drawText 的根因与两处语义修复

按“问题永远在 Ciallang 侧（语言特性/API 行为不一致）”继续排查，定位并修复：

1. **局部变量赋值表达式返回局部槽寄存器（语言/编译器语义错误）**
   - 现象：GdiPlusFontApp.drawText 的 x - sx 报
     unsupported operand types for '-' : Object(typeId=3) - 8；CIAL_TRACE_DISPATCH
     的 sub-fail 显示 r%2=Object(typeId=3) - r%25=8，局部变量快照为
     x=Object fw=27 fh=27 sx=8。
   - 根因：IRGenerator::generate(AssignExprNode) 对局部变量赋值先把 src 写入
     局部槽、随即 freeRegister(src)，却把 variable->reg（局部变量槽）作为表达式
     值返回。ForStmt 的 step 表达式（i++, x += fw）对表达式值调用
     freeRegister(stepReg)，于是把 x 的局部槽放回临时寄存器池；循环结束后的
     临时/宿主对象写入该槽，x 变成 HostObject。
   - 修复：局部赋值分支在调用方需要值时返回 src（临时寄存器，归调用方持有），
     语句上下文才释放 src；绝不释放局部槽。
   - 回归：tests/tjs/statement/assign-expression-register.tjs。
   - 效果：消息窗口首段正文 キス [kiss] 正常绘制，点击后剧情推进到
     １.ks:103（此前固定死在 １.ks:24 [ch]）。

2. **e! 即时求值只按表达式编译（语言语义不一致）**
   - 现象：１.ks:25 [p] 报 cannot evaluate expression: [with (this) .clipleft=0,...;]。
   - 根因：TJS2 VM_EVAL 在结果被丢弃（result==NULL）时按语句模式编译；Ciallang
     EvalStr 一律 parseExpression，with 语句无法解析。
   - 修复：先按表达式编译（需要值时保留 Ret 返回值）；失败后按 program/语句编译，
     在同一 eval 帧执行，结果 void。错误消息带上表达式原文，便于定位。
   - 回归：tests/tjs/native-function/eval/06.tjs（with 语句、需要值时 "1+2"!）。
   - 效果：[p] 通过，剧情从 １.ks:24 推进到 103 并显示日期「4/8(月)」。

3. **验证**
   - TJS 247/247 文件、13577 断言通过；SDK 4311/4312（1 个既有 decompile 失败，
     stash 基线同样失败）；宿主 ctest 26/26。
   - 实机副本 050：START → 消息窗口 → 首段文字 → 点击推进到 １.ks:103。
   - 新阻塞：１.ks:104 标签 佐奈 报 call target is not callable: void，
     待按同一“语言/API 行为不一致”方向继续排查。

## 2026-11-29 续：真实游戏 1.ks 首段阻塞与四处 Ciallang 语义差异

在 `out/game-smoke/ciallang-unpacked-0x` 解包目录上用“同一套脚本插装 + 两个后端各跑一次、
对比日志”的差分方式定位（TJS2 基线用 `out/macos/tjs2-current/bin/krkr2`，Ciallang 用
`out/macos/ciallang/bin/krkr2`；两侧共用同一解包目录，脚本里的插装点完全一致）。
解包目录与热补丁做法已写入 [游戏与交互测试](../../../../docs/guides/game-testing.md)。

按首错顺序修复的差异（均在 Ciallang 子模块与宿主桥接内，未改游戏资源）：

1. **宿主桥接缺少 `ScriptObject::IsValid`。** 原生插件用 `iTJSDispatch2::IsValid`
   探测脚本对象成员；脚本对象的成员在 Ciallang 身份对象里，宿主侧 tTJSCustomObject
   默认实现只查自身 _props，导致 `CSVParser::parse` 静默跳过 `doLine` 回调，
   `allStandInfoMap` 为空、立绘 `chstandinfo`/`pose` 全为 void。
   在 [CiallangRuntime.cpp](../../../../cpp/core/tjs2/CiallangRuntime.cpp) 为 ScriptObject
   增加 IsValid/IsValidByNum（成员存在性走 findMember，数组按元素边界）。
   证据：`out/inspect/run-cial-078.log`（修复前 1.ks:104 pose void）、`run-056` CSV 探针
   （修复后 charinit 解析出 13 个角色、29 行）。

2. **隐式 void 返回漏补。** `patchVoidRet` 只检查“最后一条指令是 Ret”，
   函数体最后一个 if/else 分支里的 `return x` 会让检查误判，条件不成立落到 chunk
   末尾时没有 Ret 回写，调用者目标寄存器保留池内陈旧值。真实语料表现为
   `psdlayer.getPropInfo` 缺名返回 void、`setPropName` 的 `info` 读到 Integer 1，
   随后 `info[propname]` 报 “value is not indexable”。
   修复：`src/gen/IRGenerator.cpp` 两个函数体结尾无条件补 void Ret。
   回归：`tests/tjs/statement/implicit-void-return.tjs`。

3. **类静态成员未沿基类链解析。** KAG 在 KAGEnvImage 类对象上挂
   `SHOW/CLEAR/BOTH` 等常量；派生类方法里的裸名（`disp = SHOW`）在 TJS2 按基类
   静态成员解析，Ciallang 只查实例所属类对象本身，读到 void。日志差分显示：
   Ciallang 的 disp setter 收到 `v=void`、getter 返回 void；TJS2 为 4/5。
   修复：`src/vm/VMState.cpp` 新增 classStaticInBases（沿 meta->extends 解析类对象），
   在 getThis 裸名回退与 propGetMember 的 Class 分支使用。
   回归：`tests/tjs/class-extends/static-members-inherited.tjs`。

4. **`delete dict[expr]` 动态成员名未转字符串。** `DelProp` 直接 asString，
   KAG 的 `delete allActions[target]` 用图层对象作键，抛 “Invalid type get as String”。
   修复：DelProp 与 GetIndex/SetIndex 一样先 toString 再 intern。
   回归：`tests/tjs/statement/delete-dynamic-member.tjs`。

同时增加定向诊断（默认关闭，仅环境变量开启，不影响正常运行）：
`CIAL_TRACE_MEMBER=a,b` / `CIAL_TRACE_CALL=a,b` 按名打印成员读写与调用参数、
`CIAL_DUMP_FUNC_SOURCE=xxx.tjs` 打印首次执行函数字节码与局部变量寄存器映射、
原生异常时打印调用栈各帧局部变量。脚本侧热补丁同样生效（`out/game-smoke` 副本内
用 `global.dm`，注意 KAGEnvImage 自身有同名 dm 方法，类内裸 `dm` 会被其静默拦截）。

**验证（实际执行）**：Ciallang TJS 语料 251/251 文件、13594 断言通过；
SDK CiallangTests `[sdk]` 73 用例/300 断言通过；宿主 `ctest -R '^Ciallang'` 26/26 通过。
真实游戏：xp3 运行模式 `ciallang-resume-092` 自动从标题进入并推进到 1.ks:403；
解包目录模式 `ciallang-unpacked-02`（带成员/调用打点）推进到 1.ks:700。
两者此前分别阻塞在 1.ks:104/1.ks:20，现已无致命错误。

**当前下一阻塞（尚未定位）**：解包目录模式在自动点击推进中报
`TJS dispatch failed: -1006`（TJS_E_INVALIDOBJECT）。`out/inspect/run-cial-094.log`
的 `[cial-error]` 栈显示异常发生在 `MainWindow.handleCloseByScript` →
`conductor.trigger('not_closed')` 路径（`close()` 之后的窗口关闭/失效流程），
而不是普通剧情标签；多数情况下 xp3 模式未出现，但推进到 1.ks:403 后不再前进
（自动点击只处理 mWait，疑似长转场/选项等待）。下一步先确认该路径为什么在
自动推进时被触发（窗口关闭请求来源、`isvalid` 运算符语义、关闭触发器生命周期），
再判断是宿主失效时序还是桥接包装生命周期问题；不能据此认为完整剧情通过。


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
- 对比工具 `tools/trace/diff_exec_trace.py`：归一化函数名/接收者，把 Ciallang 的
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
建议按 TJS2 的 0 → 1 语义补 `tests/tjs/class-extends/lazy-base-getter.tjs`，
修类定义/构造路径并缓存基类，回归后重跑本差分。本作标题画面暂未见可见差异，
但带副作用的 `KAGLoadScript` getter 提前且多次执行，初始化顺序已与参考不同。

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

Status: 工作区已修复并验证，未提交。

**改动**

- `external/Ciallang/src/gen/IRGenerator.cpp`：删除类定义期发射的
  `GGlobal(parentName)`。TJS2 只在实例化时求值 `extends` 表达式，定义期读取会
  提前触发 KAG 惰性 property getter/KAGLoadScript，是上一节日志差异的根因。
- `external/Ciallang/src/types/Class.cpp`：构造开始时对每个 `extends` 只求值一次，
  把结果同时用于基类字段初始化、super 链登记和 `super.<Ctor>()` 识别；
  `super` 构造分支优先复用已登记的基类，避免同一 getter 再执行一次。
  与 TJS2 的计数对齐：定义 0 次、每次 new 1 次、显式 super 构造再 1 次、
  `super` 成员访问再 1 次。
- 回归 `external/Ciallang/tests/tjs/class-extends/lazy-base-getter.tjs`（6 断言）：
  定义 `hits=0`；两次 new 分别为 1/2；带 `super.RealBase()` 的 new +2；
  带 `super` 方法的 new +1、方法内访问再 +1。
- 文档 `external/Ciallang/doc/syntax.md` 类与属性小节记录求值时机。

**验证（最终构建，clang-format 20.1.0 后重建）**

- 新用例：`__TJS_TEST_PASS__:6`，退出码 0。
- 全量 TJS：`252/252 files passed, 13600 assertions`（新增 1 文件 / 6 断言）。
- SDK `CiallangTests '[sdk]'`：73 cases / 300 assertions 通过。
- 宿主 `ctest -R '^Ciallang'`：26/26 通过。
- `clang-format --dry-run -Werror` 与 `git diff --check` 通过。
- 实机干净首跑差分（同一解包副本、同一插装、删除 savedata）：
  - 启动日志归一化后 **0 行差异**（159 vs 159 行）；Ciallang 不再提前加载
    `CheckBoxLayer/EditLayer/SliderLayer`，`Plugin.tjs` 位置与 TJS2 一致；
    `savestruct.dll` 两侧在干净首跑都加载。
  - `title.ks:33` 状态 22 行 **0 行差异**；`fore.base`、`back.base`、
    `fore.messages[0/1]`、`back.messages[0]` 无损 BMP **逐字节相同**；
    `snapshotLayer` 仍为 max=1 的舍入差；真实窗口截图 mean 0.19、max 20
    （仅 webp 编码噪声）。
  - Ciallang 到标题用时与基线同量级（el≈14.3s vs 14.0s，含固定开场等待）。
- 构建身份：Ciallang 宿主
  `out/macos/ciallang/bin/krkr2/krkr2.app/Contents/MacOS/krkr2`
  SHA256 `50472b0697c9cc6f2d49d4793db609a28388e444ff9461faa798d3f4e847ec2a`；
  CLI `out/macos/ciallang-sdk/cial` SHA256 `fceb04b42e...`。

证据：`out/inspect/cial-fixed-pair.log`、`tjs2-fixed-pair.log`、
`out/inspect/diff-title-fixed-{cial,tjs2}-window.webp`、
`out/game-smoke/diff-title-{cial,tjs2}-01/probe-title-*.bmp`。
最小探针 `out/game-smoke/lazy-extends-probe/` 的最新技术计数与 TJS2 一致。

**剩余**：启动窗口执行轨迹的工具缺口（宿主桥接 C/N 事件、函数内分支行号与
`cond=void`）未修，不影响本次语言语义修复；若要继续收敛，先补
`CiallangRuntime.cpp` HostObject 调用轨迹与分支位置/条件值记录，再重跑
`diff_exec_trace.py`。未验证点击 START 后的正文、存读档、音视频、正常退出及非
macOS 平台。

## 2026-11-30 续：KAG 场景切换/背景差分——native Layer invalidate 不生效

用户报告 Ciallang 在 KAG 场景切换与场景背景上异常。用同一份解包副本、同一
`AfterStartup.tjs`、同一原始 `system/MainWindow.tjs`，从标题自动进入 START，
在 `１.ks` 的 24/103/105/120/125/135/147/151 行稳定 1.2s 后 dump KAG 状态、
transition/camera、`env.layers`、`kag.fore.base`/`back.base` 的 native Layer 树，
并保存 `snapshotLayer`。完整报告在 `out/inspect/scene-bg-diff-report.md`。

**脚本可见数据完全一致**：`curStorage/curLine/status`、`env.trans`/`transMode`、
camera、`env.layers` 的 key 与 pairs 数、`env.characters`、base/messages 状态在 8 个
目标行逐行相同。问题不在 KAG 状态或 transition 参数。

**宿主 Layer 树不一致**（fore/back 的 children 数）：

| 1.ks 行 | Ciallang | TJS2 |
|---|---|---|
| 24 | 17 / 23 | 9 / 10 |
| 103 | 29 / 21 | 13 / 8 |
| 135 | 30 / 28 | 12 / 10 |
| 151 | 31 / 30 | 13 / 8 |

Ciallang 的 child 数随每次 `begintrans/endtrans`、`newlay/dellay`、`effect` 增长；
TJS2 转场后回稳。多出的 child 是仍挂在 base 下、多数 visible=1 的旧 native Layer
（1.ks:24 的 `abs=699900/700300/800300/1001001..5` 等标题/UI 层；1.ks:151 出现大量
重复 `abs=100/300/699900` 层）。因此 `snapshotLayer` 从 1.ks:24 起就分叉
（mean 50.89 / max 254），Ciallang 画面保留标题 logo/立绘/按钮，TJS2 为正常黑屏+文本
或街角背景+佐奈。

**最小复现**：在标题画面取 `kag.fore.base.children` 最后一个 child 执行 `invalidate`：

```
Ciallang: INVAPI before=16 after=16 isvalid-after=1
TJS2:     INVAPI before=10 after=9  isvalid-after=0
```

Ciallang 对 native Layer 的 `invalidate` 是 no-op。

**根因**：`system/KAGEnvImage.tjs:1829` 的 `_update` 用
`layer.assign(targetLayer); invalidate targetLayer;` 回收旧层，
`MainWindow.tjs:7688` 的 `clearLayers` 也依赖 native 层释放。Ciallang 的
`invalidate` 指令（`external/Ciallang/src/vm/VMState.cpp:1273-1290`）只处理
`DataObject`；native Layer 在桥接里是 `HostObject`/`NativeFacet`
（`cpp/core/tjs2/CiallangRuntime.cpp:205/925`），从未收到宿主的
`iTJSDispatch2::Invalidate`，旧层因此不会被摘除/销毁。TJS2 会立即摘除并置
`isvalid=0`。

**修复方向（未实施）**：为 Ciallang `Object` 增加通用失效入口，`VMState` 的 `Inv`
对非 `DataObject` 也调用；桥接的 `HostObject`/`NativeFacet` 转发到宿主
`Invalidate` 并让 `isvalid` 反映宿主状态，注意现有 GC/所有权约定。补 native 对象
invalidate 测试，再用本 scene 差分验证 child 数与 snapshot 像素一致。

证据：`out/inspect/scene-{cial,tjs2}.log`、
`out/inspect/scene-{cial,tjs2}-L151-window.webp`、
`out/inspect/scene/L{24,151}-{cial,tjs2}-snap.png`、
`out/inspect/inv-{cial,tjs2}.log`。未验证：1.ks:151 之后剧情、存读档、音视频、正常
退出及非 macOS 平台。

## 2026-11-30 续：native Layer invalidate 生命周期修复

Status: 已实施并验证，未提交。

**先核实生命周期前提。** Ciallang 的脚本对象是纯 mark-sweep（`Object : MarkSweepHeader`），
`Value` 析构只释放 String/Octet payload，脚本对象没有引用计数；宿主引用只存在于
`HostObject::closure`（`tTJSVariant`）和 `NativeFacet`/`ScriptObject` 的 AddRef。
`ScriptObject::root` 是 `vm::VM::Handle`（GC 根），`NativeFacet` 持有 proxy 的 AddRef，
`DataObject::markChildren` 又标记 `nativeBase`，因此脚本派生 native 实例形成
`DataObject → NativeFacet → proxy(Handle 根) → DataObject` 的环，**mark-sweep 不会回收
它们**，不只是延迟回收。TJS2 则靠 `iTJSDispatch2` 引用计数：最后一个脚本引用释放 →
`Release` → `BeforeDestruction` → `_Finalize` → native Layer Invalidate/Part。该结论
解释了“KAG 丢掉引用、Ciallang 旧层仍在”的另一条链路；完整引用计数 + 循环收集是独立
大改，本次未做。

**本次修复（显式 invalidate 路径，KAG 实际使用的主路径）**

- `external/Ciallang/src/types/Object.hpp`：新增 `invalidate()`、`invalidateNative()`、
  `isValid()` 通用入口，默认不跟踪失效。
- `external/Ciallang/src/types/Class.hpp`：`DataObject::invalidate` 标记失效并按基类链
  找真实 `finalize`（编译器补的空 finalize 只是占位）；`invalidateNative` 在脚本
  finalize 之后失效 `_nativeBase`；`isValid` 同时反映 native 基类状态。
- `external/Ciallang/src/vm/VMState.cpp`、`CallFrame.hpp`、`VMState.hpp`：`Inv` 对任意
  对象调用 `invalidate()`；若压入 finalize 帧，native 失效挂到
  `CallFrame::pendingNativeInvalidation`，由 `freeCallFrame` 在帧退出后执行。不能同步
  失效：KAG 的 `GraphicLayerEx.finalize` 在 finalize 里仍读 `window.stopAction(this)`，
  提前失效会得到 `TJS_E_INVALIDOBJECT`。
- `external/Ciallang/src/types/Class.cpp`：`findClassMethod` 优先返回基类真实方法，只有
  找不到时才回退编译器合成的空 finalize；类对象成员访问快路径同步处理。
- `cpp/core/tjs2/CiallangRuntime.cpp`：`HostObject::invalidate/isValid` 转发宿主
  `Invalidate/IsValid`；`NativeFacet::invalidate/isValid` 转发到 proxy（脚本类继承 native
  类的路径）；`NativeFacet` 成员 dispatch 错误补充成员名与 proxy 地址。工作区外部加入的
  `parent=void` 兜底已按用户要求回退；native `Invalidate` 自身已能摘除（INV4 探针
  13→12→11，重复 invalidate 返回 0）。
- 回归：宿主 `tests/unit-tests/core/tjs2/ciallang_runtime_test.cpp` 新增“直接 native
  实例”和“脚本派生类的 native 基类”两条 invalidate 用例；
  `external/Ciallang/tests/tjs/class-extends/inherited-finalize.tjs` 覆盖继承 finalize
  与 `global.Base.finalize()` 的调用点 this。

**验证**

- 宿主 `ctest -R '^Ciallang'`：28/28 通过。
- Ciallang 全量：542 tests / 253 个 TJS 文件全部通过。此前 HEAD 基线的 5 个失败已修：
  - 尾递归：`numericSelfRecursion` 把函数末尾隐式 `load self *0` 当成 self 寄存器
    重定义而整函数拒绝；常量/数值/void 写入不再触发该拒绝（`VMState.cpp`）。
  - decompile M2：短路 `&&`/`||` 跨块折叠、入口块声明不再提升（`ExprBuilder.cpp`）。
  - CiallangCli：void 成员读按 KAG 兼容语义返回 void（`option.tjs:273` 在 kag 创建前
    读取）；测试改用 void 成员写验证异常 message 纯净（`tests/cli/test_cli.py`）。
  - CiallangDecompile：`MarkSuperCall` 作为无值标记放行、短路逻辑折叠、顶层跨调用
    临时值物化为唯一 `var vN`。
- 最小探针：脚本派生 `KAGLayer` 14→13、直接 native `Layer` 13→12，重复 invalidate
  返回 0（`out/inspect/inv3-deferred2.log`）。
- scene 差分（同一解包副本、同一探针、干净首跑）child 数：
  L24 9/10、L103 13/8、L105 14/8、L120 14/8、L125 14/8、L147 13/8、L151 13/8 与 TJS2
  逐行相同；L135 为 13/11 vs 12/10，仍多一个转场源层。
  `snapshotLayer` L24 mean 0.06（615 px，max 135），标题 logo/立绘残留已消失。
- L24 画面与 TJS2 基本一致；`yuzu`/`yuzu_soft` 标题层已由 `[dellay]` →
  `invalidate` → 继承 finalize 正确摘除（`out/inspect/envfin-{cial,tjs2}.log`）。

**剩余问题（本次未修）**

- L103 起 `snapshotLayer` 仍有 mean≈91–96 的差异：Ciallang 的 `abs=300` 背景层
  `w/h=0x0`，TJS2 为 749x720。旧日志（改动前）同样是 0x0，属独立的 `assign`/图像
  路径问题，不是本次生命周期修复引入。
- L135 多一个 `abs=1001010`/`4000012` 转场源层，需继续查转场层回收时序。
- 仅靠“丢引用”释放的层仍依赖 mark-sweep；上述 Handle 根环使它们不会在运行期被回收。
  若游戏依赖 TJS2 的即时 Release 语义，需要引用计数或桥接侧宿主包装的引用计数句柄，
  属独立排期。
- 未验证：1.ks:151 之后剧情、存读档、音视频、正常退出及非 macOS 平台。

证据：`out/inspect/inv3-deferred2.log`、`out/inspect/scene-cial-fixed2.log`、
`out/inspect/scene-tjs2-ref.log`、`out/inspect/envfin-{cial,tjs2}.log`、
`out/game-smoke/scene-{cial,tjs2}-01/scene-L{24,103,135,151}-snap.bmp`。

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

- `tools/trace/headless_compare.py`：把同一份素材分别跑在两个后端，按
  `--at STORAGE:LINE` 逐检查点截图并抓宿主图层树与脚本探针，输出像素差
  （mean/max/差异像素/包围盒）、图层差与数据差。
- `tools/trace/headless_playthrough.py`：`play` 用 skip 键快进，遇到选择层点击，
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
新增 `tools/trace/headless_checkpoint.py`：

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


## 2026-12-04 续：从标题跑到第 1 章的四处阻塞

同机 Debug 构建下 Ciallang 从标题起就崩（SIGSEGV），定位到四处问题，按发现顺序记录。
Release 构建跑同样的流程快两个数量级（标题→`１.ks:105` 约 4 秒 vs 分钟级），长跑统一用
`out/macos/release`，符号定位再用 Debug。

1. **KAGParser 别名多释放一次**：`registerObject()` 会 `Release()` 传入的引用，而
   `KAGParser`/`KAGParserEx` 共用同一个类对象，第二次注册把类对象释放到 0，全局表里
   留下已析构的类。Ciallang 的宿主包装持有该引用，于是下一步 `new` 复用同一地址、
   `waveclass->PropSet` 取到垃圾 vtable 崩溃（TJS2 侧只是引用计数与槽位数不符，不立即崩）。
   修复：注册别名前 `AddRef()`（`cpp/core/script/ScriptMgnIntf.cpp`）。

2. **`Array.push` 取自脚本**：`KAGParserEx` 构造时用 `TVPExecuteExpression("Array")` 取
   `push`，Ciallang 下拿到的是脚本侧 Array 实现，它只认自己的数组实例；传进来的 `TagList`
   是宿主数组，`asArray` 直接抛 `Array receiver required`，游戏在 `first.ks` 第一个标签
   就 fatal。修复：改用引擎原生 Array 类（`TJSCreateArrayObject` 拿 classout），两个后端
   都作用在宿主数组上。

3. **`taglist` 可见成员打乱属性遍历**：`KAGParserEx` 给每个标签字典加了 `taglist`。
   天神乱漫的 `KAGEnvCharacter`/`exstand.tjs` 按“名称/值成对”遍历标签属性
   （`Array.assign(elm)`、`Dictionary.assign`），多出一项后错位，`１.ks:8`
   `[お天気お姉さん voice=1]` 走到 `pose.replace(...)` 时 `pose` 是 void，两个后端
   都报 `Cannot convert the variable type (() to Object)`。修复：`taglist` 以
   `TJS_HIDDENMEMBER` 加入，属性访问仍可用、枚举看不见。

4. **无头下的原生模态框**：TJS2 的未捕获异常走 KAG 的 `System.exceptionHandler` →
   `System.inform` → 平台 `TVPShowSimpleMessageBox` → macOS `NSAlert runModal`，无头进程
   永久阻塞（采样栈停在 `-[NSAlert runModal]`）。修复：stderr 不是终端时（无头宿主、
   smoke、CI）落日志并直接返回默认按钮，与 Windows 实现同口径。

另外 `tools/trace/headless_playthrough.py` 的点击优先级改成“选项 > title 的 start >
消息区”，原因：标题栏常驻的 `close` 等按钮会吞掉每次点击，故事位置原地不动。

改完后两个后端在 Release 下从标题跑到 `１.ks:105` 完全一致：同一个 `frames_executed`
（16966）、同样 164 个事件、36 个位置序列，末帧哈希都是 `2388876544995713643`，
无脚本错误。

遗留：Ciallang 长跑时 GC 池会被大量临时 `cial::Function`（属性读发生的绑定闭包）填满，
池满后每次分配都触发整池标记清扫，进程 100% CPU 空转；池回收后存活约 1.8 万节点、
其中 4 千多个 `vm::Chunk`/`FuncMeta` 常驻。下一步要么降低该路径的分配量，要么把回收做成
增量/分代。

## 2026-12-04 续：Ciallang 慢的根因是 GC 空闲链扫描

现象：同一段剧情（`ckpt-cial` 读档后 6000 帧）Ciallang 越跑越慢，6000 帧内单块耗时从
0.8 s 涨到 45 s；把 `CIAL_GC_NODES` 从 52 万提到 104 万立刻回到 1.1 s。采样显示主线程
约 79% 落在 `cial::DataObject::getProp → cial::MarkSweep::findIdleNode`。

根因不在"回收太频繁"（那段只回收了 1 次，存活 2.3 万节点），而在**分配路径要扫描整块池**：
池的遍历链和"找空闲节点"共用一条 `_next` 链，`find()` 从 `_head` 线性扫描到第一个空闲
节点。池里一旦出现"已分配/空闲"交错（回收后必然如此），每次分配都要扫 O(存活数) 个节点，
于是越跑越慢；池子开大一倍时半满，扫描立刻消失，所以看起来像"池大小问题"。

修复（`external/Ciallang`）：

- `MarkSweep` 增加真正的空闲链 `_freeList`：空闲节点的"下一个空闲节点"指针存在**载荷首
  字节**（对象已析构，载荷没人用；不占成员、不会顶到 `NODE_SIZE` 上限）。分配 O(1)，
  `find()` 整个删掉。
- 池改成**整块 arena**（一次 malloc）而不是每节点一次 `malloc(512)`：51 万次 malloc 变成
  1 次，分配/清扫的访存也连续了。
- 池可**按需扩容**（每次 +容量/2，上限默认 4 倍，`CIAL_GC_MAX_NODES` 可覆盖）：存活对象
  接近容量时不再退化成"每次分配整池回收"。

实测（Release、同机、同命令）：

| 场景 | 修前 | 修后 |
|---|---|---|
| 读档后 6000 帧（`１.ks:1568`） | 45.6 s | 1.79 s |
| 4 万帧通关片段（`１.ks:238`，与 TJS2 同参） | ≈20 min | 42.9 s（TJS2 23.6 s） |
| 20 万帧（`１.ks:1206`） | >45 min 未跑完 | 472 s |

结果一致性：4 万帧两侧 415 事件 / 85 位置 / 末帧哈希 `3390949628625617099` 完全相同；
20 万帧与 TJS2 基线 404 个位置逐项相同（`１.ks:1206`），无脚本错误。回归：宿主
`ctest -R Ciallang` 28/28、SDK `[sdk]` 300 断言/73 用例、TJS 语料 253/253 文件 13602 断言全绿。

仍未做（下一档优化，按收益排序）：`DataObject::getProp` 每次读到类方法都新建一个绑定
`Function`/`NativeFunction`，浅层剧情里 Ciallang 仍比 TJS2 慢约 1.8 倍，这是剩余分配量的
主源；可选按 (实例, 名字) 缓存绑定闭包（用 `_slotRevision` 失效），代价是闭包身份与
`delete`/覆写语义要单独对齐。

## 2026-12-04 续：四项性能/回收优化的结果

按“方案 1..4”逐项实施并实测（Release、同机；深浅两个基准：从标题跑 4 万帧到 `１.ks:238`、
读档后 6000 帧停在 `１.ks:1568`）。

1. **绑定闭包缓存（已做）**：`DataObject::getProp` 每次读到类方法都新建一个绑定
   `Function`/`NativeFunction`，是最大的分配源。现在按实例缓存（`_boundMethods`），
   类对象被写时用 `Runtime::classRevision` 整体失效。4 万帧 41.7 s → 26.3 s，
   深层 1.78 s → 0.73 s。
2. **桥接参数缓冲（已做）**：宿主调用原来每次 new 两个 `std::vector` 转参数，改成按嵌套
   深度复用的线程局部缓冲（`ArgBuffers`）。4 万帧 26.3 s → 25.8 s（桥接只占整体约一成，
   收益有限但无风险）。
3. **增量回收（部分做、全量放弃）**：先把“找不可达且需终结对象”的整池扫描换成终结对象
   注册表，单次停顿上限 77.7 ms → 22.3 ms、23 次回收总耗时 817 ms → 390 ms。剩下的
   “分片清扫”实测**崩溃**：解释器在两次分配之间用裸指针持有对象（项目约定里也写明
   “回收不能放进分配路径”），清扫在分配路径上推进就会把这些对象释放掉。全量增量标记
   需要写屏障 + “跨分配不持裸指针”的审计，本轮不做，已回退并在代码注释里留结论。
4. **泄漏核查（结论：无无界泄漏）**：新增 `CIAL_GC_DUMP`，关停前按脚本类名统计存活实例。
   同一剧情点连跑 6 万帧，存活实例数完全不变（`BitmapAffineSourceLayer` 56、
   `AnimationConductor` 56、`KAGMenuItem` 152 …），说明回收是收敛的；之前看到的
   “每轮 +3000 个 Property”是剧情推进带来的正常留存（历史记录/新场景层），不是泄漏。
   长跑内存仍会随剧情增长，靠池扩容兜住（上限 `CIAL_GC_MAX_NODES`）。

最终对比（Release，同一套驱动命令、同一份素材副本）：

| 项目 | TJS2 | Ciallang |
|---|---|---|
| 20 万帧总耗时 | 99.3 s | **102.3 s**（优化前 >45 min 未跑完） |
| 帧执行数 / 事件数 | 225975 / 2012 | 225966 / 2012 |
| 位置序列 | 404 个，止于 `１.ks:1206` | 404 个，逐项相同 |
| 脚本错误 | 0 | 0 |

回归：`ctest -R Ciallang` 28/28、SDK `[sdk]` 300 断言/73 用例、TJS 语料 253/253 文件
13602 断言全绿；两后端 4 万帧末帧哈希仍同为 `3390949628625617099`。

## 2026-12-04 续：读档通路（`Scripts.evalStorage` 的读取模式）

**症状**：`kag.loadBookMark(n)` 在 Ciallang 里必然失败，报
`null object access`（`conductor.tjs:581`，`dic` 为空）。TJS2 存的书签也一样。

**根因**：书的存档文件是“BMP 缩略图 + 结构体文本”，读的时候走
`Scripts.evalStorage(fn, "o" + size)` 跳过缩略图。Ciallang 的 `Scripts` 命名空间
（`external/Ciallang/src/stdlib/ScriptsLib.cpp`）在 `registerScriptsLib` 没给
`TextStorageReader` 时只读明文文件，**非空 mode 直接抛
`storage mode requires a host TextStorageReader`**；异常被 `readBookMarkFromFile` 的
`catch` 吞掉 → 返回空字典 → debug 模式按“强制读其他数据”继续 → `pcflags.mainConductor`
为空 → restore 崩掉。

**修复**（`cpp/core/tjs2/CiallangRuntime.cpp`）：桥接实现 `HostTextStorageReader`，用
`TJSCreateTextStreamForRead`（＝ `TVPCreateTextStreamForRead`，含 XP3/放置路径搜索、
`"o<偏移>"` 等模式与 BOM/UTF-16 解码）读文本，`registerScriptsLib` 时注入。和
`Array.load/save` 已有的宿主流路径同口径。

**验证**（`out/game-smoke/ck-fresh`，全新副本）：

| 操作 | TJS2 | Ciallang |
|---|---|---|
| TJS2 在 `１.ks:103` 存书签 100，读回 | `１.ks:102`（0.9 s） | `１.ks:102`（2.1 s） |
| `ck-save2` 里 `１.ks:1555` 书签 300 读回 | — | 直接落在 `１.ks:1568` |

## 2026-12-04 续：写档差异（未修）

同样用 `kag.saveBookMark` 存（`１.ks:120`，书签 200）后，**两个后端都读不回来**
（TJS2 报 `Accessing to nullptr object`，Ciallang 报 `null object access`）。结构体文本里：

```
"mainConductor" => null /* (object) "<object>" */,     ← Ciallang 写的
"mainConductor" => (const) %[ ... ],                   ← TJS2 写的
```

`kag.mainConductor.store()` 是原生 `KAGParserEx::store`，返回宿主 `tTJSDictionaryObject`；
Ciallang 这边它是 `HostObject`，而 `Dictionary.saveStruct` 用的是 **Ciallang stdlib 的实现**
（`SerializeLib.cpp`），只认 `cial::Dictionary`/`cial::Array`，其他对象一律写 `null`。
定界：`(Dictionary.saveStruct incontextof kag.mainConductor.store())` 直接报
`Dictionary.saveStruct expects a dictionary`；把 `store()` 的结果先用 `Dictionary.assign`
拷到脚本字典再存就正常（内容一致）。修法：序列化器接一个宿主钩子（按 TJS2 的结构体文本
写出宿主字典/数组），不要给每个宿主字典做快照转换（会丢对象身份）。

## 2026-12-04 续：`１.ks:1568` 停住的判定

新增 `headless_playthrough.py play --resume <书签>`：先等标题稳定、`kag.loadBookMark(n)`，
再按原来的“step + 点消息区/选项”驱动。配合 TJS2 存的检查点，停住点从“每次几分钟”变成
约 1 分钟复现（`ck-save2`，书签 300）。

判定结果：

- 停住时 `kag.conductor.status == 0`（mStop）、`lastTagName == "begintrans"`、
  `curLine == 1568`；宿主侧 `GetNextTag` 之后仍能取到 `godbox`（打了临时 `[tag]` 日志），
  所以不是“剧本读完”（`_GetNextTag` 的两个 `return nullptr` 分支都没命中）。
- 自设 `System.exceptionHandler = function(e){ global.__exc = e.message; }` 后整局跑到停住，
  `global.__exc` 一直是 `none`——**脚本异常没有浮现到宿主**，`Conductor` 的 catch 之后
  异常就消失了（stderr 里也没有 `System.inform` 的落日志）。
- 停住状态下调 `kag.unknownHandler('godbox', %[tagname=>'godbox'])` 会抛
  `Cannot convert the variable type (() to Object)`（`TJSThrowVariantConvertError`，
  `tjsVariant.cpp:149`，说明有 void 被当 Object 用），但**同一状态再调一次又成功**；
  `佐奈`/`newlay` 两个 tag 始终正常。
- 层树里 `godbox` 存在（1280x960、visible）；TJS2 在同一书签下继续推进到 `１.ks:2655`。

关于“异常消失”：`HostObject::call` 直接调宿主闭包、不接 `eTJS`，这类异常会穿过 Ciallang
的 VM（`VM::run` 的 `catch(...)` 只清理状态后重抛）落到宿主边界；按 TJS2 语义它应当是可被
脚本 catch 的异常，并由 `System.exceptionHandler` 兜底。下一步先把这条通道补上（桥接里把
`eTJS`/`eTJSScriptError` 转成脚本异常），再定位 godbox 分发里那个 void。

## 2026-12-04 续：回归

- 宿主 `ctest -R '^Ciallang'` 28/28（含“arrays use host text storage paths modes and encoding”）；
- `CiallangTests`：282 用例 / 4312 断言全过；
- TJS 语料：253/253 文件、13602 断言全过。

## 2026-12-04 续：结构体序列化对齐 TJS2（写档）

上节的“写档”差异按“改 Ciallang stdlib”落地，没有在宿主加序列化钩子。

改动（`external/Ciallang/src/stdlib/SerializeLib.cpp`）：写出器新增 `StructWriter`
（持 `VM`），判定对象类别改用 TJS2 的同一判据——`instanceOf(Runtime::ATOM_DICTIONARY /
ATOM_ARRAY)`。桥接的宿主包装没有 cial::Dictionary/Array 类型，但 `instanceOf` 会转发到
宿主对象（`TJSCreateDictionaryObject`/`TJSCreateArrayObject` 创建时会登记类名），所以原生
返回的宿主字典/数组也按结构体写出：

- 成员经 `Runtime::hostEnumMembersHook` 枚举（与 `Dictionary.assign` 同一条通路）；
- 数组经 `Runtime::hostArrayAssignHook` 复制进临时 `cial::Array`（`rt.create<Array>(&rt)`，
  句柄保根）；
- 文本与二进制两条路径都改；二进制地图要先写成员数，先数一遍再写一遍，避免把宿主值
  留在容器里跨分配持有；
- 其它对象仍然写 `null /* (object) ... */`（与 `tjsArray.cpp` 的原版一致）。

验证：

- `１.ks:120` 用 Ciallang 存书签 200，结构体里 `"mainConductor" => (const) %[...]`（原来
  是 `null /* (object) "<object>" */`），两个后端都能读回；`１.ks:130` 再存一次书签 201，
  两个后端都回到 `１.ks:129`。
- 回归用例 `Ciallang struct writer emits host dictionaries and arrays like TJS2`：宿主字典
  （含嵌套字典与数组）经 `Dictionary.saveStruct` 写出后，文本里是结构体、没有 `null /*`。

## 2026-12-04 续：宿主异常 → 脚本异常

`HostObject::call/getProp/setProp` 现在捕获宿主抛出的 `eTJS` 系列异常（`tjsVariant.cpp`
的 `TJSThrowVariantConvertError`、原生代码的 `TVPThrowExceptionMessage` 等），用
`State::hostException()` 造一个 TJS `Exception` 实例（全局 `Exception` 类 `CreateNew`，
带 `message`），再以 `cial::vm::ScriptExceptionCarrier` 抛回 VM。这样脚本的 `try/catch`
能接住，未捕获时也会按 TJS2 语义走 `System.exceptionHandler`，而不是静默消失。

回归用例 `Ciallang turns host TJS exceptions into catchable script errors`（宿主 `FuncCall`
里 `TJS_eTJSVariantError("host boom")`，脚本 `catch(e)` 拿到 `e.message == "host boom"`）。

注意：这条通道**没有**改变 `１.ks:1568` 的停住——说明那处不是宿主抛出的 `eTJS`。另外发现
`Conductor.onTag` 对未知标签（`godbox` 不在 `handlers` 里）不更新 `lastTagName`，所以
`lastTagName == "begintrans"` 并不排除“`env.unknown` 返回 -1 使 `processTag` 走
`case -1` → `onStop`”这条路径。下一轮先在一次真实推进里记录 `env.unknown("godbox", …)` 的
返回值再继续。

## 2026-12-04 续：回归（本轮）

- 宿主 `ctest -R '^Ciallang'`：30/30（新增 2 个用例）；
- `CiallangTests`：282 用例 / 4312 断言；TJS 语料 253/253 文件、13602 断言；
- 两后端从标题跑 4000 帧：`frames_executed` 4754、41 事件、10 个位置、末帧哈希
  `13850066888457636378` 完全相同。

## 2026-12-04 续：`１.ks:1569` 的报错定位到脚本侧（`LayerEx.tjs` 的裸 `window`）

用 `--loglevel=debug` 跑停住点，KAG 自己在 `Conductor` 的 catch 里打出了完整信息（默认
`--loglevel=warn` 时它只是 info，之前的报告看不到）：

```text
[engine] [info] 致命的なエラーが発生しました。
 ファイル : １.ks   行 : 1569
 タグ : godbox ( ← エラーの発生した前後のタグを示している場合もあります )
 Cannot convert the variable type (() to Object)
```

最小对照（title 下用 eval 直接调，两个后端都跑）：

| 调用 | Ciallang | TJS2 |
|---|---|---|
| `new Layer(void, kag.fore)` | `Cannot convert the variable type (() to Object)` | 同左 |
| `kag.fore.messages[0].fillOperateRect(0,0,8,8,1,1)` | ok | ok |
| `kag.fore.fillOperateRect(...)`（没有这个方法） | `call target is not callable: void` | `Member ... does not exist` |

根因：`system/LayerEx.tjs` 的 `Layer.fillOperateRect` 里 `var fillLayer = new
global.Layer(window, this);` 用的是**裸 `window`**。KAG 里 `window` 是“漏写 var 的全局”，
只有 `standview.tjs:134` 会赋值；KAG 的消息层恰好有 `window` 成员（`this.window`），所以
消息层上同样的调用两边都成功；而 affine source 的 `_image` 是原生 Layer（没有 `window`
成员），裸名解析落到未定义的全局 → `new Layer(void, this)` → 类型转换失败。

TJS2 没有走这条路径：同一书签下 TJS2 的 debug 日志里没有这条致命错误，一路推进到
`２.ks:1525`。也就是说差异在 `KAGEnvImage.tagfunc` 的分支选择（`env.transMode` /
`isSkip()` / `trans.time` / `kag.skipNoDisp`），而不是 void→Object 转换本身。
`--no-skip`（不按 ctrl）也停在同一位置，可以排除跳过键。

顺带发现：`env` 对象在 eval 里拿不到（`kag.env` 是 undefined），只能经
`kag.unknownHandler` 间接碰到；下一步要给 `KAGEnvironment` 暴露一个只读的调试入口，
或在 `tagfunc` 的分支上加一次性日志，才能确认两个后端各走了哪条分支。

## 2026-12-04 续：宿主发起的脚本调用也会把异常交还宿主

`ScriptObject::FuncCall`（宿主经 `iTJSDispatch2::FuncCall` 调脚本回调的入口，比如定时器、
事件）原来让 `ScriptExceptionCarrier` 直接穿过引擎的
`TVP_CATCH_AND_SHOW_SCRIPT_EXCEPTION`（它只认 `eTJS` 系），既进不了
`System.exceptionHandler` 也不写日志。现在在这里把它转成
`eTJSScriptException`（`State::raise`，带脚本栈与源码行），宿主那一层就能照常记录/处理；
宿主抛出的 `eTJS` 也走 `throwHostException` 转成脚本异常。

效果与回归：`１.ks:1568` 的停住现象不变（说明 `Conductor` 的 `ConductorException` 不是从
这条入口出去的，下一步继续查定时器/事件的实际派发点）；两后端 4000 帧仍逐项一致
（哈希 `13850066888457636378`）；宿主 `ctest -R '^Ciallang'` 30/30。

工具：`headless_playthrough.py` 的 `ERROR_PATTERNS` 增加 `致命的なエラーが発生しました` 与
`Cannot convert the variable type`（KAG 的 `dm` 是 info 级，要配合 `--loglevel=info` 才会
出现在报告里）。

## 2026-12-05 续：`fillOperateRect` 的函数体没问题，坏在“原始函数的自由名绑定”

把 `Layer.fillOperateRect` 用**同一份函数体**替换后（先经 eval、再改成从 `.tjs` 文件
`Scripts.execStorage` 加载），两个后端都能通过 `１.ks:1569`：

| 方式 | Ciallang | TJS2 |
|---|---|---|
| 原版（`system/LayerEx.tjs` 里定义的函数） | 抛 `Cannot convert the variable type (() to Object)`，停在 1568 | 正常推进 |
| 同一函数体、从磁盘 `.tjs` 加载后赋给 `Layer.fillOperateRect` | **推进到 `１.ks:2085`**（`fillOperateRect` 调用 2 次，无错误） | 正常 |

诊断过程里排除的假设（都在两个后端上对拍过，结论一致）：

- `new Layer(void, kag.fore)` 两边都报同样的转换错误；`new Layer(null, kag.fore)` 两边都报
  `Please specify layerTreeOwnerInterface object` — 不是宿主构造器的差异；
- `kag.fore.messages[0].fillOperateRect(...)` 两边都成功（消息层有 `window` 成员）；
- 在 `fillOperateRect` 里打点（`typeof window` / `typeof this` / 每句 step 标记）显示两边
  `this.window` 都是 Object，`new global.Layer(window, this)`、`fillLayer.fillRect(...)`、
  `global.Layer.operateRect(...)` 逐句都成功；
- `typeof Layer.window/face/holdAlpha/isPrimary/parent` 两边都报错（类对象上读实例属性
  → `-1008` / `Invalid object context`），不是“绑到类对象”；
- 用 eval 定义同名同体函数替换 → 两个后端都正常；改成从 `.tjs` 文件加载 → 也正常。

所以差异在 **Ciallang 编译 `system/LayerEx.tjs` 里那个函数时对自由名（`window`、`face`、
`holdAlpha`、`isPrimary`、`dfOpaque`）的绑定/解析**，与函数体本身无关。下一步：把这两份
编译结果（shipped 文件 vs 单独文件）做对照——最直接的是给 Ciallang 前端加一个“转储
chunk/名字解析结果”的调试开关，看 `window` 被编成了 `GProp`（动态 this）还是固定槽位。

## 2026-12-05 续：`kag.kagPlugins[i].env` 是读 `KAGEnvironment` 的入口

`kag.env` 不存在，但 `kag.kagPlugins` 里有 `world_object`（`KAGWorldPlugin`），它的 `env`
成员就是 `KAGEnvironment`。停住处读到的状态：

- Ciallang：`env.transMode == 1`、`env.envinfo.nosynctrans == 1`、`kag.conductor.status == 0`；
- TJS2：同一书签加载后一路推进到 `２.ks:1525`，`env.transMode == 0`（`[endtrans]` 之后）。

`transMode` 只是障眼法：手工把 `transMode` 置 0 或 1 再调 `unknownHandler('godbox', …)`，
两个后端都正常返回 0，说明停住与 `transMode` 无直接关系——真正相关的是**原始函数对象**。

## 2026-12-05 续：`global.window = kag` 不能绕过

试图用 `global.window = kag` 让裸 `window` 有值再推进：仍然停在 1568，说明该名字在
Ciallang 里既不是 `this.window`，也不是 `global.window`（否则赋值后会生效）。这一条与
“自由名绑定”结论互补，缩小了下一步的检查范围。

带这个“同体替换”绕过再长跑（120 万帧上限、`--loglevel=info`）：Ciallang 从书签 300 出发
推进到 `１.ks:2085` 后再次停下（`kag.conductor.status == 0`、`lastTagName == "msgoff"`），
比 1568 多走约 500 行；说明 1569 这一处确实只是 `LayerEx.tjs` 里那个函数的编译差异，
后面的停住是另一件事，等前者修好再继续定位。

## 2026-12-05 续：`fillOperateRect` 的触发条件缩到“函数体首条语句”

用同一份 shipped 函数体做二分（都在 `ck-save2` 里 `Scripts.execStorage` 后跑书签 300）：

| 变体 | 结果 |
|---|---|
| shipped 函数体原样 | 停在 1568 |
| 去掉注释 / tab 换空格 / 简化 else 分支 | 仍停 |
| 包在 `if (true) { }` 或 `(function(){ })()` 里 | 仍停 |
| **函数体首行加 `global.__probeFill = global.__probeFill + 1;`** | **通过（到 1692）** |
| 去掉函数体内那行计数（外层 init 保留） | 停 |
| 去掉外层 `global.__probeFill = 0;`（内层计数保留） | 通过 |

也就是说：函数体里**有没有一条全局写语句**决定了成败，和注释、缩进、else 形式、外层的
包裹都无关。

进一步用 `CIAL_TRACE_MEMBER=window` 观察（引擎侧把 stderr 尾部上限调到 40 万行）：

- 全程有 4547 条 `get this.window`（`this` 都是 `BaseLayer`/`MessageLayer` 等 KAG 脚本层，
  全部成功），**没有一条** `get global.window`，也没有 `-> void`，更没有 `this` 是
  `HostObject`（原生 Layer 包装）的记录；
- 也给 `GThis` 的“快速路径（`this` 为空/global → 直接读全局）”临时加了 trace，同样没有命中。

结论：出错那次 `window` 的读**既不是 `GThis` 也不是 `GGlobal`**（两者都会打印），说明它在
编译期就被处理成了别的形态（常量/void 折叠或走了另一条发射路径），而这取决于函数体里是否
存在全局写——这是 Ciallang 前端/优化器里一个可复现的编译差异，不是运行时绑定。

下一步（已缩小到编译器内部）：
1. 用 `--dump-tac` 的“每 chunk”输出（现在只打印顶层）或给 `IRGenerator::generate(
   IdentifierExprNode)` 加一次性 trace，确认该 `window` 具体被编成了哪条指令；
2. 对照“有/无全局写”两种编译，找出 `isTopScope()`/`_scriptContext`/优化器里的分支。

另外给宿主异常补了脚本栈：`State::hostException` 现在把 VM 的 fault 帧与出错行挂到
`Exception.trace` 上，KAG 的 `dm(msg)` + `e.trace` 就能带出调用链（这条消息在本轮还没被
命中——见上，说明这次的异常不是走 `hostException` 那条路）。
