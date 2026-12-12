# motionplayer 私有 GL 合成迁移到渲染管理器：调用点清单与设计

Status: proposed

总计划 G8 的设计稿（[完全 GPU 后端计划](2026-12-11-full-gpu-backend-plan.md)，已定决策 4）。本文只做调用点清单与迁移设计；迁移本身还没动。
行号原基于 `dev` @ `0609a157` 加本分支的计划提交（`d0ee7952`），**2026-12-12 由 t4（G8 前置）按 `full-gpu-backend` @ `25adad16` + 骨架改动逐条复核并更正**：两份文件的 `gl*` 实测是 36 处（不是 34），GL 头、`IsSoftware()`、`RenderManager`/`SdlGpu*`/`D3DAdaptor` 的引用行号均按实测重写，见「G8 前置（t4）实测复核」一节。

## 现状事实

| 项 | 事实（位置，2026-12-12 复核） |
|---|---|
| 裸 GL 头 | `cpp/plugins/motionplayer/PrivateMotionGLL.cpp:19-23`、`PlayerRenderTargets.cpp:19-23`（两份逐字相同：`#if __EMSCRIPTEN__` → `GLES2/gl2.h`，`#elif !KRKR2_WASMTIME_HEADLESS` → `ogl/ogl_common.h`）；非 headless 构建下插件传递依赖 GLEW（`cpp/core/visual/CMakeLists.txt:107-108`） |
| 裸 GL 调用 | 共 **36 处**（两份各 18，非 34）：GLL `:204-210`（7）、`:226-240`（10）、`:251`（1）；D3D `:533-539`（7）、`:557-571`（10）、`:582`（1） |
| `IsSoftware()` 调用点 | 直接调用 **8 处**（骨架前：GLL `172/212/231/259`、`PlayerRenderTargets.cpp:463/543/562/592`）+ 1 处封装（`PlayerRenderInternal.cpp:574`，`isAccurateSlaRenderEnabled`）。骨架把两个 `select*` 里的各 1 处收敛进共享选择器（`PlayerRenderInternal.cpp:587/645`），模板三函数里的 6 处未动 |
| GPU 方法名 | `*_color`/`*_AlphaTest` 共 10 个名字（`PrivateMotionGLL.cpp:146-167`、`PlayerRenderTargets.cpp:432-456`）在全仓库**没有任何注册**：软件只注册 62 个名字，`GetRenderMethod(name)` 查不到即 `krkr::renderhost::ReportUnsupportedOperation(name, GetName())` 并返回 `nullptr`（`cpp/core/visual/RenderManager.cpp:2544-2559`） |
| `hardware` 下的实际行为 | `IsSoftware()` 如实转发软件管理器（`SdlGpuRenderManager.cpp:310`；同一处 `:316` 把 `IsGpuComposited()` 覆盖为 true），所以两个 `select*RenderMethod` 恒走软件分支；模板三函数先调 `BeginStencil`/`EndStencil`（`:349-352` 转发软件，基类空实现 `RenderManager.h:281-282`），再因 `IsSoftware()` 为真跳过裸 GL。即**今天 hardware 下模板完全不生效**，也没有 GL 上下文被触碰 |
| 模板缓冲 | SDL_GPU 后端所有渲染通道都只带颜色附件（`SDL_BeginGPURenderPass(cmd, &targetInfo, 1, nullptr)`：`SdlGpu.cpp:513/924/1088/1416/1682/1936/2525/2767`），没有深度/模板纹理 |
| 几何绘制 | 两条路径都经 `OperateTriangles`（`PrivateMotionGLL.cpp:363/416`、`PlayerRenderTargets.cpp:598/651`），每个四边形 2 个三角形、逐格调用；`hardware` 下只有轴对齐矩形被接管，其余回退软件 |
| 渲染目标 | `SetRenderTarget(targetTexture)`（`PrivateMotionGLL.cpp:200/572`、`PlayerRenderTargets.cpp:529`）；目标纹理来自 `GetDrawTargetBitmap` + `GetTextureForRender(true,&clipRect)`（`PrivateMotionGLL.cpp:557/565`）或 `D3DAdaptor::ensureTargetTexture` 的 `CreateTexture2D`（`D3DAdaptor.cpp:124`） |
| 像素出口 | D3DAdaptor 捕获走 `GetScanLineForRead` 整幅回读（`D3DAdaptor.cpp:167`）后 `layer->Update(false)`（`:94`）；SLA 路径由 `Layer_UpdateRect` 触发 `Draw_GPU` |

"约 36 处 gl* 调用"的原始估计是对的：实测 36 = 18 + 18。早先记的"34 = 7+12+1 两份"是把两段 `apply*Stencil*` 的 10 处误计成 12 处（`7+12+1=20` 也与 34 自相矛盾），以本节实测为准。

## 调用点清单与所需能力

### A. 方法选择（非 GL，但属于迁移范围）

