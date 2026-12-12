# 完全 GPU 后端：缺口、阶段顺序与转正条件

Status: proposed

本页是总计划，只写缺口、顺序、判据和待定决策。已实现部分的事实见
[纹理呈现](../../../../docs/subsystems/render-presentation.md)，各专题的取舍与实测见文末入口。
基线：`dev` @ `0609a157`，clean working tree，2026-12-11 按代码核对。

## "完全"的判据

`renderer=hardware` 下，脚本可观察的绘制全部由 GPU 完成，或显式回退且可见，并且端到端不劣于软件。
软件后端始终保留为对拍基准和低端回退，`"software"` 注册不移除。

| 编号 | 条件 | 现状 |
|---|---|---|
| F1 算子 | 软件注册的全部方法名都有 GPU 实现 | 62 个注册名里 11 个未接管（见下表） |
| F2 几何 | 三角形、任意四边形、透视、旋转不因几何回退 | 只有轴对齐矩形接管 |
| F3 缩放 | 软件支持的 `StretchType` 全部接管 | Area（`stFastLinear`）回退 |
| F4 模板/目标 | `Begin/EndStencil`、`SetRenderTarget` 有 GPU 实现 | 转发软件 |
| F5 像素权威 | 每帧 readback/upload 趋零，只在显式物化时发生 | 无头每帧回读，文字与回退仍整层传输 |
| F6 插件 | motionplayer 不再依赖裸 GL 和 `IsSoftware()` 转发 | 未开始 |
| F7 平台 | 四平台的合成与呈现都有运行证据 | 只有 macOS arm64 做过端到端验证 |
| F8 转正 | `KRKR2_GPU_COPY`、`KRKR2_GPU_AUTHORITY` 默认开启 | 默认关闭，GPU 合成慢 1.4–2.0 倍 |

## 缺口清单

把 `RenderManager.cpp` 的 `RegisterRenderMethod`（含 `REGISER_BLEND_*` 宏展开）与
`SdlGpuRenderManager.cpp` 的 `IsSupportedName`、`LookupDstBlend` 两张表对照：软件共注册 62 个名字
（36 个显式名 + 26 个混合宏展开），其中 51 个已接管，未接管的 11 个如下。

| 类别 | 未接管项 | 引擎调用点 |
|---|---|---|
| 单纹理算子 | `RemoveConstOpacity`、`AdjustGamma`、`AdjustGamma_a`、`AlphaToAdditiveAlpha`、`AdditiveAlphaToAlpha`、`DoGrayScale`、`BoxBlur`、`BoxBlurAlpha` | `LayerIntf.cpp`、`LayerBitmapIntf.cpp`、`ImageFunction.cpp` 的脚本 API |
| 通用转场 | `UnivTransBlend`、`UnivTransBlend_d`、`UnivTransBlend_a`（phase/vague 规则表） | `TransIntf.cpp`，淡入淡出期间每帧调用 |
| 缩放 | `stFastLinear`（Area，变长权重表，整数倍缩小另走整数累加） | 回退并记 `areaScale` |
| 几何 | 旋转、任意四边形、透视 | `TryRectTriangles`/`TryRectPerspective` 之外整条回退 |
| 模板/目标 | `BeginStencil`、`EndStencil`、`SetRenderTarget` | `SdlGpuRenderManager.cpp:308-313` 转发；引擎核心无调用点，只有 motionplayer |
| 文字 | 字形图集；快速路径（RGB 双预乘） | 每字形一次纹理 `Update`，对话帧仍写 CPU |
| 生命周期 | 无头取帧、`Independ()`、压缩纹理全量解码、插件直写扫描线 | `HeadlessHost.cpp:333` 走软件帧 |
| 语义 | `IsSoftware()` 转发控制的 `InternalComplete2_GPU`、9-patch、motionplayer 方法集 | 见[影响面记录](2026-12-09-issoftware-forwarding.md) |

回退不是免费的：按权威模型的不变量 3，一次回退等于"整幅物化 → 软件绘制 → 整幅上传"。
所以覆盖率同时是正确性问题和性能问题，通用转场和旋转每帧回退时尤其明显。

## 阶段

顺序沿用[权威重构](2026-12-08-gpu-authority-refactor.md)的教训：先补算子，再动生命周期，最后转正。
每个阶段独立提交，验收都包含现有 C1–C6 口径（见 [macOS 稳定化](2026-12-09-macos-gpu-stability.md)）。

