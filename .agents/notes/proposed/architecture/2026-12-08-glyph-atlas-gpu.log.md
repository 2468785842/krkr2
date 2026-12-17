# 文字合成上 GPU：实现落点与逐像素验收（过程记录）

Status: proposed

正文见 [字形图集与算子接管设计](2026-12-08-glyph-atlas-gpu.md)；本文件记录方案 A 落地到
HEAD 的进度、接缝核对结果与验收工具，避免把这些过程细节塞回设计正文。

本页另收：**B0/B1a 的完成记录**（标记早已拆分、本轮补统计与 oracle）与**"为什么 upload 占 23%"
的初始量测**（2026-12-08 的 1.33 次/对话帧、1280x720 整层上传；图集与子矩形上传落地后已不成立，
只作对照）。

## 方案 A 在当前 HEAD 的落点

| 项 | 状态 |
|---|---|
| 栅格化 | 仍在 CPU（`TVPFontCache` + FreeType），`InternalBlendText` 每字形一张 `Gray` 纹理后走 `OperateRect` |
| 文字算子接管 | **未落地**：`SdlGpuRenderManager::OperateRect` 里还没有 `ApplyColorMap`/`_d`/`_a`/`RemoveOpacity`/`AlphaBlend_a` 的接管点 |
| `Gray` 源的 GPU 镜像 | **未落地**：`Wrap()` 仍只包装 `RGBA`（其余格式直接返回软件纹理），`Texture::Update` 也只接受 `RGBA` |
| 每字形上传去重与缓存回收 | 归 t12 的 R8 镜像：缓存必须按**内容**判定同一字形——`_CharacterTexture` 在更大的字形到来时会被 `Release` 后重建，按纹理指针做键会命中陈旧内容；回收按字节预算 LRU，并在设备 `Reset()` 时整清 |
| `FullColored` 字形（`numcolor > 256`） | 当时在 `InternalBlendText` 里固定走软件合成并打印 `[gpu-fallback] text-glyph count=N`，判定与打印节奏在 `TextComposeRoute.h`；2026-12-15 后续补齐改为 GPU `AlphaBlend` 族并删除该头与对应单测 |
| 图集（B2） | 未做，等方案 A 落地并有测量数据后再议（见正文阶段表） |

## 接缝核对（对照设计正文逐条）

| 设计里的接缝 | 当前实现 | 结论 |
|---|---|---|
| `InternalBlendText` 每字形源纹理 | `_CharacterTexture`（Gray，单张共享）+ 每字形 `Update` | 成立，无需改 |
| `InternalDrawText` 的 `srect` 平移 | 未裁剪时 `srect = (0,0,BlackBoxX,BlackBoxY)`；裁剪只改 `srect`/`drect` | 图集才需要平移；方案 A 不需要 |
| `TVPClearFontCache` 钩子 | `TVPClearFontCache()` 清 CPU 字形缓存，不动 `_CharacterTexture` | 图集才需要；方案 A 下 `_CharacterTexture` 只是草稿缓冲 |
| `CharacterData.Identity` | 不加新字段 | 方案 A 不需要（内容去重放在 t12 的 GPU 缓存里） |
| `OperateRect` 前的接管点 | 已有 `TryGpuFill`/`TryGpuCopy`/`TryGpuAlphaD`，无写字的 | 待 t12/t3 加，位置就是这三个之后、`soft->OperateRect` 之前 |
| `Wrap`/`Texture::Update` 的 R8 缺口 | 两者都只处理 RGBA | 未修，归 t12 |

## 既有缺陷：左裁剪字形的列偏移（已修）

`InternalBlendText` 取源行指针时原本是 `bp = data->GetData() + pitch * srect.top`，
**漏了 `+ srect.left`**，而宽度用的是裁剪后的 `drect.right - drect.left`：左边界被裁剪的字形会把
字形最左那几列画到裁剪边界上，视觉上整体右移 `srect.left` 像素；右边界裁剪不受影响。两个后端读
同一份灰度字节，所以跨后端对拍看不出来。

修法：快速路径的 `bp` 补上 `srect.left`；常规路径改成上传**整字形**、把裁剪交给源矩形 `srect`
（指针留在 (0,0)）。后者还消除了一个隐患：旧实现按裁剪后宽度建纹理，`Update` 的
`min(pitch, dstPitch)` 拷贝在 `srect.left + align4(w) > pitch` 时会在最后一行读到行尾之外。

回归：`tools/game-smoke/repros/glyph_clip_repro.py` + `fixtures/text-clip`（ctest
`glyph-clip-runtime`）在同一帧画"未裁剪/被裁剪"两行再逐列比对——修复前 23 列不一致
（首个差异 (70,20)），修复后 0 列。`games/tslm` 的两个 checkpoint 哈希不变（`600f7ffe…`、
`8608802e…`，13/13 步通过），因为游戏对话文本没有被左裁剪，golden 无需重采。

## 快速路径（ltAlpha + 硬件后端）在当前树里不可达

