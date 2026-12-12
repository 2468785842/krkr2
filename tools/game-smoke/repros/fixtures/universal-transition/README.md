# universal-transition

Role: 引擎级覆盖 `UnivTransBlend` / `UnivTransBlend_d` / `UnivTransBlend_a`——通用转场（rule 图像 + `vague` 软边）专用的双纹理混合。这三个方法只由 `tTVPUniversalTransHandler`（转场名 `"universal"`，`TransIntf.cpp:719`/`:782`）派发；`sd-transition` 夹具驱动的是 `crossfade` → `ConstAlphaBlend_SD` 族，**不是**这里。

Lifecycle: 长期；G2/G2b 的引擎级回归入口。改 `UNIVERSAL_CELLS` 表后要重跑基线并更新本页。
Platform: 桌面；用 RPC 通道驱动，需要能创建窗口的会话（window 组）；frame 组只需要无头宿主。
Needs: `krkr2`（`--rpc=stdio` 支持的构建）+ Python 3.11+；驱动 `tools/game-smoke/repros/universal_transition_probe.py`（已注册 ctest `universal-transition-runtime`）。

## 为什么需要驱动

转场只在过渡图层被再次完成时推进；TJS 的每帧钩子（`Timer`、`onPaint` 自更新）在 headless/截帧宿主使用的虚拟时钟下不触发。静态 `startup.tjs` 无法推进相位，必须由驱动逐帧 `step(1)` 后调用 `transitions[i].update()`。

## 覆盖表

`UNIVERSAL_CELLS` 是唯一数据源，每行 `[目的图层类型, vague]`：

| 目的类型 | `vague` | 分支（`TransIntf.cpp:880`） | 方法名 |
|---|---|---|---|
| `ltOpaque` | 64 | switch（`Vague < 512`） | `UnivTransBlend` |
| `ltAlpha` | 64 | switch | `UnivTransBlend_d` |
| `ltAddAlpha` | 64 | switch | `UnivTransBlend_a` |
| `ltOpaque` | 1024 | lerp（`Vague >= 512`） | `UnivTransBlend` |
| `ltAlpha` | 1024 | lerp | `UnivTransBlend_d` |
| `ltAddAlpha` | 1024 | lerp | `UnivTransBlend_a` |

每个 band 是同尺寸 holder + 填满 holder 的过渡图层 + 隐藏的同尺寸过渡源，`beginTransition("universal", false, ts, %[time: (255+vague)*10, vague: …, rule: <rulePath>, selfupdate: true])`。`rule.bmp` 由场景在运行时用 `saveLayerImage` 生成（三段平坦灰度 0/128/255），不需要外部素材；引擎的 8bpp 规则加载会把它转成规则值。

**产物位置**：`rule.bmp` 写在 `System.dataPath`（引擎的可写数据目录，即 `<project>/savedata/`），**不要**写成 `System.exePath`——后者在 KrKr2 里等于项目目录（`TVPGetAppPath()` 取 `TVPProjectDir`），直接对夹具目录跑（`window_parity`、手工 `--game`）会把生成物丢在 `startup.tjs` 旁边。驱动每轮把 `startup.tjs` 复制到 `out/<tag>/scene` 再跑，产物随之落在 `out/` 下；夹具目录的 `.gitignore` 另外忽略 `savedata/` 与 `rule.bmp` 兜底。驱动跑完会断言仓库树没有新增未跟踪文件（`git status --porcelain` 前后对比），发现即判失败。

## 判据

- **reference 组**（RPC `screenshot(target=frame)` 的引擎软件帧）：两后端 `max_delta=0`、超阈 0。本夹具的混合是整数查表/阈值运算，GPU 按软件公式复刻，因此不接受 1 级容差；`--max-delta` 只作为平台排障时的显式放宽开关。
- **window 组**（真实窗口截帧 `screenshot(target=window)`）：同样 `max_delta=0`、超阈 0；无显示服务的 CI 上这一组不可用，驱动会记 note 并跳过该组，不把环境差异判成缺陷。
- **接管**：hardware 日志必须出现 `[gpu] 接管 UnivTransBlend`、`…_d`、`…_a` 三条；`[gpu-fallback]` 汇总里不应出现 `transSwitch` / `transVariant` / `transParam`（驱动带 `KRKR2_GPU_STATS=1`）。software 侧不应有 `[gpu]` 行。
- **确定性**：`--repeat 2` 要求同一后端两次运行的同一组帧逐字节相同。

证据分级沿用 `tools/game-smoke/core/backend_evidence.py`：hardware 侧出现上述接管行记 `gpu` 级；显式跑在 software 渲染器记 `software` 级；两者都没有判失败（防两侧都没画的假通过）。默认**不**硬要求接管（CPU-only CI 上 hardware 会回退软件），只有 `--require-gpu` 才要求。

## 覆盖到哪一层（如实）

- 覆盖：`"universal"` 处理器的真实派发、三种目的类型 × 两条 `vague` 分支、GPU 接管、与软件逐字节 0 差、`transSwitch`/`transVariant`/`transParam` 无回退。
- **不**覆盖：switch 与 lerp 两条公式的**像素级隔离**。驱动默认 100 帧（相位约 52%），此时本夹具的 rule 值都落在软边带里，两条公式给出相同结果；把帧数加到 300 时 switch band 已到 `src2` 终点、lerp band 仍在过渡带，但那是相位不同而不是公式判别。switch/lerp 的逐字节公式 oracle 仍在 `sdlgpu_tests` 的单测里。
- 不覆盖半透明源（本夹具的 src1/src2 都是不透明色块）。

## 命令

```sh
python3 tools/game-smoke/repros/universal_transition_probe.py \
    --engine <krkr2> --output-dir out/universal-transition
```

`--renderer software|hardware` 可只跑一侧（此时报告注明只跑一侧、没有跨后端像素对比）；`--require-gpu` 给确定有 GPU 的 CI 用。