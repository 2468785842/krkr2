# Ciallang 可切换脚本后端接入与 TJS2 替换

Status: proposed

## 任务与边界

用 Ciallang 执行既有 TJS 游戏脚本，保持 TJS 原生接口、游戏与插件可观察行为；TJS2 保留为差分基线。
第一阶段只做“脚本后端可替换 + 真实游戏可运行”，不删除 TJS 类型、绑定层或旧插件 ABI。
平台替换（Cocos/OpenCV 精简）与本任务分开验收。

目标游戏『天神乱漫』（`~/Documents/tslm`）。素材只读：所有运行都在 `out/game-smoke/`
的隔离副本上做，游戏插装、解包目录与截图也只写 `out/`。

## 当前状态（2026-12-04）

- TJS2 与 Ciallang 编入同一二进制，运行时用 `--script-backend=tjs2|ciallang` 选择，
  不再需要为换后端重新配置或重建（见 `cpp/core/tjs2/CMakeLists.txt`、`cpp/core/script/ScriptMgnIntf.cpp`）。
- 从标题起跑的通路已经打通：修掉本页“2026-12-04 四处阻塞”后，两个后端在 Release 构建下
  驱动同一套命令，结果逐项一致——4 千帧（`１.ks:105`）、4 万帧（`１.ks:238`，415 事件 /
  85 位置 / 同一末帧哈希）、20 万帧（`１.ks:1206`，404 位置）都相同，无脚本错误。
- 迭代用 Release 构建（`out/macos/release`，标题→第 1 章约 4 秒），符号定位再用 Debug
  （`out/macos/ciallang`，同样流程分钟级）。
- GC 性能：空闲链改 O(1) 链表、节点池改整块 arena、池可扩容，加上绑定闭包缓存与桥接
  参数复用后，读档 6000 帧 45.6 s → 0.73 s，20 万帧“45 分钟没跑完” → 102 s（TJS2 99 s），
  位置序列与 TJS2 逐项一致；回收单次停顿上限 77.7 ms → 22.3 ms（终结对象改走注册表）。
  增量清扫实测会释放解释器裸指针持有的对象，已回退：需要写屏障才能做，见逐日日志。
- 仍未完成：整局通关（第 1 章之后）、存读档、音视频、正常退出、非 macOS 平台、
  点击等待记号的图像尺寸、`src_*` 转场源层尺寸；Ciallang 侧 `cial::Property` 每轮回收仍
  净增约 3000 个（层/原生实例不被回收的既有根环问题，现在由池扩容兜住而不是拖慢进程）；
  长跑内存随剧情增长（正常留存，非泄漏），由池扩容兜住，上限 `CIAL_GC_MAX_NODES`。

## 已定决定

- 两个脚本后端编入同一二进制，运行时用 `--script-backend=tjs2|ciallang` 选择；`KRKR2_ENABLE_CIALLLANG` 只决定“构建里有没有 Ciallang”（桌面默认 ON、Android 默认 OFF）。
- 子模块未检出时 CMake 告警并退化为 TJS2-only；不用空实现冒充可用后端。
- GC 池默认 524288 节点（`CIAL_GC_NODES` 可按进程覆盖），低水位回收只在宿主执行脚本的安全点调用；不能放进分配路径（会打断跨分配持有裸指针的代码段）。
- 回归用游戏自己的书签存档做检查点（`headless_checkpoint.py save/load`），把单轮迭代从十分钟级压到秒级。
- 差异只在 Ciallang 语言/API/桥接内修，不用游戏特例或改存档；游戏素材只读，运行都在 `out/game-smoke/` 副本。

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

## 2026-12-04 四处阻塞（已修）

| 症状 | 根因 | 修复 |
|---|---|---|
| Ciallang 启动即 SIGSEGV（`waveclass->PropSet` 取到垃圾 vtable） | `KAGParser`/`KAGParserEx` 共用类对象，`registerObject()` 第二次又 Release 一次，引用计数归零后内存被复用 | 注册别名前 `AddRef()`（`ScriptMgnIntf.cpp`） |
| Ciallang 在 `first.ks` 首个标签 fatal：`Array receiver required` | `KAGParserEx` 用 `TVPExecuteExpression("Array")` 取 `push`，拿到脚本侧实现，拒绝宿主数组 | 改为取引擎原生 Array 类（`TJSCreateArrayObject` 的 classout） |
| 两个后端都在 `１.ks:8` 报 `Cannot convert the variable type (() to Object)` | 新加的 `taglist` 作为可见成员进入标签字典，打乱按“名称/值成对”遍历属性的脚本 | `taglist` 以 `TJS_HIDDENMEMBER` 加入 |
| TJS2 无头进程永久阻塞（采样停在 `-[NSAlert runModal]`） | 未捕获异常 → `System.inform` → 平台模态框 | stderr 非终端时落日志并返回默认按钮（与 Windows 同口径） |

细节和复现命令见本目录逐日日志的 2026-12-04 小节。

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
  `tools/game-smoke/core/headless_game_smoke.py prepare/run`。
- 真实游戏副本一律由 `prepare` 生成；原始 `~/Documents/tslm` 不改。


## 未验证与风险

- 主风险仍是 GC 与引用计数跨堆循环、原生数组/字典实例假设、Object/ObjThis、
  UTF-16/WTF-8 转换，以及存档/第三方插件兼容；性能须测真实帧率与 GC 停顿。
- CI 的 `actions/checkout` 未取子模块，因此 CI 构建是 TJS2-only（配置期会有 WARNING），
  Ciallang 路径只在本地构建验证；要让 CI 覆盖需在应用构建作业加 `submodules: true`。
- Android 默认不构建 Ciallang，未验证。

## 证据入口

- 像素/图层差分与检查点报告：`out/cap-03`、`out/game-smoke/headless-backend-*`。
- 构建身份：宿主 `out/macos/ciallang`、SDK `out/macos/ciallang-sdk`。
- 与正版 DLL、Sabbat 相关的对照记录见[游戏兼容表](../../../../docs/reference/game-compatibility.md)与 game-compat 下的 note。

逐日过程、每轮测量与失败记录在[同目录日志](2026-11-25-ciallang-tjs-runtime.log.md)，默认不加载。