`InternalBlendText` 的快速路径条件是 `fastGPURoute && bmAlphaOnAlpha && opa > 0`，而
`fastGPURoute = !TVPIsSoftwareRenderManager() && !ogl_accurate_render`。`hardware` 管理器在
`IsSoftware()` 里转发给软件管理器（`SdlGpuRenderManager.cpp` 的 `IsSoftware() { return soft->IsSoftware(); }`），
于是 `TVPIsSoftwareRenderManager()` 恒为真、`fastGPURoute` 恒为假——`_CharacterTextureRGBA` + `AlphaBlend_a`
那条分支（含 t15 修的同一个 `bp` 偏移）不会执行。实测：`--renderer=hardware` + ltAlpha 图层 + opa=255
时日志只有 `[gpu] 接管 ApplyColorMap_d`，没有 `[text] fast-path` 命中行；alpha 图层实际走的是慢路径的
`_d` 变体。要用合成帧直接覆盖这条分支，得先改这个门（SdlGpu 或 RenderManager），不在文字任务范围内。
`tools/game-smoke/repros/text_clip_alpha_repro.py` 覆盖的是实际在跑的 alpha 图层路径；快速路径目前只有
防御性修复，没有可执行证据。

## 逐像素验收工具

`tools/trace/text_parity.py`：无头 JSON-RPC 跑同一段对话脚本（等 `start` 图层 → 点开 → 每按一次
`return` 推进若干帧 → 截图），两端各截同索引样本，只比文字区域，判据是
`max_delta <= 1` 且差值超过 1 的像素数为 0；另外要求两端样本帧序号相同、区域非空白、
硬件侧 stderr 出现 `[gpu] 接管` 的文字算子名。缺任意一条都退出 1，`--allow-no-takeover` 只用于采基线。

首次基线（debug 构建、`--env KRKR2_GPU_COPY=1`、4 个样本）：文字区域 `max_delta=1`、超阈 0，
接管算子只有 `AlphaBlend/Copy/CopyColor/FillARGB`——文字仍在软件合成，所以工具在严格要求下退出 1，
这正是 t12 落地前应有的结论。

纯逻辑（区域解析、差值统计、接管识别、判定分支）由 `tests/python/game-smoke/test_text_parity.py`
覆盖，不需要引擎。

## 2026-12-12 B0 完成记录：标记早已拆分，本轮补的是统计与证据

**结论一：`GpuValid`/`CpuValid` 拆分不需要重做。** 它是在 `b53abfa3`（GPU 权威纹理：
CPU 镜像按需释放与整幅物化）落地的，`SyncToSoftware()` 末尾只把 `CpuValid` 置真、
不动 `GpuValid`，所以回读之后 `EnsureGpu()` 直接返回、不重传。本任务描述里的
"只有一个 `GpuDirty`"是 `46cc969f`/`7a5cff17` 时期的状态，已过时。
既有用例 `a GPU readback does not force the next full upload` 用
`Texture::UploadCount()` 盯着这条不变量，本轮保留并补了统计口径的断言。

**结论二：本轮真正缺的是"可观测"，已补。**

1. `HybridTexture` 的整层上传（`EnsureGpu`）与整层回读（`SyncToSoftware`）现在都
   计入 `krkr::sdl::gpu::TransferStats`：次数、字节、以及**尺寸直方图**
   （`<16KB / <64KB / <256KB / <1MB / <4MB / >=4MB`，名字 `lt16k / 16-64k /
   64-256k / 256k-1m / 1m-4m / ge4m`）。分档的意义是把"还剩多少次整层搬运"从
   次数细化到尺寸：字形级/局部传输落在前两档，1280×720 的整层（3.5MB）落在第 4 档。
2. 计数**无条件累加**（几次加法对 3.5MB 的搬运可忽略），打印仍由
   `KRKR2_GPU_STATS` 控制；`SnapshotTransferStats()` / `FormatGpuStats()` 给单测与
   诊断用，后者与退出时那行同源。
3. `[gpu-stats] summary …` 行保留原有 9 个字段与顺序（`uploads` / `bytes` / `static` /
   `snapshots` / `snapshotKB` / `snapshotUs` / `fullSnapshots` / `fullSnapshotKB` /
   `snapshotAllocs`），末尾追加 `readbacks` / `readbackKB` / `uploadSizes` /
   `readbackSizes`。每 200 次那条 `[gpu-stats] uploads=N bytes=MMB static=S WxH`
   格式不变（`tools/trace/text_parity.py:parse_upload_stats` 只认这条），只是计数
   改从同一份 `TransferStats` 取，避免两个计数器漂移。

**实测：拆分前后每次"回读 + 再用"多付几次整层上传**

做法：把 `SyncToSoftware()` 末尾临时改回拆分前的语义（同时 `GpuValid = false`），
重建后跑同一条用例，再改回来重跑（临时补丁已还原，工作树里没有残留）。

| 语义 | 一次"GPU 用 → 回读 → 再 GPU 用"的整层上传 | 用例断言 |
|---|---|---|
| 拆分前（回读同时清 `GpuValid`） | 1 → 2（多 1 次；`UploadCount` 1 → 2） | 红：`afterReuse.uploads == base.uploads` 3 == 2、`afterCpuWrite.uploads` 4 == 3、`uploadBytes` 512 == 384 |
| 拆分后（当前） | 1 → 1（0 次额外） | 绿：`readbacks +1`、`uploads` 不变、CPU 再写后才 +1 |

