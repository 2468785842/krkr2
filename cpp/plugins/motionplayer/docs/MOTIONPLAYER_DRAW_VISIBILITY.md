# MotionPlayer 立绘不可见问题排查

> **关联代码：** `PlayerRenderItems.cpp`（渲染项收集）、`PlayerRenderTargets.cpp`（画布与调试红块）、`PlayerDrawDispatch.cpp`（绘制入口）  
> **架构说明：** [`MOTIONPLAYER_ARCHITECTURE.md`](MOTIONPLAYER_ARCHITECTURE.md)  
> **文档索引：** [`README.md`](README.md)  
> **API：** [`MOTIONPLAYER_API_GUIDE.md`](MOTIONPLAYER_API_GUIDE.md)  
> **位置/仿射偏差（TVP vs OpenGL）：** [`MOTIONPLAYER_TVP_COORDINATES.md`](MOTIONPLAYER_TVP_COORDINATES.md)  
> **编译 / 启动 / 日志 / 单测：** [`MOTIONPLAYER_RENDER_TEST.md`](MOTIONPLAYER_RENDER_TEST.md)

**调试开关现状：全部是环境变量，不是编译宏。** 本仓库 `cpp/plugins/motionplayer/`
只识别下列 `getenv` 开关（无 `EMOTE_DRAW_DEBUG` 之类编译期宏）：

| 变量 | 作用 |
|---|---|
| `KRKR2_MOTION_DEBUG_RECT=1` | 详细日志 + **向 Layer 主图像写红块**（见 §2.7.2 警告） |
| `KRKR2_MOTION_DISABLE_CHILD_MERGE=1` | 关闭子 motion 合并，复现 2026-12-04 之前的旧行为 |
| `KRKR2_MOTION_DUMP_PARAMS=1` | 转储参数表 |
| `KRKR2_MOTION_SKIP_SRC=src/a,src/b` | 诊断：按 source 前缀丢弃渲染项（进程内解析一次，prepare 每轮快照，逐 item 只判一个预计算 bool） |
| `KRKR2_MOTION_PROFILE=1` | 记录每帧 progress 毫秒分布（Tracy 构建用） |
| `KRKR2_MOTION_SLA_CACHE=0` | 关闭精确 SLA 图层复制缓存（默认开；用于同二进制 A/B 与失效排查） |
| `KRKR2_MOTION_SLA_DIRECT_MASK=0` | 关闭单个遮罩完全覆盖目标时的直接裁剪，恢复临时层累加 |
| `KRKR2_MOTION_SLA_MASK_CACHE=0` | 关闭默认启用的精确 SLA 遮罩结果缓存，每次都重新裁剪 |
| `KRKR2_MOTION_SELECTION_CACHE=0` | 关闭 E-mote 节点选帧时间区间缓存，每次重扫帧列表 |
| `KRKR2_MOTION_TIMELINE_CACHE=0` | 保留选帧区间，关闭两槽与比例未变时的局部结果复用 |
| `KRKR2_MOTION_PARALLEL_GRID=0` | 关闭独立曲面/形状网格的 `ForRanges` 并行生成，恢复串行 |
| `KRKR2_MOTION_LINEAR=1` | 位图拉伸强制走线性插值（`stFastLinear`），用于最近邻 A/B |
| `KRKR2_MOTION_TRACE_TL=1` | 时间线 play/stop/blend/fadeOut 的调用序列 |
| `KRKR2_MOTION_TRACE_ANIM=1` | `animating` 判定的来源与当前播放集合 |
| `KRKR2_MOTION_TRACE_NODES=a,b` | 指定节点的 tick/角度/坐标，每 30 次 layer 更新一次 |
| `KRKR2_MOTION_TRACE_TLST=1` | 时间线通道状态与参数表，每 30 次 layer 更新一次 |
| `KRKR2_MOTION_TRACE_FIRST=n` | 每个 player 前 n 帧的根变换、drawAffine 与全节点角度 |

