# macOS SDL_GPU 稳定化：按日期的过程记录

服务于 [2026-12-09-macos-gpu-stability.md](2026-12-09-macos-gpu-stability.md)。正文只留现状、
决定与入口；这里保存按日期展开的现象、定位路径、命令与当时的数字，追溯时读取。
数字只对应当时的构建与夹具，不能当作当前基线（当前门限见正文的验证节）。
合并 CLI/settings 前的命令写作 `--set=renderer=x`，现在写作 `--renderer x`；下文保留历史原样。

## 2026-12-10 进展（窗口 + RPC 口径）

把 GPU 路径放进"窗口控制模式"（`--rpc=stdio` 无 `--headless`，逐帧 `step`）里测，
顺带修了三处与控制层无关的固定开销（均已提交）：

- `4f31e52`：控制循环先派发再空闲等事件，命令到达时用用户事件唤醒 `SDL_WaitEventTimeout`，
  逐帧 `step 1` 不再每帧多付 16ms。
- `e7e74dc`：`HybridTexture::EnsureGpu` 的上传缓冲按线程复用（原来每次上传新建并清零整幅缓冲，
  1280x960 约 4.9MB）。logo 段 hardware 30.8→19.6ms/帧，游戏内 14.4→8.4ms/帧。
- `e0bb61f`：控制层帧快照复用缓冲，拷贝失败时保留上一帧，逐帧 `step` 不再重复分配 5MB。

本轮落地的 GPU 改动（均已提交）：

1. **呈现引用取代租约，消掉每帧写时复制**（`914d681`）。`TextureLease` 的 `AddRef` 把引擎
   纹理引用计数抬到 2，`Independ()` 每帧判共享并复制整幅纹理（`sample`：logo 段主线程 23% 在
   `CopySelf`，其下 `Independ`/`CreateTexture2D`/`EnsureGpu` 占 21%/13%/7%）。直接松开租约
   会让截帧拿到无效纹理（窗口截图全黑）；改为给 `iTVPTexture2D` 增加只保活、不计入
   `IsIndependent()` 的呈现引用，并在引擎绘制前等上一帧 GPU fence。hardware 逐帧
   19.6→7.1ms（logo）、8.4→2.4ms（游戏内），900 帧基准 61.2→163.0fps、16.62→3.80ms
   CPU/帧，与 software（165.4fps/3.52ms）持平；窗口像素 `max_delta=0`。
2. **子矩形接管**（`28aab87`、`ce4f0c6`）。`ConstAlphaBlend_SD*` 与 `AlphaBlend_d` 改用
   `BlendRegion`（viewport+scissor+源原点），`[gpu-fallback]` 从 2834 降到 0；sd-transition
   与 blend-matrix 的 reference/window 对拍均 `max_delta=0`。成本在呈现引用改造后已中性
   （GPU_COPY=0 3.33→3.26ms/帧，GPU_COPY=1 3.29→3.37ms/帧）。
3. **`SdlGpuFrame` 尺寸核对**（`1d0c1c9`）：帧尺寸与源纹理不符时退回软件帧并记日志。

结论不变：GPU 合成（`KRKR2_GPU_COPY=1`）的端到端帧时间仍高于软件，默认值不翻转。

## 2026-12-10 修正：快照复用时源采样步长算错（标题页 / １.ks:65 画面不一致）

**症状**：`--set=renderer=hardware` 与 `renderer=software` 在同一场景（标题页静止帧、
推进 30 句对话后的 `１.ks:65`）画面不一致：标题页 `max_delta=254`、80.6% 像素不同，人物画被
水平条带切开、右侧按钮区发白；`１.ks:65` 为 `max_delta=188`、83.8%。无头引擎帧与窗口呈现帧
给出同一组差异，说明差异在合成结果本身，不在呈现。

**定位路径**（每步都留下可复现证据）：

1. 逐帧比对引擎帧哈希（`seed=0`，等待可见 `start` 图层后逐帧 `step 1`）：前 591 帧完全一致，
   第一处分歧在 serial 353（标题演出收尾）。
2. 在该帧导出合成调用（`OperateRect` 逐调用：方法名、目标/源矩形、纹理尺寸与指针、走了哪条
   路径）：只有 `AlphaBlend_d` 走 GPU，其余仍在 `KRKR2_GPU_COPY=0` 的软件路径；用
   `KRKR2_GPU_SKIP=AlphaBlend_d` 强制回退，哈希立刻与软件一致 → 锁定 `AlphaBlend_d`。