| 阶段 | 内容与落点 | 阶段判据 | 估算 |
|---|---|---|---|
| G0 基线 | 四平台各建一份 Release 构建，跑通现有 `sdlgpu_tests`、blend-matrix、stretch-matrix、tslm 13 步；记录同机软件/硬件配对数字 | 每个平台有一份可复现的基线，或写明阻塞原因 | 3 天 |
| G1 单纹理算子 | 补齐上表 8 个名字：着色器放 `sdl3/shaders/`，公式照抄 `tvpgl.cpp`/`blend_functor_c.h` 的整数写法，查表一律上传原表 | 每个算子有对软件 oracle 的单测和正证据断言；`scene_matrix.py --check` 通过 | 1–1.5 周 |
| G2 通用转场 | `UnivTransBlend*` 的规则表上传为常驻纹理，按 phase 采样 | sd-transition 与 tslm 转场步两后端 C1 通过，回退汇总不再出现该名字 | 1 周 |
| G3 Area 缩放 | 权重表与 `ImageOps_native.cpp` 的 `resizeArea` 同源生成，变长表按目标行分批上传或拆成两张表 | stretch-matrix 的 `areaScale` 归零，11 组几何对 `TVPImageOps::Resize` 逐通道差 0 | 3–4 天 |
| G4 任意几何 | `OperateTriangles`/`OperatePerspective` 改为真正的顶点绘制（透视校正插值、裁剪），不再换算成矩形 | imageops 夹具两后端通过事先定好的几何容差（见决策 1） | 1.5–2 周 |
| G5 字形图集 | 按[字形图集方案](2026-12-08-glyph-atlas-gpu.md)实现页、装箱、淘汰；`InternalBlendText` 传子矩形 | text-clip 系列 C1 仍为 0 差；对话场景不再出现逐帧整层上传 | 1.5–2 周 |
| G6 传输收敛 | `Independ()` 走 GPU 拷贝；压缩纹理上传不强制全量解码（※见待办）；插件直写的纹理标为软件常驻（无头取帧保持现状，见已定决策 3） | 窗口量测里 readback/upload 次数相对 G0 下降并记录 | 1 周 |
| G7 语义拆分 | `IsSoftware()` 改为只回答"像素权威在 CPU"；`InternalComplete2_GPU`、9-patch 按新语义逐处核对后切换 | 13 处调用点全部按新语义复核，`getPixel`、存档缩略图、`saveLayerImage` 结果不变 | 1 周 |
| G8 motionplayer | 用渲染管理器方法替换私有 GL 合成，模板改为 `DEPTH_STENCIL_TARGET` 或等价裁剪；之后移除 GLEW/`opengl` 依赖 | 插件夹具两后端对拍通过；全仓无 `gl*` 调用 | 1.5–2 周 |
| G9 四平台 | Windows（Vulkan）、Linux、Android 跑合成与呈现对拍；CI 增加有 GPU 的验收任务 | 每个平台有 C1/C2/C5 证据；做不到的平台在文档写明未验证 | 1–2 周 |
| G10 转正 | 满足[翻转触发条件](2026-12-09-gpu-composite-flip-decision.md)后把两个开关默认改为开启，同步 docs 四页 | 同会话配对复测端到端不明显劣于软件；`--repeat 2` 与 `window_parity` 门限通过 | 1 周 |

合计约 10–13 周（单人估算，未含真实游戏兼容性返工）。G0 可与 G1 并行，G5 与 G1–G4 无依赖，
G8 依赖 G7，G10 依赖 G5、G6、G9。

## 已定决策（2026-12-12，用户确认）

1. **任意几何的容差**：接受容差对拍。G4 的几何场景按事先定好的 `max_delta` 与超阈比例验收，
   数值在 G4 开工时写进 C1 的例外清单；其余场景仍用 `max_delta<=1`、超阈 0，不放宽。
2. **Windows 继续用 Vulkan**：不引入 dxc/D3D12。
3. **无头不再作为性能口径**：性能判定只用窗口配对量测；无头仍用于正确性对拍与帧哈希。
   `HeadlessHost.cpp` 的每帧软件帧因此不做"只在检查点物化"的改造，G6 相应缩小。
4. **motionplayer 迁移到渲染管理器**：按 G8 迁移估算，模板用 `DEPTH_STENCIL_TARGET` 或等价裁剪实现。
5. **Linux 用 WSL、Android 本轮不做**（2026-12-12 追加）：Linux 证据在一套专用 WSL 发行版里采集，
   不使用开发者的个人发行版。本机 WSL 只有 llvmpipe，因此 Linux 只能取得**软件 Vulkan 的正确性证据**，
   不算硬件证据；Android 的运行验证不在本轮范围，文档写明未验证。

## 待定决策

G4 的具体容差数值（开工时按夹具实测确定并记录）。
## 风险与回退

- 着色器槽序、16 字节 uniform 槽、`flat` 限定符这类错误编译通过但画面静默变错；
  新增采样器后必须核对生成的 `GpuShaders.h` 签名，并用"两种运算结果必须不同"的用例把关。