旧版本本文描述的 `EMOTE_DRAW_DEBUG` / `EMOTE_DRAW_DEBUG_CENTER` /
`EMOTE_DRAW_DEBUG_SOLID` 编译宏，以及 `EmoteDrawDebug.h`、`EmoteDrawDbg` 日志标签，
**在本仓库中都不存在**（`cpp/` 与 `tests/` 均 0 命中）。它们属于上游 sdl3 参考实现
（工作区 `out/upstream/krkrsdl3/plugins/emoteplayer/`），不要按本文旧版去改 CMake。

---

## 1. 现象分层

| 现象 | 说明 |
|------|------|
| **红块/调试矩形可见** | `draw()` → Layer `MainImage` → 屏幕合成正常 |
| **立绘不可见** | 问题在 Emote **离屏位图内容**、**贴回 Layer 后仍透明**（含 `hda` 误用 §8）、或 **在屏外** |
| **日志无 error** | `readIconTobuffer`、`_currmotion`、`progress` 均正常时，常见原因为 **静默裁剪** 或 **目标 alpha 未写入**（无 SDL_Log） |

绘制路径：

```
frameProgress / progress  →  节点树求值，构建渲染项（矩阵 + opa）
draw()                    →  解析目标 Layer 画布尺寸（queryLayerCanvasSize，
                              取不到才回退 activeMotion 尺寸）
                          →  收集 preparedRenderItems（含子 motion 合并）
                          →  逐顶点应用 drawAffineMatrix 后提交绘制
```

红块若画在 **Layer 上**（绕过离屏），则会出现「有红块、无人」。

---

## 2. 已知的「无日志」原因

### 2.1 progress / draw 的 lim 不一致（高优先级）

| 阶段 | `lim` 来源 |
|------|------------|
| `progress` | 沿树传递；`blank/1830:1800:…` 等可使子节点 `lim` 远大于 `screenSize` |
| 绘制 | 目标 Layer 尺寸（`queryLayerCanvasSize`），失败才回退 `activeMotion` 尺寸 |

建树时 `glm::ortho` 可能按 **大 lim** 写入 `renderMethod.matTrans`；绘制时 `clipToLayerPoint` 按 **画布尺寸** 映射像素。三角形可能落在离屏外，剪裁为空时直接 return。

**调试：** 开 `KRKR2_MOTION_DEBUG_RECT=1` 后日志会打印画布尺寸与裁剪拒绝原因。

### 2.2 贴片被 clip / 非有限坐标跳过

`PlayerRenderExecute.cpp` / `PlayerRenderItems.cpp` 的绘制路径在以下情况跳过：

- `opa <= 0`
- 三角形非有限（NaN/Inf）
- 与目标 clip 无交
- `renderMethod` 层数超限 → 原有 `render failed` 日志

### 2.3 `renderMethod` 为空（未 progress 或类型判定失败）

绘制要求 `renderMethod.size() >= 1`。若本帧未 `progress`，或节点 `isNeedDraw == false`，该节点不产生渲染项。

### 2.4 父层 `type == 2` 的 demux 分支无 projection

矩阵栈在上一项为 `type == 2` 时使用 `demuxMat * model`，**不**再乘 `projection`。与 `lim` 不匹配时矩阵可能错误，三角形飞出视口（仍可能无 error 日志）。

### 2.5 透明度连乘为 0

`totalOpa` 为整条 `renderMethod` 的 `opa` 连乘。任一层接近 0 则该贴片被跳过。

### 2.6 脚本仿射 / 缩放

`AffineSourceMotion.tjs` 每帧：

- `setScale(_emotescale * … * (100/resolutionx))` — `resolutionx` 过大 → 缩到不可见  
- `setDrawAffineTranslateMatrix(a,c,b,d,tx,ty)` — 2×2 行列式 ≈ 0 → 网格退化  

**调试日志：** `playerScale`、`affineDet2x2`；`HINT` 在 det/scale 异常时打印。

**位置「差很多」：** 优先查 [`MOTIONPLAYER_TVP_COORDINATES.md`](MOTIONPLAYER_TVP_COORDINATES.md) 与
[MATRIX_PIPELINE §4.2](MOTIONPLAYER_MATRIX_PIPELINE.md) — 本仓库的典型成因是
`drawAffineMatrix` 的取逆方式（只逆 2×2 线性部分、平移保留），或把 Layer 仿射
重复乘进顶点变换，导致 `tri` 飞出数千像素。

