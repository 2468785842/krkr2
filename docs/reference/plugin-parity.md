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
| 等价 | 5 | getSample、wutcwf、getabout、EmotePlayer（装载壳，功能已内建）、LayerExBase（基类，当前无人使用） |
| 部分等价 | 12 | KAGParserEx、saveStruct、varfile、layerExMovie、layerExPerspective、layerExBTOA、csvParser、addFont、scriptsEx、xp3filter、dirlist、fstat |
| 大面积降级 | 3 | windowEx、psdfile（`psd://` 子功能损坏）、TextRender（本地新增，能力受限） |
| 桩实现 | 4 | json、steam、fftgraph、win32dialog |
| 未编译 | 1 | DrawDeviceForSteam |

最需要优先处理的问题：

1. **`json`、`steam`、`fftgraph`、`win32dialog` 是桩**：`json` 的四个函数把入参原样返回，
   `steam` 返回假数据（`getDLCCount()==2` 之类会让游戏误判 DLC），`fftgraph` 只定义一个空函数，
   `win32dialog` 只剩一个签名和返回值都改过的 `messageBox`。
2. **`windowEx` 名称齐全但行为基本为空**：`minimize`/`maximize`/`showRestore` 直接
   `return TJS_S_OK`，`maximized` 恒 true、`minimized` 恒 false、`getDoubleClickTime` 恒 -1，
   20 余个扩展事件依赖的窗口消息通道在引擎侧是空函数（`cpp/core/visual/WindowLayer.h:85`）。
3. **写回语义丢失**：`varfile` 的 `close()` 不再 `PropSet` 回父对象，对 `var://` 的写入被丢弃
   （`cpp/plugins/varfile.cpp:127-134`）；`saveStruct` 输出固定 UTF-16 且把 null 写成
   `nullptr`（`cpp/plugins/saveStruct.cpp:177`），生成的 struct 文件无法再被 `(const)` 载入。
4. **`psdfile` 的 `psd://` 图层流返回了错误的流对象**（`cpp/plugins/psdfile/psdclass.cpp:793`
   返回底层 PSD 文件流而非 BMP 内存流），并且路径解析用首个 `/` 而非末个 `/`。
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

本地构建状态（`cpp/plugins/CMakeLists.txt`）：20 个源文件直接编入 `krkr2plugin_impl`
（第 6-27 行），`psdfile` 受 `KRKR2_ENABLE_PSD` 控制（默认 ON，根 `CMakeLists.txt:78`），
`fstat` 常开（第 67 行），`json`、`steam`、`DrawDeviceForSteam` 的子目录被注释（第 66-69 行）。

注册机制需要特别注意：`ncbAutoRegister::AllRegist()`（`cpp/core/plugin/PluginImpl.cpp:92`）
只把模块登记进内部表，真正执行 `Regist()` 的是 `LoadModule()`（`cpp/core/plugin/ncbind.cpp:12-28`）。
启动时只有 `xp3filter.dll` 被显式加载，其余内建插件必须由脚本 `Plugins.link("xxx.dll")`
或同名 `.tpm` 才生效。因此下文所说的“已编译”不等于“脚本一调用就可用”。

## 逐模块差异

### 不可用或桩实现

#### json（未编译）

上游 API 面就是 `evalJSON`、`evalJSONStorage`、`saveJSON`、`toJSONString` 四个函数
（`out/upstream/json/Main.cpp:989-992`），本地同名注册（`cpp/plugins/json/jsonPlugin.cpp:98-103`）
但实现是占位：`evalJSON` 把字符串原样返回，`saveJSON`/`toJSONString` 用 `AsStringNoAddRef()`
代替序列化，`newline` 参数读出后丢弃。上游的 `\uXXXX` 转义、注释/单引号/无引号键、
整数与浮点区分、缩进与 CRLF 选择全部缺失。

即使打开 `add_subdirectory(json)` 也编译不过：`jsonPlugin.cpp:42`、`:70` 调用的
`TVPLoadText`/`TVPSaveText` 在本地引擎中不存在（全仓仅这两处引用）。结论：**桩 + 不可编译**。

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

#### win32dialog（桩）

本地 12 行只定义了一个 TJS 类 `WIN32Dialog.messageBox(message, caption, type)`，
实现为 `!System.inform(message, caption, 2)`（`cpp/plugins/win32dialog.cpp:5-10`）。
与上游相比有三处语义改变：

