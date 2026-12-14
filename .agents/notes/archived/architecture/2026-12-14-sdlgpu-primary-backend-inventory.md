# SDL_GPU 唯一主后端：架构盘点与迁移清单（迁移前快照，已归档）

Status: archived（盘点完成；GPU-only 迁移已落地，保留为迁移前快照）

> 2026-12-14：用户确认 GPU-only 决定，见
> [GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)；迁移已于 2026-12-15 由 t4/t22 复验落地。
> 本页 P1 原写"软件仅显式回退"，按决定改为删除 `--renderer`/`Renderer::Software` 与软件后端
> 注册；其余盘点事实是迁移前基线（t19 数字），只作历史。

盘点身份：`HEAD c697b72` + dirty 工作树；运行身份取自 t19：`krkr2` sha256
`5c6c6641d44ef59c…`（44934376 字节、Release、full scope、macOS 26.5.1、SDL3 3.4.8、Mac15,12 / M3）。
计数场景 `nekopara-vol0`（10 步、seed 0、`hash_mac`、`--purge-savedata`），取自四档探针（六开关显式）；
口径与逐阶段证据见 [GPU 权威契约](2026-12-13-gpu-authority-contract.md) 与
[过程记录](2026-12-13-gpu-authority-contract.log.md)。本轮 t1 复跑的基线（`071a2873…`、46937/549300）与最终 GPU-only 基线（`1fbe29ad…`）见
[GPU 唯一渲染后端：决定与落地结果](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)；本页数字保留为盘点时的 t19 快照。

## 0. 结论摘要

- **渲染后端只剩两个注册**：`software`（`RenderManager.cpp:5189`）与 `hardware`
  （`SdlGpuRenderManager.cpp:3278`）；`environ/` 下没有 ogl/cocos 宿主。**OGL 渲染后端已移除**。
- **但 OGL 残留没清完**：`core_visual_module` 仍在链接 GL/GLEW/GLES（`visual/CMakeLists.txt:101-113`），
  `visual/gl/` 与 `visual/ogl/` 仍参与编译，另有三处死接口（`GLHost.h`、`TVPGetOpenGLInfo`、
  `OpenGLFrame`）。"项目 CMake 无 OpenGL"这个已知前提**不成立**（§1）。
- 默认仍是软件渲染（`RenderSettings.h:9`）；即使硬件档也仍是"软件合成 + GPU 呈现"：默认档
  `[gpu-fallback] notHybrid=89154`（方法级全是 `Copy`）、FillARGB 回读 14744、整层回读 14756、
  `readbackKB` 549917。这些就是"CPU 冒充 GPU / 不必要回读"的清单（§2）。
- 迁移顺序为**六批**（§3.5，覆盖 §4 的 P1–P5）；其中 P3 必须与"传输批量化"合并做，否则耗时拿不回来（默认档 `durationS`
  34.42/34.63 vs 改前 32.71，见[契约](2026-12-13-gpu-authority-contract.md)的「下一轮范围」）。

## 1. 现有后端与残留

| 位置 | 内容 | 编译/链接 | 结论 |
|---|---|---|---|
| `visual/RenderManager.cpp:5189` | `software` 管理器注册 | 编译 | 删除中（GPU-only 决定；不再作为可选后端） |
| `environ/sdl3/SdlGpuRenderManager.cpp:3278` | `hardware` 管理器注册 | 编译 | 唯一 GPU 后端 |
| `environ/` | 窗口宿主在 `sdl3/`，无窗口宿主在 `headless/`；无 ogl/cocos 目录 | 编译 | 无旧宿主 |
| `visual/ogl/` | `astcrt`、`etcpak`、`pvrtc`、`imagepacker`（纹理压缩/打包）+ `ogl_common.h`、`pvr.h` | 四个 `.cpp` 在 `visual/CMakeLists.txt:46-49` 编译；`ogl/` 是 include 目录（`:70`）；不 include GL | 目录名是历史，**代码不是 GL** |
| `visual/ogl/ogl_common.h` | GL 头聚合（`:14` `GL/glew.h`、`:24-34` 各平台 GL/GLES） | 无源码 include（唯一提及是 `PrivateMotionGLL.cpp:22` 的"已删除 include"注释） | 死头 |
| `visual/gl/` | `blend_function`、`ResampleImage`、`WeightFunctor` | `visual/CMakeLists.txt:42-44` 编译；无 GL include | CPU 像素实现（历史命名）；`blend_functor_c.h` 是着色器 oracle |
| `visual/GLHost.h` | `krkr::glhost` 接口声明 | 无实现、无调用 | 死接口 |
| `visual/RenderCapabilities.h:7` | `TVPGetOpenGLInfo()` 声明 | 无定义、无调用 | 死声明 |
| `visual/TexturePresentation.h:31/46` | `OpenGLFrame` 仍在 `TextureFrame` variant 里 | 编译 | 死分支（无生产者/消费者） |
| `visual/CMakeLists.txt:101-113` | GL 链接：Android `GLESv2 EGL`（`:102`）、iOS `OpenGLES`（`:104`）、其余 `GLEW`+`OpenGL::GL`（`:108-112`） | **链接** | P5 清理目标 |
| `impl/BasicDrawDevice.cpp`、`PassThroughDrawDevice.cpp`、`TVPScreen.cpp`（`:52`/`:61-62`） | 旧 draw-device 层；脚本仍注册 `BasicDrawDevice`/`PassThroughDrawDevice`（`ScriptMgnIntf.cpp:560-567`） | 编译 | 非 GL；属于 TJS 可见面，**不动** |