### 2.7 仅 layout / motion 节点入栈，无 icon 绘制

`drawToBitmap` 只绘制 `isIcon == true` 的叶子；`motion/…` 引用走子 `emotemotion`。若子树未展开到 icon，计数上 `iconTry=0`。

### 2.7.1 `draw()` 直接抛异常（结构源被当文件）
`blank/32:32:16:16` 这类结构源带参数冒号，若被交给 `TVPGetPlacedPath`，引擎会把
`blank/32` 当介质名并抛 `Not supported media type`，异常从 `player.draw()` 冒到脚本，
本轮渲染整帧中断——镜头、日志里只有一条 `affinesourcemotion.tjs` 脚本异常，
看不出是“没画”还是“画了但透明”。2026-12-03 修复后结构源不再进入存储解析，
判定见 `PlayerInternal.h` 的 `isStructuralSource()`，细节与复现见
[`MOTIONPLAYER_TEXTURE_WORLD_COORDS.md`](MOTIONPLAYER_TEXTURE_WORLD_COORDS.md) §3.3。

### 2.7.2 E-mote 子 motion 未合并 → 全部渲染项被裁剪

`全体構造` 这类父 motion 只有结构节点，图标都在 `motion/body_parts/…`、
`motion/head_parts/…` 引用的子 Player 里。`PlayerRenderItems.cpp` 曾对
`isEmoteLikeMotion()` 为真的 PSB 跳过 `nodeType == 3` **与 `nodeType == 4`（粒子）**
子项的合并，结果是渲染列表里 0 个图标项、所有 paintBox 都是 `[1,1,-1,-1]`，
`computeAccurateSlaClip` 逐项判空，一条子层都不创建。2026-12-04 起
合并改为**默认执行**（仅 `_preview` 跳过），可用 `KRKR2_MOTION_DISABLE_CHILD_MERGE`
复现旧行为。细节见
[`.agents/notes/implemented/bug-fix/2026-12-04-motionplayer-child-motion-merge.md`](../../../../.agents/notes/implemented/bug-fix/2026-12-04-motionplayer-child-motion-merge.md)。

> ⚠️ **`KRKR2_MOTION_DEBUG_RECT` 不只是日志。** 除打印路由、渲染项统计、裁剪拒绝原因
> 和源缺失键之外，它还会**向目标 Layer 的主图像写入一块不透明红色方块**：
> `PlayerRenderTargets.cpp:34-68` 的 `paintDebugRectIfRequested` 取
> `GetMainImagePixelBufferForWrite()`，按 4 字节 BGRA 写
> `min(240,w) × min(240,h)` 个像素并 `Update(false)`；调用点在 `:1340`、`:1627`。
> 用于截图对比或 A/B 时必须关闭，否则红块本身会污染画面，也会掩盖「是否真的画了东西」。
> 该函数按 `row[x*4 + 0..3]` 写死 4 字节像素布局，非 BGRA 后端未经验证。

### 2.8 其它（解析层已排除后）

- `transformOrder` 未实现 → 姿态错误，不一定出屏  
- `zcc`/`ccc` 曲线未参与插值 → 变形错误，少见整人消失  
- Stencil 依赖 `maskLayer`，当前实现常传 `nullptr`，个别资源可能异常  

---

## 3. 调试手段（本仓库实际可用的）

### 3.1 开关

**全部是运行时环境变量，无需重新编译。** 本仓库的诊断开关如下（另有
`KRKR2_MOTION_PROFILE` / `KRKR2_MOTION_LINEAR` 两个 A/B 专用）：