- 共享构建目录会污染验收数字：每人一个构建目录，验收前完整重建并记录二进制哈希。
- 工具链缺失时着色器降级为空桩，`hardware` 静默退回软件；GPU 验收先过 C5。
- 任何阶段不达标都停在原地：开关默认值不变，已落地的算子与测试保留，不回退代码。
- 四平台中若有平台无法取得 GPU 运行证据，G10 只在已验证平台翻转默认值，其余保持选开。

## 完成条件

F1–F8 逐项有证据；C1–C6 在已验证平台全绿；`ctest` 与单进程随机顺序通过；
真实游戏无头对拍和窗口呈现对拍各有一条固定命令；docs 写明默认值、未验证平台和剩余例外。

## 流程约束（G4 repair 轮起生效，G5+ 必须遵守）

- **红/绿两提交**：每个算子先提交只含用例的改动（红，提交说明里附实现前的
  失败输出：哪几条断言、计数差多少），再提交实现（绿）。禁止实现与用例同批
  提交后再回头补"红证据"。
- **历史提交的已知不可复核项**：本轮之前（G1–G4 首版、t13 repair-2）的部分
  实现与用例是同批提交的，红态输出只在提交说明里留了文字，无法再复现当时的
  失败现场——把这批提交记为"已知不可复核"，后续不再以它们作为"先红后绿"的
  证据。
- 每次修复都要在单测里断言**回退类别增量**（`FallbackCount(...)`），不静默
  回退；alpha 混合这类固定管线无法逐位复刻的路径一律整条回退、不许用几何
  容差兜底。

## 2026-12-12 G4 repair-3：Perspective 快路径删除

`TryRectPerspective` 已整体删除：软件自己的矩形分支对四点布局
`(LT,RT,LB,RB)` 会用 `dstpt[2]`（= 左下）当右下算出零宽矩形，
`TVPIntersectRect` 失败后 `processed=false`，照样落到 `WarpPerspective`。也就
是说**软件对透视四边形永远走 warp**，GPU 侧保留一条"轴对齐矩形"快路径既不
必要也必然与软件不同源。现在 `OperatePerspective` 无条件交给
`TryGpuWarpPerspective`（1:1 与缩放都是），轴对齐 1:1 的 `Copy` 逐字节 0 差，
`PerspectiveAlphaBlend_a` 记 WarpAlpha 回退、不动 WarpDrawCount。

同时把方法名判断从入口移进 `PrepareWarpQuad`：未知方法统一记 `FreeGeom`
（有单测断言增量），不再在入口静默 return。
## 2026-12-12 G6 剩余项分析：压缩纹理上传是否强制全量解码（t32，只读分析）

**结论先说**：按"GPU 压缩格式（PVRTC/ETC2/BC/ASTC）直传"理解，这项**在本仓库不存在**
——建议把 G6 行里的"压缩纹理上传不强制全量解码"划掉；唯一真实的"上传时解码"是
**CPU 侧的 LZ4/TLG5 存储容器**，而它的解码粒度是 16KB 块，**t12 的子矩形增量上传
已经把解码限制在被覆盖的块内**，没有可再收敛的空间。下面是逐条证据。

### 1. 调用链（GPU 压缩格式那条）

| 环节 | 位置 | 行为 |
|---|---|---|
| 图形加载入口 | `cpp/core/visual/GraphicsLoaderIntf.cpp:1920-1926` | `mode == glmNormal && 无缩放` 时先试 `TVPInternalLoadTexture(...)`；拿不到再走 `TVPInternalLoadBitmap`（CPU 解码） |
| 直传封装 | `GraphicsLoaderIntf.cpp:1788-1803` | `TVPInternalLoadTexture` → `TVPLoadPVRv3(stream, cb)` |
| PVRv3 直传 | `cpp/core/visual/LoadPVRv3.cpp:109-125` | `TVPGetRenderManager()->CreateTexture2D(src)`；返回 nullptr 就直接 nullptr |
| 硬件管理器 | `cpp/core/environ/sdl3/SdlGpuRenderManager.cpp:429-430` | `return Wrap(soft->CreateTexture2D(s));` —— 纯转发 |
| 软件管理器 | `cpp/core/visual/RenderManager.cpp:3206-3208` | `CreateTexture2D(tTJSBinaryStream *s) { return nullptr; }` |

因为软件管理器返回 `nullptr`、硬件只是 `Wrap(nullptr)`，**`TVPInternalLoadTexture` 恒返回
nullptr**，`GraphicsLoaderIntf.cpp:1923` 的分支每次都落到 CPU 解码的 `TVPInternalLoadBitmap`。
即：**没有任何路径把压缩格式的字节直接交给 GPU**。