**GL 调用实况**：`cpp/` 全树 0 处真实 GL 调用（正则 `\bgl[A-Z]\w*\(` 的唯一命中是
`movie/ffmpeg/BaseRenderer.h:162` 的注释），也没有 `SDL_GL_*`。

**结论**：OGL **渲染后端**已移除（无 `RenderManager_ogl`、只有两个注册、无 GL 调用）；但 **GL 链接、
`gl/`+`ogl/` 编译单元、三处死接口仍在**。P5 以"删链接 + 删死接口 + 目录改名"收尾。

## 2. CPU 冒充 GPU / 不必要回读的现存路径

| # | 路径 | 行号 | 实测（默认档，nekopara-vol0） |
|---|---|---|---|
| 1 | 默认渲染器就是软件 | `environ/settings/RenderSettings.h:9` | `renderer=Software` |
| 2 | `KRKR2_GPU_COPY` 默认关 + Fill/Copy 门 | `SdlGpuRenderManager.cpp:410`、`:1359-1364` | `[gpu-fallback] notHybrid=89154`，方法级 `Copy=89154` |
| 3 | FillARGB 不能当纯覆写 → 每笔物化目标 | `SdlGpuRenderManager.cpp:1669`（`IsPureOverwrite`，FillARGB 排除理由在上方注释）、`HybridTexture::BeginCpuWrite`（`SdlGpu.cpp:1673`） | FillARGB 回读 14744 次 |
| 4 | 整层回读 | `HybridTexture::EnsureCpu`（`SdlGpu.cpp:1944`）→ `SyncToSoftware`（`:2013`） | 整层回读 14756 次 |
| 5 | 整层回读字节 | 同上 | `readbackKB=549917` |
| 6 | 括号外扫描线写 → 整层物化 + 整层标脏 | `HybridTexture::GetScanLineForWrite`（`SdlGpu.cpp:1600-1620`） | 插件直写安全网（未单列计数） |
| 7 | `Independ()` / `SetSize(keepimage)` 整幅 CPU 拷贝 | `LayerBitmapImpl.cpp:692/703/1636`；`KRKR2_GPU_RESIZE_COPY` 默认关（`SdlGpuRenderManager.cpp:439`） | 翻转档 136394 次 / 30GB；默认档 `Independ` 14769 次 |
| 8 | 呈现兜底整幅上传 | `SdlHost.cpp:1480`（调用 `:934`）、`SdlGpu.cpp:5362` | **无计数**；命中条件=无 GPU 副本/跨设备/软件后端 |
| 9 | 每次传输一笔（未批量） | `Texture::UploadRect`（`SdlGpu.cpp:808`）/`DownloadRect`（`:882`） | `uploads 18576`、`readbacks 46988`、`uploadBytes 901MB` |
| 10 | 无头每帧软件帧 | `HeadlessHost` → `GetSoftwarePresentationFrame` | 已定决策 3：无头不是性能口径，**不改** |
| 11 | 9-patch 走 CPU 分支 | `LayerBitmapIntf.cpp:1172` | 两条 Copy9Patch 用例在本机 SKIP（`bad_alloc`） |

`IsSoftware()` 仍转发软件管理器（`SdlGpuRenderManager.cpp:581`）是**语义上的 CPU 权威**，G7 已定论
"值不翻"；它不是"骗"，但迁移后必须让"后端自报"与"实际执行"一致（P4）。

## 3. 未接管算子清单（按族）

