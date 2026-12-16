# 文字合成上 GPU：字形图集与算子接管设计

Status: proposed（图集已落地，含 Gray 与 RGBA 多色页；剩余真实游戏采帧/收敛估计）

> **2026-12-15 现状**：GPU 唯一后端已落地（t22），软件渲染管理器删除；单测里以软件管理器为
> oracle 的图集/文字断言已迁到 golden 字节（t16/t17），软件侧对照数字只作历史。图集默认开与
> 小页策略不变；Phase 5 增补 RGBA `FullColored` 字形页（独立 RGBA 图集，按 Identity 缓存），
> `RepackPage` 改临时缓冲 + 分块 `Update` 归因 `GlyphAtlas`。剩余仍是真实游戏采帧与收敛估计。见
> [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)。

实现落点、接缝核对与逐像素验收工具记在 [同名过程记录](2026-12-08-glyph-atlas-gpu.log.md)。

> **现状（2026-12-13）**：B0/B1a/B2 全部落地，图集页、装箱、淘汰与**子矩形增量上传**都在
> （`cpp/core/visual/GlyphAtlas.{h,cpp}` + `cpp/core/visual/backend/sdlgpu/SdlGpu.h` 的
> `UpdateMirror`/`UploadRect`，提交 `dfe85f12`/`e299646a`/`c6eca558`/`6f8b4c00`）。
> 页尺寸自 t41 起是"小页起步 + 按需整合"，盈亏点从 ~1400 字形降到 **~30–50 字形**；
> G10 的结论是默认值翻为开，**已由 `55cc9800` 执行**（两个后端都开，`KRKR2_GLYPH_ATLAS=0`
> 是逃生口；GPU-only 决定后只剩 `hardware` 一个后端，软件侧数字只作历史对比）。本页留在 `proposed/` 只剩两件事：真实游戏里的采帧（1300 字形 × 3 字号仍只有
> 单测）与"一次跳到目标档"的收敛估计（继续压 4 字形场景那 1KB）。

"文字上 GPU"在本仓库只指**字形覆盖率位图与颜色/透明度的合成**在 GPU 完成：FreeType 光栅化、模糊、
下划线、预渲染字体取出仍留在 CPU（取舍见 [macOS GPU 稳定化（archived）](../../archived/architecture/2026-12-09-macos-gpu-stability.md)）。
本文先按代码与实测纠正任务描述里的两处偏差，再给出字形图集的键、淘汰、装箱、逐值一致性与回退设计。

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
