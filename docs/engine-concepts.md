# 引擎核心概念

面向 AI 助手和第一次接触本仓库的开发者。这里只建立心智模型和"该改哪里"的判断；
具体实现、命令和验证边界见[当前架构](architecture.md)、[文档索引](README.md)和各子系统文档。
核对日期：2026-11-29；以本地代码、CMake 和实际运行结果为准，不以传闻或上游教程替代实现。

## 先用三句话建立模型

1. **KrKr2 是 TVP 运行环境**，不是把游戏逻辑编译进 C++ 的引擎。C++ 提供 TJS 原生对象、
   窗口、图层、渲染、音视频、存储和平台服务。
2. **游戏是一组存储里的脚本与素材**（散文件或 ZIP/7z/TAR/XP3 归档）。引擎只负责按存储名
   查找、读出字节、把 `.tjs` 交给 TJS2 执行。
3. **启动只做一件事：找到并执行 `startup.tjs`**。之后的 KAG、标题画面、菜单、存读档都是
   游戏脚本的行为，不是 C++ 里写死的流程。

## 分层

```text
platforms/<平台>/main.cpp                 进程入口
  └─ host/launch/DesktopLaunch.cpp     命令行、游戏目标解析、退出码
      └─ host/sdl3/SdlHost.cpp         SDL3 窗口、输入、帧循环、呈现、平台服务
          └─ cpp/core                    TJS2 / 脚本 / 事件 / 宿主 / visual / storage / archive / sound / movie / plugin
              └─ 游戏存储                startup.tjs、kag3/、*.ks、图片音频、data.xp3
```

记住分工：**引擎决定"怎么读、怎么显示、怎么响应"；游戏决定"读什么、显示什么、剧情怎么走、存档里放什么"。**
因此"游戏里标题没出来"可能出在游戏脚本、KAG 版本、素材编码或引擎原生类，不能直接归因于 C++。

## 启动链路

1. `platforms/linux|windows|macos/main.cpp` 进入 `DesktopLaunch`。目标解析规则在
   [LaunchTarget.cpp](../cpp/core/host/launch/LaunchTarget.cpp)：
   - 传入目录：优先散装 `startup.tjs`，否则扫描根级 XP3，选择根索引含 `startup.tjs` 的归档（`data.xp3` 优先）；
   - 传入归档：必须能在根目录找到 `startup.tjs`（`TVPCheckArchive`），否则拒绝启动。
2. 宿主在归档校验前安装本地资源、可写目录和平台服务（见[当前架构](architecture.md)与
   [桌面运行时](subsystems/native-runtime.md)）。
3. `SdlHost::Run` 调用 `Application->StartApplication(path)`。
4. [Application.cpp](../cpp/core/host/app/Application.cpp) 中的启动顺序：
   `TVPInitScriptEngine`（创建 tTJS、执行内建常量脚本、注册原生类）→ 字体与文件后端 →
   `TVPInitEngineArchiveCreators`（ZIP、7z、TAR、XP3）→ `TVPInitializeBaseSystems` →
   `tvpLoadPlugins` → `TVPSystemInit`（`TVPBeforeSystemInit` 设置当前目录、data path）→
   `TVPInitializeStartupScript`。
5. 启动脚本顺序（[ScriptMgnIntf.cpp](../cpp/core/script/ScriptMgnIntf.cpp)）：
   - 项目目录的 `patch.tjs`（可选，先于启动脚本）；
   - 项目存储中的 `startup.tjs`；
   - 若 `startup.tjs` 失败且存在 `system/Initialize.tjs`，回退执行它；否则把原异常抛出；
   - 项目目录的 `AfterStartup.tjs`（可选，异常被吞掉，常用于测试插桩）。
   `-startup=NAME` 可改启动脚本名。
6. 之后进入 SDL3 主循环：事件 → `FrameStep` 帧推进 → 脚本与图层 → 呈现；
   `System.exit()` 或窗口关闭结束进程。

注意：启动脚本失败并不必然意味着整个程序失败，`system/Initialize.tjs` 是兼容回退；
排查"为什么还能跑"时先看这条路径。

## 虚拟文件系统

这是最容易凭直觉猜错的部分。实现集中在
[StorageIntf.cpp](../cpp/core/storage/StorageIntf.cpp)、
[StorageImpl.cpp](../cpp/core/storage/impl/StorageImpl.cpp) 和
[CreateStream.cpp](../cpp/core/storage/impl/CreateStream.cpp)。

### 存储名 vs 本地名