用例几何是 8×4 RGBA（128 字节），按图层 1280×720（3.5MB）换算，拆分前每次回读
都会多付一次整层上传——这正是无头取帧（`HeadlessHost` 每帧 `GetSoftwarePresentationFrame`）
在阶段 C 转正后会变成的底噪。对话期那 1.33 次/对话帧来自**文字写入**触发的整层上传，
与回读无关，要等 B1（R8 镜像 + `ApplyColorMap` 接管）与 B2（字形图集）才降下来。

**用例**（`sdlgpu_test.cpp`）：`a readback does not re-upload while the GPU copy stays
current`（真实 GPU 使用走 `Device::CopyRect` + `MarkGpuModified`，与管理器落笔顺序一致）、
`transfer histogram separates layer-sized transfers from small ones`（32 字节落第 0 档、
1280×720 落第 4 档，并锁死汇总行的字段与档位名）。`ctest -R sdlgpu` 6/6 通过
（单进程基线 + seed 4/5/7/8/12）。

**仍未做**：局部 `Update`（图集插入）仍走整层上传——那是 B1/B2 的脏矩形/子矩形路径，
本轮不动；`Texture::Upload/Download`（非 `HybridTexture`）的搬运不计入这套直方图。

## 2026-12-12 B1a 完成记录：算子与 R8 通路早已存在，本轮补 oracle 与"只建一次"

**结论一：四个算子与 R8 通路在 t12 那一轮就已经实现**（`gpu_colormap.frag` +
`Device::ColorMap` + `Wrap` 同时包装 RGBA/Gray + `TryGpuColorMap`），本任务描述里
"Texture::Update 只接受 RGBA / Wrap 只包装 RGBA"已过时。本轮**没有**改渲染行为。

**结论二：原来的期望值是硬编码常量，抓不出"着色器与常量一起写错"。** 本轮改成
直接调软件侧的 `TVPApplyColorMap_HDA/_o`、`TVPApplyColorMap_d/_do`、
`TVPApplyColorMap_a/_ao`、`TVPRemoveOpacity/_o`（`blend_functor_c.h` 的同一份整数
实现，经 `TVPGL_C_Init` 安装的函数指针）逐值对拍：

| 对拍维度 | 取值 |
|---|---|
| 算子 | ApplyColorMap / _d / _a / RemoveOpacity |
| opacity | 255 / 200 / 128（各自走 `_o` 与非 `_o` 分支） |
| color | `0xFF4080C8`、`0x00102030`（含 alpha=0 的色） |
| 覆盖率 | 0..255 每 17 一格 + 1/127/128/254/255 边界（22 列） |
| 目标像素 | 7 个：不透明/半透明/近零 alpha、跨字节进位、`0x40FE01FF` 饱和边界 |

273 条断言**全部 0 差**——即 `TVPMulColor` 式截断、`sopa`/`NegativeMul` 查表、
`premulalpha_blend_a_ca` 的 `dopa -= dopa>>8` 修正、`RemoveOpacity` 的
`(a*(255-m))<<16` 与 `_o` 变体里 `opa>127?opa+1:opa` 的调整都与软件逐位一致。
结论以"软件函数指针"为 oracle，不再依赖人工推的常量。

**本轮真正新增的东西**

1. `Device::LookupTableAllocCount()`：两张 256x256 表**被创建**的次数（Reset 归零）。
   用例断言首次取表后为 2，之后反复 `EnsureLookupTables()` 与跑 8bit 查表合成都不再增长
   ——t12 的逐值比对只证明内容对，不证明"没有反复重建"。
2. `ColorMapDrawCount()`：8bit 覆盖率合成**真的在 GPU 上落笔**的笔数。只有像素相等
   不够：回退软件也会相等，所以管理器级用例同时断言这个计数 +1 且
   `notHybrid/geometry/scale/noColor` 都不增。
3. 管理器级用例走真实入口 `OperateRect`：Gray 源 16x12、源矩形 `(3,2)-(11,9)`
   （**带偏移**，模拟字形被行首裁剪）、目标矩形 `(1,1)-(9,8)`，两后端逐字节 0 差。
   这就是 t7（`InternalBlendText` 传子矩形）要依赖的"Gray 子矩形取源"能力，
   采样偏移由 `BlendRegion.srcX/srcY` 表达，接口即
   `OperateRect(method, tar, reftar, rctar, { { GrayTexture, tTVPRect srcRect } })`
   ——**t7 不需要新的 C++ 接口**，只要把源矩形传对。
4. R8 子矩形 `Update` 用例：8x6 Gray（pitch 11）写第 1..4 行、宽 4 列的一条，
   GPU 上传后整幅回读逐字节等于期望；断言 GPU 纹理格式是 `Gray`、pitch 是 1 字节/
   像素（RGBA 路径会是 4 倍）；格式不匹配（RGBA 数据打到 Gray）与 `rc.left != 0`
   的 `Update` 一律忽略，不写花镜像。