| 变量 | 作用 | 落点 |
|---|---|---|
| `KRKR2_MOTION_DEBUG_RECT=1` | 详细路由/渲染项/裁剪日志，**并在 Layer 主图像上画 240×240 红块** | `PlayerRenderTargets.cpp:34-68` |
| `KRKR2_MOTION_DISABLE_CHILD_MERGE=1` | 关闭 `nodeType` 3/4 子 motion 合并，用于复现旧行为 A/B | `PlayerRenderItems.cpp:549-564` |
| `KRKR2_MOTION_DUMP_PARAMS=1` | 转储参数表条目 | 参数加载路径 |
| `KRKR2_MOTION_SKIP_SRC=src/a,src/b` | 按 source 前缀丢弃渲染项，用于把补丁归因到具体图层（如 `src/#custom`） | `PlayerRenderTargets.cpp:247-300`、prepare 循环前快照 `:1052` |
| `KRKR2_MOTION_SLA_CACHE=0` | 关闭精确 SLA 图层复制缓存（默认开），用于同二进制 A/B | `PlayerRenderTargets.cpp` `renderAccurateSla` |
| `KRKR2_MOTION_SLA_DIRECT_MASK=0` | 强制走临时层累加，用于直接裁剪对拍 | `PlayerRenderTargets.cpp` `renderAccurateSla` |
| `KRKR2_MOTION_SLA_MASK_CACHE=0` | 关闭遮罩结果复用；直接裁剪开关独立生效 | `PlayerRenderTargets.cpp` `renderAccurateSla` |
| `KRKR2_MOTION_SELECTION_CACHE=0` | 关闭节点选帧区间缓存 | `PlayerUpdateLayerEval.cpp` `selectEmoteNodeFrames` |
| `KRKR2_MOTION_TIMELINE_CACHE=0` | 关闭局部时间线结果复用 | `PlayerUpdateLayerEval.cpp` `reuseTimelineState` |
| `KRKR2_MOTION_PARALLEL_GRID=0` | 关闭曲面/形状网格并行生成 | `PlayerUpdateGeometry.cpp` `updateEmoteSurfaceGeometry` |
| `KRKR2_MOTION_TRACE_TL=1` | 时间线 play / stop / blend / fadeOut 的 label、flags 与播放集合前后值 | `PlayerTimeline.cpp:232,293,371,418`、`EmotePlayer.cpp:695` |
| `KRKR2_MOTION_TRACE_ANIM=1` | `animating` 为何为真/假：tween、controls、主/差异时间线，每 60 次采样一条 | `PlayerCore.cpp:233` |
| `KRKR2_MOTION_TRACE_NODES=a,b` | 指定层名的 tick、角度、坐标，每 30 次 layer 更新一条 | `PlayerUpdateLayers.cpp:88-142` |
| `KRKR2_MOTION_TRACE_TLST=1` | 时间线通道状态、非默认状态与参数表，按 player 分组，每 30 次一条 | `PlayerUpdateLayers.cpp:144-248` |
| `KRKR2_MOTION_TRACE_FIRST=n` | 每个 player 前 n 帧的根变换、drawAffine、参数表与全节点角度 | `PlayerUpdateLayers.cpp:250-306` |

日志走 `G_PluginLog`（spdlog），统一带 `motion=` 前缀或动作标记（如
`draw.renderToCanvas`、`setDrawAffine`、`0x6D4F14` 这类上游地址标记），
用 `0x` 地址串可快速定位到对应函数。

> ⚠️ 开 `KRKR2_MOTION_DEBUG_RECT` 做截图或 A/B 前务必关闭：红块会污染画面，
> 也会掩盖「是否真的画了东西」的判断（详见 §2.7.2）。

### 3.2 该看什么

| 现象 | 先查 |
|---|---|
| 完全没画出来 | `PlayerRenderItems.cpp` 的渲染项数量；`preparedRenderItems` 是否为空 → 见 §2.7.2 子 motion 合并 |
| 渲染项有但被裁光 | paintBox 是否为 `[1,1,-1,-1]`；`computeAccurateSlaClip` 的逐项判空 |
| 立绘过大/过小、头部出框 | `drawAffineMatrix` 的取逆方式（`PlayerDrawDispatch.cpp:61-77`），见 [MATRIX_PIPELINE §4.2](MOTIONPLAYER_MATRIX_PIPELINE.md) |
| 五官缺失 | 参数表来源 clip（[HEAD_FACE_FIX §2.4](MOTIONPLAYER_HEAD_FACE_FIX.md)）、`motion/face_parts/*` 子节点 `parameterize` 越界 |
| 五官/身体整体漂移 | 参数表是否误取 `頭部変形基礎`（15 条）而非 active clip（9 条） |
| 透明底上什么都不显示 | `AffineBlt` 的 `hda` 参数；`Fill(0)` 后须 `hda=false` |
| 脚本侧静默异常 | `AffineSourceMotion.drawAffine` 日志；结构源被当文件名 → 见 §2.7 与 [TEXTURE_WORLD_COORDS §3.3](MOTIONPLAYER_TEXTURE_WORLD_COORDS.md) |