| 族/方法 | 现状 | 难度 | 语义风险 | 新着色器 |
|---|---|---|---|---|
| Fill/Copy 族 13 名（`Copy`/`CopyColor`/`AlphaBlend`/`AdditiveAlphaBlend`/`Add`/`Darken`/`Lighten` + `FillARGB`/`FillColor`/`FillMask`/`ConstColorAlphaBlend{,_d,_a}`） | 默认档被 `:1359` 门挡、不接管也不计数；`GPU_AUTHORITY=1` 后接管 | 低 | 目标物化（t12 的 57 px 回归） | 无（`gpu_fill.frag`/`gpu_blend2.frag` 已有） |
| `Ps*` 16 + 双采样 33 族 | 翻转档已接管，逐位对拍 | 低 | 逐位公式已对拍 | 无 |
| `FillARGB` | 默认档 14744 次回退；翻转档接管 | 低-中 | 软件 `Fill` 先 `Independ()` 整幅拷贝，跳过物化会陈旧 | 无 |
| `RemoveConstOpacity` | 矩形已接管（`gpu_filter.frag`）；warp/任意几何上回退（tslm 6 次 `geometry`） | 中 | alpha-only；声明矩形外写 | warp 段需要 |
| `BoxBlur{Alpha}` | 已接管；Metal 上 BoxBlur/warp 快照共 3 条用例 SKIP（无正向证据） | 中 | 核半径 >2 超出括号 2px 外扩 | 无 |
| `ApplyColorMap{,_d,_a}`/`RemoveOpacity` | 默认档已接管（文字） | 低 | 图集/表；多色字形回退 | 无 |
| warp 非预乘 `AlphaBlend` | 两趟路径已实现，只在 `KRKR2_GPU_WARP_ALPHA=1` 放行；`opa<255` 整条回退 | 高 | `hda_translucent` 整数公式逐位；场景级证据未取得 | **需要**（`gpu_warp.frag` 加 opa 通路） |
| warp 上的 Cubic 取样 | `freeGeom` 回退 | 高 | 4 抽头权重表 | **需要** |
| 9-patch GPU 支路 | 只画上/左、`return false` → CPU | 中 | `copy9Patch` 脚本返回值变化 | 无 |
| stencil（motionplayer） | 已实现；本机 DS 附件被 SDL 丢弃 → `HasStencil()=false` | 平台依赖 | 遮罩失效（插件语义） | 无 |

## 3.5 按族指标、四条门与批次顺序（用户定义）

**全局不变量**：正常渲染计算不得发生 CPU 替代性 Readback；GPU↔CPU 同步只由真实数据消费驱动
（脚本读像素、导入导出、截图/帧哈希、显式兜底），不得由算子实现缺失驱动。
**三类指标（当前测不出，需先补）**：`gpu_fallback_hits[family]`（只有方法级、未按族聚合）；
`substitution_readback_count/bytes[family]`（t8 的按方法归因是**临时插桩、已回滚**）；
`cpu_mutation_reupload_count/bytes[family]`（未区分首次/供给上传与 CPU 改后重传）。补计数
（t28）是每批前置条件。
**四条验收门**：①`gpu_fallback_hits=0`；②`substitution_readback=0`（次数+字节）；③不再因 CPU
修改重传；④像素一致性（window_parity/oracle + steps hash_mac）。
**批次顺序（用户指定，替代 §4 编号）**：①FillARGB + GPU COW（§2 #3/#7，14744 回读）②AlphaBlend
+ DirectCopy（§2 #2 门控；29103/3036 回读）③SD Blend 与 Filter/ColorMap 边界 ④`Ps*` 族（翻转档
已接管，需转默认）⑤warp `opa<255`（需新着色器）⑥全局清理：删四个旧开关、CPU 正常路径退出、P5
的 GL 残留。§4 的 P1/P3/P4 并入 ⑥；P2 按 ①→⑤ 拆批验收。

## 4. 分阶段迁移清单（已锁定，实施进行中）

### P1 默认渲染路径改为硬件并删除软件后端（已锁定，实施进行中）
- 改动：删除 `RenderSettings.h` 的 `Renderer`/`Software` 默认值与 `--renderer`；只注册/返回
  `hardware`；设备创建失败时**明确报错并以非零码结束**，不回落 CPU 合成（原"显式回退软件"
  已被 GPU-only 决定替换）。`TVPGetSoftwareRenderManager` 若保留仅供解码/图像算法辅助与测试，
  它不是渲染后端。
- 证明：`KRKR2_GPU_STATS=1` 的 `[mgrsem] backend=hardware softwareBackend=0 gpuComposited=1`
  （`RenderManager.cpp:5168-5176`）、`[gpu] compositor uses shared device`、`[gpu] 完成路径 GPU 权威`。