骨架落地后两个 `select*` 都只剩一行转发，决策逻辑在共享实现里（见「G8 前置（t4）」）。

| 调用点 | 现状 | 所需能力 | 结论 |
|---|---|---|---|
| `PrivateMotionGLL.cpp:169-181` `selectPrivateMotionGLLRenderMethodLike_0x6DD56C` | 转发 `render_detail::selectMotionBlendMethod`；软件分支 `GetRenderMethod(opa,false,bm*)`，能力分支用 `Ps*Blend_color[_AlphaTest]` + `color` + `alpha_threshold=64` | 按"混合模式 + 不透明度进颜色 alpha + 可选 alpha 测试"选方法 | **新能力**：方法名与参数都需注册（见 B1） |
| `PlayerRenderTargets.cpp:458-471` `selectD3DRenderMethod` | 同上，多一个 `alphaOpAdd` → `AlphaBlend_color_a` | 同上 + `a` 变体 | **新能力**，可与上一条合并（骨架已合并决策逻辑） |
| 混合映射 | 低 4 位 1→PsAdd、2/5→PsSub、3→PsMul、4→PsScreen、其余→Alpha（GLL 无 `a` 变体）：`PrivateMotionGLL.cpp:129-144`、`PlayerRenderTargets.cpp:208-222` | — | 与 `LookupDstBlend` 的 `PsAddBlend/PsSubBlend/PsMulBlend/PsScreenBlend`（`SdlGpuRenderManager.cpp:944-960`）同名族，可复用其目标混合算子 |

注意：GLL 路径把 `opacity` 放进 `color` 的 alpha（`packedColorWithOpacityLike_0x6DD56C`，`PrivateMotionGLL.cpp` 的 `rgb | opacity<<24`，`0xff808080` 视为白），D3D 路径同样打包（`d3dPackedColorWithOpacity`）。软件分支却用 `opacity` 参数而不是颜色 alpha，两条分支的语义并不相同，迁移时必须以**软件分支的结果**为对拍基准（它是当前两后端实际跑出来的画面）。

### B. 模板三函数（全部 36 处裸 GL）

两份实现逐字等价，只差字段名（`stencilRefFromItem22/23` ↔ `stencilMaskRef/WriteRef`）。下表以 GLL 行号为主，D3D 对应行见括号；行号按 2026-12-12 复核。

| # | 调用点 | GL 语义 | 所需渲染管理器能力 | 模板/目标 |
|---|---|---|---|---|
| B0 | `:200-201`（`:529-530`） | 无 GL | `SetRenderTarget(target)` + `BeginStencil(target)` | 需要：目标即模板附件宿主 |
| B1 | `:204`（`:533`） | `glDisable(GL_DEPTH_TEST)` | 管线不启用深度测试、深度写关闭 | 管线状态 |
| B2 | `:205`（`:534`） | `glStencilMask(255)` | 写掩码 = 全 1 | 管线状态 |
| B3 | `:206-207`（`:535-536`） | 模板清 0 | **把目标模板附件清为 0**（一次清除通道或 `load_op=CLEAR`） | 新能力 |
| B4 | `:208`（`:537`） | 失败 REPLACE / 其余 KEEP | 模板测试恒通过时写入 ref | 管线状态 |
| B5 | `:209`（`:538`） | `glDepthMask(GL_FALSE)` | 深度写关闭 | 管线状态 |
| B6 | `:210`（`:539`） | `glDisable(GL_STENCIL_TEST)` | 清除阶段不测试 | 管线状态 |
| B7 | `:226-227`（`:557-558`） | 启用模板测试，`GL_LEQUAL, writeRef, 255` | **比较 = LEQUAL，参考值 = writeRef，读掩码 255** | 新能力（每项状态） |
| B8 | `:229-230`（`:560-561`） | 掩码 = maskRef，KEEP/REPLACE/REPLACE | 写掩码 = maskRef，测试通过/失败时写入 | 管线状态 |
| B9 | `:232`（`:563`） | 无掩码时 KEEP/KEEP/KEEP | 只测试不写 | 管线状态 |
| B10 | `:235-237`（`:566-568`） | 启用测试，`GL_ALWAYS, maskRef, 255` | 比较 = ALWAYS，参考值 = maskRef | 管线状态 |
| B11 | `:238`（`:569`） | REPLACE/REPLACE/REPLACE | 纯写入 | 管线状态 |
| B12 | `:240`（`:571`） | `glDisable(GL_STENCIL_TEST)` | 关闭模板测试 | 管线状态 |
| B13 | `:251`（`:582`） | `glDepthMask(GL_TRUE)` | 恢复默认（迁移后无意义） | 删除 |
| B14 | `:254`（`:585`） | 无 GL | `EndStencil()` | 结束模板附件绑定 |

