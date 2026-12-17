# nekopara-vol0 优化后原生调用栈与 GPU 开销复采

Status: implemented

> 后续三项已在[第二轮优化实施](2026-12-17-nekopara-vol0-optimization-round2.md)完成：几何输入签名缓存与
> 求值器点存储优化、整目标 ping-pong、参数绑定 string_view；本文保留优化后的基线数据。

## 采集身份与范围

在上一轮四项优化已实施的当前工作树（`fa6feb0d` + 未提交改动）继续采集。被测游戏仍为隔离副本
`nekopara-vol0`，无头 seed 0，从标题进入 `start.ks:18` 双立绘首场景后追加稳定帧，正常退出；
不覆盖后续剧情、窗口呈现/音频设备或其他平台。

- 原生 CPU 采样：Release `-O3 -DNDEBUG`，最终二进制 SHA-256 `87a2fcbd12c8…`。xctrace Time Profiler
  附着，额外 900 帧（总 1740 帧），正常 exit 0；55393 个 Running 样本、耗时 55.393 s CPU。
  Release 无 DWARF 源行但有局部符号，函数名可解析；中文报告中的“CPU”均为采样 CPU 时间，不是墙钟。
- 区域计时：`KRKR2_ENABLE_TRACY=ON` 的 RelWithDebInfo 重编译当前优化源码，额外 300 帧
  （1142 连接帧/1140 引擎帧），`tracy-capture -s 150`，驱动墙钟 35.45 s。Tracy 只测 CPU 侧
  zone 的编码/提交/执行区间，不是 Metal GPU 硬件时间戳；zone 可嵌套，不能直接求和。
- 传输统计：最终 Release + `KRKR2_GPU_STATS=1`，额外 300 帧，同前次干净基线的 1140 帧场景；
  引擎 exit 0、`[gpu-fallback] summary total=0 compose=0`。该次 `/usr/bin/time -l`：墙钟 34.08 s、
  user 23.62 s、sys 9.39 s、max RSS 674742272 B（约 643.5 MiB；与长时 RSS 口径不同）。

原始 trace/XML、55393 行完整栈、按线程 folded、Tracy trace/CSV、GPU summary 和驱动日志都在
`out/macos/opt-profile-20261217/post-opt/`（忽略）；基线对照来自同目录上一级已保留的 A/B 记录和
本报告引用的前一轮调查。xctrace 附着完成前标题 240 帧已基本跑完，因此标题的 CPU 热点没有进入本栈
样本；标题收益看前一份实施报告的墙钟 A/B。

## 原生调用栈：优化后去向

55.393 s 中主线程 37.740 s（68.1%），其余线程 17.653 s（31.9%）。优化前带符号调查为
68.793 s：主线程 49.303 s、其余 19.490 s；总量少 13.400 s（**-19.5%**），主线程 -23.4%。

| self 热点（主线程） | CPU 时间 | 占全部样本 | 说明 |
|---|---:|---:|---|
| `motion::sdl3::SurfaceChainEvaluator::evaluate` | 12.113 s | 21.87% | 仍为最大单函数；inclusive 13.363 s（24.12%） |
| `<deduplicated_symbol>` | 2.055 s | 3.71% | 系统库去符号帧，不臆测函数 |
| `AccelerateCrypto_SHA256_compress` | 0.871 s | 1.57% | 启动/归档/资源校验链 |
| `_platform_memset` / `_platform_memmove` | 0.738 / 0.516 s | 2.26% | 主要在图形资源/混合路径 |
| `Device::WarpMeshCopy` | 0.600 s | 1.08% | inclusive 1.483 s（2.68%） |
| `_tlv_get_addr` / `fstat` / `__sysctl` | 0.588 / 0.583 / 0.509 s | 3.03% | 运行库/文件探测 |
| `Player::bindParameterValueLike_0x6C4668` | 0.320 s | 0.58% | 参数绑定，新进入前十；inclusive 0.558 s |