- 判据：无参数启动即 hardware（日志 + 构建身份）；`pixel-authority-runtime`、`window_parity`
  reference 组 0 差；`--renderer` 与 software 注册删除（`git grep` 证据）。

### P2 算子覆盖收敛到「零 CPU 替代」
- 改动：打开 Fill/Copy 门（或删门）；补 §3 的 warp `opa<255`、warp Cubic、9-patch；stencil 按平台如实降级。
- 证明：同场景 `[gpu] 接管 <方法>` 覆盖每一族；`[gpu-fallback] summary total=0`（stencil 平台例外单列）。
- 判据：`scene_matrix.py --check` 通过；`text_parity.py --require-takeover`；像素门限（C1/C2、
  pixel-authority、universal-transition）全过；未接管清单归零或逐条登记例外。

### P3 消除正常流程中的回读与 CPU 后上传
- 改动：传输批量化（一次 transfer buffer 装多矩形 + 每帧一次 fence）、FillARGB 上 GPU、
  `Independ`/`CreateTexture2D` 整幅拷贝收敛、呈现只走 `SdlGpuFrame`；与契约「下一轮范围」①合并做
  （原 t22 未交付，需重新立项）。
- 证明：`[gpu-stats]` 新增"fence 等待次数/每帧传输批次数"；整层回读=0（除显式物化：`getPixel`/
  `saveLayerImage`/截图/存档缩略图）；呈现上传计数=0。
- 判据：`uploadBytes` ≤901MB、`readbackKB` ≤549917 且整层回读→0；`durationS` 的中位数与最小值
  ≤32.71s（≥3 次独立跑，记录负载）；同后端重复帧哈希不变。

### P4 软件回退条件显式化并可观测
- 改动：每个回退类别带方法名+矩形+原因的一次性日志与计数；新增严格模式（如 `KRKR2_GPU_STRICT=1`）
  在出现任何回退时使 steps/ctest 失败；回退条件整理成 docs 判据表。
- 证明：逐类负向用例（强制触发每个类别）打日志并计数；严格模式退出码 1。
- 判据：`[gpu-fallback] summary` 的 total/byKind/byMethod 完整；不再有"既不接管也不计数"的黑洞。

### P5 OGL 残留清理
- 改动：删 `visual/CMakeLists.txt:101-113` 的 GL 链接；删 `GLHost.h`、`RenderCapabilities.h:7`、
  `TexturePresentation.h:31` 的 `OpenGLFrame`、`ogl_common.h`；把 `ogl/` 与 `gl/` 按实际职责改名
  （如 `texturecodec/`、`blend/`）并同步 CMake/包含。
- 证明：`otool -L`（macOS）/`ldd`（Linux）不再出现 OpenGL/GLEW/GLES；`grep -rn "GLEW\|OpenGL/gl\|
  GL/glew\|SDL_GL_" cpp/` 为 0；干净重建（macOS/Linux；Windows/Android 走 CI）通过。
- 判据：ctest 全绿；`pixel-authority-runtime`/steps/parity 不变；二进制依赖清单前后对比。

## 5. 非目标与风险

- **不改 TJS 可见行为**：`getPixel`/`mainImageBuffer*`/`copy9Patch`/`saveLayerImage` 与脚本 API 形态不变；
  `BasicDrawDevice`/`PassThroughDrawDevice` 注册保留。
- **不降低效果**：stencil、BoxBlur、warp 的像素必须逐位或容差内与软件一致；不许用"简化算法"换覆盖率。
- **不改 motionplayer/立绘行为**：E-mote 模板、混合与顶点路径单独回归（motion-sla 基线）。
- **不扩范围**：Linux/Android 只做构建与设备级验证；不改 Ciallang、不改无头口径。
- **不通过增加 CPU 逻辑绕过迁移**：禁止再加 CPU 旁路/缓存来消计数；回退必须显式。
- 风险：删 GL 链接后若某个未发现的第三方头仍引用 GL，会在干净构建暴露（这正是 P5 判据）；
  P3 的批量 fence 若改变可见性会引入跨帧陈旧像素，必须用同后端重复哈希与 parity 兜住。

## 6. 入口

- 当前实现与计数口径：[纹理呈现](../../../../docs/subsystems/render-presentation.md)
- GPU 权威契约与剩余项：[2026-12-13 契约](2026-12-13-gpu-authority-contract.md)
- 缺口与阶段历史：[完全 GPU 后端计划（archived）](../../archived/architecture/2026-12-11-full-gpu-backend-plan.md)
