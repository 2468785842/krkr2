# macOS SDL_GPU 稳定化：验收口径、现状与剩余工作

Status: proposed

把"在 macOS 上把 SDL_GPU 后端做稳"的口径、已完成项与剩余项集中在一页；实现与操作细节在
[docs/subsystems/render-presentation.md](../../../../docs/subsystems/render-presentation.md)、
[游戏与交互测试](../../../../docs/guides/game-testing.md)。范围只有 macOS arm64；Windows/Linux/
Android 未构建、未验证，vcpkg 基线未动。

## 现状事实

| 项 | 事实 | 位置 |
|---|---|---|
| 后端与开关 | `hardware` 为 SDL_GPU 合成后端，按方法名接管；接管由 `KRKR2_GPU_COPY=1` 打开（`AlphaBlend_d` 例外），默认关闭 | `cpp/core/environ/sdl3/SdlGpuRenderManager.cpp` |
| 设备 | 引擎合成与宿主呈现共用一台 `SDL_GPUDevice`（`AcquireSharedDevice()`），跨进程唯一、at-exit 销毁 | `cpp/core/environ/sdl3/SdlGpu.cpp` |
| 呈现 | macOS + `renderer=hardware` 默认走 SDL_GPU swapchain；`KRKR2_GPU_PRESENT=0/false/off/no` 关闭 | `cpp/core/environ/sdl3/SdlHost.cpp` |
| 开关语义 | 所有布尔开关共用 `EnvSwitch.h`：未设/空/空白取默认，`0|false|off|no` 关，其余非空为开 | `cpp/core/environ/sdl3/EnvSwitch.h` |
| 着色器 | 构建期 GLSL→SPIR-V/MSL；工具链缺失降级为空，`Supported()` 为假、`hardware` 退回软件 | `cpp/core/environ/CMakeLists.txt`、`sdl3/gen_shaders.py` |
| 文字 | 逐字形走 `ApplyColorMap` 族，已接管；字形快速路径因 `IsSoftware()` 恒真仍不可达 | `cpp/core/visual/impl/LayerBitmapImpl.cpp`、`cpp/core/visual/TextComposeRoute.h` |

## 性能基线

旧基线（2026-12-08，`tracy-csvexport -e`）：软件 1.18ms/帧（1038 帧）、hardware 2.93ms/帧
（738 帧），readback 42%、upload 23%、copyrect 6%。两处偏差：硬件那次运行在第 7 步 checkpoint
断言失败后中断、软件到第 11 步；两端 checkpoint 区域哈希当时都已过期。

现状（t8/t19，同会话配对、定步 1040 帧无丢帧）：`engine.frame` inclusive 软件 0.811ms vs
hardware+GPU_COPY 2.241ms（**2.2–2.8 倍**，五种口径交叉一致），self 两侧相同 → 慢在搬运不在计算。
增量里 87% 是每帧整层回读与上传。**因此不翻转 `KRKR2_GPU_COPY` 默认值**，判据、数据与翻转触发
条件见 [GPU 合成转正判定](2026-12-09-gpu-composite-flip-decision.md)。

硬门限：任意阶段 `hardware` 不高于同会话软件基线；软件侧劣化 ≤5%；同一后端连跑两次每帧均值
偏差 ≤5%。阶段目标 A 算子补齐 ≤3.10ms、B 文字上 GPU ≤2.50ms、C 呈现转正 ≤1.10ms、D 权威纹理
≤1.10ms 且 upload 均值 ≤100µs——A/B 已达成，C 的端到端门限未达成（见上），D 未开工。

## 正确性口径

- **C1 合成等价**：同场景同 `steps`、步骤集合一致时，引擎软件帧跨后端逐帧 `max_delta<=1` 且超阈
  （>1）像素数为 0（`pixel_diff.py --threshold 1` 退出 0 且 `over=0`）；同一后端连跑两次 `max_delta=0`。
- **C2 呈现等价**：窗口呈现帧（固定像素尺寸、虚拟时钟、同一帧号）允许亚像素采样边界例外，但须
  `max_delta<=32`、超阈（>1）占比 ≤0.1%，差异包围盒落在 1 像素宽边线；视频叠加层另需独立阈值。
- **C3 算子级**：每个 GPU 算子至少一条单元测试对软件公式，逐通道容差 ≤3；读目标像素的算子必须有
  "两种运算结果必须不同"的用例。
- **C4 全量**：`ctest` 全绿；有进程级资源的目标另跑单进程随机顺序（`sdlgpu_single_process`）。
- **C5 GPU 生效自证**：`[gpu] 接管 …` 行、`render.gpu.*` zone、`[gpu] shared SDL_GPUDevice created`
  三者之一出现才说明 GPU 真在跑；软件侧阴性对照必须一条都没有。
