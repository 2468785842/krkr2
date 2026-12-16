# 插件来源

本表保留插件原始资料入口，不表示这些插件全部内建、仍可下载或已经兼容。

| DLL name               | Source or binary location                                                                               |
|:-----------------------|:--------------------------------------------------------------------------------------------------------|
| AlphaMovie.dll         | http://kaede-software.com/krlm/plugin/alphamovie.zip                                                    |
| DrawDeviceD3D.dll      | https://github.com/krkrz/krkr2/tree/master/kirikiri2/trunk/kirikiri2/src/plugins/win32/drawdeviceD3D    |
| DrawDeviceD3DZ.dll     | https://github.com/krkrz/krkrz/tree/last_hodgepodge_repository/src/plugins/win32/drawdeviceD3D          |
| ExtKAGParser.dll       | http://keepcreating.g2.xrea.com/krkrplugins/ExtKAGParser/ExtKAGParser-0143.zip                          |
| KAGParserEx.dll        | https://github.com/wtnbgo/KAGParserEx                                                                   |
| KAGParserExb.dll       | https://github.com/sakano/krkr_archives/tree/master/kagex_plugin/KAGParserExb                           |
| KaichoTrans.dll        | http://keepcreating.g2.xrea.com/krkrplugins/KaichoTrans/KaichoTrans.zip                                 |
| LayerExDraw.dll        | https://github.com/wtnbgo/layerExDraw                                                                   |
| LayerExImage.dll       | https://github.com/wtnbgo/layerExImage                                                                  |
| LayerExSave.dll        | https://github.com/wtnbgo/layerExSave                                                                   |
| PSBFile.dll            | M2 Inc. PSB Library                                                                                     |
| PackinOne.dll          | nan                                                                                                     |
| TextRender.dll         | nan                                                                                                     |
| addFont.dll            | https://github.com/wtnbgo/addFont                                                                       |
| csvParser.dll          | https://github.com/wtnbgo/csvParser                                                                     |
| dirlist.dll            | https://github.com/krkrz/krkrz/tree/last_hodgepodge_repository/src/plugins/win32/dirlist                |
| emoteplayer.dll        | M2 Inc. : https://emote.mtwo.co.jp/download/                                                            |
| expat.dll              | https://github.com/krkrz/krkrz/tree/last_hodgepodge_repository/src/plugins/win32/expat                  |
| extNagano.dll          | https://web.archive.org/web/20120604091809fw_/http://ymtkyk.sakura.ne.jp/krkr.STG/plugin/extNagano.html |
| extrans.dll            | https://github.com/krkrz/SamplePlugin/tree/master/extrans                                               |
| fftgraph.dll           | https://github.com/krkrz/fftgraph                                                                       |
| savestruct.dll         | https://github.com/wtnbgo/saveStruct                                                                    |
| fstat.dll              | https://github.com/wtnbgo/fstat                                                                         |
| getSample.dll          | https://github.com/wtnbgo/getSample                                                                     |
| getabout.dll           | nan                                                                                                     |
| gfxEffect.dll          | http://kaede-software.com/krlm/plugin/gfx_effect.zip                                                    |
| json.dll               | https://github.com/wtnbgo/json                                                                          |
| kirikiroid2.dll        | nan                                                                                                     |
| layerExAlpha.dll       | nan                                                                                                     |
| layerExAreaAverage.dll | https://github.com/wtnbgo/layerExAreaAverage                                                            |
| layerExBTOA.dll        | https://github.com/wtnbgo/layerExBTOA                                                                   |
| layerExImage.dll       | https://github.com/wtnbgo/layerExImage                                                                  |
| layerExMovie.dll       | https://github.com/krkrz/krkrz/tree/last_hodgepodge_repository/src/plugins/win32/layerExMovie           |
| layerExRaster.dll      | https://github.com/wtnbgo/layerExRaster                                                                 |
| layerExShimmer.dll     | http://keepcreating.g2.xrea.com/krkrplugins/ShimmerPlugin/layerExShimmer.zip                            |
| lzfs.dll               | 参考 https://github.com/krkrsdl3/krkrsdl3/blob/main/plugins/lzfs.cpp（原 DLL 无公开源码）                  |
| minizip.dll            | https://github.com/wtnbgo/minizip                                                                       |
| motionplayer.dll       | nan                                                                                                     |
| multiimage.dll         | nan                                                                                                     |
| perspective.dll        | https://github.com/krkrz/krkrz/tree/last_hodgepodge_repository/src/plugins/win32/layerExPerspective     |
| saveStruct.dll         | https://github.com/wtnbgo/saveStruct                                                                    |
| scriptsEx.dll          | https://github.com/wtnbgo/scriptsEx                                                                     |
| shrinkCopy.dll         | https://github.com/wtnbgo/shrinkCopy                                                                    |
| sqlite3.dll            | https://github.com/krkrz/krkrz/tree/last_hodgepodge_repository/src/plugins/win32/sqlite3                |
| util_generic.dll       | 参考 https://github.com/krkrsdl3/krkrsdl3/blob/main/plugins/util_generic.cpp（原 DLL 无公开源码）          |
| util_graph.dll         | nan                                                                                                     |
| util_system.dll        | nan                                                                                                     |
| varfile.dll            | https://github.com/wtnbgo/varfile                                                                       |
| win32dialog.dll        | https://github.com/wtnbgo/win32dialog                                                                   |
| windowEx.dll           | https://github.com/wtnbgo/windowEx                                                                      |
| wutcwf.dll             | https://github.com/krkrz/SamplePlugin/tree/master/wutcwf                                                |
| xp3filter.dll          | nan                                                                                                     |