模板项的分配规则（`assignStencilRefsLike_0x6ADFBC`，`PlayerRenderTargets.cpp:500-522`，非 preview 时执行）：按顺序给每个"有父项且可绘制"的项一个 1..255 的 `writeRef`，并把同一 ref 写进它的祖先链与兄弟项的 `maskRef`。语义是"遮罩项写入模板 → 其子树只在模板值 ≤ ref 处绘制"，最多 255 个遮罩，超出即不再分配。

### C. 几何与目标（已经经渲染管理器）

| 调用点 | 所需能力 | 结论 |
|---|---|---|
| `PrivateMotionGLL.cpp:363/416`、`PlayerRenderTargets.cpp:598/651` `OperateTriangles(method,2,target,target,clip,dst,src)` | 源=目标的自拷贝三角形绘制，带裁剪矩形，UV 可为亚像素（GLL 网格用 floor/ceil） | 已有接口；任意几何接管属 G4。自拷贝（`reftar==target`）需要 G4 实现支持目标快照，且**要带模板状态** |
| `PrivateMotionGLL.cpp:557/565` `GetDrawTargetBitmap`/`GetTextureForRender(true,&clip)` | 取图层的可渲染纹理与裁剪矩形 | 已有 |
| `D3DAdaptor.cpp:124` `CreateTexture2D` + `FillARGB` 清屏（`:137`） | 离屏 RGBA 目标与填充 | 已有 |
| 逐格调用（每个网格单元一次 `OperateTriangles`） | 批量三角形 | 建议把同一项的网格单元合并成一次 `nTriangles` 调用，减少 per-call 回退检查；非必须 |

## G8 前置（t4，2026-12-12）：两后端基线 + 能力查询骨架

迁移前先落两件事：可复现的两后端数字，和一处行为等价的能力查询入口（不删裸 GL）。

### 1. 基线（命令与实测）

探针：`tools/game-smoke/repros/motion_sla_baseline.py`（仓库内只新增这一个脚本；
场景在运行时生成到 `out/`，PSB 路径在命令行传参）。

```sh
pwsh -NoProfile -File out/dev.ps1 -Dir out/windows/w-plugins -Build -Target krkr2
python tools/game-smoke/repros/motion_sla_baseline.py \
  --engine out/windows/w-plugins/bin/krkr2/krkr2.exe \
  --output-dir out/motion-sla-baseline --frames 30
```

夹具与场景：仓库样本 `tests/data/emote/e-mote3.0バニラパジャマa.psb`（seed
`742877301`），窗口 640×480、不透明根层，`player.useD3D = true` +
脚本自建 `Motion.D3DAdaptor` + `adaptor.captureCanvas(root)`。这条链正是带遮罩
项的渲染路径（`renderItemsToD3DTextureLike_0x6ADFBC` → `assignStencilRefsLike_0x6ADFBC`
→ 模板三函数）。环境：`KRKR2_GPU_STATS=1`、`KRKR2_GPU_COPY=1`、
`KRKR2_MOTION_TRACE_STENCIL=1`。

| 项 | software | hardware |
|---|---|---|
| `frame_hash()`（30 帧） | `7384776382357515971`（30 帧同值） | `7384776382357515971`（同值） |
| 末帧截图 sha256 | `b6219693d1040599…` | `b6219693d1040599…`（与软件逐字节相同） |
| 带遮罩帧 | 30/30 帧 `[motion-stencil] refs=3 target=640x480` | 同左 |
| 带遮罩帧的 `frame_hash()` | `7384776382357515971` | `7384776382357515971` |
| `isSoftware=` / `gpuComposited=` | `1` / `0` | `1` / `1` |
| `renderer=` 日志 | 无 `renderer=` 行（软件后端不打印） | 无 `renderer=` 行（`--renderer=hardware` 但 `Active()` 未走设备探测分支） |
| `[gpu-fallback] summary` | 没有（软件管理器不注册汇总） | `total=60 scale=60`，`scale methods: AlphaBlend=60` |
| `[gpu] 回退 …` 明细 | — | 仅 `AlphaBlend：源与目标尺寸不匹配（需要缩放）` |

迁移后的对拍口径：两后端 `frame_hash` 与末帧截图 sha256 不变；`refs=3` 的遮罩
帧仍是 30/30；hardware 的 `[gpu-fallback] summary` 仍应为 `total=60 scale=60`
且仍只出现 `AlphaBlend`（`Ps*Blend`/`OperateTriangles` 今天本来就没有出现，
它们是设计稿"完成条件"里要防的**新增**回退）。

限制（实测发现，必须连带记录）：

- 这份夹具选的 motion 是静态姿势（`metadata.base.motion = 全体構造`），30 帧
  只有 1 个不同哈希，逐帧对拍实际退化为"同一帧的重复"。`player.x/scale/rotate/
  opacity` 与 `setDrawAffineTranslateMatrix` 的逐帧变化都不改变无头宿主给出的
  帧（`frame_hash` 与截图都不变），原因是捕获路径把像素直接写进 Layer 主图像，
  窗口合成缓存不复位。**迁移时不要用"逐帧哈希序列"当唯一判据**，用末帧截图
  sha256 + 遮罩帧 + 回退汇总三项。
