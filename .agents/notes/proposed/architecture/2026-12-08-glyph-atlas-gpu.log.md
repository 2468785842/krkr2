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
| `FullColored` 字形（`numcolor > 256`） | 已在 `InternalBlendText` 里固定走软件合成，并在 `KRKR2_GPU_STATS` 下打印 `[gpu-fallback] text-glyph count=N`；判定与打印节奏在 `cpp/core/visual/TextComposeRoute.h`，单测 `tests/unit-tests/core/visual/text_compose_route_test.cpp` |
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