**本轮实测（Vulkan / NVIDIA GTX 1650 / Debug）**：`sdlgpu_tests` 112 用例 /
9775 断言全绿（1 SKIP），`ctest -R 'ApplyColorMap|RemoveOpacity|sdlgpu'` 10/10
（含 6 个单进程种子）。回退汇总
`total=8 scale=1 notHybrid=1 flip=1 freeGeom=3 warpAlpha=2`——`notHybrid=1` 来自
新用例里"源不是 Gray 时必须记账"的负例，正常路径不产生回退。

**顺带发现的两条既有软件侧行为（不在 B1a 范围，未修，留给 B2/t7 注意）**

1. 软件回退路径对 **Gray 源做缩放**会抛 `ImageOps: invalid image pitch`：
   `TryGpuColorMap` 拒绝缩放后交回 `soft->OperateRect`，而软件侧这条路把源当作
   4 通道视图算行宽。文字合成从不缩放，所以生产路径不会碰到；管理器级用例因此
   改用"源不是 Gray"做回退记账的负例。
2. `tTVPSoftwareTexture2D::Update` 用 `min(rc.get_height(), Height) - rc.top` 算行数，
   `rc.top != 0` 时会少写一行（`rc.get_height()` 已经是高度，不该再减 top）。
   今天每字形一张纹理、`rc.top` 恒 0，所以没暴露；**B2 的图集页往任意偏移写块时
   会踩到**，届时要么修软件侧，要么让图集只用 `top == 0` 的分块。

## 为什么 upload 占 23%

链路：图层被 CPU 写一次 → 它的 GPU 副本作废 → 下次 GPU 使用该层时 `EnsureGpu()` **整层、按字节**重传。
对话期文字是唯一持续每帧写窗口大小图层的路径（拷贝族、`FillARGB`、`AlphaBlend` 都已接管，日志里 `[gpu] 接管`
只有这四条；空闲期实测无新增上传）。实测（debug 构建，`KRKR2_GPU_COPY=1 KRKR2_GPU_STATS=1`，`--renderer=hardware`）：

| 场景 | 帧数 | `[gpu-stats]` 行数 | 结论 |
|---|---|---|---|
| 标题空闲（无对话） | 300（+启动装载） | 4（≥800 次） | 上传集中在启动装载，空闲期不增长 |
| 同前 300 帧 + 对话 900 帧（4 段文本） | 1200 | 10（≥2000 次） | **+1200 次，约 1.33 次/对话帧** |

日志里上报的上传尺寸恒为 `1280x720`，均值 3.26MB（6517MB/2000 次）；trace 侧同构：`out/tracy/hw.csv` 的
`render.gpu.upload` 1055 次/738 帧、均值 478µs，`render.gpu.readback` 892 次/738 帧、均值 1020µs，
而 `render.gpu.copyrect` 1502 次/738 帧、均值仅 81µs——量级差说明瓶颈是整层搬运，不是绘制。
探针脚本与日志在 `out/game-steps/t5-probe/`（忽略目录）。

两处需要写进验收口径的补充：

1. **上传是"整层"而不是"脏矩形"**：文字改动 40×40 的区域，代价是 3.6MB 上传；这是"每字形一次小 `Update`"
   与"每帧一次整层 `EnsureGpu`"叠加的结果。
2. **回读是上传的孪生**：`SyncToSoftware()` 把 `GpuDirty` 置 false（`SdlGpu.cpp` 的 `SyncToSoftware` 末尾），之后任何
   GPU 使用都要重传。对话场景里文字写已足够触发每帧上传；但呈现转正（阶段 C）之后，无头取帧
   （`cpp/core/environ/headless/HeadlessHost.cpp:378`）与插件读像素仍会制造同样的整层上传，
   所以 `GpuValid`/`CpuValid` 拆分（内层 `Texture` 已有这对标记）应作为前置小改动，否则性能门禁会有底噪。

## 主 note 历史正文（2026-12-17 迁入）

## 迁移前的现状事实（2026-12-08，多数已过时，仅作对照）