- **C6 不静默失效**：未实现算子按"物化→软件→整幅上传"回退且计数可见（`[gpu-fallback] summary`）。

## 已完成（按原计划编号）

| 计划项 | 状态 | 证据 |
|---|---|---|
| 基座：判据可复现 | 完成 | `tools/trace/window_parity.py`、`text_parity.py`、`scene_matrix.py`；`pixel_diff.py` 的 `--max-delta/--max-ratio`；tslm 黄金值已按软件路径重采 |
| 回退计数 | 完成 | 七类分类 + `[gpu] 回退 <方法>：<原因>` + `KRKR2_GPU_STATS` 的 `[gpu-fallback] summary` |
| 算子补齐（两批） | 完成 | 接管方法数 34→37，`scene_matrix --check` 通过；`Add/Darken/Lighten` 的 opa<255、sopa/negativeMul 查表、`ConstAlphaBlend` 接线均在单测与 blend-matrix 上验过 |
| 文字合成上 GPU | 完成（方案 A） | `ApplyColorMap`/`_d`/`_a`、`RemoveOpacity` 接管（text-clip 两后端逐位相等）；快照改为只拷绘制矩形（-99%/-93% 单测、tslm -56%/-55%）；方案 B 字形图集未启动 |
| 呈现转正 | 完成 | macOS 默认 swapchain、失败回退 SDL_Renderer、视频与光标自带实现；窗口对拍 blend-matrix 1/0、tslm 20/198（0.006%） |
| 共享设备（原 B4 阻断项） | 完成 | 单台 `SDL_GPUDevice` + at-exit 销毁，见 [宿主退出路径与共享设备销毁点](../../implemented/architecture/2026-12-09-host-exit-and-shared-device.md) |
| 文案与文档对齐 | 完成 | `RenderHost.cpp` 的"GPU compositing is not implemented yet"已改写；docs 四页同步（t16） |

## 剩余工作与已知缺口

1. **D 阶段（权威纹理/按需物化）未开工**：readback 仍是每帧常数（约 0.9ms/帧），是翻转的唯一硬
   阻断；触发条件见 flip note。
2. **子区域回退 1141 次/13 步**：`AlphaBlend_d` 893、`ConstAlphaBlend_SD` 124、`_SD_d` 124 在局部
   矩形上回退，因为两条专用路径还要求整张目标；一般双采样路径已有 `MakeBlendRegion`，改造它们
   是最划算的一刀。数字与位置见 [纹理呈现 §合成覆盖率](../../../../docs/subsystems/render-presentation.md
   #合成覆盖率与已知缺口)。
3. **`SdlGpuFrame` 尺寸未校验**：只校验 `device`；`width/height` 只写不读（present 的 viewport 由
   图层尺寸与 letterbox 算出、UV 固定 [0,1]），今天不越界，但将来用它算 UV/裁剪必须先补 SDL 侧
   尺寸核对。
4. **`IsSoftware()` 转发保留**：`hardware` 向引擎报告自己是软件，13 处分支按软件走。
   `LayerBitmapImpl.cpp` 的文字快速分支因此不可达（已记技术债），motionplayer 的裸 GL 调用是翻转
   转发前的阻断项。影响面与决策见 [IsSoftware() 转发的影响面](2026-12-09-issoftware-forwarding.md)。
5. **视频叠加层**：GPU 呈现会画 overlay（`DrawVideoGpu`），但截帧钩子不含 overlay，`0 差异` 不等于
   "画了"；对拍阈值例外（`max_delta=61`、0.6%）见[游戏与交互测试](../../../../docs/guides/game-testing.md#窗口呈现对拍有头)
   与[视频覆盖层验证](../../implemented/testing/2026-12-09-video-overlay-verification.md)。

## 完成条件

C1~C6 全绿；单进程随机顺序与 `ctest` 都通过；两后端无头对拍与窗口呈现对拍各有一条固定命令；
`hardware` 在 macOS 默认可用（呈现默认、合成默认关）并写明未验证平台；docs 已同步。

## 风险与回退

- 着色器工具链缺失会让 GPU 静默禁用：GPU 验收先过 C5。
- 浮点混合与定点查表不可能逐像素相同，C1/C2 容差是唯一防线；超出就修公式，不放宽口径。
- `KRKR2_GPU_COPY` 默认关闭期间，`hardware` = 软件合成 + GPU 呈现；文档必须始终写清两个开关独立，
  否则"对拍通过"会被误读成"合成走 GPU"。
- 软件后端始终保留：基准与低端回退，`"software"` 注册不得移除。
