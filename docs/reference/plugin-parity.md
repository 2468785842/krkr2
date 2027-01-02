# 插件移植差异审计（对照 wamsoft 插件源码）

本页把 `cpp/plugins/` 下除 psbfile、layerExDraw、motionplayer 之外的内建插件，
逐个与 wamsoft 组织的原始 Windows 插件源码做**行为**对照，并说明若要跨平台补齐需要
哪些三方库或引擎能力。审计日期 2026-12-01，全部结论来自代码阅读，**未做运行时实测**；
标注“推断”的条目尚未验证。

上游取用方式：wamsoft 组织的独立仓库浅克隆到 `out/upstream/<repo>`；
`dirlist`、`layerExMovie`、`layerExPerspective`、`wutcwf`、`xp3filter` 在 wamsoft 组织
已无独立仓库，参照 krkrz 旧分支 `last_hodgepodge_repository`（提交 `49c4d53`，2016-08-08）；
`fftgraph` 取 [krkrz/fftgraph](https://github.com/krkrz/fftgraph) `cc73ac6`。
`TextRender`、`EmotePlayer`、`getabout`、`DrawDeviceForSteam` 无可对照的开源上游。

## 结论摘要

25 个条目（24 个模块 + 共享基类 `LayerExBase`）的状态：

| 状态 | 数量 | 模块 |
|---|---|---|
| 等价 | 6 | getSample、wutcwf、getabout、EmotePlayer（装载壳，功能已内建）、layerExBTOA（8/8 方法，代码级等价）、LayerExBase（基类，当前无人使用） |
| 部分等价 | 12 | KAGParserEx、saveStruct、varfile、layerExMovie、layerExPerspective、csvParser、addFont、scriptsEx、xp3filter、dirlist、fstat、win32dialog（四个平台均支持原生模板对话框） |
| 大面积降级 | 3 | windowEx、psdfile（部分子功能未实现）、TextRender（本地新增，能力受限） |
| 桩实现 | 2 | steam、fftgraph |
| 未编译 | 1 | DrawDeviceForSteam |

> **GPU-only 下的接口现状**：软件渲染后端已删除，`layerExBase_GL` 的 buffer 判据改为
> `CanAccessLayerPixels()`（唯一 GPU 管理器恒 true），buffer 来自
> `GetMainImagePixelBufferForWrite()` 的 CPU 镜像（按需物化，写扫描线是整层物化安全网）。
> 下表"仅软件渲染后端可用"是迁移前的旧状态，现应读作"依赖 CPU 镜像缓冲的插件路径"；算法单测
> 已覆盖，但 GPU 后端下的真实游戏/场景验收未单列（见
> [纹理呈现 · 架构决定](../subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)）。

2026-12-01 补齐的条目（原表为“本地缺失”，见 [krkrsdl3 对照](#krkrsdl3-对照本地缺失与可参考的实现)）：

| 新增模块 | 来源 | 状态 |
|---|---|---|
| json（`evalJSON`/`evalJSONStorage`/`saveJSON`/`toJSONString`） | 重写，语义对照 wamsoft/json 与 krkrsdl3/json.cpp | 解析与序列化有单测，Windows 无头脚本覆盖读取与转字符串；`saveJSON` 未实跑 |
| util_generic（`Digest.sha256`、`tpdm*`） | krkrsdl3/util_generic.cpp | 已编译，单测覆盖 SHA-256 向量；字符串按 UTF-16LE 字节哈希以与旧 DLL 一致 |
| lzfs（LZ4 frame 存储媒体） | krkrsdl3/lzfs.cpp（改用 `LZ4F_decompress`） | 已编译，单测覆盖往返/截断/非 LZ4 |
| LayerExRaster（`Layer.copyRaster`） | krkrsdl3/LayerExRaster.cpp | 已编译；经 `layerExBase` 的 CPU 镜像缓冲工作（`CanAccessLayerPixels()` 恒 true；buffer 为空时仍抛异常） |
| LayerExAreaAverage（`Layer.stretchCopyAA`） | krkrsdl3/LayerExAreaAverage.cpp | 已编译，定点算法照搬上游 |
2026-12-11 移植的条目（krkrsdl3 `c774f5e`，见下文 [krkrsdl3 对照](#krkrsdl3-对照本地缺失与可参考的实现)）：

| 新增模块 | 来源 | 状态 |
|---|---|---|
| shrinkCopy（`Layer.shrinkCopy` / `shrinkCopyFast`） | krkrsdl3/shrinkCopy.cpp（算法原样，仅换 `LayerIntf.h` 缓冲访问与 ncbind 绑定） | 已编译；读写 CPU 镜像缓冲（按需物化）；单测覆盖 2×2→1×1 平均值、均色 1/4 缩放、目标裁剪与非法参数 |
| layerExImage（`Layer.light/colorize/modulate/noise/generateWhiteNoise`） | krkrsdl3/LayerExImage.cpp（内嵌 CxImage 5.99c HSL 例程，保留其版权声明） | 已编译；读写 CPU 镜像缓冲；对 clip ∩ image 生效；单测覆盖 light 公式、对比度钳位、lut 反转、带 padding 的 pitch、白噪灰度/alpha 保持 |
| AlphaMovie（`AlphaMovie` 类：`open/clear/showNextImage/isPlaying/play/stop/setPosition/setNextMovieFile` + `numOfFrame/frame/loop/nextLoop/preloadSamples/left/top/screenWidth/screenHeight/FPSScale/FPSRate`） | krkrsdl3/AlphaMovie.cpp（熵解码与 8×8 IDCT 源自 IJG，保留其声明；alpha 面 zlib 解压） | 已编译；`showNextImage` 直接写层 CPU 镜像缓冲（不再分配 `tTVPBaseTexture`）；单测用脚本生成的最小 `.amv` 夹具解码 DC-only 帧 |
| extrans / extNagano（19 种转场：`wave`、`mosaic`、`turn`、`rotatezoom`、`rotatevanish`、`rotateswap`、`ripple`；`3duniversal`、`blurfade`、`scanline`、`zoomfade`、`rgbfade`、`spin`、`flutter`、`book`、`imagewipe`、`honeyturn`、`morphing`、`multiripple`） | krkrsdl3/plugins/extrans + extNagano（`NCB_MODULE_NAME` 改 `TJS_W`，`TVPTrans.h`/`TVPMsg.h` 映射到 `TransIntf.h`/`MsgIntf.h`，`turntrans_table.cpp` 原样保留；本仓库 `iTVPScanLineProvider` 无 `GetScanLine*`，用 `TransScanLine.h` 适配到 `iTVPTexture2D`） | 已编译，按行读写 CPU 像素；单测覆盖 19 个 provider 名可被 `TVPFindTransHandlerProvider` 查到，冒烟 `Plugins.link` 后 `beginTransition` 全部 19 个名字都能开始并写入像素 |

最需要优先处理的问题：

1. **`steam`、`fftgraph` 仍是桩**：`steam` 返回假数据
   （`getDLCCount()==2` 之类会让游戏误判 DLC），`fftgraph` 只定义一个空函数。
2. **`windowEx` 名称齐全但行为基本为空**：`minimize`/`maximize`/`showRestore` 直接
   `return TJS_S_OK`，`maximized` 恒 true、`minimized` 恒 false、`getDoubleClickTime` 恒 -1，
   20 余个扩展事件依赖的窗口消息通道在引擎侧是空函数（`cpp/core/visual/window/WindowLayer.h:85`）。
3. **写回语义丢失**：`varfile` 的 `close()` 不再 `PropSet` 回父对象，对 `var://` 的写入被丢弃
   （`cpp/plugins/varfile.cpp:127-134`）；`saveStruct` 输出固定 UTF-16 且把 null 写成
   `nullptr`（`cpp/plugins/saveStruct.cpp:177`），生成的 struct 文件无法再被 `(const)` 载入。
4. ~~`psdfile` 的 `psd://` 图层流返回了错误的流对象~~（已修复 2026-12-27：改为由
   `tTVPMemoryStream` + `TVPCreateIStream` 返回 BMP 流，路径分隔改为末个 `/`）。
5. **“失败即返回成功”的模式普遍存在**：`fstat.truncateFile` 打印 warn 后 `return true`
   （`cpp/plugins/fstat/main.cpp:407-410`），`json.saveJSON` 恒真，`addFont` 返回值含义更换。
   脚本不会报错，只会静默走错分支。
6. **无卸载路径**：`Plugins.unlink` 是空实现（`cpp/core/plugin/PluginImpl.cpp:59-62`），
   ncbind 的 Unregist 机制没有调用者，`windowEx` 的 `PostUnregistCallback` 是死代码，
   解码器/全局对象的生命周期问题无法通过卸载规避。

## 审计基线

上游提交（浅克隆 HEAD）：

| 本地模块 | 上游 | 提交 |
|---|---|---|
| addFont.dll | wamsoft/addFont | `86e6ecc` 2026-03-31 |
| csvParser.dll | wamsoft/csvParser | `7c757cf` 2026-03-31 |
| getSample.dll | wamsoft/getSample | `6ffb3ec` 2026-03-31 |
| varfile.dll | wamsoft/varfile | `e8742b4` 2026-03-31 |
| json.dll | wamsoft/json | `331577f` 2026-07-02 |
| fstat.dll | wamsoft/fstat | `cf314eb` 2026-10-19 |
| saveStruct.dll | wamsoft/saveStruct | `f03a81a` 2026-10-19 |
| ScriptsEx.dll | wamsoft/scriptsEx | `cc219b5` 2026-04-04 |
| layerExBTOA.dll | wamsoft/layerExBTOA | `a57e7a2` 2026-07-24 |
| LayerExBase（共享） | wamsoft/layerEx | `a391405` 2024-09-28 |
| KAGParserEx.dll | wamsoft/KAGParserEx | `61d5f1e` 2026-09-01 |
| PSD.dll | wamsoft/psdfile（psdparse `a85a9ee`） | `434c350` 2026-11-20 |
| krkrsteam.dll | wamsoft/steam | `94787b7` 2026-10-19 |
| win32dialog.dll | wamsoft/win32dialog | `d2c94f6` 2026-10-19 |
| windowEx.dll | wamsoft/windowEx | `518a589` 2026-10-19 |
| dirlist / layerExMovie / perspective / wutcwf / xp3filter | krkrz/krkrz `last_hodgepodge_repository` | `49c4d53` 2016-08-08 |
| fftgraph.dll | krkrz/fftgraph | `cc73ac6` 2024-09-17 |

本地构建状态（`cpp/plugins/CMakeLists.txt`）：直接编入 `krkr2plugin_impl` 的源文件见第 5-38 行；
`psbfile`、`layerExDraw`、`motionplayer`、`win32dialog` 等独立静态库通过 `WHOLE_ARCHIVE`
链接，`psdfile` 受 `KRKR2_ENABLE_PSD` 控制（默认 ON，根 `CMakeLists.txt:78`），
`fstat` 常开，`json`、`steam`、`DrawDeviceForSteam` 的子目录被注释。

注册机制需要特别注意：`ncbAutoRegister::AllRegist()`（`cpp/core/plugin/PluginImpl.cpp:92`）
只把模块登记进内部表，真正执行 `Regist()` 的是 `LoadModule()`（`cpp/core/plugin/ncbind.cpp:12-28`）。
启动时只有 `xp3filter.dll` 被显式加载，其余内建插件必须由脚本 `Plugins.link("xxx.dll")`
或同名 `.tpm` 才生效。因此下文所说的“已编译”不等于“脚本一调用就可用”。

## 逐模块差异

### 不可用或桩实现

#### json（已实现，2026-12-01）

原实现的四个函数把入参原样返回且引用了不存在的 `TVPLoadText`，无法编译。
现已重写：`cpp/plugins/json/jsonFormat.{h,cpp}` 是不依赖引擎的解析/序列化层
（`nlohmann::ordered_json`，保留成员顺序），`cpp/plugins/json/jsonPlugin.cpp` 只做
TJS 值转换与 `TVPCreateStream`/`TVPCreateTextStreamForRead` 读写，并已在
`cpp/plugins/CMakeLists.txt` 重新启用。

语义对齐上游 `out/upstream/json/Main.cpp`：`\uXXXX`/`\xNN`、`#`/`//`/`/* */` 注释、
单引号与无引号键（限 `true/false/null/void`）、`:`/`=`/`=>`、`,`/`;` 分隔、空列与尾逗号、
整数与浮点区分、Real 去前导 `+`、1 空格缩进与 CRLF/LF。已知与上游的文本级差异：
`{}`/`[]` 不再输出空行、Real 用最短往返表示而非 `%.15g`、`1e5` 仍按上游怪癖解析成整数 1。

为兼容旧版游戏配置，值位置还接受 `$` 开头的十六进制整数。连续数字按 32 位回绕，再解释为有符号整数，
例如 `$ffffff` 为 16777215，`$ffffffff` 为 -1。空白、分隔符或输入结束前的裸 `$` 为 0。
字符串里的 `$` 保持原样，十六进制字面量不能直接作键，输出使用十进制整数。
见 [JSON 单测](../../tests/unit/plugins/json/json_format_test.cpp) 和 [TJS 读取回归](../../tests/unit/data/json/startup.tjs)。

#### steam（未编译）

上游 `class Steam` 有 40 余个成员，本地 21 个（`cpp/plugins/steam/steamPlugin.cpp:218-254`），
其中大部分返回常量：`initialized` 恒 1、`achievementsCount` 恒 0、`getAchievement` 返回
`"Achievement 1"`、`getLanguage` 恒 `"English"`、`getDLCCount` 恒 2、`getDLCData` 返回 `"DLC1"`、
`isIsSubscribedApp` 恒 true。方法名还从上游 `isDlcInstalled`（`out/upstream/steam/Main.cpp:853`）
写成了 `ssDlcInstalled`（`steamPlugin.cpp:186,251`，本地 `manual.tjs:135` 同步写错）。

缺失的关键机制：`SteamAPI_RunCallbacks` 回调泵（上游挂在 `OnContinuousCallback`，
`Main.cpp:553-555`）、延迟初始化与失败抛异常（`Main.cpp:121-215`）、`steam://` 存储媒体
（上游 `Storages.cpp:12,327-452`）。没有这些，即使补上成就 API 也不会有解锁回调，云存档路径直接失败。

#### fftgraph（桩）

本地 10 行，注册一个无参空函数 `drawFFTGraph(){}`（`cpp/plugins/fftgraph.cpp:5-9`）。
上游要求至少 6 个参数（`out/upstream/fftgraph/Main.cpp:416`），取 2048 样本 → sin 窗 →
`ddst` → 对数频带 dB/峰值保持，按 `type=0/1` 画火色谱或 LCD 条形谱，直接写
`Layer.mainImageBufferForWrite` 并 `Layer.update`（`Main.cpp:313-498`）。

#### win32dialog

[插件目录](../../cpp/plugins/win32dialog/)作为独立静态库以 `WHOLE_ARCHIVE` 链接。
加载 `PackinOne.dll` 时会一并注册 `WIN32Dialog`，脚本也可直接调用
`Plugins.link("win32dialog.dll")`。`main.cpp` 负责 TJS 类、模板和回调。
[Core 对话框目录](../../cpp/core/host/dialog/)负责平台适配器、TGUI、内存模型和 stdio。
子类方法里可用 `new global.WIN32Dialog.Header()`、`new global.WIN32Dialog.Items()`
和 `new global.WIN32Dialog.Bitmap(layer)` 访问静态子类，避免同名构造方法遮蔽全局类。

| 平台 | 适配器 | 模板对话框 |
|---|---|---|
| Windows | `Win32DialogBackend_windows.cpp` | 生成 `DLGTEMPLATEEX`，使用 USER32 模态循环和非模态窗口。常见控件消息按目标类和参数类型转发 |
| Linux | `Win32DialogBackend_linux.cpp` | GTK3 控件、GdkPixbuf 预览。GTK 信号入队后由引擎线程派发 |
| Android | `Win32DialogStdio.cpp`、`ActivityDialogs.cpp` | [Compose 宿主](../subsystems/android-sdl3.md#win32dialog-原生弹窗)复用对话框协议。`--dialog=native` 通过 `Win32DialogBackend_android.cpp` 使用原生控件 |
| macOS | `Win32DialogBackend_macos.mm` | Cocoa 窗口、AppKit 控件和非预乘 RGBA 预览 |
| 桌面默认 | `Win32DialogTgui.cpp` | [TGUI 对话框](../subsystems/dialog-host.md#桌面截图保存)共享 SDL_GPU 设备，支持模态、非模态及 Core 提示框。未覆盖的模板沿用原生适配器 |

- 常用控件包括按钮、单选框、复选框、分组、编辑框、标签、位图、列表、下拉框和滑块。
  桌面 TGUI、stdio 和 Windows 支持[多选列表、组合框和自绘](../subsystems/dialog-host.md#多选列表组合框和自绘)。
  `onMeasureItem` 与 `onDrawItem` 是本仓库扩展，按值传递行高、文字、颜色以及[图片、线条和矩形操作](../subsystems/dialog-host.md#绘制图片线条和矩形)。
  按钮类型取 `style & BS_TYPEMASK`，静态控件类型取 `style & SS_TYPEMASK`。
  `sendItemMessage` 将文本与数值分开传递。各平台支持的 BM、EM、LB、CB、TBM 和 LVM 消息子集不同。
- `open()` 调用 `onInit`，模态窗口等待 `close(id)` 并返回结果。非模态窗口通过
  `TVPAddContinuousEventHook` 处理待派发事件。关闭、回调中 `finalize()` 和重新打开
  均按当前窗口实例清理。`WIN32Dialog.messageBox` 复用宿主消息框。
- 抑制弹窗或指定 `--dialog=headless` 时使用 `Win32DialogMemory.h`。默认模拟一次 `IDOK`，
  消息框按 `MB_DEFBUTTON*` 选默认按钮。可通过 `--dialog-result` 改写模拟值，脚本 `close(0)` 仍返回 0。
  `--dialog=stdio` 让外部客户端显示模板，详见[宿主选择与协议](../subsystems/dialog-host.md)。
- `setItemBitmap` 通过 `Win32DialogImage.h` 逐行读取 Layer，以从上到下的 RGBA8 传给平台。
  透明图层保留 alpha，`ltOpaque` 强制不透明，8 位灰度扩展为 RGB。Windows 在生成 DIB 时
  转成 BGR 并合成背景，Android 按通道组装 ARGB。预览不改写图层和文件编码器。
- 支持独立进度窗、Tab 嵌入页、基本属性表、滚动条信息、RGB 颜色选择、ListView 单选和
  Windows 本地对话框资源。向导、动态增删属性页、依赖原生指针的控件消息尚未覆盖。
  测试见 [插件回归](../../tests/unit/plugins/win32dialog/)
  和 [TJS 夹具](../../tests/unit/data/win32dialog/startup.tjs)。

#### DrawDeviceForSteam（未编译）

wamsoft 组织无对应仓库；`krkrz_old` 的 `drawdevice` 是 GDI 双缓冲样例，与 Steam overlay 无关，
所以本地是自研透传层：40 余个 `iTVPDrawDevice` 纯虚函数全部转发给 `TVPMainWindow->GetDrawDevice()`
（`cpp/plugins/DrawDeviceForSteam/DrawDeviceForSteam.cpp:39-324`），全文件无任何 `SteamAPI_*` 调用。
上游的 overlay 依赖每帧 D3D 绘制，SDL3/OpenGL 后端下该前提不成立（推断），
因此替换 DrawDevice 不会让 overlay 出现。文件内还有重复定义的 `CreateDrawDeviceForSteam`
（`:329-340` 与 `:401-410`）与无调用者的 `DestroyDrawDeviceForSteam`。

#### EmotePlayer（装载壳）

10 行，无任何 TJS 符号，只在 PreRegist 回调里 `LoadModule("motionplayer.dll")`
（`cpp/plugins/EmotePlayer.cpp:5-8`）。`motionplayer` 已作为静态库编入并在 `main.cpp:298`
注册 `EmotePlayer` 子类，所以功能等价；注意 `D3DEmoteModule`/`D3DEmotePlayer`
（`cpp/plugins/motionplayer/main.cpp:564,587`）实际归属 `motionplayer.dll`，
`cpp/plugins/motionplayer/docs/MOTIONPLAYER_API_GUIDE.md:65` 的归属说明与代码不符。

### 大面积降级

#### windowEx

上游 3135 行，本地 1591 行，API 名称基本齐全、行为大面积空转。逐项：

| 能力 | 上游 | 本地 |
|---|---|---|
| minimize/maximize/showRestore | `PostMessage(WM_SYSCOMMAND, SC_*)`（`main.cpp:211-213`） | 空实现 `return TJS_S_OK`（`windowEx.cpp:364-377`） |
| maximized/minimized | `IsZoomed`/`IsIconic`，可反向切换（`main.cpp:395-422`） | 恒 true/恒 false（`:464,479`），且属性注册被注释（`:965-967`）→ TJS 侧不存在 |
| maximizeBox/minimizeBox | `Get/SetWindowLong(GWL_STYLE)` | getter 不写 result（`:442-461`），注册被注释（`:962-964`） |
| disableResize/disableMove | 标志位 + `WM_NCHITTEST` 改 `HTBORDER`、拦 `SC_MOVE` | 只存标志（`:502-528`），无拦截 |
| getWindowRect / getClientRect / getNormalRect | 屏幕坐标 / 客户区+`ClientToScreen` / `GetWindowPlacement` | 三者都拼 `Window.left/top/width/height`（`:399-439`） |
| setClientRect | 反算边框后 `SetWindowPos` | 未注册 |
| bringTo/sendToBack | `SetWindowPos` 支持 topmost/bottom/其它窗口 | 只解析参数（`:623-649`） |
| setWindowIcon/resetWindowIcon | `ExtractIconW` + `WM_SETICON` | 空实现（`:386-396`） |
| 20 余个 `onMinimize/onMove/onResizing/onWindowsMessageHook…` | `onMessage` 逐消息分发（`main.cpp:739-907`） | `regist()` 为空（`:709`），引擎侧 `RegisterWindowMessageReceiver` 是空函数（`cpp/core/visual/window/WindowLayer.h:85`）→ 永不触发 |
| setOverlayBitmap(layer) | 子窗口 + `CreateDIBSection` + `BitBlt` | 校验后返回 true，不绘制（`:900-908`） |
| MenuItem.popupEx | `TrackPopupMenuEx`，返回被选项 | `TJS_S_OK`（`:1185-1188`） |
| registerHotKey / registerDeviceChange / acquireImeControl / setWindowCornerPreference | 真实 Win32/DWM | 未注册 |
| System.getDisplayMonitors/getMonitorInfo/getCursorPos | 返回数组/字典 | 不写 result（`:1424-1439`） |
| System.getSystemMetrics | 首次调用建 `System.metrics` 全表 | 只读不建表（`:1448-1483`），推断任何名字都返回 `TJS_E_INVALIDPARAM` |
| System.readEnvValue/expandEnvString | `GetEnvironmentVariableW`/`ExpandEnvironmentStrings` | 只校验参数 |
| System.getDoubleClickTime | `GetDoubleClickTime` | 恒 -1（`:1422`） |
| Debug.console 七个方法、Pad.registerExEvent | 操作控制台/子类化 pad 窗口 | 全空（`:1289-1331,1396`） |
| Scripts.eval / setEvalErrorLog | — | 逐行等价（`:1542-1581`） |

窗口句柄语义也变了：`HWND`/`HMENU`/`HICON` 被 typedef 成 `void*`（`cpp/plugins/win32_dt.h:9-13`），
`Window` 类没有 `HWND` 属性，`GetHWND` 恒 nullptr（`windowEx.cpp:354-358`），也没有句柄表。

结论：**可加载、方法名齐全、行为不可用**。真正卡点不在插件，在引擎缺少“窗口控制 + 窗口事件订阅”接口。

#### psdfile

本地是 Boost.Spirit/Phoenix 时代的旧 psdparse（`cpp/plugins/psdfile/psdparse/psdparse.h:6-10`
直接 include boost spirit），上游已在 2026-06-12 把 psdparse 分仓重构并完全去 Boost
（`StreamReader::Source`、`MemoryReader`、`psdwrite`、`psdfx`），**本地是分叉而非同版本拷贝**，
与 `434c350` / psdparse `a85a9ee` 无可比基线。

API 面：本地 12 项、上游 63 项（`NCB_METHOD/PROPERTY` 计数）。可用的：`load`、
width/height/channels/depth/color_mode/layer_count、getLayerType/Name/Info/Data/DataRaw/DataMask、
getSlices/getGuides/getBlend/getLayerComp/clearStorageCache。缺失：保存与新建、全部结构/像素/文本/
描述符编辑、ICC/EXIF/XMP/缩略图等元数据、运行时合成（`getComposite`/`renderLayer`）、
`loadOctet`/`clear`、`hresolution`/`vresolution`/`merged_alpha`、`layer_type_text`。

本地独有缺陷（比缺失更严重）：

- `psd://` 图层字节流已在 2026-12-27 修复：`openLayerImage` 生成的 32bpp BMP 经
  `tTVPMemoryStream`（拥有内存）和 `TVPCreateIStream` 返回；`CheckExistentStorage` 与
  `addToStorage` 改为按最后一个 `/` 解析路径。合成的最小 2x2 PSD 可经 `psd://sample.psd/root/l.bmp`
  载入图层。
- 其余差异（保存/编辑、`loadOctet`、16bit 分支等）仍未补齐。
- `load()` 路径不存在时本地回退到 boost `mapped_file_source` 并转窄字符（`psdclass.cpp:125-128`），
  非 ASCII 路径编码不一致（推断）。
- `layerNameUnicode` 是 `std::wstring`，直接 `ttstr(...)`（`psdclass.cpp:184`），隐含
  `wchar_t == char16_t`，只有 Windows 成立；上游改成 `u16ToTjs` + `static_assert`（`psdclass_conv.h:16-21`）。
- 16bit prediction 依赖 `BOOST_LITTLE_ENDIAN` 宏（`psdparse/psdimage.cpp:653`），去 Boost 时该宏消失会静默走错分支（推断）。
- `psdparse/CMakeLists.txt` 未声明 zlib，但 `psdimage.cpp` 用 `inflate*`，目前靠 `krkr2core` 的私有链接传递（推断，需看实际链接行）。

#### layerExBTOA

2026-12-01 已补齐上游全部 8 个方法（`cpp/plugins/layerExBTOA.cpp:574-581` 注册）：
`copyRightBlueToLeftAlpha`、`copyBottomBlueToTopAlpha`、`fillAlpha`、`copyAlphaToProvince`、
`clipAlphaRect`、`overwrapRect`、`fillByProvince`、`fillToProvince`。
移植来源为 `out/upstream/layerExBTOA/Main.cpp:139-693`，算法（含定点透明度运算、
province 匹配规则、`fillToProvince` 返回 `[minx,miny,w,h]`）逐段照搬。

与上游的有意差异：裁剪区一律钳到图像边界（上游会越界读写）、空裁剪区返回
`TJS_S_OK` 空操作（上游抛异常）、坐标差用 `tjs_int64` 避免极端坐标溢出、
`overwrapRect` 与上游一样不调用 `update`。`clipAlphaRect` 的既有实现未改动，
其契约仍见 [插件来源](plugins.md)。

GPU 后端：`layerExBase_GL` 的 `_buffer` 经 `CanAccessLayerPixels()` + `GetMainImagePixelBufferForWrite()`
取得（GPU 唯一后端下 `CanAccessLayerPixels()` 恒 true，CPU 镜像按需物化），新增方法在 buffer 为空时
抛异常而不是解引用空指针。

#### fstat

上游纯 Win32（`tchar.h`/`shlobj.h`/`shellapi.h`），本地改用 `std::filesystem` + `TVP_stat`。
可用：fstat/getTime/dirlist/dirtree/deleteFile/exportFile/getMD5HashString。问题：

- 多处“假成功”：`truncateFile` 打印 warn 后返回 true（`cpp/plugins/fstat/main.cpp:407-410`）、
  `changeDirectory`（`:692-693`）、`set/resetFileAttributes`（`:705-706,719-720`）、
  `getFileAttributes` 恒 0（`:734`）、`selectDirectory` 空实现（`:749-750`）。
- 不抛异常：上游 `_getTime` 在文件不存在时抛 `"cannot open : "`（`out/upstream/fstat/Main.cpp:227`），
  本地丢弃返回值恒 `TJS_S_OK`（`main.cpp:227,245`），靠异常判存在性的脚本失效。
- 时间戳语义：上游 FILETIME→毫秒，本地 `st_*` 全为秒，POSIX 下 `ctime` 是 inode 变更时间；
  符号链接用 `stat()` 跟随，无 `lstat` 等价物（`cpp/core/host/platform/Platform_linux.cpp:274-282`）。
- `dirlistEx` 的 `attrib` 直接塞 `fs::permissions()`（`main.cpp:573`），POSIX 位与
  `FILE_ATTRIBUTE_*` 完全不同，判定目录必错；`ctime`/`atime` 复用 `mtime`。
- `moveFile` 用复制+删除且删除无条件执行（`:425-426`），复制失败也会删源文件。
- `copyFile` 丢第三参 `failIfExist`（`:776`），而 `manaul.tjs:196` 文档仍写 3 参。
- `currentPath` 硬拼 `"\\"`（`:914`），POSIX 下不是分隔符。
- `TemporaryFiles.entry` 只探测可读性（`:969-985`），上游持 `FILE_FLAG_DELETE_ON_CLOSE` 句柄保证删除。

#### dirlist

本地 `getDirList` 经 `TVPGetLocalFileListAt` 把文件名**统一转小写**
（`cpp/core/storage/impl/FileMedia.cpp:141-147`，调用点 `cpp/plugins/dirlist.cpp:41`），
上游 `FindFirstFile` 保留原始大小写；目录项不补 `/`（上游 `Main.cpp:56-60` 会补）；
跳过 `.`/`..`（上游随通配符返回）；目录不存在时本地返回空数组（`FileMedia.cpp:131`），
上游抛 `"Directory not found."`。原始大小写其实已保存在 `tTVPLocalFileInfo.NativeName`
（`cpp/core/storage/impl/StorageImpl.h:23-34`），改 `dirlist.cpp` 即可修正。

### 部分等价

#### KAGParserEx

本地 `cpp/plugins/KAGParser/kagparserex.cpp` 只有 8 行（模块名 + 空回调），是**占位桩**；
功能由内建 `cpp/core/script/kag/KAGParserEx.cpp`（2569 行）承担，`cpp/core/script/ScriptMgnIntf.cpp:511`
无条件注册全局 `KAGParser`。桩不注册同名类，故无 API 冲突；但模块名已被标记 registered
（`ncbind.cpp:16-17,25`），以后真去加载外部 `KAGParserEx.dll` 会被直接跳过。

相对上游 `61d5f1e` 缺失：`hasLabel`、`paramMacros` 属性、`pmacro`/`erasepmacro` 系统标签、
`multiLineTagEnabled` 多行标签、`getNextTag` 返回字典的 `taglist` 数组。
`emb` 的 `escape` 判定方式也变了：上游用 `val.operator bool()`（`KAGParser.cpp:2111-2112`），
本地按字面比较 `"false"`/`"0"`（`script/kag/KAGParserEx.cpp:1798-1800`），行为在显式传 `true` 时相反。

#### saveStruct

缺失 `Scripts.toStructString`、四个全局常量 `ssoIndent/ssoConst/ssoSort/ssoHidden`、
全部 option 位（缩进/`(const)`/键排序/隐藏成员），以及 `utf8` 参数（形参被注释，
`saveStruct` 统一写 `sizeof(tjs_char)`，即固定 UTF-16LE 无 BOM）。三处硬不兼容：

- null 写成 `"nullptr"`（`cpp/plugins/saveStruct.cpp:177`），上游写 `"null"`（`out/upstream/saveStruct/Main.cpp:193`），
  生成的文件不是合法 TJS2 表达式。
- 字符串只转义 `"` 和 `\`（`:50-68`），键名同样，含控制字符的字符串会破坏输出。
- `Array.toStructString` 直接返回 `ms.GetInternalBuffer()` 未写终止符（`:304`），
  `tTVPMemoryStream::Write` 不追加 `\0`（`cpp/core/archive/base/MemoryStream.cpp:76-106`），按 C 字符串读取会越界；
  Dictionary 版本补了 `\0`（`:357`），两处不一致。

另有默认换行值从 LF(1) 变 CRLF(0)、octet 十六进制大小写与尾随空格、real 用十进制而非十六进制浮点等文本级差异。

#### varfile

**写入不持久化**：上游 `close()` 用 `GlobalLock` 取内容后 `PropSet` 写回父对象
（`out/upstream/varfile/Main.cpp:187-207`），本地只 `delete stream` + `value.Clear()`
（`cpp/plugins/varfile.cpp:127-134`），全文没有 `PropSet`。其余语义（读分支、UPDATE/APPEND、
`.` 域校验、Array 下标、`GetListAt` 过滤）与上游一致。`VariantStream::refCount` 未使用，
`SetEndOfStorage` 未覆写（默认抛异常，`cpp/core/tjs2/tjs.h:278`）。

#### layerExMovie

脚本 API 完全等价（openMovie/startMovie/stopMovie/isPlayingMovie + 三个事件），
上游 DirectShow/DirectDraw 换成 FFmpeg（`KRMovie::VideoPresentLayer`）。差异：

- **左右分割 α 失效**：上游逐像素把右半字节写进 alpha（`layerExMovie.cpp:369-381`）；
  本地只把 `movieWidth /= 2`（`cpp/plugins/layerExMovie.cpp:185-187`），采样矩形只覆盖左半
  （`:265-270`），并用 `CopyColor`（复制 RGB、保留目标 alpha，`cpp/core/visual/render/blend/blend_functor_c.h:161-166`），
  所以 `alpha=true` 实际退化为不透明。同时 `AddVideoPicture` 只接受 `RENDER_FMT_YUV420P`
  （`cpp/core/movie/player/KRMovieLayer.cpp:69-94`），VP9/WebM alpha 同样不支持。
- 未知扩展名不再抛异常（上游 `ParseVideoType` 抛，本地交给 FFmpeg 探测）。
- 新增音频输出（上游只 `MSPID_PrimaryVideo`，静音）。
- 播放完成回调改为 `PostUserMessage`（`:284`），`onStopMovie` 时序后移。

#### layerExPerspective（`perspective.dll`）

API 名与 13 参签名等价。实现从 AGG 2.x CPU 光栅换成渲染管线：
`krkr::imageops::PerspectiveTransform` 解 8×8 线性方程（`cpp/core/imageops/ImageOps_native.cpp:1330-1349`），
旧 GL 片元反投影路径已随 `RenderManager_ogl.cpp` 删除；当前用 `krkr::imageops::PerspectiveTransform` 解矩阵，再经 `TVPGetRenderManager()->GetRenderMethod("PerspectiveAlphaBlend_a")` 提交给渲染管线（GPU 唯一后端下的顶点管线）。差异：无边缘抗锯齿（AGG 有 scanline cover，本地依赖 MSAA，未启用，推断）、
矩阵 float vs AGG double（推断大尺度透视误差略增）、`LayerExBase` 原生类不再注册、AGG 版权日志不再输出、
方法不可卸载。

#### csvParser

解析状态机、`split()`、行号递增逐字一致。差异：`initStorage`/`parseStorage` 的第二参若为字符串，
上游当编码模式传给 `TVPCreateTextStreamForRead`（`out/upstream/csvParser/main.cpp:595-596`），
本地转 int 得 0 并忽略编码（`cpp/plugins/csvParser.cpp:372-373`）；上游按 8KB 分块流式读并逐行
`TVPUtf8ToWideCharString`，本地整文件读入（`:269-289`），内存峰值与非法字节处理不同。

#### addFont

上游三条路径（本地可访问→`AddFontResourceEx`；`extract`→临时文件；否则 `AddFontMemResourceEx`），
本地只有一条：`TVPEnumFontsProc`（`cpp/plugins/addFont.cpp:22-24`），且完全不读第二个参数。
返回值含义从“GDI 注册结果”变成“FreeType 枚举到的 face 数”。作用域从进程私有 GDI 字体变成
引擎全局字体表（`cpp/core/visual/font/FontImpl.cpp:120-129`），进程内永久有效且无卸载回调。
跳过不可缩放字体的行为也与上游不同（`FontImpl.cpp:76`）。

#### scriptsEx

13 项注册与上游逐项一致，唯一缺口是 `stringFuzzySearch`（上游 `Main.cpp:760-786` 的
bitap 模糊搜索，`bitap_fuzzy.hpp` 未移植，全仓无替代）。`clone` 少了上游
`if(!o1.Object) return obj;` 的保护（`Main.cpp:623`），"object 但 closure 为空"时由返回原值变为抛异常。
其余（safeEvalStorage、getMD5HashString、foreach、equalStruct、propSet/propGet、pf* 常量）逐行等价。
注：上游该插件**没有** `evalStorage`/`evalJSON`/异步求值线程，本地也没有——这一点与常见预期不同。

#### xp3filter

wamsoft 无对应仓库，参照只有示例 `xp3dec`/`xp3enc`。本地是上游超集：额外提供
`Storages.setXP3ArchiveExtractionFilter` / `setXP3ArchiveContentFilter`（`cpp/plugins/xp3filter.cpp:405-416`）
与内容过滤器（整文件预读，`cpp/core/archive/xp3/XP3Archive.cpp:415-426`）。问题：

- 回调多传一个 `FileName` 参数（`:508`），与上游示例签名不同。
- 线程安全：`FetchXP3Decoder` 持锁（`:428-455`），但 `TVPSetXP3FilterScript` 遍历删除
  `_thread_decoders` 时未加锁（`:535-538`），与正在读档的线程构成数据竞争；
  `_ManagedDecoderInited/_ManagedFilterInited` 是无同步裸 bool；回收进 `_cached_decoders` 的实例从不 `delete`。
- `CBinaryAccessor.add` 实现了但没接入 `FuncCall` 派发（只派发 `"xor"`，`:229-241`），脚本调用返回 `TJS_E_NOTIMPL`。
- 每个线程使用独立 `tTJS` 引擎，`xp3filter.tjs` 会被重复执行，脚本副作用被放大。

#### TextRender（本地新增，无上游）

只做**布局/度量**，不做绘制：用 `FontRasterizer` 的 `ApplyFont`/`GetTextExtent`/`GetAscentHeight`
算出逐字符 `x/y/cw/size/face/color/edge/shadow/text`，经 `getCharacters` 交给脚本画。
UTF-16 代理对合为一个码点。调用 `done()` 提交末尾待排的字符后，可用 `getCharacters(0, 0)` 读取整段布局。

- `setOption` 和 `setDefault` 接受 `word_break`、`wordbreak`、`wordBreak`。前者同时设置当前值与默认值，
  后者只改默认值。`wordBreak` 属性和 `%w0;`、`%w1;` 改当前值，`clear()` 恢复 `defaultWordBreak`。
- 默认逐字换行。`setOption` 的 `leading` 字符与后一个字符同排，`following` 字符与前一个字符同排。
  `kinsoku_max` 限制回移的字符数，默认 2，设为 0 关闭禁则。启用自动缩进时，`begin` 和 `end` 控制缩进起止。
- 关闭逐字换行后，空白分隔的单词在行尾放不下时整体移到下一行。单词本身超过一行时才按码点拆开。
  见 [TextRender 排版回归](../../tests/unit/data/text_render/startup.tjs)。

仍缺竖排、ruby、`$` eval、`%B/%S/%C/%R/%L`、图形字符 `&` 和行对齐。
[`updateFont()`](../../cpp/plugins/TextRender.cpp) 会直接修改全局光栅器字体。

### 等价

- **getSample**：旧接口逐字相同，新接口求值改写为“先取 |buf| 最大值再平方”，数学等价；
  `getVisBuffer`/`useVisBuffer` 在 `cpp/core/sound/backend/WaveImpl.cpp:3516-3562` 齐备。
- **wutcwf**：TCWF（MS ADPCM + IMA ADPCM + unexpected-peak 修正）解码逐行等价；
  存储访问从 `ITSSStorageProvider` 换成 `TVPCreateStream`。仅注册顺序（`push_back` 追加、
  查找从尾部反向，`cpp/core/sound/WaveIntf.cpp:732-766`）与格式元数据填充有差；插件从未调用
  `TVPUnregisterWaveDecoderCreator`（`:738`），creator 在卸载后悬空。
- **getabout**：一行 `System.getAboutString` 转发 `TVPGetAboutString`（`cpp/core/message/impl/Version.cpp:22-35`），
  与 `windowEx.cpp:1526` 重复注册同名函数，`TJS_MEMBERENSURE` 覆盖写不报错，行为相同。
- **LayerExBase**：`NI_LayerExBase` 与上游等价（多一个 `inited` 守卫、`unInit` 挂 atexit、去 `windows.h`），
  但本地没有注册它的使用者（`layerExPerspective.cpp` 里使用它的 `tPerspectiveCopy` 未注册，
  注册的是走 `tTJSNI_Layer` 的 `PerspectiveCopy_GL`），实际是死代码。
  真正在用的是 `cpp/plugins/layerExBase.hpp`：`layerExBase`（属性反射版）与 `layerExBase_GL`
  （原生实例版，经 `CanAccessLayerPixels()` 取 CPU 镜像 buffer/pitch，`layerExBase.hpp:167-170`）。

## krkrsdl3 对照：本地缺失与可参考的实现

[krkrsdl3/krkrsdl3](https://github.com/krkrsdl3/krkrsdl3) `c774f5e`（2026-11-24）是另一个
SDL3 跨平台移植，`plugins/` 下的代码已去掉大量 Win32/DirectX 依赖，**参考价值高于原始 Windows 插件**：
同为目标平台，移植手法（渲染、归档、存储、音频接缝）可以直接比对。

### 本仓库完全没有的模块

下表路径相对 `out/upstream/krkrsdl3/`（浅克隆，只取了 `plugins/`）。

| 模块 | 实际作用（据源码） | 参考文件 | 依赖 | 优先级 |
|---|---|---|---|---|
| extrans | 7 种转场 wave/mosaic/turn/rotatezoom/rotatevanish/rotateswap/ripple，用 `transhandler.h` + provider 注册 | `plugins/extrans/`（16 文件 533KB） | 无（本地已有 `TVPAddTransHandlerProvider`，`cpp/core/visual/transition/TransIntf.cpp:289`） | **已实现（2026-12-11）** |
| extNagano | 12 种转场：3duniversal/blurfade/scanline/zoomfade/rgbfade/spin/flutter/book/imagewipe/honeyturn/morphing/multiripple；已去 tp_stub | `plugins/extNagano/`（26 文件 199KB） | 同上 | **已实现（2026-12-11）** |
| AlphaMovie | `.amv` 带 alpha 视频：自解 JPEG（内建 IJG 表）+ zlib，逐帧写 Layer；API 为 `open/play/stop/isPlaying/clear/showNextImage/setPosition/setNextMovieFile` + `frame/loop/numOfFrame/…` | `plugins/AlphaMovie.cpp`（2089 行） | zlib（已有） | **已实现（2026-12-11）** |
| util_generic | `Digest.sha256` 等小工具；krkrsdl3 注释称部分游戏的 `patch.tjs` 会用它算资源键 | `plugins/util_generic.cpp`（94 行） | sha256 实现 | **已实现（2026-12-01）** |
| lzfs | 注册存储媒体，读取时透明识别并解 LZ4 frame | `plugins/lzfs.cpp`（393 行） | lz4（已有） | **已实现（2026-12-01）** |
| LayerExImage | `lut/light/colorize/modulate/noise/generateWhiteNoise` | `plugins/LayerExImage.cpp`（475 行） | 无（内嵌 CxImage 算法） | **已实现（2026-12-11）** |
| LayerExRaster | `copyRaster`（波纹折射式拷贝） | `plugins/LayerExRaster.cpp`（117 行） | 无 | **已实现（2026-12-01）** |
| LayerExAreaAverage | `stretchCopyAA`（定点面积平均缩放） | `plugins/LayerExAreaAverage.cpp`（231 行） | 无 | **已实现（2026-12-01）** |
| shrinkCopy | `Layer.shrinkCopy` / `shrinkCopyFast` | `plugins/shrinkCopy.cpp`（580 行） | 无 | **已实现（2026-12-11）** |
| sqlite3 | `sqlite3` 类 + `xp3_vfs`（直接以 XP3 为 VFS 开库） | `plugins/sqlite3/`（7 文件，含 4.7MB `sqlite3.c`） | sqlite3 合并源码 | 中 |
| Kirikiroid2 | 兼容层：`_str_ord`、`Storages.setTextEncoding`、TAR/ZIP/7Z 归档、JPEG/PNG/WebP/BPG 加载器 | `plugins/Kirikiroid2/`（123 文件 1.4MB） | 归档与图像格式本地均已内建 | 中（只差两个符号） |
| LayerExSave | 上游保存图层为图像；**krkrsdl3 里是 0 字节空文件** | — | — | 低（改用 wamsoft/layerExSave） |
| expat | XML 解析；krkrsdl3 只是空模块，真实现在 wamsoft/expat | `plugins/expat.cpp`（15 行） | — | 低 |
| gfxEffect / gfxFire | 火焰等特效；krkrsdl3 是 12 行桩（只定义空 `gfxFire` 类） | `plugins/gfxEffect.cpp` | — | 低 |
| ExtKAGParser | 另一套 KAG 解析器（138KB），会替换全局 `KAGParser` | `plugins/ExtKAGParser/` | — | 低（仅当游戏显式链接） |
| KAGParserExb | 同上，KAGParserEx 的变体（105KB） | `plugins/KAGParserExb/` | — | 低 |
| PackinOne | 把多个插件打包进一个 DLL 的发行工具；另含 `Scripts.saveDataPack/loadDataPack/makeDataPackDigest/makeDataPackThumb`、`Storages.saveOctet/loadOctet` | `plugins/PackinOne.cpp`（仅作行为参考） | 无（本仓库 `packinone_datapack.cpp` 重写 TJS/ns0、TJS/4s0、ChaCha、LZ4、JPEG APP11/PNG tjSs 与 XXH32/BLAKE2s 摘要；`tlgSliceLoader.cpp` 提供 SliceLayer/SliceLoader；`systemEx.cpp` 提供 System 环境方法） | **已实现原版存档容器兼容（2026-12-27）**：读写 `TJS/ns0`/`TJS/4s0`、缩略图 APP11/`tjSs`，保留 `.pbd`/旧预览存档的 `KBAD100` 读取回退；`SliceLayer`/`systemEx` 常用接口已实现，`process`/`proxyfs` 仍未实现 |
| autotest | 测试宿主脚本接口（`AutoTest.capture/pump/click/tapKey…`） | `plugins/autotest.cpp` | — | 不需要（本仓库有 `tests/` 与 game-smoke） |
| DrawDeviceD2D / DrawDeviceD3D | Direct2D / D3D 绘制设备 + D3DEmotePlayer | `plugins/DrawDeviceD2D/`、`DrawDeviceD3D/` | Windows 专属 | 不需要 |
| wuvorbis / wuopus / wuffmpeg | Vorbis / Opus / FFmpeg 音频解码插件 | `plugins/wu*.cpp` | — | 不需要（引擎已内建同级实现） |

关于 `wu*`：本地 `cpp/core/sound/codec/VorbisWaveDecoder.cpp:316` 直接定义 `OpusWaveDecoder`，
`FFWaveDecoder.cpp` 覆盖 FFmpeg，`TVPCreateWaveDecoder` 从注册表尾部反向查找
（`cpp/core/sound/WaveIntf.cpp:750-766`），三者能力已与插件等价。

### 本仓库有、但 krkrsdl3 的实现更完整

行数对照（含空行，未逐项核对完整性，仅用于定位参考实现）：

| 模块 | 本地 | krkrsdl3 | 说明 |
|---|---|---|---|
| json | 103 行桩，未编译 | `json.cpp` 1380 行 | **已重写（2026-12-01）**：`jsonFormat.cpp` + TJS 绑定层，nlohmann 后端 |
| win32dialog | 已重写为 `cpp/plugins/win32dialog/` 插件目录 | `win32dialog.cpp` 2305 行 | Win32、GTK3、Android 和 Cocoa 模板对话框，支持常用控件消息 |
| TextRender | 1118 行（缺竖排/ruby） | `textrender.cpp` 2705 行 | |
| LayerExBTOA | 139 行，1/8 方法 | `LayerExBTOA.cpp` 470 行 | 已核实注册 6 个方法，仍缺 `overwrapRect`、`fillToProvince` |
| windowEx | 1591 行，大面积空实现 | `windowEx.cpp` 1309 行 | 同样有未实现项，可对照其 SDL 映射写法 |
| saveStruct / fstat / LayerExMovie | 398 / 1025 / 342 行 | 450 / 1052 / 353 行 | |

### 建议顺序

1. `util_generic`（`Digest.sha256`）、`lzfs`、Kirikiroid2 的两个兼容符号（`_str_ord`、`Storages.setTextEncoding`）：
   成本最低，且能直接消除 `Plugins.link` 后的“函数不存在”类报错。
2. `extrans` + `extNagano`：游戏里 `trans` 指定未注册的转场名会直接失败，覆盖面最大，引擎侧 API 已就绪。**已实现（2026-12-11）**。
3. `AlphaMovie`：既补一种真实格式，也是 `layerExMovie` 左右分割 α 失效的替代路径。
4. `LayerExImage`/`LayerExRaster`/`LayerExAreaAverage`/`shrinkCopy`：纯 CPU 图层操作，可复用 `layerExBase.hpp` 与 `LayerIntf.h`。
5. 用 krkrsdl3 的 `json`、`textrender` 替换本地桩/残缺实现。
6. `sqlite3` + `xp3_vfs` 视游戏样本需要再评估。

引入前必须逐文件核对许可：仓库根 `LICENSE` 是 KrKr2 自身的 MIT 许可；来自吉里吉里/KiriKiri Z 的
文件仍遵循 `licenses/krkrz.txt` 中的上游 BSD 风格许可（保留版权声明即可再分发），
但部分文件带独立来源——`AlphaMovie.cpp` 含 IJG JPEG/CxImage 代码、`LayerExImage.cpp` 源自
CxImage 5.99c、`extNagano` 是 Ghidra 重建的双许可（吉里吉里 + GPL）。按本仓库
[外部参考](upstream.md) 的约定，引用时记录来源提交、文件与原许可。

已移植各件的许可记录（`docs/reference/plugins.md` 有同样的条目）：

- `shrinkCopy.cpp`：来源 krkrsdl3 `plugins/shrinkCopy.cpp` @c774f5e，原插件
  wtnbgo/shrinkCopy，吉里吉里许可；算法逐行保留，错误码语义（`TJS_E_INVALIDPARAM`、
  完全裁剪时静默成功）与上游一致，仅 GPU 后端（无 CPU 缓冲）改为抛异常。
- `LayerExImage.cpp`：来源 krkrsdl3 `plugins/LayerExImage.cpp` + `.h` @c774f5e，原插件
  wtnbgo/layerExImage；`RGBtoHSL`/`HSLtoRGB`/`HueToRGB` 来自 CxImage 5.99c
  （Davide Pizzolato，原始 CImage 实现版权 1995 Alejandro Aguilar Sierra），
  文件头保留 CxImage 声明并通过 `TVPAddImportantLog` 输出。`lut(BYTE*)` 与上游一样
  不暴露给 TJS。
- `AlphaMovie.cpp`：来源 krkrsdl3 `plugins/AlphaMovie.cpp` @c774f5e，原 DLL 由
  kaede-software 发布；熵解码与 IDCT 带 Independent JPEG Group（Thomas G. Lane，
  1991-1998）声明，文件头完整保留 IJG 许可文本；alpha_decode_attr == 2 的 alpha 面用
  zlib `uncompress` 展开。解码核心（`BufferManager`、Huffman 表、`jpeg_idct_data`、
  `DecodeAndConvertToRGBA`）原样搬运，仅把 `TJS_N` 换成 `TJS_W`。
- `cpp/plugins/extrans/`：来源 krkrsdl3 `plugins/extrans/` @c774f5e（extrans.cpp、wave、mosaic、turn、rotatetrans、
  rotatebase、ripple、turntrans_table 及对应头文件）。原为吉里吉里2 内建 extrans（krkrz/SamplePlugin 同源，W.Dee），
  吉里吉里许可。`turntrans_table.cpp` 常量表逐字节保留；ripple 的 SSE2 分派改用本仓库 `system/DetectCPU.h`，
  非 x86 自动回落 C 版本。
- `cpp/plugins/extNagano/`：来源 krkrsdl3 `plugins/extNagano/` @c774f5e（13 个源文件 + common.h）。原 DLL
  （extNagano.dll 1.2.4.726，2006，ヤマモト / Shun / chiyoclone.net / シノハラ）是吉里吉里许可与 GPL 的双许可；
  krkrsdl3 版是原始源码遗失后按残留 DLL 的 Ghidra 解析重建的版本，声明按吉里吉里本体许可使用，本移植沿用该声明
  （`extNagano.cpp` 文件头）。两个目录各带一份 `TransScanLine.h`（本仓库新增，非上游文件）。

## 跨插件共性问题

1. **“失败即成功”**：`fstat.truncateFile`、`json.saveJSON`、`steam.*`、`windowEx.getDoubleClickTime`
   都用固定成功值替代真实结果。对游戏而言这比抛异常更难排查。
2. **注册面收缩**：把上游的 `NCB_METHOD`/`NCB_PROPERTY` 注释掉（`windowEx.cpp:962-982`）
   会让脚本读到 `undefined` 或抛 member not found，与“存在但无效”是两种不同的失败模式。
3. **事件通道缺失**：`WindowLayer::RegisterWindowMessageReceiver` 是空函数
   （`cpp/core/visual/window/WindowLayer.h:85`），`tTVPWindowMessage` 已被注释
   （`cpp/core/visual/window/WindowImpl.h:25-33`）。受影响的不只 windowEx，还包括 Pad 扩展事件、
   覆盖层与任何依赖窗口消息的插件。
4. **平台假设残留**：`wchar_t == char16_t`（`psdfile/psdclass.cpp:184`）、固定 UTF-16 输出
   （`saveStruct.cpp:32-46`）、`"\\"` 拼路径（`fstat/main.cpp:914`）。这些在 Windows 上测不出来。
5. **生命周期**：`Plugins.unlink` 空实现 + ncbind 无 `UnloadModule`，注册过的全局对象、
   解码器 creator、字体表项都无法撤销；`wutcwf` 的 creator 指针在卸载后会悬空。
6. **隐式依赖**：`psdfile/psdparse` 依赖 zlib 但未声明；`json` 依赖不存在的 `TVPLoadText`。
   这两类问题都只能在真正编译/链接该模块时暴露，而它们恰好都不在默认构建路径上。
7. **跨插件符号依赖**：`psbfile` 用到 `xp3filter` 里的 `CBinaryAccessor`，`core_environ`
   回调 `xp3filter` 的 `TVPSetXP3FilterScript`。静态链接时靠归档顺序偶然成立，
   改成分模块链接就会暴露。`TVPSetXP3FilterScript` 已改成引擎侧钩子
   （`TVPInstallXP3FilterScriptHook`），`CBinaryAccessor` 仍是插件间未声明的共享实现。
8. **内建插件对脚本不可见（已修复）**：插件只有静态注册表没有文件，KAG 的
   `CanLoadPlugin` 按 `Storages.isExistentStorage("plugin/<id>")` 判定必然为假。
   现在注册后把它们作为虚拟存储条目发布，详见
   [插件虚拟条目](../../.agents/notes/implemented/architecture/2026-12-06-plugin-vfs-virtual-entries.md)。

## 动态加载：已评估并撤回

曾实现"引擎共享库 + 插件各自 SHARED + `dlopen`"的完整链路，Windows 上引擎 DLL 与
全部插件可以成功链接。撤回原因是成本与收益不匹配：为导出 core 符号要从静态归档生成
37000+ 行 `.def`（MSVC 的 `WINDOWS_EXPORT_ALL_SYMBOLS` 不覆盖 `WHOLE_ARCHIVE` 链入的
静态库），并牵出第 7 条的跨插件反向依赖。

若重启：先反转第 7 条的反向依赖，再处理导出表；`Plugins.unlink` 仍是空实现，
动态加载也不会带来热重载。

## 跨平台实现：所需三方库与引擎能力

### 已具备、可直接复用

| 设施 | 位置 | 可服务的插件 |
|---|---|---|
| SDL3 窗口/输入/显示器 | `cpp/core/host/sdl3/SdlHost.cpp` | windowEx、win32dialog |
| SDL3 原生对话框（文件/输入/消息/菜单） | `cpp/core/host/sdl3/NativeDialogs.h` | win32dialog、windowEx 的 popupEx |
| GTK3 原生对话框（Linux） | `vcpkg.json` 的 `native-dialogs` 特性 | win32dialog |
| TGUI 和 SDL3_ttf（桌面） | `vcpkg.json` 的 `tgui-dialog` 特性、[SDL_GPU overlay](../../vcpkg/ports/tgui/portfile.cmake) | win32dialog |
| Android 原生模板弹窗 | `platforms/android/win32dialog/` | win32dialog |
| FreeType 字体光栅化 | `cpp/core/visual/font/FreeTypeFontRasterizer.cpp` | TextRender、addFont |
| FFmpeg | `cpp/core/movie/ffmpeg/` | layerExMovie |
| ImageOps（透视/仿射/缩放） | `cpp/core/imageops/ImageOps.h:75-84` | layerExPerspective |
| 图层/位图原生访问 | `cpp/core/visual/layer/LayerIntf.h:508-513,760-768,981-983` | layerEx* 全系 |
| 音频可见缓冲 | `cpp/core/sound/backend/WaveImpl.cpp:3516-3562` | getSample、fftgraph |
| 存储/流抽象 | `cpp/core/storage/impl/CreateStream.cpp`、`cpp/core/storage/StorageIntf.h:479` | varfile、fstat、csvParser、steam 的 `steam://` |
| JSON 解析 | nlohmann-json（`cpp/core/host/control/ControlChannel.cpp`） | json |
| zlib/md5 导出 | `cpp/core/plugin/PluginImpl.cpp:186-225` | saveStruct 如要压缩、fstat 的 getMD5HashString |

### 建议新增

| 库 | 许可证 | 用途 | 涉及插件 | 备注 |
|---|---|---|---|---|
| HarfBuzz | Old MIT | 文字 shaping、kerning、连字、`vert` 竖排特性 | TextRender | 与 FreeType 配套的标准组合 |
| ICU 或 libunibreak | Unicode License v3 / zlib 类 | UAX#14 换行、UAX#29 断字 | TextRender | libunibreak 体积小得多，优先 |
| FriBidi 或 SheenBidi | LGPL-2.1+ / Apache-2.0 | BiDi | TextRender | LGPL 静态链接需评估，Android 更倾向 SheenBidi |
| Dear ImGui 或 Elements | MIT / MIT | 通用自绘对话框（控件、进度框、属性表） | win32dialog | 需接入 SDL3 渲染循环；上游 API 面与 Win32 强绑定，完整等价不现实 |
| 大浦 FFT（`fftsg.c`）或自研 DST | 公有领域 | 频谱分析 | fftgraph | 仅一个 C 文件，也可直接用 FFTW（GPL）之外的自研实现 |
| Steamworks SDK | 专有（免费分发 `steam_api64`） | 成就/统计/云存档/截图 | steam | 官方支持 Windows/Linux/macOS，移动端无官方支持，需 Dummy 回退 |
| 新版 psdparse（wamsoft/psdparse） | 见上游 README | 替换本地 Boost.Spirit 旧栈 | psdfile | 移除 boost-iostreams/phoenix/spirit 依赖，可减小体积与编译时间 |

不建议为了这些插件引入 Skia、Cairo、Qt 或恢复 cocos2d：`ImageOps` 已覆盖透视/仿射，
SDL3、TGUI 和平台原生控件已覆盖常用对话框，增加依赖与收益不匹配。

### 需要引擎层补的接口

1. **窗口控制面**：minimize/maximize/restore、resizable、矩形查询（含边框）、置顶、图标、还原矩形。
   SDL3 有 `SDL_MinimizeWindow`/`SDL_MaximizeWindow`/`SDL_RestoreWindow`/`SDL_SetWindowResizable`/
   `SDL_GetWindowBordersSize`/`SDL_SetWindowAlwaysOnTop`/`SDL_SetWindowIcon`，缺的是引擎侧暴露。
2. **窗口事件订阅**：用真实实现替换 `RegisterWindowMessageReceiver` 空壳，由 SdlHost 的 SDL_Event
   循环驱动 `onMove/onResize/onMinimize/onMaximize/onShow/onHide/onFocus`，这是 windowEx 事件、
   Pad 扩展事件、覆盖层共同的前置条件。
3. **显示器与环境信息**：`SDL_GetDisplays`/`SDL_GetDisplayBounds`/`SDL_GetDisplayUsableBounds`/
   `SDL_GetGlobalMouseState`/`SDL_WarpMouseGlobal`，用于 `System.getDisplayMonitors` 等。
4. **`lstat` 与纳秒时间戳**：`cpp/core/host/platform/Platform.h:60-70` 只提供 `TVP_stat`，
   fstat 的符号链接与毫秒精度需要扩展。
5. **存储媒体扩展点**：`steam://` 需要 `TVPRegisterStorageMedia`（`cpp/core/storage/StorageIntf.cpp:479`）
   加一套 `tTJSBinaryStream` 实现。
6. **卸载**：要么让 `Plugins.unlink` 真调用 ncbind 的 Unregist，要么明确文档化为不支持卸载，
   并让各插件按“进程级永久注册”来设计（这也是 xp3filter/wutcwf 当前的实际假设）。

## 建议优先级

1. **先修正确性 bug**（不涉及新能力）：`psdfile` 的 `psd://` 返回错误流与存储键解析、
   `varfile` 写回、`saveStruct` 的 `nullptr`/UTF-16/缓冲区越界、`fstat.moveFile` 可能删源、
   `xp3filter` 的加锁与 `add` 派发。
2. **再做“静默假成功”清理**：`fstat` 的桩方法、`steam` 的假 DLC 数据（会误导游戏分支）。
3. **引擎能力建设**：窗口控制面 + 事件通道，收益覆盖 windowEx、Pad、覆盖层多个插件。
4. **再谈补齐**：KAGParserEx 的 4 个扩展、scriptsEx 的 bitap、fftgraph 的 FFT。
5. **最后评估**：psdfile 重建到新 psdparse、TextRender 的 shaping/竖排、win32dialog 的属性表和高级控件。

已完成于 2026-12-01 的条目：`json` 重写、`layerExBTOA` 补齐 8 个方法、
`util_generic`/`lzfs`/`LayerExRaster`/`LayerExAreaAverage` 首次实现；
motionplayer 的 PSB 元数据层级、`transformOrder`、timeline `lastTime`、
`blendMode==6` 过滤与若干 API 缺口，见
[motionplayer 对照修复](../../.agents/notes/implemented/bug-fix/2026-12-01-motionplayer-krkrsdl3-alignment.md)。

## 验证缺口

本页结论来自静态阅读与构建；2026-12-01 补齐的模块只做了纯函数层单测与整体构建，
**没有脚本级或游戏级实跑**。以下条目仍须实测才能定论：

- 新增 `json`/`util_generic`/`lzfs`/`LayerExRaster`/`LayerExAreaAverage` 的 TJS 注册与调用
  （单测只覆盖不依赖引擎的纯函数层）。
- `layerExBTOA` 其余 7 个方法在真实图层上的像素结果（尤其 province 与 `overwrapRect`）。
- motionplayer 修复后的 emote 路径（变量/时间线/五官）需要能解析的 E-mote PSB；
  仓库自带的 `tests/unit/data/emote/e-mote3.0バニラパジャマa.psb` 目前 `psbfile` 解析失败，
  原因未定位。
- windowEx 的空实现是否被某些游戏实际调用（缺窗口事件时游戏可能根本不走这些 API）。
- `psd://` 图层流在真实 PSD 上的表现，以及 16bit PSD 的字节序分支。
- layerExMovie 的 `alpha=true` 是否在所有样本上都退化为不透明（结论依赖 `CopyColor` 语义与 shader 行为）。
- layerExPerspective 与 AGG 版本的像素级差异（抗锯齿、半透明目标）。
- xp3filter 的并发风险是否在实际读档路径上触发。
- saveStruct 生成的 struct 文件能否被现有存档流程读回。