- 参数错位：上游是 4 参数且首参为 owner 窗口（`out/upstream/win32dialog/main.cpp:1148-1150`），
  按上游签名调用会把窗口对象当正文，且不报错。
- 返回值：上游返回 `MessageBoxW` 的 ID 常量（IDOK=1、IDCANCEL=2、IDYES=6…），本地返回布尔。
  判断 `== 2` 的脚本会得到 false。
- `type`（MB_YESNO/MB_ICONERROR 等）被忽略，按钮固定 OK/Cancel。

上游其余全部能力缺失：模板构造对话框、控件读写、消息回调、进度框、Tab、属性表、颜色选择、
常量表（`main.cpp:1702-3133`）。结论：**只适合当“消息框兼容层”**，不宜按移植处理。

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
| 20 余个 `onMinimize/onMove/onResizing/onWindowsMessageHook…` | `onMessage` 逐消息分发（`main.cpp:739-907`） | `regist()` 为空（`:709`），引擎侧 `RegisterWindowMessageReceiver` 是空函数（`cpp/core/visual/WindowLayer.h:85`）→ 永不触发 |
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

- `psd://` 图层字节流实现错误：`psdclass.cpp:744-798` 生成了 32bpp BMP，但 `:793` 返回底层
  PSD 文件流，`free(handle)`（`:795`）不可达；上游此处返回 `new PSDMemoryStream(...)`
  （`out/upstream/psdfile/psdclass.cpp:1033`）。所有平台上的 `psd://` 图层读取都受影响。
- 存储键解析回归：本地用首个 `/`（`cpp/plugins/psdfile/main.cpp:215`），上游用末个 `/`（`main.cpp:226`）。
- `load()` 路径不存在时本地回退到 boost `mapped_file_source` 并转窄字符（`psdclass.cpp:125-128`），
  非 ASCII 路径编码不一致（推断）。
- `layerNameUnicode` 是 `std::wstring`，直接 `ttstr(...)`（`psdclass.cpp:184`），隐含
  `wchar_t == char16_t`，只有 Windows 成立；上游改成 `u16ToTjs` + `static_assert`（`psdclass_conv.h:16-21`）。
- 16bit prediction 依赖 `BOOST_LITTLE_ENDIAN` 宏（`psdparse/psdimage.cpp:653`），去 Boost 时该宏消失会静默走错分支（推断）。
- `psdparse/CMakeLists.txt` 未声明 zlib，但 `psdimage.cpp` 用 `inflate*`，目前靠 `krkr2core` 的私有链接传递（推断，需看实际链接行）。

#### layerExBTOA

上游 8 个方法，本地只实现 `clipAlphaRect`（`cpp/plugins/layerExBTOA.cpp:139` 唯一注册）。
缺失：`copyRightBlueToLeftAlpha`、`copyBottomBlueToTopAlpha`、`fillAlpha`、`copyAlphaToProvince`、
`overwrapRect`、`fillByProvince`、`fillToProvince`。影响：`readme.txt` 与 `Movie.patch` 的
alpha 视频方案（右/下半区蓝通道作 α）完全不可用，province 图像流程调用时 TJS 抛 member not found。

`clipAlphaRect` 内部也有分歧：裁剪区为空时本地静默返回 `TJS_S_OK`（`:59-60`）而上游抛
`"dest must be Layer."`；本地先快照源 mask 再写（`:74-93`）以兼容 `assignImages` 共享存储与 GPU 读回，
上游就地读写；`update` 矩形本地加上了 `imageLeft/Top` 偏移（`:130-134`），上游用裁剪相对坐标。
这些是有意的安全化处理，已在 [插件来源](plugins.md) 记为当前契约。

#### fstat

上游纯 Win32（`tchar.h`/`shlobj.h`/`shellapi.h`），本地改用 `std::filesystem` + `TVP_stat`。
可用：fstat/getTime/dirlist/dirtree/deleteFile/exportFile/getMD5HashString。问题：

- 多处“假成功”：`truncateFile` 打印 warn 后返回 true（`cpp/plugins/fstat/main.cpp:407-410`）、
  `changeDirectory`（`:692-693`）、`set/resetFileAttributes`（`:705-706,719-720`）、
  `getFileAttributes` 恒 0（`:734`）、`selectDirectory` 空实现（`:749-750`）。
- 不抛异常：上游 `_getTime` 在文件不存在时抛 `"cannot open : "`（`out/upstream/fstat/Main.cpp:227`），
  本地丢弃返回值恒 `TJS_S_OK`（`main.cpp:227,245`），靠异常判存在性的脚本失效。