| 项 | 事实（位置） |
|---|---|
| 绘制入口 | 已经不是"CPU 逐字形写图层"：`tTVPNativeBaseBitmap::InternalBlendText` 每字形建一张 `Gray` 纹理并调 `OperateRect`（`cpp/core/visual/layer/LayerBitmapImpl.cpp:775`、`:860-870`、`:900-905`） |
| 源纹理 | 单个静态共享 `_CharacterTexture`（Gray），每字形整张 `Update`（同文件 `:863-870`）；RGBA 变体 `_CharacterTextureRGBA` 只服务 `bmAlphaOnAlpha && opa>0` 的快速路径（`:798-844`） |
| 算子 | `ApplyColorMap`/`_d`/`_a`、`RemoveOpacity`、`AlphaBlend_a` 全未接管，`OperateRect` 直接 `soft->OperateRect(...)`（`cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp:96-108`） |
| 软件回退 | 软件 `DoRender` 逐行 `GetScanLineForWrite` 写目标图层（`cpp/core/visual/render/RenderManager.cpp:1004-1020`、`:3053`），目标就是该图层的混合包装 |
| 图层缓存 | `TVPFontCache` 是 LRU：键 `tTVPFontAndCharacterData`，1300 项/100（低内存），`FindAndTouch` 前移、`ChopLast` 淘汰（`LayerBitmapImpl.cpp:224-227`、`cpp/core/tjs2/tjsHashSearch.h:576`） |
| 字形位图 | FreeType `FT_RENDER_MODE_NORMAL`（256 级灰）或 MONO 归一到 256，`Gray=256`；定位全整数像素（`cpp/core/visual/font/FreeType.cpp:435`、`:469`、`:501`、`cpp/core/visual/font/FreeType.h:66`） |
| 整层上传 | `HybridTexture::EnsureGpu` 只有整张上传，触发条件只有 `GpuDirty==false`，无脏矩形；回读把它清零（`cpp/core/visual/backend/sdlgpu/SdlGpu.cpp` 的 `HybridTexture::EnsureGpu` / `SyncToSoftware`） |

## 阶段划分

| 阶段 | 内容 | 判据 |
|---|---|---|
| B0 | `HybridTexture` 把单一 `GpuDirty` 拆成 `GpuValid`/`CpuValid`；`KRKR2_GPU_STATS` 加尺寸直方图 | 回读不再引发重传 |
| B1 | R8 源纹理的 GPU 镜像 + 接管 `ApplyColorMap`/`_d`/`_a`、`RemoveOpacity`（`AlphaBlend_a` 视等价性） | 图层不再被 CPU 写；upload ≤10%，回退表 0 |
| B2 | 字形图集替换单张 `_CharacterTexture` | 每字形 `Update` 降为"新字形才写"，`render.gpu.text` < 2% |

不做：GPU/SDF/MSDF 光栅化、整段文字离屏合成（后者丢逐字形缓存且仍每帧上传一块纹理）。

## 字形缓存：键与淘汰

键 = **字形身份号**：`tTVPCharacterData` 增 `tjs_uint64 Identity`，构造时从进程内单调计数器取号
（拷贝构造也取新号）。理由：CPU 侧已按 `tTVPFontAndCharacterData`（`Face`/`Height`/`Flags`/`Angle`/
`Antialiased`/`Blured`/`BlurLevel`/`BlurWidth`/`Hinting`/`Character`）做哈希+LRU，GPU 侧重算复合键要复制
`ttstr Face` 且容易漏字段；裸指针又会因 LRU 淘汰后地址复用而误命中（ABA）。命中时再比
`BlackBoxX/Y`、`Pitch`、`FullColored` 作廉价二次校验。`TVPClearFontCache()`（`LayerBitmapImpl.cpp:234`，
字体重映射、`UnmapPrerenderedFont`、低内存、最小化都会调用）与设备 `Reset()` 时图集 generation+1 并整清。

淘汰三级：①条目 LRU（按最近使用帧号，默认 4MB 预算，可被 `IndividualConfigManager` 覆盖，淘汰只把页内
区域标空闲）；②页重打包（空闲字节多但碎片率高时按高度降序重排存活条目并重传整页，重打包前确认无在途引用）；
③页降级（`GetTextureSizeLimit()` 不够时页降到 512/256，仍失败退回今天的"每字形一张 Gray 纹理"）。

## 图集尺寸与装箱

- 页格式 `R8_UNORM`（对应 `TVPTextureFormat::Gray`），默认 1024×1024（1MB/页），页数上限 4；单字形 > 512×512
  才启用 2048×2048。1300 字形 × 40×40 ≈ 2MB，单字号 2 页够用。
- 高度分桶的 shelf：字形按高度降序放第一个能容纳的行，行内从左往右切、行高取该行最高字形，行尾剩余放小字形，
  放不下新开行/新页。
- 边界：每字形四周留 1 像素 gutter，UV 取 texel 中心 `(x+0.5)/W`，nearest + clamp；
  仅在"1 字形 = 1 像素、无缩放无旋转"的直接绘制通道使用（`Font.Angle != 0` 走 `TransBlt`，不进图集）。
- 上传：只传新插入字形的矩形（`iTVPTexture2D::Update` 已带 `tTVPRect`），同帧多个新字形合并一次 transfer buffer。

## 与 FreeType 的一致性

- 位图来源不变（256 级灰、整数定位、无 LCD 亚像素、无 fractional origin），图集只做搬运：1 texel 对 1 像素、
  nearest、无滤波，因此与软件路径位图逐字节相同。