### 3.3 上游 `EmoteDrawDbg` 日志（仅作对照）

上游 sdl3 参考实现（工作区 `out/upstream/krkrsdl3/plugins/emoteplayer/`）有一套
`EmoteDrawDbg summary` / `sampleIcon` / `HINT` 日志与若干 `EMOTE_DRAW_DEBUG*` 编译宏。
**这些在本仓库不存在**，无法照搬其字段名去 grep 日志。若需要同等观测，请在
`PlayerRenderItems.cpp` / `PlayerRenderTargets.cpp` 现有 `G_PluginLog` 调用处临时增补，
或在 `KRKR2_MOTION_DEBUG_RECT` 分支里扩展输出。
---

## 4. 历史日志样例（上游 sdl3，2026-06-01）

> ⚠️ **本节的 `EmoteDrawDbg` 输出来自上游 sdl3 参考实现的调试构建，本仓库不会产生这些
> 日志标签**（见 §3.3）。保留它是为了说明「矩阵重复叠乘会把顶点甩出离屏区域」这一
> 历史诊断结论；在当前仓库复现同类问题时，请用 §3.1 的环境变量与 `G_PluginLog` 观测。

典型「有人尝试画、离屏仍空」（**2026-06-08 前**：Layer 仿射误入 tess）：

```
EmoteDrawDbg summary: offscreen=800x1080 layer=1280x720 drawLim=800x1080 limMismatch=1
  alphaSamples~=0 iconTry=31 iconDrawn=31
EmoteDrawDbg sampleIcon[■後髪]: surf=8 totalOpa=1.0
  tri=(-9311.7,8318.4)(-9212.9,8305.2)(-9312.1,8200.1) inOffscreen=0
```

| 线索 | 解读 |
|------|------|
| `surf=14` | `renderMethod` 约 14 层；`evaluatePatchPosition` 若叠乘全栈会把顶点甩出 800×1080 |
| `tri` 大量负坐标或 `x>800` | 矩阵重复变换或 ortho 按子树大 `lim` 建树 |
| `totalOpa=1` 仍 `alphaSamples~=0` | 多半在离屏外被 clip；或 GPU 离屏 `GetScanLine` 读不到 |
| `progressLimMax=0`（旧版） | `draw` 开始时 `reset()` 抹掉同帧 `progress` 统计；已改为跨 `progress`→`draw` 保留 |

**与上游 `out/upstream/krkrsdl3/plugins/emoteplayer/emotefile.cpp` 对齐的修复：**

1. **progress**：`glm::ortho(-lim.originX, lim.width - lim.originX, …)`，用当前 progress 的 `lim`，**不要** `limToScreen` / `screenLim` 乘到矩阵上。  
2. **demux（父 type==2）**：`emt.matTrans = demuxMat * model`，**不加** `projection`（SDL3 第 1696 行）。  
3. **draw**：全栈 `surfaceCount` + `evaluatePatchPosition` 层间 UV 交换，**不要**折叠成 `surf=1`。  
4. **clipToLayerPoint**：`lim` = 目标 Layer 的画布尺寸（`queryLayerCanvasSize`，取不到才回退 `activeMotion` 尺寸），对应上游 `glViewport(0,0,lim.width,lim.height)`。
5. **矩阵顺序**（2026-06-01 修正）：`patchTransforms[i] = renderMethod[surfaceCount-1-i]`，与上游 SDL3 逆序一致。

6. **projection**（2026-06-08）：icon 须 `ortho(progress lim)`，**勿**强制 `ortho(screenSize)`；clip 用画布尺寸。后者会使 layout 世界坐标与投影尺子不一致，包围盒远小于源图且 `tri` 飞出 ±5000。

`limMismatch` 属正常现象；NDC 与 `clipToLayerPoint(画布)` 独立，与 progress `lim` 可不同。

**错误尝试（已回退）：** `limToScreen` 叠在矩阵上；`projectionLimForDraw` 强制 drawViewport 作 ortho。