- `hardware` 侧 `gpuComposited=1` 而 `isSoftware=1`，与 `SdlGpuRenderManager.cpp:310/316`
  一致：hardware 今天仍由 CPU 镜像做权威像素。

### 2. 基线的阻塞点：真实游戏在本机跑不开

`run_game.py nekopara-vol0`（`<GAME_ROOT>` 含 XP3 的安装目录，归档模式副本 +
`plugin/`）在无头宿主里直接失败：

```
[Information] startup failed: corrupted execution file
2026-12-12T13:58:46 W [core] : text encoding guessed as UTF-8 for file://…/data.xp3>startup.tjs (316 bytes)
```

换三个历史构建（本任务构建的 `out/windows/w-plugins`、`out/windows/team-baseline`、
`out/windows/team-verify-g4`）都是同一行，说明是**引擎/字节码层面的既有问题**，
与本任务改动无关，也不在 G8 范围。因此 motion 的基线改用上面的合成场景；
真实游戏侧只能等那个字节码问题解决后再补一次同样的探针。

### 3. 能力查询骨架（行为等价）

`cpp/plugins/motionplayer/PlayerRenderInternal.{h,cpp}` 新增：

| 入口 | 作用 |
|---|---|
| `MotionBlendMethodCaps` | 一个方法对象的 `method` + `EnumParameterID("color")` + `EnumParameterID("alpha_threshold")` |
| `motionBlendRouteFor(caps, softwareManager, alphaTest)` | 纯决策：`Unavailable`（非软件且方法名未注册 → 迁移前返回 `nullptr`）/ `Legacy` / `Capability` |
| `MotionBlendSelector` + `selectMotionBlendMethod(...)` | 两个 `select*RenderMethod` 的共同实现；生产端口 `ManagerMotionBlendSelector` 逐项转发 `iTVPRenderManager` |
| `motionStencilTraceLog(path, refs, w, h)` | `KRKR2_MOTION_TRACE_STENCIL=1` 时按帧落 `[motion-stencil] …`；值写 `all` 时连 `refs=0` 也记（用来确认某条渲染路径有没有被走到） |

两个选择点现在各剩一行转发（`PrivateMotionGLL.cpp:169-181`、`PlayerRenderTargets.cpp:458-471`）。
**顺序刻意保持"先问 `IsSoftware()`，非软件才查参数"**：hardware 今天 `IsSoftware()==true`，
如果反过来先查方法名，就会提前调用 `GetRenderMethod("Ps*Blend_color")`，而那些名字
未注册，`GetRenderMethod` 会走 `ReportUnsupportedOperation` 打日志——那是今天不存在的
可观察行为（也会污染上面那张回退汇总表）。等 G7b 的 `color`/`alpha_threshold` 参数
落地后，把 `softwareManager` 这一项换成参数查询即可，插件侧不用再改结构。

单测 `tests/unit-tests/plugins/motionplayer/motion_blend_capability_test.cpp`
（7 个用例，注册进 `motionplayer_blink_tests`）锁住：

| 输入 | 期望 |
|---|---|
| 软件管理器 + 方法带两个参数 | 选到 `LegacyMethod` 的对象，且**没有** `MethodByName` 调用（不加日志） |
| 非软件 + 方法名未注册 | 返回 `nullptr`（迁移前行为） |
| 非软件 + 无 `color` 参数 | 回退 `LegacyMethod` |
| 非软件 + alphaTest 但无 `alpha_threshold` | 回退 `LegacyMethod` |
| 非软件 + 两个参数都在 | 返回同一方法对象，`color` 写入打包值、`alpha_threshold=64` |
| 非 alphaTest | 不查 `alpha_threshold`、不写 opa |
| 真实软件管理器 | `selectMotionBlendMethod(mgr, …, bmPsScreen, …)` 与迁移前的 `mgr->GetRenderMethod(128,false,bmPsScreen)` **同一指针** |

### 4. 验证命令与结果

| 命令 | 结果 |
|---|---|
| `pwsh -NoProfile -File out/dev.ps1 -Dir out/windows/w-plugins -Configure -DKRKR2_ENABLE_UI_TEST_DRIVER=ON` | exit 0（首次含 vcpkg，约 21 min） |
| `… -Build -Target krkr2` | exit 0；`-Build -Target motionplayer_blink_tests` / `motionplayer_snapshot_tests` 各 exit 0（注：全量 `-Build` 会被并发改动中的 `sdlgpu_tests` 编译错误挡住，与本任务无关） |
| `… -Tests 'motion\|Motion'` | 2/2 passed（该正则只命中名字里带 motion 的两条；见下一行） |
| `motionplayer_blink_tests.exe` | **515 assertions / 60 cases** 全过（骨架前是 479/53，新增 7 cases） |
| `motionplayer_snapshot_tests.exe` | 4 assertions / 4 cases 全过 |
| `ctest -N -R 'pre-migration\|legacy method'` | 新用例确实注册成 ctest 条目（Test #219/#228） |

