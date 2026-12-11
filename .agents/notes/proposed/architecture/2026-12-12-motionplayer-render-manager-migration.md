# motionplayer 私有 GL 合成迁移到渲染管理器：调用点清单与设计

Status: proposed

总计划 G8 的设计稿（[完全 GPU 后端计划](2026-12-11-full-gpu-backend-plan.md)，已定决策 4）。本文只做调用点清单与迁移设计，不改代码。
行号基于 `dev` @ `0609a157` 加本分支的计划提交（`d0ee7952`）。

## 现状事实

| 项 | 事实（位置） |
|---|---|
| 裸 GL 头 | `cpp/plugins/motionplayer/PrivateMotionGLL.cpp:19-23`、`PlayerRenderTargets.cpp:18-22` 条件包含 `GLES2/gl2.h` 或 `ogl/ogl_common.h`；非 headless 构建下插件传递依赖 GLEW（`cpp/core/visual/CMakeLists.txt:107-108`） |
| 裸 GL 调用 | 共 34 处，全部集中在两份逐字重复的模板三函数里：`PrivateMotionGLL.cpp:213-219`（7）、`:235-249`（12）、`:260`（1）；`PlayerRenderTargets.cpp:544-550`（7）、`:568-582`（12）、`:593`（1） |
| `IsSoftware()` 调用点 | 6 处 + 1 处封装：`PrivateMotionGLL.cpp:172/212/231/259`、`PlayerRenderTargets.cpp:463/543/562/592`、`PlayerRenderInternal.cpp:571`（`isAccurateSlaRenderEnabled`） |
| GPU 方法名 | `*_color`/`*_AlphaTest` 共 10 个名字（`PrivateMotionGLL.cpp:151-165`、`PlayerRenderTargets.cpp:436-454`）在全仓库**没有任何注册**：软件只注册 62 个名字，`GetRenderMethod(name)` 查不到即返回 `nullptr` 并上报 unsupported（`cpp/core/visual/RenderManager.cpp:2463-2477`） |
| `hardware` 下的实际行为 | `IsSoftware()` 如实转发软件管理器（`SdlGpuRenderManager.cpp:269`），所以两个 `select*RenderMethod` 恒走软件分支；模板三函数先调 `BeginStencil`/`EndStencil`（转发软件，基类空实现，`SdlGpuRenderManager.cpp:308-313`），再因 `IsSoftware()` 为真跳过裸 GL。即**今天 hardware 下模板完全不生效**，也没有 GL 上下文被触碰 |
| 模板缓冲 | SDL_GPU 后端所有渲染通道都只带颜色附件（`SdlGpu.cpp:433/844/1008/...` 的 `SDL_BeginGPURenderPass(cmd,&info,1,nullptr)`），没有深度/模板纹理 |
| 几何绘制 | 两条路径都经 `OperateTriangles`（`PrivateMotionGLL.cpp:372/425`、`PlayerRenderTargets.cpp:609/662`），每个四边形 2 个三角形、逐格调用；`hardware` 下只有轴对齐矩形被接管，其余回退软件 |
| 渲染目标 | `SetRenderTarget(targetTexture)`（`PrivateMotionGLL.cpp:209/581`、`PlayerRenderTargets.cpp:540`）；目标纹理来自 `GetDrawTargetBitmap` + `GetTextureForRender(true,&clipRect)`（`PrivateMotionGLL.cpp:566-574`）或 `D3DAdaptor::ensureTargetTexture` 的 `CreateTexture2D`（`D3DAdaptor.cpp:124`） |
| 像素出口 | D3DAdaptor 捕获走 `GetScanLineForRead` 整幅回读后 `Update(false)`（`D3DAdaptor.cpp:87-94/151-170`）；SLA 路径由 `Layer_UpdateRect` 触发 `Draw_GPU` |

"约 36 处 gl* 调用"的实测数是 34 处（7+12+1 两份），差异只是计数口径。

## 调用点清单与所需能力

### A. 方法选择（非 GL，但属于迁移范围）

| 调用点 | 现状 | 所需能力 | 结论 |
|---|---|---|---|
| `PrivateMotionGLL.cpp:168-190` `selectPrivateMotionGLLRenderMethodLike_0x6DD56C` | 软件：`GetRenderMethod(opa,false,bm*)`；GPU：未注册的 `Ps*Blend_color[_AlphaTest]` + `color` + `alpha_threshold=64` | 按"混合模式 + 不透明度进颜色 alpha + 可选 alpha 测试"选方法 | **新能力**：方法名与参数都需注册（见 B1） |
| `PlayerRenderTargets.cpp:458-480` `selectD3DRenderMethod` | 同上，多一个 `alphaOpAdd` → `AlphaBlend_color_a` | 同上 + `a` 变体 | **新能力**，可与上一条合并 |
| 混合映射 | 低 4 位 1→PsAdd、2/5→PsSub、3→PsMul、4→PsScreen、其余→Alpha（GLL 无 `a` 变体） | — | 与 `LookupDstBlend` 的 `PsAddBlend/PsSubBlend/PsMulBlend/PsScreenBlend`（`SdlGpuRenderManager.cpp:523-560`）同名族，可复用其目标混合算子 |

注意：GLL 路径把 `opacity` 放进 `color` 的 alpha（`packedColorWithOpacityLike_0x6DD56C`，`PrivateMotionGLL.cpp` 的 `rgb | opacity<<24`，`0xff808080` 视为白），D3D 路径同样打包（`d3dPackedColorWithOpacity`）。软件分支却用 `opacity` 参数而不是颜色 alpha，两条分支的语义并不相同，迁移时必须以**软件分支的结果**为对拍基准（它是当前两后端实际跑出来的画面）。

