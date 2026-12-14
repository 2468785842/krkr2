# GPU 合成转正判定：历史测量与口径

服务于 [2026-12-09-gpu-composite-flip-decision.md](2026-12-09-gpu-composite-flip-decision.md)。
正文只留结论、当前数据、判据与触发条件；这里保存 2026-12-09/10 的测量口径、Tracy 数据、
差距构成与复现命令，追溯时读取。合并 CLI/settings 前的命令写作 `--set=renderer=x`，现在写作 `--renderer x`；下文保留历史原样。

## 测量口径（2026-12-09）

同一份二进制、同一会话、同一游戏（tslm 副本，headless，seed 0，虚拟时钟）：

| 口径 | 做法 | hardware 含义 |
|---|---|---|
| Tracy（定步） | `--rpc=stdio` 每 10 帧一次 `step`，共 1040 帧，`tracy-capture -m 8192` | 三个配置都稳定拿到 1040 帧，无丢帧 |
| Tracy（自由跑） | `--headless --frames=1038`，采集期间会丢帧（`engine.frame` 计数 < 1038） | 仅用于交叉核对，不用于判定 |
| 无插桩墙钟 | 每配置跑 200 与 2200 帧各 5 次，取斜率 `(t2200-t200)/2000` 的最小值 | 与 Tracy 的 instrument 开销无关 |

判据只用 **inclusive 对 inclusive**（端到端帧时间），self 同表列出但不用于判定：
两个口径会给出相反结论（hardware self 更低、inclusive 更高）。

## 数据（engine.frame，ms/帧）

| 配置 | Tracy 定步 inclusive | Tracy 定步 self | 墙钟斜率最小 | CPU 斜率最小 |
|---|---|---|---|---|
| software | 0.728 | 0.661 | 0.327 | 0.336 |
| hardware（软件合成 + GPU 呈现，即当前默认） | 0.897 | 0.777 | 0.350 | 0.365 |
| hardware + `KRKR2_GPU_COPY=1`（GPU 合成） | **1.838** | 0.634 | **0.710** | **0.812** |

自由跑口径的交叉核对（会丢帧，样本偏重帧）：software 1.100（1038 帧）、
hardware+GPU_COPY 2.454（666 帧），比值 2.23；另一次采到 1.268 vs 2.836（2.24）。
定步口径比值 2.52、墙钟最小比值 2.17、CPU 最小比值 2.42——**五种口径一致落在 2.2–2.5 倍**，
没有一种显示 GPU 合成不比软件慢。那一轮机器负载很高（load average ≈ 20.8，多个队友并行
构建/跑引擎），墙钟绝对值不可当基准，只能看同一会话内的配对比值。

上表定步数据采于二进制 sha256 `9bb79949…`。树在测量期间仍在改动，重建成 `afe5cddd…` 后
同一套定步流程复采（同一会话、1040 帧、无丢帧）：software inclusive 0.811 / self 0.724，
hardware+GPU_COPY inclusive **2.241** / self 0.725，比值 **2.76 倍**；增量 1.430 ms/帧 的构成是
readback 0.900（62.9%）、upload 0.189（13.2%）、copyrect 0.083、snapshot 0.082、blend2 0.005
（合计 87.9%）。两次重采的比值区间是 2.5–2.8 倍，方向一致。

## 差距构成（定步口径，相对 software 的每帧增量 1.110ms）

| zone | self ms/帧 | 占增量 |
|---|---|---|
| `render.gpu.readback` | 0.809（719 次/1040 帧，单次 1.17ms） | 72.9% |
| `render.gpu.upload` | 0.161（959 次，单次 0.18ms） | 14.5% |
| `render.gpu.copyrect` | 0.074（643 次） | 6.7% |
| `render.gpu.snapshot` | 0.076（837 次） | 6.8% |
| `render.gpu.blend2` | 0.005 | 0.4% |

即 **87.4% 的增量是每帧把图层回读到 CPU 再传回 GPU**（`GpuValid`/`CpuValid` 拆分与区域快照
已经把这部分压下来，但没有改变"每帧整层物化"的结构）。GPU 合成自身计算（self 0.634）确实
低于软件（0.661），慢的是搬运。

## 顺带纠正一条记录：GPU 呈现确实画视频

“GPU 呈现根本不画视频”不成立：`DrawVideoGpu` 在 `PresentGpu` 内部被调用
（`cpp/core/environ/sdl3/SdlHost.cpp`），窗口（swapchain）路径确实画视频与光标。
用自制的 raw YV12 AVI 夹具 + 按窗口 id 抓帧实测：GPU 呈现窗口上有 5440 个红样本与
5355 个绿样本（overlay 左右半色），与软件后端一致。真正缺的是**截帧钩子不含 overlay**，
所以截帧能得到“0 差异”其实是“两边都没截到叠加层”。这不是翻转的功能阻断项，是验证
手段的缺口。

## 2026-12-10 复测：差距收窄，但仍未达门限

上传缓冲复用、子矩形接管与呈现引用落地后按同一"无插桩墙钟/CPU 斜率"口径复测（Release，
`out/macos/release`，tslm 副本，headless，seed 0，200→2200 帧、每档取 3 次最小值）：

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
**结论不变：仍不翻转默认值**；验收须用窗口 CPU 斜率，不能用 headless 帧哈希口径。

## 复现命令（Tracy 定步口径）

```sh
cmake --preset macos-tracy -B out/macos/team-present-tracy \
    -DVCPKG_INSTALLED_DIR=$PWD/out/macos/tracy/vcpkg_installed
cmake --build out/macos/team-present-tracy --parallel 4
# 定步 Tracy（每 10 帧一次 step、1040 帧）与墙钟斜率脚本都是本机临时脚本，
# 只放在 out/；命令形态见上面"测量口径"一节。
KRKR2_GPU_COPY=1 out/macos/team-present-tracy/bin/krkr2/krkr2.app/Contents/MacOS/krkr2 \
    --game out/game-smoke/tslm/games/tslm --headless --frames=1100 --seed=0 --set=renderer=hardware
```