Motion 路径：`Player::updateEmoteSurfaceGeometry` inclusive 14.417 s（26.03%）、`buildSubdivMesh`
inclusive 13.130 s（23.70%）。优化前 `buildSubdivMesh` inclusive 17.497 s（25.43%），绝对减少
4.367 s（约 -25.0%）；`buildMotionLinear` inclusive 从 7.283 s 降到 0.178 s，说明矩阵/三角已不再在
每个网格顶点重复；`SurfacePoint` 分配也不再是主热点。剩余成本集中在一个内联后的
`SurfaceChainEvaluator::evaluate` 循环（矩阵乘点、Bezier/图层变换与输出），不是仍缺缓存。

其余 CPU：`GpuRenderManager::OperateRect` inclusive 14.368 s（25.94%）、`Device::BlendWithDst`
5.006 s（9.04%）、`Device::Blend2Draw` 2.322 s（4.19%）、`Device::CopyRegion` 0.450 s（0.81%）、
`BaseLayer::MeshCopy` 2.234 s（4.03%）、`renderToSeparateLayerAdaptor` 7.602 s（13.72%）。
非主线程 17.653 s 的构成：`mach_msg2_trap` 9.702 s（占 worker 55.0%）、`start_wqthread` 1.795 s、
未知系统帧 1.481 s、`iokit_user_client_trap` 1.292 s、`_platform_memset` 0.636 s 等；这些栈落在
Metal/IOGPU 提交、完成与资源回收线程，不是游戏脚本或 Motion 算法。`TVPTimer::ProgressAllTimer`
inclusive 已为 0.001 s，标题的 3.309 s 轮盘追赶快照中没有再出现。

## Tracy 区域耗时：优化前后

相同 1140 引擎帧、额外 300 稳态帧；前值是优化前的调查采集（`8e7d9f28…`，RelWithDebInfo+Tracy），
后值是当前优化源码重编译。绝对墙钟受插桩影响，看同 zone 的相对变化与次数。

| zone / 位置 | 优化前 total / mean | 优化后 total / mean | 变化 |
|---|---:|---:|---:|
| `engine.frame` | 51.974 s / 45.591 ms | 33.386 s / 29.286 ms | **-35.8%** |
| `motion.progress` | 16.220 s / 10.671 ms | 10.088 s / 6.637 ms | **-37.8%** |
| `motion.draw` | 7.284 s / 4.792 ms | 5.556 s / 3.655 ms | **-23.7%** |
| `motion.draw.sla` | 7.282 s | 5.555 s | self 5.522→4.130 s |
| `render.gpu.snapshot`（L3230） | 7.989 s / 40.19 µs，198778 次 | 1.307 s / 6.57 µs，198762 次 | 均值 **-83.6%** |
| `render.gpu.blend2`（L4061） | 14.577 s / 86.80 µs，167948 次 | 9.437 s / 56.20 µs，167936 次 | total **-35.3%** |
| `render.gpu.blend2`（L2897） | 2.271 s / 93.62 µs，24259 次 | 1.456 s / 60.01 µs，24255 次 | total **-35.9%** |
| `render.gpu.copyrect`（L4094） | 2.696 s / 109.34 µs，24660 次 | 2.342 s / 94.99 µs，24658 次 | total **-13.1%** |
| `render.items.prepare` | 0.717 s | 0.488 s | **-31.9%** |
| `render.cmd.build` | 0.353 s | 0.302 s | **-14.5%** |
| `render.gpu.readback` | 0.058 s | 0.054 s | 基本不变 |

快照 zone 大幅下降与 `snapshotUs` 下降一致：合批把 copy pass 的提交并进 blend2 的共享提交，快照
只剩拷贝编码；blend2 total 下降、self 相对上升（共享提交计入该 zone）。`copyrect` 的 2.342 s 和
快照拷贝字节仍在，说明“消除快照本身”仍是下一步，而不是已解决。Tracy 1142 帧 span 从 52.81 s
降到 34.08 s（-35.5%），但这是 -O2+插桩构建，对正式 Release 的墙钟结论仍以之前的 21.9% A/B 为准。

## GPU 上传、快照、回读与同步

优化版 1140 帧的 `KRKR2_GPU_STATS=1` 关键字段：