### B. 模板三函数（全部 34 处裸 GL）

两份实现逐字等价，只差字段名（`stencilRefFromItem22/23` ↔ `stencilMaskRef/WriteRef`）。下表以 GLL 行号为主，D3D 对应行见括号。

| # | 调用点 | GL 语义 | 所需渲染管理器能力 | 模板/目标 |
|---|---|---|---|---|
| B0 | `:209-210`（`:540-541`） | 无 GL | `SetRenderTarget(target)` + `BeginStencil(target)` | 需要：目标即模板附件宿主 |
| B1 | `:213`（`:544`） | `glDisable(GL_DEPTH_TEST)` | 管线不启用深度测试、深度写关闭 | 管线状态 |
| B2 | `:214`（`:545`） | `glStencilMask(255)` | 写掩码 = 全 1 | 管线状态 |
| B3 | `:215-216`（`:546-547`） | 模板清 0 | **把目标模板附件清为 0**（一次清除通道或 `load_op=CLEAR`） | 新能力 |
| B4 | `:217`（`:548`） | 失败 REPLACE / 其余 KEEP | 模板测试恒通过时写入 ref | 管线状态 |
| B5 | `:218`（`:549`） | `glDepthMask(GL_FALSE)` | 深度写关闭 | 管线状态 |
| B6 | `:219`（`:550`） | `glDisable(GL_STENCIL_TEST)` | 清除阶段不测试 | 管线状态 |
| B7 | `:235-236`（`:568-569`） | 启用模板测试，`GL_LEQUAL, writeRef, 255` | **比较 = LEQUAL，参考值 = writeRef，读掩码 255** | 新能力（每项状态） |
| B8 | `:238-239`（`:571-572`） | 掩码 = maskRef，KEEP/REPLACE/REPLACE | 写掩码 = maskRef，测试通过/失败时写入 | 管线状态 |
| B9 | `:241`（`:574`） | 无掩码时 KEEP/KEEP/KEEP | 只测试不写 | 管线状态 |
| B10 | `:244-246`（`:577-579`） | 启用测试，`GL_ALWAYS, maskRef, 255` | 比较 = ALWAYS，参考值 = maskRef | 管线状态 |
| B11 | `:247`（`:580`） | REPLACE/REPLACE/REPLACE | 纯写入 | 管线状态 |
| B12 | `:249`（`:582`） | `glDisable(GL_STENCIL_TEST)` | 关闭模板测试 | 管线状态 |
| B13 | `:260`（`:593`） | `glDepthMask(GL_TRUE)` | 恢复默认（迁移后无意义） | 删除 |
| B14 | `:263`（`:596`） | 无 GL | `EndStencil()` | 结束模板附件绑定 |

模板项的分配规则（`assignStencilRefsLike_0x6ADFBC`，`PlayerRenderTargets.cpp:511-532`，非 preview 时执行）：按顺序给每个"有父项且可绘制"的项一个 1..255 的 `writeRef`，并把同一 ref 写进它的祖先链与兄弟项的 `maskRef`。语义是"遮罩项写入模板 → 其子树只在模板值 ≤ ref 处绘制"，最多 255 个遮罩，超出即不再分配。

### C. 几何与目标（已经经渲染管理器）

| 调用点 | 所需能力 | 结论 |
|---|---|---|
| `PrivateMotionGLL.cpp:372/425`、`PlayerRenderTargets.cpp:609/662` `OperateTriangles(method,2,target,target,clip,dst,src)` | 源=目标的自拷贝三角形绘制，带裁剪矩形，UV 可为亚像素（GLL 网格用 floor/ceil） | 已有接口；任意几何接管属 G4。自拷贝（`reftar==target`）需要 G4 实现支持目标快照，且**要带模板状态** |
| `PrivateMotionGLL.cpp:566-574` `GetDrawTargetBitmap`/`GetTextureForRender(true,&clip)` | 取图层的可渲染纹理与裁剪矩形 | 已有 |
| `D3DAdaptor.cpp:124-146` `CreateTexture2D` + `FillARGB` 清屏 | 离屏 RGBA 目标与填充 | 已有 |
| 逐格调用（每个网格单元一次 `OperateTriangles`） | 批量三角形 | 建议把同一项的网格单元合并成一次 `nTriangles` 调用，减少 per-call 回退检查；非必须 |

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

## 完成条件与风险

- 完成条件：`cpp/plugins/motionplayer` 无 `gl*` 调用与 GL 头包含；含遮罩项的 motion 在 `software` 与 `hardware` 下帧哈希 C1 一致；`hardware` 下回退汇总不再出现 `Ps*Blend`/`OperateTriangles`。
- 风险：模板语义是 `LEQUAL` 对 8 位 ref，255 个遮罩上限与现状一致；D3D 路径的 `writeRef` 分支写掩码为 `maskRef`（GLL 同），迁移时照抄，不要"修正"。
- 风险：hardware 下 `GetTextureForRender` 返回的是混合纹理，GPU 直接绘制后 CPU 镜像失效，`D3DAdaptor` 的 `GetScanLineForRead` 捕获需要先同步（G6 范围）。
- 未验证：模板附件纹理在 Android/Linux 驱动上的支持（G9）。