复测期望：`tri` 进入 `[0,800)×[0,1080)`，`alphaSamples~` > 0；`surf` 可能 >1（与 SDL3 相同）。

---

## 5. 建议修复方向（其它仍不可见场景）

1. **脚本隔离：** `setScale(1)`、固定 `setCoord`、暂时禁用 `setDrawAffineTranslateMatrix`。  
2. **矩阵 / lim：** §2.1、矩阵栈顺序、`progress` 的 ortho 与上游一致（§4）。  
3. **合成路径：** 确认有非透明像素后，查 Layer 透明度与 `AffineBlt` 的 `hda`。  
4. **TODO API：** `setTimelineBlendRatio` / `startWind` 未实现，影响表情/风，一般不是整人消失主因。

---

## 6. 相关文件

| 文件 | 作用 |
|------|------|
| `PlayerDrawDispatch.cpp` | 绘制入口、`drawAffineMatrix` 取逆、日志 |
| `PlayerRenderItems.cpp` | `prepareRenderItems`、子 motion 合并、逐顶点应用仿射 |
| `PlayerRenderTargets.cpp` | 画布尺寸、SLA 子层、**调试红块**（`KRKR2_MOTION_DEBUG_RECT`） |
| `PlayerRenderExecute.cpp` | 实际提交绘制 |
| `PrivateMotionGLL.cpp` | SLA 私有 Layer、`SetSize` |
| `data/system/AffineSourceMotion.tjs` | `setScale` / 仿射 / `progress`+`draw` 调用顺序 |

> 旧版本文在此表列出的 `emoteplayerclass.cpp`、`EmoteNode.cpp`、`EmoteTVPRenderer.cpp`、
> `EmoteDrawDebug.cpp` 属上游 sdl3 参考实现，本仓库不存在。

---

## 7. 维护

- 问题类型或日志字段变化时，同步更新本文与 `MOTIONPLAYER_ARCHITECTURE.md` §8。  
- 本仓库无编译期调试宏；排查结束记得清除 `KRKR2_MOTION_DEBUG_RECT` 等环境变量。

---

## 8. 结案总结（NEKOPARA macOS，2026-06-01）

### 8.1 最终根因（一行代码语义）

绘制路径在透明底（`Fill(0)`）上调用 `AffineBlt` 时若使用 **`hda=true`**，就会出现这个现象。

TVP 中 `hda` = **hold destination alpha**（保留目标 alpha）。`bmCopy` + `opa=255` + `hda=true` 走 `TVPCopyColor`，只拷贝 RGB，**不覆盖目标 alpha**（`cpp/core/visual/render/blend/blend_functor_c.h` 的 `color_copy_functor`：`d & 0xff000000` + `s & 0x00ffffff`）。

因此：解码与 GPU 贴图均正常，仿射也执行了，但 MainImage/离屏在 `Fill(0)` 后 alpha 仍为 0，Layer 合成时整层仍透明。

**正确写法**（与引擎 Layer 一致）：

```cpp
// tTJSNI_BaseLayer::AffineCopy，DrawFace == dfAlpha
MainImage->AffineBlt(..., bmCopy, 255, &updaterect, false, ...);
```

修复：所有 Emote 路径 `AffineBlt` 及缩放合成改为 **`hda=false`**。

**透明叠盖（2026-06-01）：** icon 默认须 **`bmAlpha` + `hda=false`**（按源像素 alpha 合成）。勿把 `bmAlpha` 改成 `bmCopy`：`ConstAlphaBlend` 只用恒定 `opa`，透明区 RGB 仍会盖住下层。SDL 用 `GL_BLEND`+深度缓冲，TVP 靠 **Z 排序 + `bmAlpha`** 近似。

### 8.2 决定性日志（修复前）

CENTER 模式 + 红条探针下：

```
sampleIcon[■髪揺れ_後髪]: dataAlpha~=1298 texAlpha~=1298
summary: iconTry=26 iconDrawn=26 alphaSamples~=40
```

| 指标 | 含义 |
|------|------|
| `dataAlpha~` / `texAlpha~` > 0 | `readIconTobuffer` + `uploadSourceTextureFromData` **无问题**（非 psbfile / seed） |
| `iconDrawn` > 0 | `AffineBlt` **被调用** |
| `alphaSamples~` ≈ 40 | 帧缓冲上几乎仍透明（红条 + 极少噪点），指向 **blit 未写目标 alpha** |