- 时间戳语义：上游 FILETIME→毫秒，本地 `st_*` 全为秒，POSIX 下 `ctime` 是 inode 变更时间；
  符号链接用 `stat()` 跟随，无 `lstat` 等价物（`cpp/core/environ/platform/Platform_linux.cpp:274-282`）。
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
（`cpp/core/base/impl/StorageImpl.h:23-34`），改 `dirlist.cpp` 即可修正。

### 部分等价

#### KAGParserEx

本地 `cpp/plugins/KAGParser/kagparserex.cpp` 只有 8 行（模块名 + 空回调），是**占位桩**；
功能由内建 `cpp/core/kag/KAGParser.cpp`（2569 行）承担，`cpp/core/script/ScriptMgnIntf.cpp:511`
无条件注册全局 `KAGParser`。桩不注册同名类，故无 API 冲突；但模块名已被标记 registered
（`ncbind.cpp:16-17,25`），以后真去加载外部 `KAGParserEx.dll` 会被直接跳过。

相对上游 `61d5f1e` 缺失：`hasLabel`、`paramMacros` 属性、`pmacro`/`erasepmacro` 系统标签、
`multiLineTagEnabled` 多行标签、`getNextTag` 返回字典的 `taglist` 数组。
`emb` 的 `escape` 判定方式也变了：上游用 `val.operator bool()`（`KAGParser.cpp:2111-2112`），
本地按字面比较 `"false"`/`"0"`（`kag/KAGParser.cpp:1798-1800`），行为在显式传 `true` 时相反。

#### saveStruct

缺失 `Scripts.toStructString`、四个全局常量 `ssoIndent/ssoConst/ssoSort/ssoHidden`、
全部 option 位（缩进/`(const)`/键排序/隐藏成员），以及 `utf8` 参数（形参被注释，
`saveStruct` 统一写 `sizeof(tjs_char)`，即固定 UTF-16LE 无 BOM）。三处硬不兼容：

- null 写成 `"nullptr"`（`cpp/plugins/saveStruct.cpp:177`），上游写 `"null"`（`out/upstream/saveStruct/Main.cpp:193`），
  生成的文件不是合法 TJS2 表达式。
