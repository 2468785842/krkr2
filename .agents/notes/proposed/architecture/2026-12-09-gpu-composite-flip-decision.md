# GPU 合成转正判定：暂不翻转 `KRKR2_GPU_COPY` 默认值

Status: proposed

结论：**不翻转**。当前 `renderer=hardware` 保持“软件合成 + GPU 呈现”
（`KRKR2_GPU_COPY=1` 才开 GPU 合成）。在 macOS 上 GPU 合成的端到端每帧时间仍是
软件合成的 2.2–2.5 倍，硬门限“端到端不明显劣于软件”没有达成；翻转会把每帧多出的
1.1ms 全部带给 macOS 用户。

## 测量口径

同一份二进制、同一会话、同一游戏（tslm 副本，headless，seed 0，虚拟时钟）：

| 口径 | 做法 | hardware 含义 |
|---|---|---|
| Tracy（定步） | `--rpc=stdio` 每 10 帧一次 `step`，共 1040 帧，`tracy-capture -m 8192` | 三个配置都稳定拿到 1040 帧，无丢帧 |
| Tracy（自由跑） | `--headless --frames=1038`，采集期间会丢帧（`engine.frame` 计数 < 1038） | 仅用于交叉核对，不用于判定 |
| 无插桩墙钟 | 每配置跑 200 与 2200 帧各 5 次，取斜率 `(t2200-t200)/2000` 的最小值 | 与 Tracy 的 instrument 开销无关 |

判据只用 **inclusive 对 inclusive**（端到端帧时间），self 同表列出但不用于判定：
t23 已证明两个口径会给出相反结论（hardware self 更低、inclusive 更高）。

## 数据（engine.frame，ms/帧）

| 配置 | Tracy 定步 inclusive | Tracy 定步 self | 墙钟斜率最小 | CPU 斜率最小 |
|---|---|---|---|---|
| software | 0.728 | 0.661 | 0.327 | 0.336 |
| hardware（软件合成 + GPU 呈现，即当前默认） | 0.897 | 0.777 | 0.350 | 0.365 |
| hardware + `KRKR2_GPU_COPY=1`（GPU 合成） | **1.838** | 0.634 | **0.710** | **0.812** |

自由跑口径的交叉核对（会丢帧，样本偏重帧）：software 1.100（1038 帧）、
hardware+GPU_COPY 2.454（666 帧），比值 2.23；t8 在 t26 之前采到 1.268 vs 2.836（2.24）。
定步口径比值 2.52、墙钟最小比值 2.17、CPU 最小比值 2.42——**五种口径一致落在 2.2–2.5 倍**，
没有一种显示 GPU 合成不比软件慢。注意本轮机器负载很高（load average ≈ 20.8，多个队友
并行构建/跑引擎），墙钟绝对值不可当基准，只能看同一会话内的配对比值。

上表定步数据采于二进制 sha256 `9bb79949…`。树在测量期间仍被 t29 改动，重建成
`afe5cddd…` 后同一套定步流程复采（同一会话、1040 帧、无丢帧）：software inclusive
0.811 / self 0.724，hardware+GPU_COPY inclusive **2.241** / self 0.725，比值 **2.76 倍**；
增量 1.430 ms/帧 的构成是 readback 0.900（62.9%）、upload 0.189（13.2%）、copyrect 0.083、
snapshot 0.082、blend2 0.005（合计 87.9%）。两次重采的比值区间是 2.5–2.8 倍，方向一致。

## 差距构成（定步口径，相对 software 的每帧增量 1.110ms）

| zone | self ms/帧 | 占增量 |
|---|---|---|
| `render.gpu.readback` | 0.809（719 次/1040 帧，单次 1.17ms） | 72.9% |
| `render.gpu.upload` | 0.161（959 次，单次 0.18ms） | 14.5% |
| `render.gpu.copyrect` | 0.074（643 次） | 6.7% |
| `render.gpu.snapshot` | 0.076（837 次） | 6.8% |
| `render.gpu.blend2` | 0.005 | 0.4% |

即 **87.4% 的增量是每帧把图层回读到 CPU 再传回 GPU**（t12 的 `GpuValid`/`CpuValid`
拆分与 t26 的区域快照已经把这部分从 t23 的水平压下来，但没有改变“每帧整层物化”的
结构）。GPU 合成自身计算（self 0.634）确实低于软件（0.661），慢的是搬运。

## 翻转前必须满足的触发条件

1. **readback 不再是每帧常数**：只在显式物化（`Layer.getPixel`、存档缩略图、插件直写
   扫描线）时回读，对应稳定性方案的“D 权威纹理”阶段；目标是每帧 readback 趋零。
2. **文字/合成不再触发整层物化**：`ApplyColorMap` 族当前每次绘制都物化目标，t26 已按
   矩形裁剪，但仍需按字形/批次收敛。
3. **同一会话配对复测**：software 与 hardware+GPU_COPY 各自 inclusive 与 self 都要采，
   端到端不明显劣于软件才翻转；届时另需 `--repeat 2` 的确定性数据与 `window_parity`
   的 reference/window 两组门限。