## 迁移设计

### 1. 模板能力（新接口，交 captain 排期在 `cpp/core/environ/sdl3/` 实现）

`BeginStencil/EndStencil` 现有签名为空实现，且缺少"每项状态"的入口。建议在 `iTVPRenderManager` 增加：

```cpp
// 可选能力：false 表示后端无模板，调用方须整体回退到不依赖模板的路径。
virtual bool HasStencil() { return false; }
// 每次绘制前设置模板状态；只在 BeginStencil/EndStencil 之间有效。
// compare: 0=禁用 1=ALWAYS 8=LEQUAL（与 SDL_GPUCompareOp 数值对齐）；writeMask=0 表示只测试不写。
virtual void SetStencilState(int compare, int ref, int writeMask) {}
```

`BeginStencil(reftex)` 负责：绑定/分配与 `reftex` 同尺寸的模板附件并把模板清 0；`EndStencil()` 解绑并保留内容直到下一次 Begin（SLA 一帧内多次 Draw_GPU 之间不保留模板，现状 GL 也只在三函数之间有效）。软件后端仍保持空实现并让 `HasStencil()` 返回 false。

**实现方式建议（决策 4）**：用 `SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET` 的 D24S8（或 D32S8）纹理，按目标尺寸做哈希缓存（与 `SnapshotTexture`/重采样 scratch 同一套淘汰策略），`BeginStencil` 时用一次 `SDL_BeginGPURenderPass` 加 `load_op=CLEAR`/`clear_stencil=0` 清除；带模板的绘制通道把 `depth_stencil_target` 指向它，管线里 `enable_depth_test=false`、`enable_stencil_test` 与 `front_face` 的 `compare_op/fail_op/pass_op/depth_fail_op/write_mask` 由 `SetStencilState` 映射，绘制前 `SDL_SetGPUStencilReference`。`SDL_SetGPUStencilReference` 在 SDL 3.4.8 可用，参考值不必并入管线缓存键。

"等价裁剪"的替代方案（遮罩项先画进一张覆盖纹理，子项用双采样着色器按覆盖裁剪）在子树有 255 个独立遮罩时需要多张覆盖纹理，且与 `LEQUAL` 语义不等价，不建议作为主方案；只在某平台模板附件不可用时作为回退。

### 2. 混合方法（新能力）

`*_color*` 方法族全仓库未注册。原稿建议由 GPU 后端按下列名字注册；**已定决策不采用**（见文末），保留表格只作语义说明——下列语义改由现有 `Alpha*`/`Ps*` 系列的可选参数承载：

| 名称 | 参数 | 语义 |
|---|---|---|
| `AlphaBlend_color`、`PsAddBlend_color`、`PsSubBlend_color`、`PsMulBlend_color`、`PsScreenBlend_color` | `color`(Color4B) | 源像素 RGB × color.rgb、alpha × color.a，再按同名混合规则写入目标 |
| `AlphaBlend_color_a` | `color` | 同 `AlphaBlend_color`，目标 alpha 按加法规则（对应 D3DAdaptor 的 `alphaOpAdd`） |
| 以上各名的 `_AlphaTest` 变体 | `color`、`alpha_threshold` | 同上，源 alpha ≤ 阈值（64）的像素丢弃 |

可复用部分：目标混合算子与 `LookupDstBlend` 的 `PsAdd/PsSub/PsMul/PsScreen` 相同，顶点/采样结构可沿用 `gpu_blend2`。区别在于"颜色乘法在采样后、混合前"，需要一个新的片元着色器或给现有着色器加一个 uniform 分支；`_AlphaTest` 只多一个 `discard`。

替代做法是不注册新名字，而是给已有 `Ps*Blend` 系列增加可选的 `color` 参数；这样 `IsSupportedName` 不必扩表，但 `EnumParameterID("color")` 返回 -1 时调用方要能识别。已定决策取后一种：不新增方法名，给现有系列加 `color`/`alpha_threshold` 可选参数；接口需求是**按名字取现有方法 + 按 `EnumParameterID` 查询参数是否存在 + 设置 Color4B 与 alpha 阈值**。

### 3. 插件侧改动（迁移实施时做，本任务不改）

1. 删除两处 GL 头包含与全部 34 处 `gl*` 调用；模板三函数改成 `HasStencil()` → `BeginStencil` → 每项 `SetStencilState` → `EndStencil`，并把两份重复实现合并为一份（放 `PlayerRenderInternal.h`，字段通过访问器传入）。
2. `begin*`：`SetStencilState` 不需要；`apply*` 按下表映射：