改 `hda=false` 后，CENTER 网格立绘与 `alphaSamples~` 均正常。

### 8.3 排查过程中仍有效的改动（非根因，但应对齐 SDL3）

| 改动 | 作用 |
|------|------|
| `patchTransforms[i]=renderMethod[n-1-i]` | 与 SDL3 uniform 逆序一致，三角落在离屏内 |
| 单 icon `AffineBlt` 用 **triClip** 非整层 `targetClip` | 避免每 icon 全屏 `warpPerspective` 卡死 |
| `progress` 内 `readIconTobuffer` 后 **立即** `uploadSourceTextureFromData` | 与 SDL3 `glTexImage2D` 时机一致 |
| macOS `colorType==0` **BGRA 直传** `Update(data)` | 与 SDL3 Apple `GL_BGRA` 一致 |
| `EMOTE_DRAW_DEBUG_CENTER` + 红条 + `dataAlpha~`/`texAlpha~` | **隔离矩阵**，证明贴图链路 OK，把怀疑从 PSB 转到 TVP blit |

**明确未改 / 不应改：** `psbfile`、默认 decrypt seed 重试、调色板 `palbuff + coloridx * 4`（保持与 SDL3 `palbuff + coloridx` 一致）。

### 8.4 弯路与误判（避免重演）

| 误判 | 事实 |
|------|------|
| 「`hda=true` 才能写入 alpha」 | **相反**；`hda=true` 在透明底上会 **保留** alpha=0 |
| 「`else` 分支从未进 → 上传路径错了」 | `colorType` 恒为 0，应走 BGRA 分支；`else` 是 RGBA |
| 「`dataAlpha~=0` → 解码失败」 | 曾按遍历 **第一个** icon 采样；该节点当帧可为空，与全局解码无关 |
| 长时间怀疑 psbfile / seed | 用户约束下已排除；`texAlpha~>0` 后应 **立即** 查 TVP `AffineBlt` 参数 |

根因本质是 **未对照 `LayerIntf.cpp` 的 `AffineCopy(dfAlpha)`**，而不是 PSB 或矩阵 alone。调试框架的价值在于把问题收敛到「贴图有、屏上无」；最后一跳应对照 TVP 文档/引擎既有 Layer 路径。

### 8.5 验证通过后

本仓库没有编译期调试宏，验证完把环境变量去掉即可：

```bash
unset KRKR2_MOTION_DEBUG_RECT      # 否则红块会留在画面上
```

若位置仍偏，再查 §2.1 的 lim 与脚本仿射，与本次透明底 bug 无关。

### 8.6 Bezier 网格与 TVP 软件渲染（卡死 / OpenCV）

**栈：** `meshCopyToBitmap` → `AffineBlt` → `OperateTriangles` → `cv::warpPerspective`（`RenderManager.cpp` ~3700）。

**原因：**

- SDL3 用 **GPU tessellation** 一次绘制；TVP 路径对每个 mesh cell 做 **2 次** `AffineBlt`，非轴对齐四边形走 **OpenCV 透视**。一帧数十 icon × 每 icon 数十 cell → **数千次 warp**，macOS 上表现为卡死或 NEON 内崩溃。
- 与 §8.6 旧述 `triClip`/`destrect` 不一致、退化三角等问题叠加时更易崩。

**当前策略（`PlayerRenderExecute.cpp` / `PlayerRenderItems.cpp`）：**

- 默认 **`kEnableCpuBezierMesh = false`**：有 `controlPts` 的变形仍经 **`evaluatePatchPosition` 全栈** 算三角顶点，但只打 **1 次** `affineTargetTriangle` 仿射（与无 mesh 的 icon 相同次数级）。
- 内部细分网格代码保留，仅当显式改 `kEnableCpuBezierMesh` 为 `true` 时启用（调试用，生产勿开）。

**代价：** 强弯曲部位可能略逊于 SDL3 网格；换稳定与可玩性。若将来接 GPU 或 `InternalAffineBlt` 批量路径，可再开 mesh。
