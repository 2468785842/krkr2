# sd-transition

Role: 引擎级覆盖 `ConstAlphaBlend_SD` / `_SD_d` / `_SD_a`——转场（crossfade）专用的双纹理
混合；这三种方法只有 `tTVPCrossFadeTransHandler::Blend` 会派发。
Lifecycle: 长期；`tools/trace/scene_matrix.py --check` 解析这里的 `TRANS_CELLS`。
Platform: 桌面；用 RPC 通道驱动，不需要显示服务。
Needs: `krkr2`（`--rpc=stdio` 支持的构建）+ Python 3.11+；驱动 `sd_transition_probe.py`。

## 为什么需要驱动

转场只在“过渡图层被再次完成”时推进；TJS 的每帧钩子（`Timer`、`onPaint` 自更新）在
headless/截帧宿主使用的虚拟时钟下不触发（`Timer` 的对象已建、`interval`/`enabled` 已设，
但回调不跑）。所以静态 `startup.tjs` 无法推进 crossfade，必须由驱动逐帧 `step` 后调用
`transitions[i].update()`：

```sh
python3 tools/game-smoke/repros/sd_transition_probe.py \
    --engine <krkr2> --output-dir out/sd-transition --frames 100
```

## 几何约束（GPU 接管条件）

`TryGpuSdBlend` 要求目标、图层副本、过渡源三张纹理同尺寸，且目标矩形从 (0,0) 起。每个带
因此是“同尺寸 holder + 填满 holder 的过渡图层 + 隐藏的同尺寸过渡源”。

## 判据

- 像素：软件 vs 硬件（`KRKR2_GPU_COPY=1`）同一相位帧 `max_delta<=1`、超阈 0；
- 接管：硬件日志必须出现 `[gpu] 接管 ConstAlphaBlend_SD`、`..._SD_a`、`..._SD_d` 三条。
两条都满足才算覆盖；只有像素一致可能是两端都回退了软件。
