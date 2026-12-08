# blend-matrix

Role: 一格一种图层混合方法的静态网格，给窗口/参考帧对拍提供不依赖商业素材的场景。
Lifecycle: 长期；`tools/trace/scene_matrix.py --check` 用它核对覆盖矩阵，改 `CELLS` 表后要重跑。
Platform: 需要能建窗口的桌面会话（配合 `tools/trace/window_parity.py`）；无头也能跑但只出软件帧。
Needs: `krkr2`；没有外部素材、脚本或字体依赖。

`startup.tjs` 的 `CELLS` 表是唯一数据源，每行 `[draw 类型, 目的类型, holdAlpha, opacity]`：

- 目的类型 `ltOpaque`：图层直接混到不透明根图层上，`bmCopy/bmAlpha` 等基础方法；
- 其它目的类型：先建一个该类型的中间图层（目的 alpha = 160），把 draw 图层放进它里面，
  于是走到 `bmCopyOnAlpha`/`bmAlphaOnAlpha`/`bmAddAlphaOnAddAlpha` 等 `_d/_a` 变体；
- `holdAlpha` 决定 `_HDA` 变体（例如 `MulBlend_HDA`）；opacity 非 255 时用带 opa 的形式。

最后一行的填充带来自 `FILL_CELLS` 表（`[draw 类型, 填充 opacity]`）：`ColorRect(..., opa<255)`
不经图层混合，而是按 DrawFace 走填充族——`ltAlpha` → `ConstColorAlphaBlend_d`、
`ltAddAlpha` → `ConstColorAlphaBlend_a`。`ltOpaque`（dfOpaque）会走 `ConstColorAlphaBlend`，但引擎
`iTVPBaseBitmap::FillColor` 在 opa<255 时没有给该渲染方法设置 opacity，实测输出是 (254,254,254)
的未初始化结果，因此这张表刻意不含它（要覆盖得先修引擎）。

注意：这三种填充方法目前**不会被 GPU 接管**——`SdlGpuRenderManager.cpp` 的 `TryGpuFill` 在
`FillARGB/FillColor/ConstAlphaBlend/FillMask` 之外直接早退，后面处理
`ConstColorAlphaBlend*` 的分支走不到。所以填充带的像素对拍在两端一致（都走软件），
不能用它证明 GPU 覆盖；接管清单以 `[gpu] 接管` 日志为准。

整个场景不推进时间、不用定时器，捕捉模式下虚拟时钟保证同一个帧号逐像素可复现。
每个图层都放进 `global.layers`：TJS 会回收没有被引用的 Layer，被回收的图层会从父图层上
摘掉，网格会静默缺格。

```sh
python tools/trace/window_parity.py --engine <krkr2> \
    --game tools/game-smoke/repros/fixtures/blend-matrix \
    --output-dir out/window-parity/blend-matrix --frames 30 --repeat 2
python tools/trace/scene_matrix.py --method PsDiff5Blend
```