- 字符串只转义 `"` 和 `\`（`:50-68`），键名同样，含控制字符的字符串会破坏输出。
- `Array.toStructString` 直接返回 `ms.GetInternalBuffer()` 未写终止符（`:304`），
  `tTVPMemoryStream::Write` 不追加 `\0`（`cpp/core/storage/impl/MemoryStream.cpp:76-106`），按 C 字符串读取会越界；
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
  （`:265-270`），并用 `CopyColor`（复制 RGB、保留目标 alpha，`cpp/core/visual/gl/blend_functor_c.h:161-166`），
  所以 `alpha=true` 实际退化为不透明。同时 `AddVideoPicture` 只接受 `RENDER_FMT_YUV420P`
  （`cpp/core/movie/ffmpeg/KRMovieLayer.cpp:69-94`），VP9/WebM alpha 同样不支持。
- 未知扩展名不再抛异常（上游 `ParseVideoType` 抛，本地交给 FFmpeg 探测）。
- 新增音频输出（上游只 `MSPID_PrimaryVideo`，静音）。
- 播放完成回调改为 `PostUserMessage`（`:284`），`onStopMovie` 时序后移。

#### layerExPerspective（`perspective.dll`）

API 名与 13 参签名等价。实现从 AGG 2.x CPU 光栅换成渲染管线：
`TVPImageOps::PerspectiveTransform` 解 8×8 线性方程（`cpp/core/imageops/ImageOps_native.cpp:1330-1349`），
GL 片元按 `gl_FragCoord` 反投影采样（`cpp/core/visual/ogl/RenderManager_ogl.cpp:3428-3441`），
软件路径走 `WarpPerspective`。差异：无边缘抗锯齿（AGG 有 scanline cover，本地依赖 MSAA，未启用，推断）、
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
引擎全局字体表（`cpp/core/visual/FontImpl.cpp:120-129`），进程内永久有效且无卸载回调。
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
缺失：竖排（`m_vertical` 只被读写，布局忽略）、ruby、`$` eval、`%B/%S/%C/%R/%L`、图形字符 `&`
（`pushGraphicalCharacter` 是空函数，`cpp/plugins/TextRender.cpp:854-856`）、禁则配对、行对齐。
风险：`updateFont()` 直接改全局光栅器字体（`:1031-1043`，注释自承可能破坏字体设置）；
非 BMP 字符（emoji、异体字）直接抛异常（`:868-871`）；`setOption` 依赖空的 `deserialize`（`:189-194`）完全无效。

### 等价

- **getSample**：旧接口逐字相同，新接口求值改写为“先取 |buf| 最大值再平方”，数学等价；
  `getVisBuffer`/`useVisBuffer` 在 `cpp/core/sound/backend/WaveImpl.cpp:3516-3562` 齐备。
- **wutcwf**：TCWF（MS ADPCM + IMA ADPCM + unexpected-peak 修正）解码逐行等价；
  存储访问从 `ITSSStorageProvider` 换成 `TVPCreateStream`。仅注册顺序（`push_back` 追加、
  查找从尾部反向，`cpp/core/sound/WaveIntf.cpp:732-766`）与格式元数据填充有差；插件从未调用
  `TVPUnregisterWaveDecoderCreator`（`:738`），creator 在卸载后悬空。
- **getabout**：一行 `System.getAboutString` 转发 `TVPGetAboutString`（`cpp/core/msg/impl/Version.cpp:22-35`），
  与 `windowEx.cpp:1526` 重复注册同名函数，`TJS_MEMBERENSURE` 覆盖写不报错，行为相同。
- **LayerExBase**：`NI_LayerExBase` 与上游等价（多一个 `inited` 守卫、`unInit` 挂 atexit、去 `windows.h`），
  但本地没有注册它的使用者（`layerExPerspective.cpp` 里使用它的 `tPerspectiveCopy` 未注册，
  注册的是走 `tTJSNI_Layer` 的 `PerspectiveCopy_GL`），实际是死代码。
  真正在用的是 `cpp/plugins/layerExBase.hpp`：`layerExBase`（属性反射版）与 `layerExBase_GL`
  （原生实例版，**仅在软件渲染时提供 buffer/pitch**，`layerExBase.hpp:167-170`）。

## 跨插件共性问题

1. **“失败即成功”**：`fstat.truncateFile`、`json.saveJSON`、`steam.*`、`windowEx.getDoubleClickTime`
   都用固定成功值替代真实结果。对游戏而言这比抛异常更难排查。
2. **注册面收缩**：把上游的 `NCB_METHOD`/`NCB_PROPERTY` 注释掉（`windowEx.cpp:962-982`）
   会让脚本读到 `undefined` 或抛 member not found，与“存在但无效”是两种不同的失败模式。
3. **事件通道缺失**：`WindowLayer::RegisterWindowMessageReceiver` 是空函数
   （`cpp/core/visual/WindowLayer.h:85`），`tTVPWindowMessage` 已被注释
   （`cpp/core/visual/impl/WindowImpl.h:25-33`）。受影响的不只 windowEx，还包括 Pad 扩展事件、
   覆盖层与任何依赖窗口消息的插件。
4. **平台假设残留**：`wchar_t == char16_t`（`psdfile/psdclass.cpp:184`）、固定 UTF-16 输出
   （`saveStruct.cpp:32-46`）、`"\\"` 拼路径（`fstat/main.cpp:914`）。这些在 Windows 上测不出来。
5. **生命周期**：`Plugins.unlink` 空实现 + ncbind 无 `UnloadModule`，注册过的全局对象、
   解码器 creator、字体表项都无法撤销；`wutcwf` 的 creator 指针在卸载后会悬空。
6. **隐式依赖**：`psdfile/psdparse` 依赖 zlib 但未声明；`json` 依赖不存在的 `TVPLoadText`。
   这两类问题都只能在真正编译/链接该模块时暴露，而它们恰好都不在默认构建路径上。

## 跨平台实现：所需三方库与引擎能力

### 已具备、可直接复用

| 设施 | 位置 | 可服务的插件 |
|---|---|---|
| SDL3 窗口/输入/显示器 | `cpp/core/environ/sdl3/SdlHost.cpp` | windowEx、win32dialog |
| SDL3 原生对话框（文件/输入/消息/菜单） | `cpp/core/environ/sdl3/NativeDialogs.h` | win32dialog、windowEx 的 popupEx |
| GTK3 原生对话框（Linux） | `vcpkg.json` 的 `native-dialogs` 特性 | win32dialog |
| FreeType 字体光栅化 | `cpp/core/visual/FreeTypeFontRasterizer.cpp` | TextRender、addFont |
| FFmpeg | `cpp/core/movie/ffmpeg/` | layerExMovie |
| ImageOps（透视/仿射/缩放） | `cpp/core/imageops/ImageOps.h:75-84` | layerExPerspective |
| 图层/位图原生访问 | `cpp/core/visual/LayerIntf.h:508-513,760-768,981-983` | layerEx* 全系 |
| 音频可见缓冲 | `cpp/core/sound/backend/WaveImpl.cpp:3516-3562` | getSample、fftgraph |
| 存储/流抽象 | `cpp/core/storage/impl/CreateStream.cpp`、`cpp/core/base/StorageIntf.h:479` | varfile、fstat、csvParser、steam 的 `steam://` |
| JSON 解析 | nlohmann-json（`cpp/core/environ/ConfigManager/ConfigFormat.cpp:2`） | json |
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
SDL3 + GTK3 已覆盖对话框，增加依赖与收益不匹配。

