# stretch-matrix

Role: 一格一种 StretchType 与几何组合的静态缩放网格，给 "GPU 权重重采样" 和窗口/参考帧
对拍提供不依赖商业素材的场景。
Lifecycle: 长期；Linear/Cubic 的 GPU 权重重采样与 Area 回退口径的 C1 回归入口，改
`CASES`/`TYPES` 表后要重跑基线并更新本页的覆盖表与判定口径。
Platform: 需要能建窗口的桌面会话（配合 `tools/trace/window_parity.py`）；无头也能跑，
但只出软件帧。
Needs: `krkr2`（工具侧 Python 3.11+）；没有外部素材、脚本或字体依赖。

`startup.tjs` 用引擎真实入口 `Layer.stretchCopy(dx, dy, dw, dh, src, sx, sy, sw, sh, type)`
（`cpp/core/visual/layer/LayerIntf.cpp` 的 `stretchCopy`）建 5 行 × 4 列网格：**行是几何用例，
列是 `StretchType`**。同一行四格用同一个源层、同一个源矩形，所以行内差异只可能来自采样器。

## 覆盖表

源层是 96×72 的自创图案（1px 棋盘、1px 竖线/横线、1px 阶梯、孤立单像素、横向与纵向灰阶
渐变）。目的层先填固定底色，裁剪格未被盖住的部分因此是可复现颜色，不是未初始化内存。

| 行 | 源矩形 → 目的矩形 | 覆盖点 |
|---|---|---|
| `up-2x` | 64×48 → 128×96 | 精确 2 倍放大 |
| `down-noninteger` | 96×72 → 61×45 | 非整数比例缩小（0.64×/0.63×） |
| `odd-to-even` | 63×47 → 96×70 | 奇数源尺寸 → 偶数目的尺寸，非整数放大 |
| `clip-left-top` | 96×72 → 128×96 @ (-20,-14) | 目的矩形左侧/顶部越界，引擎按比例收缩源矩形 |
| `clip-right-bottom` | 96×72 → 128×96 @ (52,38) | 目的矩形右侧/底部越界 |

| 列 | `type` | 枚举 | 软件侧的采样语义 |
|---|---|---|---|
| 1 | 0 | `stNearest` | 最近邻（对照列） |
| 2 | 1 | `stFastLinear` | `RenderManager::OperateRect` 直接按 `krkr::imageops::Interpolation` 取 `Area`（枚举值 1 是 Area，不是 bilinear） |
| 3 | 2 | `stLinear` | Linear |
| 4 | 3 | `stCubic` | Cubic |

映射依据：`cpp/core/visual/render/RenderManager.cpp` 的 `OperateRect` 用
`static_cast<krkr::imageops::Interpolation>(StretchType)`，`cpp/core/imageops/ImageOps.h` 的枚举是
`Nearest=0, Area=1, Linear=2, Cubic=3`。注意 `Area` 只在源不小于目标时走面积平均；精确整数
放大（`up-2x`）会退化成最近邻，所以该行的 area 列与 nearest 列逐像素相同，这是软件参考
的行为，不是夹具缺信号。

## 判定口径

- C1（参考帧，`KRKR2_CAPTURE_REFERENCE`）：同帧号下两后端的引擎软件帧 `max_delta <= 1`
  且差值 >1 的像素数为 0。
- C2（窗口帧）：`max_delta <= 32` 且超阈（>1）占比 ≤ 0.1%；窗口是 Retina 像素尺寸，
  与参考帧尺寸不同，`window_parity` 分组比较，不能混算。
- `--repeat 2`：同一后端两次运行必须 `max_delta = 0`，否则跨后端数字没有意义。
- 夹具自检：同一帧里相邻类型列必须能看出差异。2026-12-10 基线实测（软件参考帧）
  除 `up-2x` 的 area/nearest 退化相等外，各几何行的相邻类型列 `max_delta` 在 47–236，
  即 pattern 对采样器有信号；若将来整行相邻列全为 0，先怀疑夹具而不是采样器。

整个场景不推进时间、不用定时器，捕捉模式下虚拟时钟保证同一帧号逐像素可复现。每个图层都
放进 `global.layers`：TJS 会回收没有被引用的 Layer，被回收的图层会从父图层上摘掉，网格会
静默缺格。

## 命令

```sh
python3 tools/trace/window_parity.py --engine <krkr2> \
    --game tests/smoke/repros/fixtures/stretch-matrix \
    --output-dir out/window-parity/stretch-matrix --frames 30 --repeat 2

# GPU 合成打开时再跑一次：确认缩放调用真的没有接管，而是记了回退。
python3 tools/trace/window_parity.py --engine <krkr2> \
    --game tests/smoke/repros/fixtures/stretch-matrix \
    --output-dir out/window-parity/stretch-matrix-gpucopy --frames 30 --repeat 2 \
    --env KRKR2_GPU_COPY=1 --env KRKR2_GPU_STATS=1
```

## 接管范围与回退口径

Linear/Cubic 的重采样接管不受 `KRKR2_GPU_COPY` 限制（不接管就得把整条绘制丢给软件 Resize，
属一致性能力），所以两轮的命令都要过 C1/C2，但回退计数不同。2026-12-11 独立验收（Debug，
`--frames 30 --repeat 2`）的实测口径：

| 配置 | hardware 日志 | 读法 |
|---|---|---|
| 默认（`KRKR2_GPU_COPY` 关闭） | `[gpu-fallback] summary total=5 areaScale=5`、`areaScale methods: Copy=5` | 只有 Area 列（type=1）回退；`type=2/3` 的 5 行放大/缩小全部在 GPU 上重采样 |
| `KRKR2_GPU_COPY=1` | `total=10 scale=5 areaScale=5`、`scale methods: Copy=5`、`areaScale methods: Copy=5` | `scale=5` 是 nearest 列（type=0）的自拷贝缩放，既有行为不变；Area 仍回退 |

两轮都应出现 `[gpu] 接管 Copy（权重重采样 Linear 64x48→128x96）` 与 cubic 同款行；
`KRKR2_CAPTURE_REFERENCE`/窗口帧的 `max_delta` 仍为 0（见上面的判定口径），且软件参考帧
sha256=`52474583593ada1116869a5fd302428b214b9edab9e75ab18135a5d18b19626c`
（`52474583…`）与基线一致。

注意：`[gpu] 回退 Copy` 按方法名去重只打一行，计数只看 `[gpu-fallback] summary`；`type=0`
仍是既有最近邻路径，`type=1`（Area）的变长权重表本轮仍未接管——若这两个数字变成
`total=20 scale=20`，说明重采样派发没有生效，先查着色器工具链与 `scene_matrix.json`。