3. 把该调用的输入/输出落盘（目标矩形 (0,0,446,244)、源矩形 (813,44,1259,288)，两张纹理
   都是 1280x720）后发现：GPU 输出与软件公式在 108824 像素里只有 44612 个一致，且
   `dst(0,0)` 采到的是 `dst(1,1)` 附近的值 → 采样位置整体错位。
4. 根因：`gpu_blend2.frag` 的 `uvSrcOf` 用 `textureSize(uDst)`（目标快照纹理尺寸）当源采样
   步长的分母。快照纹理是"只增不减"复用的（`Device::SnapshotScratch`），画 446x244 的矩形
   时它可能是 1280x720，步长被算成 `446/1280`，源只采到左上角一小块。目标 UV 仍应用纹理
   尺寸（快照内容在纹理左上角），这条原本是对的。

**修复**：`Blend2Draw` 把本次绘制的目标矩形尺寸放进 `Rect2.zw`（`srcExtent[2..3]`），
`uvSrcOf` 只用它算步长；`uvDstOf` 保持按快照纹理尺寸换算。新增单测
"BlendAlphaD keeps a sub-rect aligned when the snapshot is reused"：先用 16x16 整层混合撑大
快照，再画 6x5 局部矩形逐像素对软件公式——在旧着色器上失败、修复后通过。

**验收（Debug，`seed=0`，`KRKR2_GPU_COPY` 保持默认关闭）**：

| 检查 | 结果 |
|---|---|
| 标题页引擎帧（`renderer=software` vs `hardware`） | 哈希相同、BMP 逐字节相同 |
| 标题页窗口呈现帧 | 引擎帧相同；窗口帧 0.06% 像素差异（边界采样，C2 口径内） |
| `１.ks:65`（30 句对话后，serial 1518） | 哈希相同（`4885317157226123633`），BMP 逐字节相同 |
| tslm 13 步黄金检查点（`--engine-arg=--set=renderer=hardware`） | 13/13 通过 |
| `ctest` | 325/325 |

`KRKR2_GPU_COPY` 不是软件/硬件开关，`--set=renderer=software|hardware` 才是；本轮所有对拍都
保持 `KRKR2_GPU_COPY` 关闭，`hardware` 仍然只是"软件合成 + GPU 呈现"，`AlphaBlend_d`
与文字合成两条不受该开关限制的接管路径才是被验证的对象。

## 2026-12-10 复测：steps.json 两后端速度（含 `KRKR2_GPU_COPY=1`）

同一份 `tools/game-smoke/games/tslm/steps.json`、同一私有副本、`seed=0`、每次
`--purge-savedata`，两后端 13/13 检查点全过，帧序列一致（serial 702）。行是端到端
`run_steps.py` 全程（含启动、截图与区域哈希），括号里是只算推进的每帧耗时：

| 构建 | 配置 | 耗时 | 每帧 |
|---|---|---|---|
| Debug | `renderer=software` | 9.82 s（三次均值） | 13.1 ms |
| Debug | `renderer=hardware`，`GPU_COPY` 关 | 12.51 s | 16.9 ms |
| Debug | `renderer=hardware`，`GPU_COPY=1` | 10.83 s | 15.1 ms |
| Release | `renderer=software` | 1.46 s（暖机后） | 2.00 ms |
| Release | `renderer=hardware`，`GPU_COPY` 关 | 2.18 s | 3.01 ms |
| Release | `renderer=hardware`，`GPU_COPY=1` | 2.92 s | 4.11 ms |

读法：

- **Release**：`GPU_COPY=1` 约为软件的 2 倍、比 `GPU_COPY=0` 再慢 37%。这条无头流程每步都要
  截图/区域哈希，GPU 权威纹理时每次都要整层回读；Release 的 CPU 混合本来就快，同步开销摊不掉。
- **Debug**：方向相反，`GPU_COPY=1`（10.83 s）比 `GPU_COPY=0`（12.51 s）快 13%，因为 Debug 的
  软件混合慢，GPU 省下的计算超过同步开销；但仍慢于 software。
- 结论不变：**默认值不翻转**。翻转前提是窗口内连续渲染场景的端到端帧时间不高于软件。

### 带窗口复测（同一份 steps.json，真实窗口，`--windowed`）