## extrans 与 extNagano 转场插件

两个转场插件按本仓库接口从 krkrsdl3 移植内建，不再是独立 DLL。来源提交均为
krkrsdl3 `c774f5e`（`out/ref/krkrsdl3`，构建清单 `cmake/cmake_plugins.txt`），
只用于确认语义；代码按 `cpp/core/plugin/ncbind`、`TJS_W` 宽字符和本仓库
`cpp/core/visual/transition/TransIntf.h` 重写接入，没有把 krkrsdl3 的 core 头拷进仓库。

| 模块 | 注册名（`NCB_MODULE_NAME`） | 转场名 | 来源文件 | 许可 |
|:--|:--|:--|:--|:--|
| extrans | `extrans.dll` | `wave`、`mosaic`、`turn`、`rotate`（zoom/vanish/swap 三种）、`ripple` | `plugins/extrans/{extrans,wave,mosaic,turn,rotatetrans,rotatebase,ripple,turntrans_table}.cpp` | 吉里吉里许可（W.Dee / 吉里吉里2 内建 extrans，krkrz SamplePlugin 同源） |
| extNagano | `extNagano.dll` | `3duniversal`、`blurfade`、`scanline`、`zoomfade`、`rgbfade`、`spin`、`flutter`、`book`、`imagewipe`、`honeyturn`、`morphing`、`multiripple` | `plugins/extNagano/*.cpp`（13 个源文件） | 原 DLL 为吉里吉里许可 / GPL 双许可；krkrsdl3 版为 Ghidra 重建版，本移植按吉里吉里本体许可使用 |

文件位置：`cpp/plugins/extrans/`、`cpp/plugins/extNagano/`，各自以静态库登记在
`cpp/plugins/CMakeLists.txt`，通过 `WHOLE_ARCHIVE` 并入 `krkr2plugin`，使
`NCB_PRE_REGIST_CALLBACK` 的 provider 注册不会被链接器裁掉。`turntrans_table.cpp`
（377KB 常量表）原样保留。

移植时的接口映射（以本仓库头文件为准）：

- krkrsdl3 的 `TVPTrans.h` → `TransIntf.h`（`TVPAddTransHandlerProvider` /
  `TVPRemoveTransHandlerProvider` / `TVPFindTransHandlerProvider` 签名相同）；
- `TVPMsg.h` → `message/MsgIntf.h`（`TVPThrowExceptionMessage`、`TVPFormatMessage`）；
- `TVPFont.h` / `TVPStorage.h`：extrans.cpp 原本 include 但未使用，直接去掉；
- `TJS_N(...)` 窄字符串统一改为 `TJS_W(...)`（两个目录共 133 处）；
- 本仓库 `iTVPScanLineProvider` 把 `GetScanLine` / `GetScanLineForWrite` /
  `GetPitchBytes` 放在 `#if 0`，只公开 `GetTexture()` / `GetTextureForRender()`。
  两个目录各带一份同内容的 `TransScanLine.h`，用 `TVPTransGetScanLine*` /
  `TVPTransGetPitchBytes` 自由函数把原调用形映射到 `iTVPTexture2D` 的
  `GetScanLineForRead` / `GetScanLineForWrite` / `GetPitch`，转场本体保持逐行对应；
- `ripple.cpp` 的 SSE2 分派改用本仓库 `system/DetectCPU.h`（`TVPGetCPUType`），
  非 x86 / 非 MSVC 自动回落到 C 版本；
- extNagano 自带的两个 rule 图像 provider（`3duniversal.cpp` 的
  `tRuleScanLineProvider`、`imagewipe.cpp` 的 `tTVPImageWipeLayerScanLineProvider`）
  额外用 `TVPGetRenderManager()->CreateTexture2D(..., STATIC)` 把 CPU 缓冲区包成
  静态纹理，使同一套适配器既能读引擎图层也能读 rule 图像。

引擎按名称查找 provider 的入口是 `TVPFindTransHandlerProvider(ttstr)`，脚本层
`<layer>.startTrans(name, ...)` / `beginTransition(name, ...)` 直接使用上面的转场名。
## layerExBTOA 的 clipAlphaRect