| 字段 | 优化版实测 | 解读 |
|---|---:|---|
| `uploads` / `bytes` | 375 / 58 MB | 全部首次使用整层上传；`uploadSources=engine:375/60000KB`，另有 `glyphAtlas:35/6KB` 局部上传 |
| `wholeUploadOrigins` | `firstuse:375/60000KB, draw:5/192KB` | 无 `cpuauthority`/`snapshot`/`rendertarget` 重传，无 CPU 权威回传风暴 |
| `snapshots` / `snapshotKB` | 198762 / 18578015 KB | 约 174.4 次/帧、15.9 MiB/帧，累计约 17.72 GiB GPU 拷贝 |
| `fullSnapshots` / `fullSnapshotKB` | 7662 / 839405 KB | 整张快照约占 7662 次、819.7 MiB；其余为局部 |
| `snapshotUs` / `snapshotAllocs` | 1292181 µs / 1 | 快照池只分配一次纹理；1.292 s 为 `MakeSnapshot` 内编码耗时（合批口径） |
| `readbacks` / `readbackKB` | 83 / 50755 KB | 约 49.6 MiB；`engine:4/14400KB`、`glyphAtlas:4/16KB`、`cpuPixel:75/36339KB` |
| 同步 | `fenceWaits=83,cpuSync=83,fallbackSync=0` | 与回读次数一致；无软件 fallback |
| 局部供给 | `localUploads=35,localKB=6`，`supplyUploadBatches=35/items=35/KB=6` | 字形批次平均 1 块，批量合并空间有限 |
| 回退/镜像 | `gpu-fallback total=0 compose=0`；mirror dropped 25 次、累计 20000 KB | 无软件回退；镜像丢弃/重建是局部诊断，不是泄漏 |

对照干净基线 `5c942c4b7766…` 的相同 1140 帧：`uploads=375/58MB`、`readbacks=83/50755KB` 完全一致，
`snapshots=198778`、`snapshotKB=18573305` 基本一致，`snapshotUs=7073662 µs`；优化后
1,292,181 µs（-81.7%）与 Tracy snapshot -83.6% 相互印证。注意该内置计时不含合批后共享的最终提交，
所以不能把 5.78 s 全称为 CPU 净收益；正式 Release 正常推进 A/B 的净墙钟收益是 -21.9%，长跑
4440 帧 -12.8%，见[优化实施记录](../../implemented/performance/2026-12-17-nekopara-vol0-profiling-optimization.md)。

## 下一步优先级与边界

1. **Motion evaluator 内核（仍占主线程约 1/3）。** 当前已经是缓存后的纯求值循环，下一步须减少
   每帧真正需要求值的节点/顶点：先统计并实现控制网仿射/未变形网格早退、按几何签名缓存未变化网格，
   再评估 SIMD/float 数学；必须以现有点击/网格像素对拍，不能以丢变形换速度。
2. **GPU 快照本身（仍约 174 次/帧）。** 当前只合批，不省 17.72 GiB 拷贝；对连续 destination-reading
   blend 可做 ping-pong 目标或同一目标多笔共享/合并，先加按方法名计数验证头部；保留 region、模板、
   alpha 阈值和回读语义。GPU 侧硬件执行耗时与 shader 占用本次未采（需要 Metal System Trace/GPU
   timestamp），现有数字只能归因 CPU 编码、提交和 Metal 驱动线程开销。
3. **系统/驱动开销作为背景。** worker 的 `mach_msg2_trap`/IOKit 约 11 s CPU 在驱动内部，减少提交数
   和纹理资源寿命只能间接影响；不要把系统栈帧改写成引擎热点。`bindParameterValueLike` 0.558 s
   可作为小而独立的后续脚本绑定优化点。
4. 中文报告中的旧绝对指令/帧哈希仍受既有进程间非确定性影响；本次不用哈希判性能，GPU 像素正确性
   继续由已有 180 个 SDL_GPU 用例和官方 10/10 steps smoke 保证。未实测真实 GPU 硬件时间、完整剧情、
   窗口呈现/音频和 Windows/Linux/Android。