| 项状态 | compare | ref | writeMask |
|---|---|---|---|
| `writeRef!=0 && maskRef!=0` | LEQUAL | writeRef | maskRef（通过/深度失败写 ref） |
| `writeRef!=0 && maskRef==0` | LEQUAL | writeRef | 0 |
| `writeRef==0 && maskRef!=0` | ALWAYS | maskRef | maskRef |
| 两者皆 0 | 禁用 | — | — |

   `end*` 只剩 `EndStencil()`；`glDepthMask(GL_TRUE)` 随 B13 删除。

3. **`HasStencil()==false` 时的回退**：硬件后端未实现模板前，`stencilEnabled` 的帧不能继续走"忽略模板"的 GPU 路径（会画出本应被遮罩的像素）。回退到现有的 `renderAccurateSlaLike_0x6C9CA8`（用真实子图层与图层类型做遮罩的精确路径，`PlayerRenderTargets.cpp:864`），这也是 `isAccurateSlaRenderEnabled` 今天恒为真的原因。因此 G8 的顺序必须是：**先落模板能力，再切换选择逻辑**。
4. `select*RenderMethod` 的 `IsSoftware()` 分支改为按能力查询选择：取现有方法后用 `EnumParameterID("color")` 是否 ≥0 判断这一笔能否带颜色参数，不能则沿用 `GetRenderMethod(opa,false,bm*)`；`alpha_threshold` 同理。这样不再读 `IsSoftware()`，G7 语义拆分时无需再改这里。但要保留一处判断：D3D 路径的 `reftar==target` 自拷贝与非轴对齐几何在 G4 之前仍会回退软件，回退时软件 `OperateTriangles` 不认识 `color`/`alpha_threshold` 参数，所以**回退项必须用软件方法对象**。最稳妥的写法是保持"先问管理器这一笔能否接管（几何自拷贝 + 方法名），再选方法"，这需要 G4 提供的几何接管查询，接口需求：`bool CanOperateTrianglesSelfCopy(method)` 或等价的命名查询。
5. `isAccurateSlaRenderEnabled`（`PlayerRenderInternal.cpp:569-572`）改为 `!HasStencil() || 需要精确图层语义`，不再读 `IsSoftware()`（已定决策：留到 G7/G7b 之后随插件迁移落实）。SLA 路径与精确路径的取舍不只取决于模板：精确路径用真实图层（参与点击、`getPixel`），迁移后要确认游戏脚本是否观察这些子图层；建议保守做法是 SLA 的 `accurateSla` 保持现状，仅把判断依据从 `IsSoftware()` 换成显式开关/能力查询，交 G7 一并复核。
6. 清屏：`D3DAdaptor::clearTargetTexture` 已用 `FillARGB`，不动。
7. 移除 GLEW/`opengl` 依赖：插件侧只在上面两个文件包含 GL 头；`cpp/core/visual/CMakeLists.txt:107-111` 的 GLEW/OpenGL 链接是 `krkr2_visual` 的，是否还有其他使用方需另查（`ogl/` 下的 astcrt/etcpak 等不依赖 GL 上下文），不在本设计范围。

## 已定决策（2026-12-12，captain 确认）

1. **模板**：按上文设计实现，由 G7b 在渲染管理器侧提供 `HasStencil()`/`SetStencilState` 与 D24S8 附件；插件迁移（G8，排在 G7b 之后）按其任务输出写明的调用方式接入。
2. **混合**：不注册 `*_color*` 方法名——全仓库没有它们的软件实现，新名字等于凭空造一套只给插件用的方法。改为给现有 `Alpha*`/`Ps*` 系列加 `color`(Color4B) 与 `alpha_threshold` 两个可选参数，走 `SetParameterColor4B`/`QueryParameterColor4B` 现成的参数通道。插件侧**按能力查询选方法**（参数 id 是否 ≥0），不再用方法名后缀区分。
3. **任意几何**：即总计划 G4，在主链上，不另开接口。
4. **计数更正**：裸 `gl*` 实测 34 处（非 36）、`IsSoftware()` 8 处，以上文清单为准。
5. **`isAccurateSlaRenderEnabled` 改读能力查询**（上文第 5 点）不在本设计阶段动手，留到 G7/G7b 之后随插件迁移一并落实。

## 需要交给 captain 的接口需求汇总

| 优先级 | 接口 | 用途 | 依赖阶段 |
|---|---|---|---|
| 高 | `HasStencil()`、`SetStencilState(compare, ref, writeMask)`，`Begin/EndStencil` 的 GPU 实现（D24S8 附件 + 清除） | 替换 34 处裸 GL | G7b |
| 高 | 给现有 `Alpha*`/`Ps*` 系列加可选参数 `color`(Color4B)、`alpha_threshold` | 替换两个 `select*RenderMethod` 的死分支 | 无 |
| 中 | 自拷贝 `OperateTriangles`（`target==reftar`）的任意几何接管 | 网格/仿射绘制不回退软件 | G4 |
| 低 | 网格单元批量提交 | 减少调用开销 | G4 之后 |

## G8 实施记录（t13，2026-12-12）

### 已落地

