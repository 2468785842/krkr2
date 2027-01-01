# 插件清单

本文件列出 krkr2 的内建插件。状态和"提供什么"都来自两处依据：

- **源码**：`cpp/plugins/CMakeLists.txt` 的 `target_sources` 列表，以及各文件里的 `NCB_MODULE_NAME` 和登记内容。
- **实测**：对每个模块调用 `Plugins.link`，看日志里的 `Success`/`Failed`，再检查它提供的类或方法是否存在。

实测时间：2026-12-14，Windows Debug 构建；`kztouch.dll`、`k2compat.dll` 于 2026-12-24 补充验证。

## 总览

| 状态 | 数量 | 说明 |
|---|---|---|
| 内建 | 36 | 源码在仓库里，编进了引擎，`Plugins.link` 成功 |
| 源码在仓库里但没有编入 | 3 | Steam 相关，CMake 里的 `add_subdirectory` 被注释掉 |
| 登记了名字但没有内容 | 1 | `getabout.dll`，没有登记任何类或回调 |
| stub | 0 | 没有发现只做了空壳的插件 |
| 不支持 | — | 外部的 `.dll`、`.so`、`.tpm` 插件，见 [loading.md](loading.md) |

源码里一共定义了 40 个不同的 `NCB_MODULE_NAME`。

## 内建插件（36 个）

"提供什么"一栏里，`类:名字` 表示定义了脚本可见的类，`函数:名字` 表示添加了函数或方法。

### 图层与图像

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `layerExDraw.dll` | `cpp/plugins/layerExDraw/blend2d/LayerExDraw.cpp` | `class:GdiPlus`；给 `Layer` 加 `LayerExDraw`；`GdipWrapper`、`Path`、`FontInfo` 等子类 |
| `layerExImage.dll` | `cpp/plugins/LayerExImage.cpp` | 给 `Layer` 加 `layerExImage` |
| `layerExMovie.dll` | `cpp/plugins/layerExMovie.cpp` | 给 `Layer` 加 `layerExMovie` |
| `layerExRaster.dll` | `cpp/plugins/LayerExRaster.cpp` | 给 `Layer` 加 `layerExRaster` |
| `layerExBTOA.dll` | `cpp/plugins/layerExBTOA.cpp` | `fillAlpha`、`clipAlphaRect`、`copyBottomBlueToTopAlpha` 等 8 个函数 |
| `layerExAreaAverage.dll` | `cpp/plugins/LayerExAreaAverage.cpp` | `stretchCopyAA`（面积平均缩小） |
| `perspective.dll` | `cpp/plugins/layerExPerspective.cpp` | `perspectiveCopy`（透视变换） |
| `shrinkCopy.dll` | `cpp/plugins/shrinkCopy.cpp` | 给 `Layer` 加 `shrinkCopy`、`shrinkCopyFast` |
| `psd.dll` | `cpp/plugins/psdfile/` | `class:PSD` |
| `psbfile.dll` | `cpp/plugins/psbfile/main.cpp` | `class:PSBFile` |
| `AlphaMovie.dll` | `cpp/plugins/AlphaMovie.cpp` | `class:AlphaMovie` |
| `TextRender.dll` | `cpp/plugins/TextRender.cpp` | `class:TextRenderBase` |
| `addFont.dll` | `cpp/plugins/addFont.cpp` | `FontEx`（添加字体文件） |

### 动画

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `motionplayer.dll` | `cpp/plugins/motionplayer/main.cpp` | `class:Player`、`class:Motion`、`class:BezierPatch`、`class:D3DEmotePlayer`、`class:D3DEmoteModule`，另有十几个子类 |
| `emoteplayer.dll` | `cpp/plugins/EmotePlayer.cpp` | 只加载 `motionplayer.dll`，本身不提供类。脚本按 `emoteplayer.dll` 加载时拿到的是 motionplayer 的功能 |

### 转场

这两个模块不添加全局名字。它们在加载时向引擎注册转场处理程序，所以"没有新类或新函数"是正常的。

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `extrans.dll` | `cpp/plugins/extrans/extrans.cpp` | 5 种转场：`wave`、`mosaic`、`turn`、`rotate`、`ripple` |
| `extNagano.dll` | `cpp/plugins/extNagano/extNagano.cpp` | 12 种转场：`3duniversal`、`BlurFade`、`ScanLine`、`ZoomFade`、`RGBFade`、`SpinFade`、`Flutter`、`Book`、`HoneyTurn`、`ImageWipe`、`Morphing`、`MultiRipple` |

转场的名字是 `[trans method=...]` 里 `method` 属性的取值，来自各插件里 `Register<名字>TransHandlerProvider` 函数名。