| 构建 | 配置 | 全程耗时 | 600 帧连续推进 |
|---|---|---|---|
| Release | `renderer=software` | 6.07 s | 0.70 ms/帧 |
| Release | `renderer=hardware`，`GPU_COPY` 关 | 6.12 s | 0.73 ms/帧 |
| Release | `renderer=hardware`，`GPU_COPY=1` | 6.05 s | 0.68 ms/帧 |
| Debug | `renderer=software` | 10.57 s | 1.00 ms/帧 |
| Debug | `renderer=hardware`，`GPU_COPY` 关 | 12.94 s | 1.27 ms/帧 |
| Debug | `renderer=hardware`，`GPU_COPY=1` | 12.44 s | 0.77 ms/帧 |

带窗口后 Release 三种配置的每帧耗时几乎相同（0.68–0.73ms），呈现与 RPC 命令开销盖过了
合成差异；全程耗时（6.0–6.1s）主要由控制面决定（`wait_layer` 每帧一次 `state` 快照 +
两次截帧），三配置差异在 1% 内。Debug 下 `GPU_COPY=1` 仍优于 `GPU_COPY=0`（0.77 vs
1.27ms/帧），与无头结论一致。

窗口下最初检查点哈希与无头不一致（`55a6d573e4ea` vs 黄金 `600f7ffe…`），原因不是时钟：
控制通道早已让窗口宿主用虚拟时钟，逐帧哈希与无头完全一致；差异来自 `screenshot` 在窗口
宿主上取的是窗口像素（letterbox 后的 2560×1384）。给控制协议加 `target=frame`（写引擎软件
帧）后，`run_steps.py --windowed` 默认用它，窗口运行的检查点哈希与无头黄金一致，13 步全部
通过；`--screenshot-target window` 仍可取窗口像素。

### 2026-12-10 三角形/透视：轴对齐四边形接管 + 窗口黄金对比

`OperateTriangles`/`OperatePerspective` 原来整条转发软件。现在若四边形退化成轴对齐矩形
（软件自己也有同样的捷径），按软件同款换算——`tTVPRect` 截断、裁剪矩形 `rcclip` 求交、
源矩形按比例收缩——转成一次矩形算子派发，能否上 GPU 交给已有的矩形路径。换算逐行对齐软件，
所以结果不变，只是这条路径也能吃到 GPU 收益。

实现：`SdlGpuRenderManager.cpp` 的 `TryRectTriangles`/`TryRectPerspective` + `DispatchRectQuad`；
`isDoubleEqual`（1e-3）与 `TVPIntersectRect` 与软件同一口径。旋转、任意四边形与真正的透视
变换仍回退软件：软件用 double 逐像素做映射，GPU 只有 float，逐位对齐不成立。

**验证**（Debug，窗口，`seed=0`，`run_steps.py --windowed`，截图取引擎帧）：

| 配置 | 结果 |
|---|---|
| `renderer=software` | 13/13 通过（黄金哈希未变） |
| `renderer=hardware`，`GPU_COPY` 关 | 13/13 |
| `renderer=hardware`，`GPU_COPY=1` | 13/13 |
| 逐帧比对（软件 vs 硬件 `GPU_COPY=1`，标题演出 738 帧） | 738/738 帧哈希相同 |

tslm 的三角形调用全部是轴对齐 `Copy`（源 800×600、目标 800×600 浮点原点如 239.488，软件截断
为 239），因此这条路径在真实游戏里确实被接管；该段耗时被其它算子与呈现盖住，未测出可辨差异。

## 2026-12-10 逐项核对（已被 2026-12-11 的独立验收购代）

Debug，macOS arm64；当时 `ctest` 为 325/325、`sdlgpu_tests` 63 条，均早于本轮的权重重采样、
`AlphaBlend_SD` 接线与文字能力查询改动：

| 条件 | 结果 | 证据 |
|---|---|---|
| C1 合成等价 | 通过 | 标题页与 `１.ks:65`：引擎帧哈希相同、BMP 逐字节相同；blend-matrix 对拍 `max_delta=0` |
| C2 呈现等价 | 通过 | blend-matrix 窗口 `max_delta=0`；tslm 标题页窗口 0.06% 像素边界差异 |
| C3 算子级 | 通过 | `sdlgpu_tests` 63 条（含新增快照复用与不透明源两条） |
| C4 全量 | 通过 | `ctest` 325/325；`sdlgpu_single_process` 通过 |
| C5 GPU 生效自证 | 通过 | `[gpu] 接管 …`、`render.gpu.*`、`shared SDL_GPUDevice created` 均出现 |
| C6 不静默失效 | 通过 | `[gpu-fallback]` 分类计数；子矩形改造后几何类回退为 0 |
| 未验证平台 | 未完成 | Windows / Linux / Android 未构建、未运行 |