### 需要引擎层补的接口

1. **窗口控制面**：minimize/maximize/restore、resizable、矩形查询（含边框）、置顶、图标、还原矩形。
   SDL3 有 `SDL_MinimizeWindow`/`SDL_MaximizeWindow`/`SDL_RestoreWindow`/`SDL_SetWindowResizable`/
   `SDL_GetWindowBordersSize`/`SDL_SetWindowAlwaysOnTop`/`SDL_SetWindowIcon`，缺的是引擎侧暴露。
2. **窗口事件订阅**：用真实实现替换 `RegisterWindowMessageReceiver` 空壳，由 SdlHost 的 SDL_Event
   循环驱动 `onMove/onResize/onMinimize/onMaximize/onShow/onHide/onFocus`，这是 windowEx 事件、
   Pad 扩展事件、覆盖层共同的前置条件。
3. **显示器与环境信息**：`SDL_GetDisplays`/`SDL_GetDisplayBounds`/`SDL_GetDisplayUsableBounds`/
   `SDL_GetGlobalMouseState`/`SDL_WarpMouseGlobal`，用于 `System.getDisplayMonitors` 等。
4. **`lstat` 与纳秒时间戳**：`cpp/core/environ/Platform.h:60-70` 只提供 `TVP_stat`，
   fstat 的符号链接与毫秒精度需要扩展。
5. **存储媒体扩展点**：`steam://` 需要 `TVPRegisterStorageMedia`（`cpp/core/base/StorageIntf.cpp:479`）
   加一套 `tTJSBinaryStream` 实现。
6. **卸载**：要么让 `Plugins.unlink` 真调用 ncbind 的 Unregist，要么明确文档化为不支持卸载，
   并让各插件按“进程级永久注册”来设计（这也是 xp3filter/wutcwf 当前的实际假设）。

## 建议优先级

1. **先修正确性 bug**（不涉及新能力）：`psdfile` 的 `psd://` 返回错误流与存储键解析、
   `varfile` 写回、`saveStruct` 的 `nullptr`/UTF-16/缓冲区越界、`fstat.moveFile` 可能删源、
   `xp3filter` 的加锁与 `add` 派发。
2. **再做“静默假成功”清理**：`fstat` 的桩方法、`json`（要么实现要么不注册）、
   `steam` 的假 DLC 数据（会误导游戏分支）。
3. **引擎能力建设**：窗口控制面 + 事件通道，收益覆盖 windowEx、Pad、覆盖层多个插件。
4. **再谈补齐**：layerExBTOA 其余 7 个方法（纯 C 算法，成本低）、KAGParserEx 的 4 个扩展、
   scriptsEx 的 bitap、fftgraph 的 FFT。
5. **最后评估**：psdfile 重建到新 psdparse、TextRender 的 shaping/竖排、win32dialog 的通用对话框。

## 验证缺口

本页全部结论来自静态阅读，**没有编译、没有运行时测试**。以下条目必须实测才能定论：

- windowEx 的空实现是否被某些游戏实际调用（缺窗口事件时游戏可能根本不走这些 API）。
- `psd://` 图层流在真实 PSD 上的表现，以及 16bit PSD 的字节序分支。
- layerExMovie 的 `alpha=true` 是否在所有样本上都退化为不透明（结论依赖 `CopyColor` 语义与 shader 行为）。
- layerExPerspective 与 AGG 版本的像素级差异（抗锯齿、半透明目标）。
- xp3filter 的并发风险是否在实际读档路径上触发。
- saveStruct 生成的 struct 文件能否被现有存档流程读回。