4. **关闭方式语义补齐**：已落地——`KRKR2_GPU_COPY` 与其他布尔开关统一走
   `cpp/core/environ/sdl3/EnvSwitch.h`，`0`/`false`/`off`/`no`（大小写不敏感、允许空白）
   都算关闭，空串按默认（关闭）；默认值仍是关闭。单测覆盖取值表，语义见
   [纹理呈现](../../../../docs/subsystems/render-presentation.md#sdl_gpu-呈现转正macos-默认开启)。
5. **视频叠加层的验证手段**：截帧钩子（`Capture`/`CaptureGpu`）只重绘图层源纹理，
   不含视频与虚拟光标，所以 `window_parity` 无法证明叠加层；本轮的窗口级实测见下。

## 顺带纠正一条记录

“GPU 呈现根本不画视频”不成立：`DrawVideoGpu` 在 `PresentGpu` 内部被调用
（`cpp/core/environ/sdl3/SdlHost.cpp`），窗口（swapchain）路径确实画视频与光标。
用自制的 raw YV12 AVI 夹具 + 按窗口 id 抓帧实测：GPU 呈现窗口上有 5440 个红样本与
5355 个绿样本（overlay 左右半色），与软件后端一致。真正缺的是**截帧钩子不含 overlay**，
所以截帧能得到“0 差异”其实是“两边都没截到叠加层”。这不是翻转的功能阻断项，是验证
手段的缺口。

## 2026-12-10 复测：差距收窄，但仍未达门限

上传缓冲复用（`e7e74dc`）、子矩形接管（`28aab87`/`ce4f0c6`）与呈现引用（`914d681`）
落地后按同一"无插桩墙钟/CPU 斜率"口径复测（Release，`out/macos/release`，tslm 副本，
headless，seed 0，200→2200 帧、每档取 3 次最小值）：

| 配置 | 墙钟斜率 | CPU 斜率 |
|---|---|---|
| software | 0.501ms/帧 | 0.462ms/帧 |
| hardware（软件合成 + GPU 呈现，当前默认） | 0.594ms/帧 | 0.651ms/帧 |
| hardware + `KRKR2_GPU_COPY=1` | 0.666ms/帧 | 0.766ms/帧 |

差距从 2.2–2.8 倍收敛到 1.33 倍（GPU 合成），默认硬件（软件合成 + GPU 呈现）为 1.19 倍。
`KRKR2_GPU_STATS=1` 显示回读已不是主因：600 帧 snapshots=426 但 `snapshotUs` 合计仅 29.6ms
（0.05ms/帧），uploads=296/866MB；剩余差距是 GPU 提交与混合本身。回退合计 1 次（`Copy` 缩放）。

**口径修正**：上面这组 headless 斜率里，每帧的帧哈希会强制 `GetSoftwarePresentationFrame`
（GPU 合成时=整幅回读，软件合成时=整幅 memcpy+FNV），两档都测得偏大。改用窗口模式
（`--frames`，无 RPC 哈希，仍含 16ms 帧节拍）比较 CPU 斜率更贴近真实使用：

| 配置（Release，600→2400 帧） | CPU 斜率 |
|---|---|
| software | 0.884ms/帧 |
| hardware（软件合成 + GPU 呈现） | 1.068ms/帧 |
| hardware + `KRKR2_GPU_COPY=1` | 1.067ms/帧 |

窗口口径下 GPU 合成与"软件合成 + GPU 呈现"持平（都约 1.07ms/帧），比软件高 21%。
**结论不变：仍不翻转默认值**；触发条件保持"GPU 合成 ≤ 软件基线"，验收须用窗口 CPU 斜率，
不能用 headless 帧哈希口径。回读与上传的定论以窗口为准（无强制回读）。

```sh
cmake --preset macos-tracy -B out/macos/team-present-tracy \
    -DVCPKG_INSTALLED_DIR=$PWD/out/macos/tracy/vcpkg_installed
cmake --build out/macos/team-present-tracy --parallel 4
# 定步 Tracy（每 10 帧一次 step、1040 帧）与墙钟斜率脚本都是本机临时脚本，
# 只放在 out/；命令形态见上面“测量口径”一节。
KRKR2_GPU_COPY=1 out/macos/team-present-tracy/bin/krkr2/krkr2.app/Contents/MacOS/krkr2 \
    --game out/game-smoke/tslm/games/tslm --headless --frames=1100 --seed=0 --set=renderer=hardware
```

## 未验证与风险

- 本轮数据来自 dirty working tree（t29 的 `[gpu-fallback]` 计数与快照复用等改动在途），
  已按二进制 `9bb79949…` 与 `afe5cddd…` 各采一次（比值 2.5 与 2.8）；树稳定后仍应再采
  一次作为最终门限，数值可能变化，结论（远高于 1 倍）不会变。
- 定步口径的两次采样之间插了 RPC 等待，绝对每帧时间比自由跑低（缓存/带宽压力不同），
  只能用于口径内配对比较。
- 未在 4K/大字号文字场景复测；readback 占比随图层面积线性增长，分辨率越高差距越大。
