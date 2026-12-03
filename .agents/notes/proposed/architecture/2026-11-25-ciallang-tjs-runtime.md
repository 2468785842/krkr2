# Ciallang 可切换脚本后端接入与 TJS2 替换

Status: proposed

## 状态

Ciallang 后端在 macOS 上已跑通真实商业游戏到标题与 `１.ks` 剧情中段，启动/标题的双后端差分
收敛到 0 行脚本状态差异；仍不属于替换验收（见完成条件）。Windows/Linux 未验证。

## 任务边界

- 由 Ciallang 执行游戏脚本，保留既有 TJS 原生接口、游戏与插件可观察行为；原 TJS2 后端保留作差分基线。
- 对侧实现在 `external/Ciallang` 子模块，宿主桥接在 `cpp/core/tjs2/CiallangRuntime.cpp`。
- 不修改游戏资源与原始游戏目录；只用 `tools/game-smoke` 的隔离副本与自制探针。
- 游戏侧问题只在 Ciallang 语言/API/桥接内修，不用游戏特例或改存档绕过。
- 完全删除 TJS 类型、绑定层或旧插件 ABI 不在本任务范围。

## 已知结构约束

- `cpp/core/base/ScriptMgnIntf.*` 直接初始化 tTJS，`TVPGetScriptEngine()` 返回具体 tTJS 指针，不能只替换一个 eval 调用。
- `base/impl/SystemImpl.cpp`、`plugins/dirlist.cpp` 等直接持有 `tTJSArrayNI` 等具体类型，普通 Dispatch 代理不能冒充其布局；数组/字典逐次复制会破坏身份、别名与共享修改语义。
- 文本扫描（排除 `tjs2`、`external`）约 170 个源文件直接用 `tTJSVariant`、165 个用 `iTJSDispatch2`、64 个用 `tTJSNativeClass/Instance`；只能作规模参考，不等于当前平台实际编译量。

## 已定决定

- 接入方式改为 `.gitmodules` 子模块 + `add_subdirectory`，不再走 vcpkg port 或本地补丁源目录。
- 按进程选择后端（`KRKR2_SCRIPT_BACKEND=ciallang`），默认 TJS2；执行失败后不混切两套对象与全局状态。
- 宿主保持 C++17，适配层用 C++20；保留 `tTJSVariant`/`iTJSDispatch2`/ncbind 兼容表面。
- JIT 默认关闭；诊断开关（`CIAL_TRACE_*`、`CIAL_RET_DIAGNOSTICS`）默认关闭或仅 Debug 开启。
- 桥接分派逐项处理 flags、数字成员、getter/setter、一次 Operation、枚举、原生实例与 `Invalidate`；不伪造 `tTJSArrayNI` 类型身份。
- 容器策略（可插拔兼容容器或迁移直接原生实例消费者）先用最小原型定；存储读写一律接 TVP/XP3 文本与二进制流，`TextStorageReader` 不替代全部容器文件 API。

## 当前阻塞点

1. `１.ks:103` 起的背景层在 Ciallang 侧为 `w/h=0x0`（TJS2 为 749×720），`snapshotLayer` 仍有 mean≈91–96 差异；倾向 `assign`/图像路径，不是生命周期修复引入。
2. `１.ks:135` 多一个转场源层（child 13/11 对 12/10）。
3. 依赖"丢引用即释放"的图层仍靠 mark-sweep：脚本派生 native 实例形成 `DataObject → NativeFacet → proxy(Handle 根) → DataObject` 环，运行期不回收；需要引用计数或宿主句柄，属独立排期。
4. `１.ks:151` 之后的剧情、存读档、音视频、正常退出与非 macOS 平台均未验证。

## 已解决的缺陷（按主题合并，逐轮细节见日志）