| 项 | 现状 |
|---|---|
| 裸 GL | `git grep -n "gl[A-Z]" -- 'cpp/plugins/motionplayer/*.cpp' 'cpp/plugins/motionplayer/*.h'` **零命中**；两份 GL 头包含删除。仓库里还剩 8 处命中，全在 `docs/MOTIONPLAYER_*.md`，是**上游参考实现**的 GL 描述（glViewport/glUniform/glReadPixels），不是本仓库代码 |
| 模板三函数 | 合并为 `motion::internal::render_detail` 的一份实现（`BeginMotionStencilFrame` / `ApplyMotionStencilState` / `EndMotionStencilFrame`），GLL 与 D3D 各自只剩调用；`DepthMask(TRUE)` 恢复调用删除 |
| compare | 一律 `StencilCompare::{Disabled,LessEqual,Always}`（SDL 编号 0/4/8）。设计稿早期写的「1=ALWAYS、8=LEQUAL」是错的——照那个传会把裁剪传成全通过 |
| 无模板能力 | `isAccurateSlaRenderEnabled()` 改成 `!MotionStencilCapability(mgr)`：本机 `HasStencil()==false`，带遮罩项的帧整帧走 `renderAccurateSlaLike_0x6C9CA8` 精确路径；D3D/GLL 路径在「有遮罩项但无能力」时**拒绝绘制**并让调用方落地（`drawCompat` 的 shared-D3D 分支改为继续走普通路径） |
| 选方法 | 不再读 `IsSoftware()`：用**现有名字**（`PsAddBlend`/`AlphaBlend`/`AlphaBlend_a`…）查方法，`EnumParameterID("color") >= 0` 才走能力路径（同时写 colour、opacity，alphaTest 时写阈值 64），不可用则回退**软件方法对象**（`TVPGetSoftwareRenderManager()->GetRenderMethod(opa,false,bm*)`）。画完 `ResetMotionBlendMethod` 把 color 归零 |
| 呈现失效 | `captureCanvas` 之后 `FinishLayerDirectWrite()`：capture → 纹理侧 CPU 权威（`NotifyCpuDirectWrite` 的接口级等价：混合纹理的写扫描线） → `layer->Update(false)`。`KRKR2_MOTION_TRACE_CPUDIRECT=1` 落 `[motion-cpudirect] … captures=N notifies=N updates=N` |
| 夹具 | `fixtures/motion-sla/` 删掉 t25 的 1×1 时钟层；前三个姿态走捕获路径（`drawCapture`，覆盖失效链路），后两个走精确路径（`drawAccurate`，覆盖两种遮罩形态） |

### 实测（`--frames 60`，5 姿态 × 12 帧，两后端逐字节相同）

| 项 | software | hardware |
|---|---|---|
| 每姿态 distinct 哈希 | 1（共 5） | 1（共 5） |
| 逐帧换姿序列 | period5=True、5 distinct | 同 |
| `[motion-stencil]` | `refs=[1]`（口パク）/`refs=[3]`（全体構造）、`route=accurate`、`capability=0`、`capabilityCompiled=1` | 同 |
| `[motion-cpudirect]` | 36 行，captures==notifies==updates | 同 |
| 逐姿态截图 sha256 | 与 hardware 逐字节相同 | 与 software 相同 |
| `[gpu-fallback]` | 无（软件管理器不注册） | `scale methods: AlphaBlend=…`、`notHybrid methods: Copy=…`，**没有** `Ps*Blend`/`OperateTriangles`，但有 `blendColorDropped=12~24`（见下） |

### t40 接管预判接入后的实测（2026-12-13）

`krkr::sdl::gpu::WillTakeOver(mgr, method, target, rctar, src, rcsrc)` 已接进两个
`select*RenderMethod`：会接管 → 能力路径；会回退 → 软件方法对象且不设 colour。
几何按实际绘制口径传（源=整张源纹理，目标=这一项自己的 AABB 尺寸放在原点）。

实测两件事：

1. **传整张目标纹理会让 hardware 崩**：预判按"源 120x80 → 目标 640x480"计算时，
   hardware 侧进程直接退出（`engine closed the channel`，日志停在
   `[gpu-fallback] … 缩放请求回退软件`）。改成传这一项的 AABB 后不再崩。这种
   "矩形远大于源、且与真实绘制不符"的输入值得在 t40 侧补一条鲁棒性用例。
2. **预判与三角绘制不一致（仍未达标）**：`AlphaBlend quad=120x80 src=120x80` 时
   预判 `willTakeOver=1 fallback=""`，但真实的 `OperateTriangles` 这一笔回退且
   丢参数——同一次运行里 `[gpu-fallback] summary total=1 blendColorDropped=1`
   且没有对应 scale 行，说明就是这一笔。hardware 各捕获姿态仍是 12~24 笔
   `blendColorDropped`。