- 合成必须逐值复刻（`cpp/core/visual/render/blend/blend_functor_c.h`）：
  - `ApplyColorMap`：`out = d + ((c - d) * s >> 8)`，逐通道、算术右移（`:805-816`）。
  - `ApplyColorMap_d`：`sopa = TVPOpacityOnOpacityTable[s*256+da]`、`da' = TVPNegativeMulTable[s*256+da]`，
    再走同一 lerp（`:870-884`）。两张 256×256 表由**浮点公式**生成（`cpp/core/visual/render/tvpgl.cpp:224-250`），
    不是闭式整数，必须把现有表原样上传成两张常驻 R8 纹理，不在 shader 里重算。
  - `ApplyColorMap_a`：`tmp = (s*color_lane)>>8` 的预乘色，`sopa = (s<<8) - ((s<<8)>>8)`，再走
    `premulalpha_blend_a_ca`：`dopa = da+sopa-(da*sopa>>8); dopa -= dopa>>8;`
    `rgb = sat_add((d*(sopa^0xff))>>8, tmp)`（`blend_functor_c.h:891-905`、`gl/blend_util_func.h:124-136`）。
  - `RemoveOpacity`：`a' = ((da * (256 - s)) << 16) & 0xff000000`，RGB 不变（`blend_functor_c.h:922-941`）。
  - `AlphaBlend_a`（`bmAlphaOnAlpha && opa>0`）：今天靠 CPU 预乘色 RGBA 纹理（`LayerBitmapImpl.cpp:803-844`）；
    图集版需在 shader 复刻 `mul_color(color, s) | (color & 0xff000000)` 再混合，逐值对拍不过就退回"每字形
    RGBA 小纹理"，不影响其余算子。
- 精度：`R8_UNORM` 采样返回精确 0..255 浮点，`(c-d)*s ≤ 65025 < 2^24`，`floor(/256)` 在 float32 下精确，
  浮点实现也能逐值相等；禁止 sRGB 转换与 linear 采样。文字按 C1 硬口径要求**逐像素 0 差**（不是 C3 的 ≤3），
  做不到的算子回退软件并计数，不放宽口径。

## 接缝点

| 位置 | 改动 |
|---|---|
| `LayerBitmapImpl.cpp:775` `InternalBlendText` | 源改为 `TVPGlyphAtlasLookup(data)` 返回 `{page, rect}`，`tRenderTexRectArray` 传子矩形；保留旧单纹理分支作回退 |
| 同文件 `:908` `InternalDrawText` | 裁剪后的 `srect` 平移到图集坐标（`rect.left + srect.left`），这是最容易错的几何换算 |
| 同文件 `:234` `TVPClearFontCache` / `TVPMapPrerenderedFont` / `TVPUnmapPrerenderedFont` | 加图集整清钩子 |
| `cpp/core/visual/font/CharacterData.h:21` | 加 `Identity`（+8 字节/字形） |
| `SdlGpuRenderManager.cpp:96` `OperateRect` | 前插 `TryGpuApplyColorMap`，成功即 `MarkGpuModified()` 并跳过软件；失败计数 |
| `SdlGpuRenderManager.cpp:127` `Wrap` | 只包装 `RGBA`，文字源是 `Gray`：新增惰性 `GrayTexture`（CPU 权威 + R8 镜像 + 子矩形 `Update`），只给被 GPU 算子引用的 Gray 纹理用 |
| `cpp/core/visual/backend/sdlgpu/SdlGpu.cpp` 的 `Texture::Update` | 只接受 `RGBA`，R8 需要独立上传路径与 `SDL_GPU_TEXTUREFORMAT_R8_UNORM` 纹理 |

## 失败与回退

| 触发 | 行为 |
|---|---|
| 设备/着色器不可用（`Supported()` 假、stub） | `hardware` 全转发软件：图集页本身是 `Gray` 纹理，软件方法按子矩形读 CPU 镜像，逐值等同今天 |
| 单算子不等价 | 该算子返回 false → 软件回退 + `KRKR2_GPU_STATS` 计数（C6 的"不静默失效"） |
| 条目/页分配失败 | 条目 LRU → 页重打包 → 页降级 → 单张 `_CharacterTexture`，不崩不卡 |
| `FullColored` 字形（`numcolor>256`，RGBA 数据） | 图集只收 8 位灰阶，一律软件路径并计数；保持现状语义，不顺手修遗留问题 |
| 设备 reset / 字体重映射 | 图集整清重建，generation 递增，旧 region 视为失效 |
| 线程 | 只在渲染线程取 region（`InternalBlendText` 即取即用、`OperateRect` 同步提交）；跨线程绘制不支持 |

## 风险

1. 逐值是硬约束（C1 超阈 0）：公式写成浮点近似就会在抗锯齿边缘出 ±1；所有公式走整数、表一律上传原始表。
2. 裁剪几何换算错会让字形缺角或串行，C3 需覆盖 `srect != {0,0,w,h}` 与 `drect` 越界的组合。
3. 身份号必须唯一：`Blur`、`Resample4/8`、拷贝构造产生的派生物也要新号，否则不同内容共用条目。
4. 内存与命中率：多字号 + 阴影（`shlevel` 另建一份）会放大占用，预算与页上限要可配。
5. 收益依赖 B0：不做 B0，回读孪生上传会把 B1/B2 的收益吃掉一部分，验收会误判成"图集没效果"。

## 验收