`cpp/plugins/layerExBTOA.cpp` 内建 `Layer.clipAlphaRect(dleft, dtop, src,
sleft, stop, swidth, sheight, clear=void)`，只覆盖这个方法，不宣称整个插件完成。
按源图 alpha 乘目标 alpha；普通图层保留 RGB，`ltAddAlpha` 同步缩放预乘 RGB。
只修改目标 clip 与图像边界的交集，源 clip 不参与；clear 在 0–255 时处理交集内
操作矩形以外的区域，省略/void/越界值保留原像素。普通图层 clear 直接设 alpha，
预乘图层 clear 作为颜色和 alpha 的倍率。无交集时仍保持这一预乘契约。
源 mask 在写入前快照，支持自身重叠与 assignImages 共享存储；坐标计算使用 64 位中间值。
通过现有纹理读写接口处理 CPU/GPU 数据，并更新 imageModified 和对应显示区域。

行为核对来源：[wamsoft/layerExBTOA](https://github.com/wamsoft/layerExBTOA/tree/a57e7a25a9e079f95b93cf9768949e0f8789f685)
的 Main.cpp（clipAlphaRect、ClipAddAlpha）与 readme.txt，作者 わたなべごう；
原 readme 声明插件许可遵循吉里吉里本体。本实现重新组织原生 Layer 访问、裁剪与
快照流程，保留其整数透明度运算规则，没有引入 AGPL 项目代码。

启用 `KRKR2_ENABLE_PSBFILE_SMOKE=ON` 时同时注册 `layer-alpha-runtime`，
运行 `tests/smoke/repros/layer_alpha.py` 的合成像素测试（需要显示服务）。
覆盖透明度端点、部分透明、clip、clear、负坐标、源边界、极值坐标、重叠/共享、
预乘颜色、错误参数与修改标志。真实游戏验收另记于活动 note。

## krkrsdl3 移植的图层/媒体插件（2026-12-11）

以下三个模块来自 [krkrsdl3](https://github.com/krkrsdl3/krkrsdl3) `c774f5e` 的
`plugins/`，按本仓库 ncbind（`TJS_W` 宽字符）与 `LayerIntf.h` 引擎接口重写绑定层；
像素算法与上游一致。三者都只操作层的 CPU 像素缓冲（`GetMainImagePixelBuffer*`/
`GetMainImagePixelBufferForWrite`）；GPU 唯一后端下 CPU 镜像按需物化，写扫描线走整层物化安全网，
buffer 为空时按 `LayerExRaster.cpp` 的现行做法抛异常。算法单测已覆盖；GPU 后端下的真实游戏/场景
验收未单列。

| 模块名 | 本仓库文件 | 上游文件 | 原始来源 | 原许可 | 备注 |
|:--|:--|:--|:--|:--|:--|
| `shrinkCopy.dll` | `cpp/plugins/shrinkCopy.cpp` | `plugins/shrinkCopy.cpp` | [wtnbgo/shrinkCopy](https://github.com/wtnbgo/shrinkCopy)（わたなべごう） | 吉里吉里许可 | `Layer.shrinkCopy(dx,dy,dw,dh,src,sx,sy,sw,sh)` 面积平均缩小；`Layer.shrinkCopyFast(src,stepx,stepy=0)` 整步长缩小并把 alpha 置 255 |
| `layerExImage.dll` | `cpp/plugins/LayerExImage.cpp` | `plugins/LayerExImage.cpp` + `.h` | [wtnbgo/layerExImage](https://github.com/wtnbgo/layerExImage)，HSL 例程来自 CxImage 5.99c（Davide Pizzolato；CImage/CImageIterator 原始实现 © 1995 Alejandro Aguilar Sierra） | 吉里吉里许可 + CxImage 声明（文件头与 `TVPAddImportantLog` 均保留） | `light(brightness,contrast)`、`colorize(hue,sat,blend)`、`modulate(hue,sat,lum)`、`noise(level)`、`generateWhiteNoise()`；作用于 clip ∩ image，alpha 不变（noise/generateWhiteNoise 也不动 alpha） |
| `AlphaMovie.dll` | `cpp/plugins/AlphaMovie.cpp` | `plugins/AlphaMovie.cpp` | 原 DLL 由 [kaede-software](http://kaede-software.com/krlm/plugin/alphamovie.zip) 发布；krkrsdl3 版为逆向重建，熵解码/IDCT 带 Independent JPEG Group 声明 | 吉里吉里许可 + IJG 许可（文件头完整保留） | `.amv`（`AJPM`）全量解码：`alpha_decode_attr==2` 时 alpha 面用 zlib 解压；`open()` 即解码所有帧，`showNextImage(layer)` 逐帧写入层并返回帧号（1 起），`stop()` 清空 |

注册方式：`shrinkCopy` 用 `NCB_ATTACH_FUNCTION` 挂到 `Layer`；`layerExImage` 用
`NCB_ATTACH_CLASS_WITH_HOOK` 挂到 `Layer`（每个方法调用前 `reset()` 重新取缓冲）；
`AlphaMovie` 是独立类，用 `NCB_REGISTER_CLASS` 注册为全局 `AlphaMovie`。

单测见 `tests/unit/plugins/layer_ports/`：`shrink_copy_test.cpp`（尺寸/像素）、
`layer_ex_image_test.cpp`（light/lut 数值）、`alpha_movie_test.cpp`（`make_amv_fixture.py`
用标准 JPEG Annex K Huffman 表合成 16×16 DC-only `.amv` 夹具后 `open`/解码）。
