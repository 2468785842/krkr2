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

## 验证与证据分级

驱动器是 `tools/game-smoke/repros/sd_transition_probe.py`（已注册 ctest
`sd-transition-runtime`）。转场相位只能靠 RPC 逐帧 `step(1)` + 每帧
`transitions[i].update()` 推进，静态场景或 `Timer` 都不会让 crossfade 前进。

证据分级沿用 `tools/game-smoke/core/backend_evidence.py`：

- `gpu`：引擎日志出现 `[gpu] 接管 ConstAlphaBlend_SD` / `_SD_a` / `_SD_d`；
- `software`：显式跑在 software 渲染器上（软件路径的像素比对同样有意义）；
- 无：两类都没有 → 判失败（防"两侧都没画"的假通过）。

默认**不硬要求**接管：只有加 `--require-gpu`（等价于"确定有 GPU 的 CI"）才要求至少一侧给出
GPU 接管证据。像素判据不受影响——两侧都跑时跨后端对比必须有结论且通过，不能被另一侧掩盖。
`--renderer software|hardware` 可只跑一侧（例如无 GPU 环境复验软件路径），此时报告里注明
"只跑一侧，没有跨后端像素对比"。