**名字写错不会报错，而是悄悄退化成 `crossfade`。** 引擎找不到对应的转场时，只在第一次显示一条警告
`[Warning] Cannot find transition handler: <名字>`，然后用 `crossfade` 代替
（`cpp/core/visual/transition/TransIntf.cpp:322-343`）。实测 `[trans method="Wave"]`（大写 W）就是这样：
`wave` 才是注册的名字，`Wave` 触发了警告并改用 `crossfade`。

所以不能用"脚本没有报错"来判断转场名是否正确，要在日志里找这条警告。

另外一种失败要区分开：名字正确、但该转场需要的参数没有给齐时，会抛出
`Transition handler error iTVPTransHandlerProvider::StartTransition failed`。实测
`3duniversal` 在一个只填了背景色的最小场景里就是这样失败的，它需要额外的参数。

### 存储与归档

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `xp3filter.dll` | `cpp/plugins/xp3filter.cpp` | XP3 归档的加密和解密过滤。启动时自动登记，不需要 `Plugins.link` |
| `lzfs.dll` | `cpp/plugins/lzfs.cpp` | 注册一个存储介质，用于读取 lzfs 格式的归档。不添加全局名字 |
| `varfile.dll` | `cpp/plugins/varfile.cpp` | 注册一个存储介质（Variant 引用型流）。不添加全局名字 |
| `fstat.dll` | `cpp/plugins/fstat/main.cpp` | `class:TemporaryFiles`，给 `Storages` 加 `StoragesFstat` |
| `dirlist.dll` | `cpp/plugins/dirlist.cpp` | 全局函数 `getDirList` |

### 脚本与数据

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `json.dll` | `cpp/plugins/json/jsonPlugin.cpp` | 给 `Scripts` 加 `evalJSON`、`evalJSONStorage`、`saveJSON`、`toJSONString`（都是静态成员） |
| `saveStruct.dll` | `cpp/plugins/saveStruct.cpp` | 给 `Array` 和 `Dictionary` 加 `saveStruct` 相关方法（静态成员） |
| `csvParser.dll` | `cpp/plugins/csvParser.cpp` | `class:CSVParser` |
| `varfile.dll` | 见"存储与归档" | |
| `ScriptsEx.dll` | `cpp/plugins/scriptsEx.cpp` | 给 `Scripts` 加 `ScriptsEx`、`rehash` |
| `util_generic.dll` | `cpp/plugins/util_generic.cpp` | `class:Digest` |
| `KAGParserEx.dll` | `cpp/plugins/KAGParser/kagparserex.cpp` | 扩展 `KAGParser`。引擎把 `KAGParser` 和 `KAGParserEx` 注册成同一个类 |
| `PackinOne.dll` | `cpp/plugins/packinone.cpp` | 加载捆绑模块：`addFont`、`csvParser`、`fstat`、`layerExBTOA`、`layerExImage`、`layerExRaster`、`savestruct`、`scriptsEx`、`shrinkCopy`、`tlgSliceLoader`、`systemEx`、`tjsDataPack`；`process`、`proxyfs` 目前仅保留名字。另提供 `Scripts.saveDataPack/loadDataPack/makeDataPackDigest/makeDataPackThumb`（`loadDataPack` 与 `makeDataPackThumb` 不可被脚本覆盖）与 `Storages.saveOctet/loadOctet`：存档为原版 `TJS/ns0`/`TJS/4s0` 容器（LZ4/ChaCha、seed/iv/校验，缩略图写入 JPEG APP11 或 PNG `tjSs`），`makeDataPackDigest` 为 XXH32（或 BLAKE2s 8 字节）；`.pbd` 与旧预览存档的 `KBAD100` 仍可读取 |
| `tlgSliceLoader.dll` | `cpp/plugins/tlgSliceLoader.cpp` | `class:SliceLayer`（`SliceLoader`、`Config`）与 `class:SliceLoader`（静态 `loadNormalImage`/`loadSlicedImage`，实例 `loadImages`/`setSliceProp`/`sliceDelayed`/`foreachSlice`）；按整图载入目标 Layer |
| `tjsDataPack.dll` | `cpp/plugins/tjsDataPack.cpp` | 直接链接时注册与 PackinOne 相同的 `Scripts.saveDataPack/loadDataPack/makeDataPackDigest/makeDataPackThumb`（与 `packinone.cpp` 共享实现） |
| `systemEx.dll` | `cpp/plugins/systemEx.cpp` | `System.getOSVersion`/`urlencode`/`urldecode`/`confirm` 及 `writeRegValue`/`writeEnvValue`/`waitForAppLock`/`setDpiAwareness`/`getKnownFolderPath`/`processApplicationMessages`/`handleApplicationMessage`/`setDefaultDllDirectories`/`addDllDirectory`/`removeDllDirectory` 与 `dac*`/`lls*` 常量 |