- 脚本和引擎内部使用**存储名**：`scenario/first.ks`、`system/Initialize.tjs`。
- 归档内文件用 `>` 分隔：`data.xp3>scenario/first.ks`。分隔符默认是 `>`，
  可由引擎参数 `-arcdelim` 修改，`TVPArchiveDelimiter` 是唯一来源。
- 完整形式是 `media://domain/path`；桌面本地文件使用 `file` media。相对名会拼到
  **当前目录**（`TVPSetCurrentDirectory` 设置的 `CurrentPath`）后面。
- 存储名在引擎内统一小写（`NormalizePathName` / `NormalizeInArchiveStorageName`）；
  本地打开时会逐级按目录项做大小写不敏感匹配（`tTVPFileMedia::GetLocallyAccessibleName`），
  所以大小写敏感的 Linux/macOS 也能读到 `Foo.PNG`。但新代码不要依赖"用本地路径拼出来"的
  大小写形状。

### 解析顺序

`TVPGetPlacedPath(name)` 的顺序是：

1. 自动路径缓存；
2. 当前目录直接命中；
3. 由 `Storages.addAutoPath(...)` 建立的自动路径表（**按裸文件名索引**，与注册路径的前缀层级无关）；
4. 都没有则返回空；`TVPSearchPlacedPath` 此时抛 `TVPCannotFindStorage`。

`Storages.addAutoPath` 的参数必须以 `/` 或 `>` 结尾：目录形如 `extra/`，
归档形如 `patch.xp3>`。当前目录变化会清空缓存并让自动路径表重建。

自动路径表的登记粒度两侧不同（`cpp/core/storage/StorageIntf.cpp:884-981` 的
`TVPRebuildAutoPathTable`）：

- **归档**：只登记该前缀下的**直接子项**，不递归（`:906-944`）。
- **本地目录**：先由存储介质列直接子文件（`:954-955`），再用
  `TVPAddNestedAutoPathEntries` **递归**遍历子目录、把每个文件的 basename 也登记进来
  （`:839-880`，调用点 `:959`）。

递归扫描的结果按注册路径**缓存**复用：整棵树的遍历在大型游戏上要几秒，而自动路径表在应用
失焦时会被整体清空（`OnCompact` 收到 `TVP_COMPACT_LEVEL_DEACTIVATE`，见下），不清缓存就会
变成「每次失焦都全树重扫」。运行期目录内容不变，是该缓存可以不失效的前提；如果将来支持运行时
增删散文件，需要同时提供失效入口。

**失焦会清空自动路径缓存**：`cpp/core/host/app/Application.cpp:786-805` 的 `OnDeactivate`
派发 `TVP_COMPACT_LEVEL_DEACTIVATE`，`StorageIntf.cpp:770-777` 的清缓存回调据此丢掉
`TVPAutoPathCache` 与 `TVPAutoPathTable` 并复位 `AutoPathTableInit`，下次查找整表重建。
因此**重建成本直接决定窗口模式能否正常启动**——重建过慢时游戏会一直卡在启动阶段
（实测：未缓存时单次 3.6 s、45 s 未过启动画面；缓存后 511 ms 正常进标题）。

所以对目录注册一次就会让整个子树里的文件都能按裸名命中。同一 basename 被多处登记时
**后注册的覆盖先注册的**（`cpp/core/tjs2/tjsHashSearch.h:232-257` 的同 key 覆盖）——
脚本侧 `system/Initialize.tjs:159-163` 的「後に登録した物ほど検索の優先度が高くなります」
就是这条语义。混合散文件与归档时实际命中哪一份，由注册顺序决定，不能只看路径嵌套深度。

### 归档

- 归档创建器按注册顺序尝试：ZIP、7z、TAR、XP3，由各创建器读内容判断（例如 ZIP 检查 `PK` 头、XP3 检查自身的 11 字节魔数），不是按扩展名分派。
- **归档只读**：写入归档表达式会抛 `TVPCannotWriteToArchive`；`TArchiveStream::Write`
  返回 0。需要落盘的内容必须写到本地可写路径。
- 归档与散文件**不会自动互相覆盖**。启动为目录且使用散装 `startup.tjs` 时，当前目录就是
  游戏目录，旁边的 `data.xp3` 不会被自动检索；启动为 `data.xp3` 时当前目录变成
  `.../data.xp3>`，旁边的散文件也不会自动出现。需要混用时由脚本 `addAutoPath`。
- 当前实现没有自动扫描 `patch.xp3` 的通用逻辑；自动执行的只有项目目录的 `patch.tjs`
  和 `AfterStartup.tjs`。