| 现象 | 根因 | 修复 |
|---|---|---|
| 桥接测试 3/4，导出回调释放触发 CRT abort | 宿主临时引用释放时执行了第二套脚本 finalize | 代理构造时清空终结入口（`TJS_CII_SET_FINALIZE`），终结权留给 VM |
| 空 `tTJSScriptBlock` 崩溃 | 异常桥用空源码块构造 `eTJSScriptException` | 诊断构造持有源码、文件名与行表，不改对象布局 |
| 属性探测报 `-1003` | `NativeFacet::hasProp` 给 `PropGet` 传空输出指针 | 改用临时 Variant，保留 `TJS_IGNOREPROP` |
| 25 个 KAG 脚本解析失败 | 类体只接受 var/function/property、调用目标白名单、下标 `++/--`、限定名 `extends`、`default` 后 `case` | 逐项补语法与代码生成，收敛到最后一处嵌套类问题 |
| 方法内裸名实例化嵌套类报 TypeError | 定义期寄存器编号被写进另一个 chunk 的实例初始化器 | 初始化器用自己的寄存器与常量表取 nestedMeta |
| `typeof` 判错导致数组未初始化 | 缺失成员与 void 槽混为一谈，对象返回类名 | 新增 `TypeOfMember`：缺失=undefined、void=void、对象=Object |
| 宿主看不到脚本成员，CSV 回调静默跳过 | `ScriptObject` 缺 `IsValid/IsValidByNum` | 存在性走 `findMember`，数组按元素边界 |
| 隐式 void 返回读到陈旧寄存器 | `patchVoidRet` 只看"最后一条是 Ret" | 函数体结尾无条件补 void Ret |
| 类静态常量读到 void | 静态成员只查实例所属类对象 | 新增 `classStaticInBases`，用于裸名回退与 Class 分支 |
| `delete dict[obj]` 抛 Invalid type as String | `DelProp` 直接 `asString` | 先 `toString` 再 intern，与 GetIndex/SetIndex 一致 |
| 标题按钮点击无响应 | `String.escape` 把非 ASCII 按 UTF-8 字节转义 | 按 UTF-16 码元只转义控制字符/引号/反斜线，保留 hexflag |
| 普通告警升级为致命错误 | `sprintf` 的 `%s` 只接受 String | 复制参数后 `toString()`，不可转换值不输出 |
| 正文报 `unsupported operand types for '-'` | 局部赋值表达式返回局部槽并提前 `freeRegister`，槽被复用 | 需要值时返回临时寄存器，语句上下文才释放，绝不释放局部槽 |
| `[p]` 的 `with` 语句无法求值 | `EvalStr` 一律按表达式编译 | 需要值时先按表达式，失败再按语句在同一 eval 帧执行 |
| `e!` 取不到调用者 this | EvalStr 新建帧未继承 thisObj/thisData | 压帧后 `inheritThisObj(callerThis, callerThisData)` |
| 间接祖先 `super.Layer(...)` 未初始化原生基类 | 只对直接原生基类做就地初始化，其余 `CreateNew` 新对象 | 新增 `MarkSuperCall` 指令，桥接对祖先原生类 `initializeNative` |
| 宿主字典/数组赋值失败 | 宿主 TJS 容器不能被 Ciallang `assign` 复制 | 增宿主枚举/赋值挂钩，逐项转换并保留嵌套对象身份 |
| ncbind 挂接时 SIGSEGV | 只持有临时 Variant 的 `AsObjectNoAddRef` 代理 | 用 Variant 持有整批类代理，End 时释放 |
| 裸属性字符串判假，标题黑屏 | `Value::asBool` 走严格整数转换 | 字符串真值复用 `stringToNumber` 再取整数真值 |
| 构造后局部值被清空 | 构造路径在寄存器已回收后又 `pop(cnt)`，重复扣缺省参数槽 | 移除两处多余 pop，补调用方寄存器保留回归 |
| `extends` 基类 getter 提前且多次执行 | 类定义期求值基类表达式，`new` 时重复求值 | 定义期不求值；构造时每个 `extends` 只求值一次并缓存 |
| native Layer `invalidate` 无效、旧层堆积 | `Inv` 只处理 `DataObject`，桥接待理未转发宿主 `Invalidate` | 增通用失效入口并在 finalize 帧退出后执行，`isvalid` 反映宿主 |

## 尚未解决

- 背景层 `w/h=0x0` 与 `１.ks:135` 多余转场源层：场景差分报告 `out/inspect/scene-bg-diff-report.md`、`out/inspect/scene-cial-fixed2.log`。
- 执行轨迹工具缺口：Ciallang 未记录类对象/`new` 回落与宿主桥接 HostObject 调用，分支行号与条件值口径与 TJS2 不同。
- TJS2 侧脚本窗口开关（`TJS_TRACE_EXEC_GATE`）经全局 PropGet 读取会破坏执行状态，正式对拍只能用 `*_TRACE_EXEC_SOURCE`。
- 开场 logo/ATTENTION 动画与 TJS2 基线仍未对齐；资源存在性两侧一致，问题在图层提升与前景更新回调。
- 启动窗口执行轨迹的宿主调用事件缺失，分支数 165 对 162 属覆盖口径问题，未修。

## 下一步

1. 定位 `１.ks:103` 背景层 `w/h=0x0` 的来源，确认是否为 `KAGEnvImage._update` 的 `assign` 分支。
2. 查 `１.ks:135` 转场源层回收时序，把 8 行 child 数差分收敛到 TJS2。
3. 补 Ciallang 类对象/`new` 回落与 HostObject 调用的 C/N 轨迹事件，再重跑 `diff_exec_trace.py`。
4. 越过 `１.ks:151` 继续推进，直到存读档、音视频与正常退出各自有独立证据。

## 完成条件

- 同一游戏资源与脚本在新后端达到既定兼容门槛：标题、剧情推进、存读档、正常退出、音视频均有独立证据。
- 原 TJS2 后端仍可作差分基线，差分工具能在同一输入下给出逐帧/逐行一致结论。

## 证据入口与哈希

- 宿主 Ciallang 应用 SHA256 `50472b0697c9cc6f2d49d4793db609a28388e444ff9461faa798d3f4e847ec2a`；SDK CLI `fceb04b42e…`。
- 首次无窗口 heartbeat 的 exe SHA256 `143c11a8bf09bd70133c8ad2279e34bdc6448ef4560cdfaa6d2fd93343d1c056`（期限强停，不代表正常退出）。
- 关键错误：`-1006 TJS_E_INVALIDOBJECT`（`MainWindow.handleCloseByScript` → `conductor.trigger('not_closed')`）、`unsupported operand types for '-'`。

逐日过程、每轮命令与日志在 [同目录日志](2026-11-25-ciallang-tjs-runtime.log.md)，默认不加载，仅追溯时读取。