### 声音与视频

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `wutcwf.dll` | `cpp/plugins/wutcwf.cpp` | 注册 TCWF 音频格式的解码器。不添加全局名字 |
| `getSample.dll` | `cpp/plugins/getSample.cpp` | `getSample`，给 `WaveSoundBuffer` 加 `WaveSoundBufferAdd`、`setDefaultCounts`、`setDefaultAheads` |
| `fftgraph.dll` | `cpp/plugins/fftgraph.cpp` | 全局函数 `drawFFTGraph` |

### 窗口与系统

| 模块名 | 源码 | 提供什么 |
|---|---|---|
| `windowEx.dll` | `cpp/plugins/windowEx.cpp` | 给 `Window` 加 `WindowEx`、`getRect`、`setPos`、`getPlacement` 等；给 `Pad` 加 `PadEx`；给 `MenuItem` 加 `MenuItemEx`；另有 `getCPUType`、`eval` 等约 30 个函数 |
| `win32dialog.dll` | `cpp/plugins/win32dialog/main.cpp` | `class:WIN32Dialog`（模板对话框，Windows、Linux GTK3、Android、macOS 原生后端） |
| `kztouch.dll` | `cpp/plugins/kztouch.cpp` | 给 `System` 加 `checkTouchMouseLeftClick`；`Window` 的触摸属性与事件由核心 `Window` 实现 |
| `k2compat.dll` | `cpp/plugins/k2compat.cpp` | `class:System.ModelessOwnerWindow`（`HWND`、`stayOnTop`、`show`）；`class:Window.TouchMouse`（`enabled` 与 `onTouchMouse*` 回调） |
| `getabout.dll` | `cpp/plugins/getabout.cpp` | 见下一节 |

## 没有编入的模块（3 个）

`cpp/plugins/CMakeLists.txt:80-81` 把这两个目录的 `add_subdirectory` 注释掉了，所以默认构建不包含它们：

| 模块名 | 源码 | 说明 |
|---|---|---|
| `krkrsteam.dll` | `cpp/plugins/steam/steamPlugin.cpp` | `class:Steam`，需要 Steam SDK |
| `steam_api.dll` | `cpp/plugins/steam/steam_api.cpp` | `class:steam_api`，需要 Steam SDK |
| `DrawDeviceForSteam.dll` | `cpp/plugins/DrawDeviceForSteam/DrawDeviceForSteam.cpp` | `class:DrawDeviceForSteam` |

脚本里 `Plugins.link` 这三个名字会失败（日志为 `Failed`），但不会抛异常。

## 没有内容的模块（1 个）

| 模块名 | 源码 | 说明 |
|---|---|---|
| `getabout.dll` | `cpp/plugins/getabout.cpp` | 定义了模块名，但没有登记任何类、函数或回调，所以 `Plugins.link` 失败 |

## 没有 stub

任务书要求区分"内置实现 / stub / 不支持"。按"只做了空壳、调用后什么也不做"来判断，
**当前没有发现 stub 插件**。有一点需要说明：

- `Plugins.unlink` 是空实现，调用后返回 1 但不卸载任何东西（`cpp/core/plugin/PluginImpl.cpp:102-105`）。
  这是 `Plugins` 类的方法，不是插件。

## 速查：常见插件名对应的模块

任务书里列出了几个社区常见的插件名。它们在 krkr2 里的情况：

| 插件名 | 状态 | 说明 |
|---|---|---|
| `extrans.dll` | 内建 | 见上 |
| `layerEx*.dll` | 内建 | 6 个模块，见上 |
| `perspective.dll` | 内建 | 见上 |
| `psbfile.dll`、`psd.dll` | 内建 | 见上 |
| `motionplayer.dll`、`emoteplayer.dll` | 内建 | 见上 |
| `KAGParserEx.dll` | 内建 | 见上 |
| `krzipfile`、`krass`、`layerExStretch` | **不在仓库里** | 源码里没有这些模块，也没有对应的实现 |
| `layerExSave` | **不在仓库里** | 同上 |
| `menu.dll` | **不在仓库里** | 标准 KAG3 的 `startup.tjs` 会尝试加载它，这里会失败并继续 |

**待确认**：上表最后三行只说明"仓库里没有"，不表示这些功能一定不可用。
如果游戏依赖它们，需要先确认是哪一部分功能，再看能否用现有的内建插件或引擎原生类替代。

## 核对一个模块的实际状态

源码和本文都可能过期。要确认某个模块现在是否可用：

```tjs
Plugins.link("xxx.dll");                 // 失败不抛异常，要看日志
Debug.message("S xxx=" + typeof global.XXX);   // 换成该模块提供的类名
```

用无头模式运行，在日志里找 `Loading Plugin: xxx.dll Success`。