### 可写位置与路径语义

- 写入类 API 直接规范化存储名后落到本地文件，不走自动路径；`TVPOpenStream` 走
  `TVPGetLocalName`，归档内名称会直接失败。
- `System.dataPath` 是 `<项目目录>/savedata/`；当前由日志打开路径调用 `TVPEnsureDataPathDirectory` 尝试创建，脚本写存档前仍应自行确认目录存在。
- `System.exePath` 当前实现是**项目目录**（游戏目录 / `data.xp3` 所在目录），
  不是可执行文件所在目录；测试常用它把报告写进隔离游戏目录。
- `System.personalPath`、`appDataPath`、`savedGamesPath` 在本仓库当前都回落到项目目录
  （`SystemImpl.cpp` 中旧平台分支被关闭），不要按 Windows 已知文件夹语义假设。

### 文本编码

[TextStream.cpp](../cpp/core/storage/text/TextStream.cpp) 先看 BOM：UTF-8、UTF-16LE/BE、
UTF-32LE/BE 都能识别；没有 BOM 时当前默认按 UTF-8 解码。`.tjs` 和 `.ks` 可能是
UTF-16LE 或旧编码，不要用只按 UTF-8 解码的脚本去改工程文件；先确认真实编码再转码。

## TJS2

- TJS2 是独立语言，**不是 JavaScript/ECMAScript**：有自己的类与继承、`incontextof`、
  `typeof`、属性/闭包语义和运行时错误模型。ES 教程只能参考语法外形。
- 源码在运行时编译；`TVPExecuteStorage` 会先尝试按字节码加载，再按文本编译。
  `Scripts.execStorage` / `evalStorage` / `exec` / `eval` 是脚本侧入口，
  `TVPExecuteExpression` 用于表达式。
- 原生类在 `TVPInitScriptEngine` 中注册，包括 `System`、`Storages`、`Scripts`、
  `Plugins`、`Window`、`Layer`、`Bitmap`、`Font`、`Timer`、`AsyncTrigger`、
  `VideoOverlay`、`Pad`、`Clipboard`、`Rect`、`ImageFunction`、声音类、
  `MenuItem` 和 **`KAGParser`**。
- 内建常量（`ltOpaque`、`mbLeft`、`imOpen` 等）来自
  `TVPInitTJSScript` 那段内建脚本，不是 C++ 枚举导出。
- 脚本错误会带块名、行号和 trace；启动阶段失败能否继续取决于
  `system/Initialize.tjs` 是否存在。

## KAG 系统

- **KAG3 是游戏侧的 TJS 应用，不在本仓库 C++ 里**。仓库不保存 KAG3 框架；
  本地验收可从 `krkrz/kag3` 固定提交 `1f3ab30` 取框架，再复制 `system/` 和 `startup.tjs`
  到游戏目录（使用它的 CI 步骤已移除）。
- 引擎给 KAG 提供的是底层积木：`KAGParser` 原生类（解析 `.ks` 标签、
  `loadScenario` / `goToLabel` / `callLabel` / `getNextTag` / `store` / `restore`、
  `curLine` / `curStorage` / `curLabel`）、`Window` / `Layer` / `Bitmap`、
  `Storages`、`System`、`Timer`、声音与视频类。
- 典型运行方式：游戏的 `startup.tjs` 载入 KAG3 脚本 → 创建主窗口（KAG3 通常从
  `Window` 派生 `KAGWindow`）和消息/背景/前景等 `Layer` → KAG 用 `KAGParser` 逐标签读 `.ks` →
  标签处理器执行 TJS 或调用引擎原生方法 → 主循环推进帧和输入 → 存读档由 KAG 序列化。
- **`.ks` 不是 TJS**。`Scripts.execStorage("scenario/first.ks")` 会把 `*label`、`[tag]`
  等标签文本当 TJS 编译，通常直接语法错误；必须经 KAGParser 或 KAG 的标签接口。
- KAG 的存档是 KAG 自己写的（例如 `saveBookMark` 生成 `dataN.kdt` / `dataN.bmp`
  到 `System.dataPath`），不是引擎提供"存档 API"。
- 因此"KAG 标签行为不对"先判断是 KAG3 框架版本、游戏自带 `kag3/` 覆盖，还是引擎原生类
  的语义；不要默认改 C++ 就能修 KAG 标签。

## 窗口、图层与渲染