旁证：PVRTC/ETC/ASTC 的实现文件仍在构建里（`cpp/core/visual/CMakeLists.txt:46-50`：
`ogl/astcrt.cpp`、`ogl/etcpak.cpp`、`ogl/imagepacker.cpp`、`ogl/pvrtc.cpp`、`PVRTCDecoder.cpp`），
但**全仓没有任何生产者调用它们的编码/解码入口**（`git grep -n "TVPEncodePVRTC\|TVPEncodeETC\|imagepacker" -- cpp/`
只命中定义与其自身 CMake 登记）。它们是 OGL 渲染器时代的遗留；OGL 渲染器已随 SDL_GPU 迁移移除。

### 2. 调用链（CPU 存储压缩那条，真实存在）

| 环节 | 位置 | 行为 |
|---|---|---|
| 存储格式选择 | `RenderManager.cpp:3118-3133` | 按 `krkr::renderhost::SoftwareStorage()` 选 `tTVPSoftwareTexture2D` / `_half` / `_lz4` / `_lz4_tlg5` |
| LZ4 分块 | `RenderManager.cpp:616-656` | 块高 `BlockH = 16384 / Pitch`（每块约 16KB 未压缩），逐块 `LZ4_compress_default` |
| 按行解码 | `RenderManager.cpp:658-663` | `DecompressLineData(line)` 把**该行所在的整块**解压（`LZ4_decompress_fast(..., blk.Height * Pitch)`） |
| 整幅解码 | `RenderManager.cpp:433-460`（`tTVPSoftwareTexture2D_compress::GetPixelData`） | 惰性整幅物化：把所有块解码进 `BmpData`（之后复用） |
| GPU 整幅上传 | `SdlGpu.h` 的 `HybridTexture::EnsureGpu` | 走 `GetPixelData()`/逐行读 → **等价于把所有块解码一遍**（不可避：GPU 不能采样 LZ4） |
| GPU 子矩形上传 | `c6eca558` 的 `Texture::UploadRect` + `UpdateMirror` | 只读矩形覆盖的行 → 只解码被覆盖的块 |

所以"上传会不会强制全量解码"的答案是：**整幅上传会（且无法避免），子矩形上传不会**，
而子矩形上传正是 t12 已经落地的那条路。没有"少解一次码"的剩余空间。

### 3. 如果要一个可断言的观测点

唯一有意义的位置是 `tTVPSoftwareTexture2D_compress::DecompressLineData`
（`RenderManager.cpp:658`）之上加两个计数器：**块解码次数**与**解码字节**，随
`KRKR2_GPU_STATS` 打一行 `[gpu-texture] lz4Blocks=… lz4KB=…`。代价约 10 行、在
visual 侧（`RenderManager.cpp`），不影响软件回退（回退走同一访问器，只是多两个自增）。

**但本轮不建议做**：这个计数器只能"观测"、不能"收敛"——它测的是"上传时解码了多少块"，
而 16KB 块已经是 LZ4 的最小单位，再往下拆会改变存储容器格式（`tTVPSoftwareTexture2D_lz4`
的分块是 `SoftwareStorage()` 契约的一部分，动它要连带改 Lz4Tlg5 与存储测试）。
若 C6 的窗口量测确实需要这条数字，再单独开最小任务。

### 4. 建议的处置

1. **划掉** G6 行里的"压缩纹理上传不强制全量解码"（本项不存在，见 §1）。
2. 若要保留一条可观测性需求，改写成"（可选）LZ4/TLG5 存储容器的块解码计数随
   `KRKR2_GPU_STATS` 输出，用于确认增量上传只解码被覆盖的块"，并降级为非阻塞项。
3. 顺带记录一条遗留：`ogl/{pvrtc,etcpak,astcrt,imagepacker}.cpp` + `PVRTCDecoder.cpp`
   已无调用者，属 OGL 时代残留；是否删除不在 G6 范围（可能被将来的压缩纹理直传方案复用），
   建议由 G10 收尾时统一判断。

### 5. 复跑命令

```sh
git grep -n "CreateTexture2D(tTJSBinaryStream\|CreateTexture2D(TJS::tTJSBinaryStream" -- cpp/
git grep -n "TVPInternalLoadTexture\|TVPLoadPVRv3" -- cpp/core/visual
sed -n '3204,3210p' cpp/core/visual/RenderManager.cpp       # 软件管理器返回 nullptr
sed -n '1920,1926p' cpp/core/visual/GraphicsLoaderIntf.cpp  # 拿不到 texture 就落 CPU 解码
git grep -n "ogl/pvrtc.cpp\|ogl/etcpak.cpp\|ogl/astcrt.cpp" -- cpp/core/visual/CMakeLists.txt
git grep -n "TVPEncodePVRTC\|TVPEncodeETC\|imagepacker" -- cpp/   # 只有定义与 CMake 登记
sed -n '616,663p' cpp/core/visual/RenderManager.cpp         # LZ4 16KB 分块与按行解码
```