结论：t40 的预判目前按 `OperateRect` 形状建模，插件实际用的是
`OperateTriangles`（任意四边形/网格）。要落地设计稿的「回退项必须用软件方法
对象」，预判需要覆盖三角形状（或给插件一个等价的"这一笔的三角形会不会被接管"
入口）。复现：`KRKR2_MOTION_TRACE_BLEND=1` + motion-sla 夹具的 `drawCapture()`，
对照 `[motion-blend]` 与 `[gpu-fallback]` 两组行。

### t42 之后：预判按三角形状，`blendColorDropped` 归零（2026-12-13）

t42（`42ee6d01`）补了 `WillTakeOverTriangles(mgr, method, target, rcclip, pttar,
src, rcsrc)`（pttar = 4 个角点 LT/RT/LB/RB），插件改用它，几何按实际绘制口径：
- 仿射项（`meshType==0` / `geometryType==0`）：`makeAffineTargetQuad` /
  `affineTargetQuadLike` 的 p0/p1/p2/p3 作为 4 个角点；
- 网格项（mesh/bezier）：逐格形状在 operate*Mesh 里生成，这里传 `nullptr`
  → 保守地**不请求 colour**（宁可不上色，也不要静默丢参数）。

实测（`--frames 60`，两后端逐字节相同，探针 exit 0）：

| 项 | software | hardware |
|---|---|---|
| 每姿态 distinct | 1（共 5） | 1（共 5） |
| 逐帧换姿序列 | period5=True | period5=True |
| `[motion-stencil]` | `refs=[1]`/`[3]`、`route=accurate`、`capability=0`、`capabilityCompiled=1` | 同 |
| `[motion-cpudirect]` | 36 行，三计数相等 | 36 行，三计数相等 |
| `[gpu-fallback]` | 无 | `scale methods: AlphaBlend=12/24`、`notHybrid methods: Copy=12/60/40`，**没有 `blendColorDropped`** |

### 途中发现的坑：软件管理器单例的 RenderMethodCache 可能为空

把回退项改成 `TVPGetSoftwareRenderManager()->GetRenderMethod(opa,false,bm*)` 之后，
hardware 首帧就 SIGSEGV（栈落在 `ManagerMotionBlendSelector::SoftwareMethod`）。
原因：`TVPGetSoftwareRenderManager()` 返回的单例只在被
`TVPGetRenderManager("software")` 走过时才 `Initialize()`；引擎当前管理器是
hardware 时它从未初始化，`RenderMethodCache == nullptr`，`GetRenderMethod(opa,…)`
直接解引用空缓存。修法：取到软件单例后按需 `Initialize()`（见 `SoftwareMethod`
的注释）。其它直接拿软件单例取 `opa` 方法的插件会踩同一个坑。

### 阻塞发现：hardware 下 `blendColorDropped` 非 0

捕获路径（D3D 分支）现在会按能力给 `AlphaBlend` 写 colour，但那些笔的几何是**缩放**（源纹理尺寸 ≠ 目标四边形），GPU 不接管，软件回退不认识这两个参数 → 管理器记 `blendColorDropped`（每个捕获姿态 12 笔，与 `scale methods: AlphaBlend=12` 同源）。像素不变（软件侧丢参数，C1 仍逐字节相同），但按 t13 的验收口径「非 0 即该帧颜色没画对」这是**未达标**。

根因是接口缺口：插件无法在选方法前知道「这一笔会不会被 GPU 接管」（那是几何层的判断，只有管理器知道）。可行修法：

1. **引擎侧（renderer）**：给一个 `bool WillTakeOver(method, geometry)` / `bool CanComposeThisDraw(...)`，插件据此选软件方法对象——与设计稿「回退项必须用软件方法对象」一致，是本问题的正解；
2. 插件侧启发式：只在轴对齐 1:1（无缩放）时请求 colour——要复制管理器的接管规则，脆弱；
3. 暂不请求 colour（回到迁移前行为）：计数器归零，但 t8 的能力在 motionplayer 里落空。

在 1 落地前，插件保持现状（请求 colour），并把 `blendColorDropped` 当作"这一笔没被接管"的诚实信号。

## 完成条件与风险

- 完成条件：`cpp/plugins/motionplayer` 无 `gl*` 调用与 GL 头包含；含遮罩项的 motion 在 `software` 与 `hardware` 下帧哈希 C1 一致；`hardware` 下回退汇总不再出现 `Ps*Blend`/`OperateTriangles`。
- 风险：模板语义是 `LEQUAL` 对 8 位 ref，255 个遮罩上限与现状一致；D3D 路径的 `writeRef` 分支写掩码为 `maskRef`（GLL 同），迁移时照抄，不要"修正"。
- 风险：hardware 下 `GetTextureForRender` 返回的是混合纹理，GPU 直接绘制后 CPU 镜像失效，`D3DAdaptor` 的 `GetScanLineForRead` 捕获需要先同步（G6 范围）。
- 未验证：模板附件纹理在 Android/Linux 驱动上的支持（G9）。