- `Window` 原生类对应 `iWindowLayer`（[WindowLayer.h](../cpp/core/visual/window/WindowLayer.h)），
  生产实现是 SDL3 宿主。窗口尺寸、缩放、全屏、关闭否决、焦点都在这层。
- `Layer` 是图层树：`Layer` 可挂到 `Window` 或父 `Layer`，持有 `Bitmap`；
  绘制类型包括 `ltOpaque`、`ltAlpha`、`ltAdditive`、`ltSubtractive` 以及一组
  Photoshop 混合模式（[drawable.h](../cpp/core/visual/render/drawable.h)）。
- 渲染后端只有 SDL_GPU（`hardware`），由 `cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp`
  注册；软件渲染管理器与 `--renderer` 选择已删除（`cpp/core/visual/render/RenderManager.cpp`
  只保留基类与注册表）。CPU 只做命令提交与资源供给，未接管算子显式拒绝；没有 OpenGL 渲染路径，
  也没有 OpenGL 链接依赖。宿主呈现统一走 SDL_GPU swapchain（Windows/Linux/Android 为 Vulkan，
  macOS 为 Metal）；窗口 `SDL_Renderer` 回退与 `KRKR2_GPU_PRESENT` 开关已删除，
  Windows/Linux/Android 当前树尚未重新验收。
- `Window` / `Layer` 不是 UI 控件库：没有标准按钮/布局/控件体系；提供图层、命中测试、
  焦点链与 attention 等原语，KAG 的 `MessageLayer`、`ButtonLayer` 在此基础上实现。

## 输入、事件与帧

- SDL 事件先由 SDL3 宿主处理，再更新 [core/input](../cpp/core/input) 的共享虚拟键、
  修饰键和指针状态，最后回调 `Window` 的 `onKeyDown` / `onKeyUp` / `onKeyPress` /
  `onMouseDown` / `onMouseUp` / `onMouseMove` / `onMouseWheel` / `onActivate` /
  `onDeactivate` / `onResize` / `onCloseQuery`。
- 失焦时先清空按键并补发抬起，再通知失焦；具体顺序见[共享输入状态](subsystems/input-state.md)。
- 帧推进与主线程消息队列在 `event/FrameStep.*`、`event/MainThreadMessageQueue.*`；
  涉及窗口、图层和 TJS 的操作应回到主线程，不要从随意的工作线程直接改。
- 输入、IME、触控和手柄的平台差异见各宿主文档；不要把 X11/XTest 探针结果当成物理设备验收。

## 插件

- 内建插件在 `cpp/plugins/`，通过 `TVPLoadInternalPlugins` 注册；外部插件是
  `.tpm`，由 `tvpLoadPlugins` 自动搜索并按文件名 ASCII 排序加载
  （[PluginImpl.cpp](../cpp/core/plugin/PluginImpl.cpp)）。
- 脚本里的 `Plugins.link("xxx.dll")` 是**模块名**，不是必须存在的磁盘 DLL。内建插件在
  `cpp/plugins/` 用 `#define NCB_MODULE_NAME TJS_W("xxx.dll")` 注册，启动时由
  `TVPLoadInternalPlugins` 调 `ncbAutoRegister::AllRegist()` 统一注册
  （[PluginImpl.cpp](../cpp/core/plugin/PluginImpl.cpp)）。要定位 `Plugins.link` 字符串
  对应的原生实现，按该 DLL 名在 `cpp/plugins/` 搜 `NCB_MODULE_NAME`；部分插件在子目录
  （`motionplayer/`、`psbfile/`、`psdfile/`、`layerExDraw/`、`json/`、`KAGParser/` 等），
  模块名与文件名不必一致（如 `perspective.dll` 在 `layerExPerspective.cpp`、
  `ScriptsEx.dll` 在 `scriptsEx.cpp`）。未内建或未找到的插件名在 `Plugins.link` 时只
  记录加载失败并继续，脚本行为要用日志和实际效果核对。
- **模块名永远是 `xxx.dll`，物理产物按平台**：Windows 是 `xxx.dll`，其它平台是
  `xxx.dll.so`（Android 带 `lib` 前缀）。`TVPGetPluginModuleId()` 把
  `fstat`、`FSTAT.DLL`、`libfstat.so`、`fstat.dll.so` 都归一成同一个 id，
  所以同一个 `Plugins.link` 调用在各平台行为一致。