```sh
B=out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2; G=out/game-smoke/tslm/games/tslm
ctest --test-dir out/macos/debug -R 'GlyphAtlas|ApplyColorMap|RemoveOpacity|AlphaBlend_a' --output-on-failure --no-tests=error
KRKR2_GPU_COPY=1 python3 tests/smoke/core/run_steps.py tslm --engine $B --game-root $G --engine-arg=--renderer=software --output-dir out/game-steps/t5-sw
KRKR2_GPU_COPY=1 KRKR2_GPU_STATS=1 python3 tests/smoke/core/run_steps.py tslm --engine $B --game-root $G --engine-arg=--renderer=hardware --output-dir out/game-steps/t5-hw
python3 tests/smoke/core/pixel_diff.py out/game-steps/t5-sw out/game-steps/t5-hw --threshold 1
```

## 完成条件

文字区域在 C1 口径下 0 超阈；`KRKR2_GPU_STATS` 里不再出现逐帧 1280×720 上传、`text-fallback` 计数为 0；
1300 字形 × 3 字号不超预算且无页重打包抖动；回退到软件时帧哈希与软件后端逐帧相同。

## B0 / B1a 的两条前提更正（细节见过程记录）

- **GpuValid/CpuValid 拆分不需要重做**：早在 `b53abfa3` 就落地了（回读只置 `CpuValid`，不重传）。
  本轮交付的是**传输统计与证据**：拆分前一次"GPU 用 → 回读 → 再用"是 1 → 2 次整层上传，
  现在是 1 → 1；并补了尺寸直方图（`lt16k`…`ge4m`）与 `readbacks`/`readbackKB` 字段。
- **四个文字算子与 R8 通路在 t12 那一轮就已实现**（`gpu_colormap.frag` + `Device::ColorMap` +
  `Wrap` 同时包 RGBA/Gray）；本轮把硬编码期望值换成**软件函数指针**当 oracle（273 条断言
  全 0 差），并补"查表只建一次"（`LookupTableAllocCount`）与"真的在 GPU 上落笔"
  （`ColorMapDrawCount`）两个正证据。
- 顺带发现两条既有软件侧行为（未修，已记录）：Gray 源做缩放在软件回退路径会抛
  `ImageOps: invalid image pitch`；`tTVPSoftwareTexture2D::Update` 曾少写一行并忽略 `rc.left`
  （B2 的图集页写入踩到，已修并加回归用例）。

## 2026-12-12 B2 完成记录：页式图集落地，GPU 侧等一个子矩形转发

**实现**（`cpp/core/visual/GlyphAtlas.{h,cpp}`，提交 `dfe85f12` + 后端感知默认值那一笔）：

| 项 | 落地 |
|---|---|
| 页 | R8/Gray，常规 1024×1024（1MB），单字形 >512 才要 2048；降级链 1024 → 512 → 256 |
| 装箱 | 高度分桶 shelf：按高度降序放进第一个能容纳的行，行内从左往右切，矮字形可回填已开的高行；每字形四周 1 像素 gutter |
| 键 | `tTVPCharacterData::Identity` + 廉价二次校验（BlackBoxX/Y、Pitch、FullColored、BlurLevel/BlurWidth/Blured） |
| 淘汰 | ①条目 LRU（腾出页内区域，同尺寸直接复用）→ ②页重打包（先在副本上试装，全部成功才落地，避免半新半旧）→ ③页降级；都不行返回 false，调用方退回单张 `_CharacterTexture` |
| 预算 | 默认 4MB（`KRKR2_GLYPH_ATLAS_MB` 覆盖），页数 = 预算/1MB |
| 整清 | `TVPClearFontCache()` 接 `TVPGlyphAtlasInvalidateAll()`（generation+1、清页清条目），命中/淘汰/上传等累计计数保留 |
| 开关 | `KRKR2_GLYPH_ATLAS=1/0` 显式覆盖；默认**软件后端开、GPU 合成后端关**（理由见下） |

**t6 那条缺陷已修**：`tTVPSoftwareTexture2D::Update` 原来 `min(rc.get_height(), Height)
- rc.top`（`rc.top != 0` 少写一行）且完全忽略 `rc.left`（子矩形一律写到第 0 列）。
现在按 left/top 钳制、行数取 `bottom - top`、目标列从 `rc.left` 起算，保留整幅快速
路径；回归用例 `Software texture Update honours a sub-rect destination` 覆盖
`rc.left=7, rc.top=5` 的 6×4 子块，逐字节比对目标区域并断言"区域外一个字节都没动"。

**生产主路径换号已补**：`FreeTypeFontRasterizer.cpp:219` 的 `Blur()` 之后加
`RenewIdentity()`（t7 只覆盖了 `LayerBitmapImpl.cpp` 的两处）。图集命中时先比身份号
再比几何/格式/模糊参数，所以"只改像素不改几何"的模糊派生物不会再命中旧条目。

**实测（Windows Debug，text-clip 夹具，`KRKR2_GPU_STATS=1`）**