- **内建插件对脚本可见，不需要磁盘上的 `plugin/` 目录**。注册完成后
  `TVPLoadInternalPlugins` 把每个模块名注册为 `<项目目录>plugin/<id>` 的虚拟存储条目，
  于是 KAG 的 `CanLoadPlugin("emoteplayer.dll")`（它查的正是
  `Storages.isExistentStorage("plugin/<id>")`）能通过。虚拟条目没有内容：
  `Open` 失败、`getLocalName` 报告不可本地访问、`dirlist` 报 `size` 0。
- 插件通过 `ncbind` 把 C++ 类/函数绑定进 TJS 全局；插件看到的原生对象身份、引用计数和
  注册顺序会影响游戏兼容，修改时保持导出接口和实例身份。
- 插件加载失败通常只记录日志并继续，不能仅凭"进程没崩"判断插件已生效。

## 平台与宿主边界

- `cpp/core` 不直接依赖 Win32/Cocoa/GTK；平台差异由 `platforms/` 和
  `host/sdl3/<平台>/` 的 HostServices 提供（菜单、文件对话框、剪贴板、IME、资源根、配置路径）。
- 桌面渲染后端只有 GPU（SDL_GPU `hardware`）；`--renderer` 已删除，传入按未知参数退出 2，
  GPU 不可用时明确报错并以退出码 1 终止（见[桌面命令行](subsystems/desktop-cli.md) 与
  [纹理呈现](subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)）。
- Android 的 Material 启动器是独立进程，游戏在另一个 SDL3 进程里运行；不要假设启动器和游戏共享
  TJS 状态。
- 设置与资源路径见[宿主可写目录、语言与字体](subsystems/host-resources.md)；
  恢复其他平台要接新宿主，不能照搬旧实现。

## AI 常见误解速查

| 误解 | 事实 | 先看 |
|---|---|---|
| KAG 是引擎 C++ 的一部分 | KAG3 是游戏侧 TJS 应用；仓库只提供 KAGParser 和底层类 | 本文 KAG 一节 |
| `.ks` 可以直接 `Scripts.execStorage` | 不行，`.ks` 要经 KAGParser | `KAGParser.cpp` |
| 归档比散文件优先，会覆盖同名文件 | 不自动覆盖；由当前目录和 `addAutoPath` 决定 | `StorageIntf.cpp` |
| 虚拟文件系统可以写归档 | 归档只读，写入抛异常 | `CreateStream.cpp` |
| `System.exePath` 是可执行文件目录 | 当前是项目目录（游戏目录） | `SystemImpl.cpp` |
| 有自动 `patch.xp3` 加载 | 没有通用自动扫描；只有 `patch.tjs`/`AfterStartup.tjs` | `ScriptMgnIntf.cpp` |
| TJS2 就是 JavaScript | 独立语言，类和闭包语义不同 | `tjs2/` |
| `Window`/`Layer` 是 UI 框架 | 是窗口与图层绘制原语，控件由 KAG 组合 | `visual/` |
| 启动入口在 `cpp/core` | 入口在 `platforms/`，经 `host/launch` 进宿主 | `platforms/` |
| 还有 OpenGL 渲染路径 | 只有 SDL_GPU `hardware` 后端；GL 链接/源码已移除 | `RenderManager.cpp`、`SdlGpuRenderManager.cpp` |
| 编译和单测过了就兼容游戏 | 不等价；需要真实游戏或自制 KAG/媒体样本验收 | [游戏验证范围](reference/game-compatibility.md) |

## 读代码的顺序

| 想了解 | 先读 |
|---|---|
| 进程怎么起来、参数怎么解析 | `platforms/*/main.cpp`、`host/launch/DesktopLaunch.cpp`、`host/launch/cli/LaunchParser.cpp`、`host/settings/Settings.h` |
| 窗口/输入/帧循环 | `host/sdl3/SdlHost.cpp`、`core/event/FrameStep.*` |
| 脚本加载与启动 | `script/ScriptMgnIntf.cpp`、`system/impl/SysInitImpl.cpp` |
| 存储与归档 | `storage/StorageIntf.cpp`、`storage/impl/`、`archive/` |
| TJS2 编译与执行 | `tjs2/`（词法/语法/字节码/解释器） |
| 图层与渲染 | `visual/layer/LayerIntf.h`、`visual/render/RenderManager.cpp` |
| KAG 标签解析 | `script/kag/KAGParserEx.cpp` |
| 插件绑定 | `plugin/ncbind.cpp`、`plugin/PluginImpl.cpp` |

概念清楚后，具体改动仍需按 [AGENTS.md](../AGENTS.md) 的约束读接口、调用方、实现和测试，
并用 [krkr-verify](../.agents/skills/krkr-verify/SKILL.md) 选择验证范围。