| 配置 | 产物 | 图集统计 | GPU 上传 |
|---|---|---|---|
| software，图集开（默认） | 五个组合逐字节相同 | 1 页 / 4 条目 / 命中 4 / 插入 4 / 上传 2KB | —（软件纹理，无 GPU 上传） |
| software，图集关 | 同上 | 无 | — |
| hardware，图集关（默认） | 同上 | 无 | `uploads=9`，8 个是 <16KB 的字形小纹理 |
| hardware，`KRKR2_GLYPH_ATLAS=1` | 同上 | 1 页 / 4 条目 / 命中 4 / 插入 4 | `uploads=5 bytes=4MB`（4 次 1MB 整页上传） |
| 改动前快照二进制（`w-g0-clean`，f3030206） | 同上 | — | — |

这里刻意**不逐行写死 BMP 的 sha256**：字节哈希跨字体面不通用（WIN32 默认面已从黑体变微软雅黑，
见 `FontImpl.cpp` 的候选顺序与 tslm 的黄金值变更）。当前可引用的值是 `55cc9800` 复测的
text-clip 产物 `D27D5C2C…2739FDD`——software、hardware（默认开）与显式 `KRKR2_GLYPH_ATLAS=0`
三种情况**全等**；引用时必须同时注明平台与字体面。

C1 口径：五个组合的 `savedata/text-clip.bmp` **逐字节相同**；`glyph-clip-runtime` 与
`text-clip-alpha-runtime` 两个引擎级驱动（逐列/两后端）在默认配置下通过。

**为什么 GPU 合成后端默认关图集（接口需求，不是缺陷回避）**：`HybridTexture::Update`
目前只把像素写回软件镜像并 `MarkCpuModified()`，GPU 副本要等下一次 `EnsureGpu()` 整幅
上传（`SdlGpu.h` 的 `Update` 未转发 rect）。图集页每插入一个新字形就触发一次整页
1MB 上传——上面表格第四行就是它的代价，而 `Texture::Update` 本身**已经支持**子矩形
（`SdlGpu.cpp:638-660` 按 left/top 夹取并写 `Pixels`）。

**待办（已由 t12 / G6 落地，保留原文便于对照）**

| 项 | 内容 | 结果 |
|---|---|---|
| 谁改 | renderer，`cpp/core/visual/backend/sdlgpu/SdlGpu.h` 的 `HybridTexture::Update` | `c6eca558` |
| 改哪一行 | 原来只有 `EnsureCpu(); MarkCpuModified(); Software->Update(...)`；补上"若 GPU 副本已分配则按矩形增量上传" | 新增 `Texture::UpdateMirror`（只写镜像、不改 `GpuValid`）与 `Texture::UploadRect`（从镜像按矩形增量上传） |
| 判据 | 图集开与关的上传字节落到同量级（≥90% 下降） | 1024x1024 Gray 页 + 4 次 40x40 插入：`full uploads +0 / local uploads +4 / local bytes +6400`，对比旧行为 4×1MB |
| 落地后 | 默认值从 `!IsGpuComposited()` 改回 `true` | **未做**：见下面"最终结论" |

**未做 / 下一个任务**：设备 `Reset()` 时整清图集已在 `c6eca558` 接上（`Device::Reset()` 调
`TVPGlyphAtlasInvalidateAll()`，用例断言 generation 递增、页数归零）；1300 字形 × 3 字号的压力
场景仍只有单测覆盖（4MB 预算、`repacks=0`），没有在真实游戏里采帧。

## 2026-12-13 最终结论：增量上传到位，盈亏点降到 30–50 字形

**增量上传（t12 之后实测）**：240 字形场景 `localUploads 2396→239`、`localKB 546→54`；
888 字形场景 `4422→887`、`1211KB→243KB`（−80~90%）。**注意口径**：t12 记的 99.84% 只是
"增量部分"的比例，**不含页自身的首次上传**——把两者混起来会把 1MB 的页首传算丢。

**页尺寸策略（t41，`6f8b4c00`）**：起始页边长取"能装下首个字形的最小档"（64 起翻倍到
1024），小页装不下时先**整合**（按存活负载 ×2 选最小总字节方案）再考虑 LRU 淘汰；顺序反过来
会出现"淘汰一个、下一帧插回来"的抖动（实测 hits=0、evictions=2391、uploads 91→1047）。

| 场景 | 图集开 | 图集关 | 判定 |
|---|---|---|---|
| A text-clip（4 个字形） | 8KB（页 4KB + 字形 4KB） | 7KB | **+1KB（已知代价）** |
| B 240 个不同字形 | ~264KB | 546KB | **−52%** |
| C 888 个不同字形 | ~1.09MB | 1.21MB | **−10%** |

首屏页内存 4KB / 192KB（3×256²）/ 768KB（3×512²），旧策略一律 1MB。盈亏点因此从
~1400 字形降到 **~30–50 字形**。

**默认值该不该翻归 G10 评估，结论是翻，已执行**（`55cc9800`，两个后端都开）：真实对话场景
（几百到上千字形）省一半上传且内存更小，最坏情况的绝对浪费只有 1KB；`KRKR2_GLYPH_ATLAS=0`
是逃生口。刻意**不加**"按首帧字形数自动选页边长"的阈值：最多再省几 KB，却引入首帧依赖与迟滞。
"一次跳到目标档"的收敛估计仍是已记录的下一步（继续压 A 场景的 1KB）。
