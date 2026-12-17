# GPU 算子资源复用、临时纹理回收与网格顶点缓存

Status: implemented

## 决定

承接[渲染通道合并与管线缓存](2026-12-17-gpu-render-pass.md)。针对 GPU 资源生命周期、
临时/快照纹理容量回收与 Motion 网格重复上传，在 [SdlGpu.cpp](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.cpp)
和设备状态中做以下改动：

- 色彩映射、motion 遮罩、权重重采样、无模板滤镜（RGBA/R8）、高斯模糊与 BoxBlur 的管线
  改为设备级缓存，共享最近邻采样器；模板激活时仍使用提交后释放的临时管线。
- `ResampleWeighted` 按源/目标尺寸与模式缓存权重表键，键不变跳过 CPU 建表与上传。
  `GaussianBlur` 按半径重建权重纹理、内容不变跳过上传，两趟中间纹理按尺寸复用；
  `BoxBlur` 的 F32/R8 管线与采样器复用。
- [HostFrame.cpp](../../../../cpp/core/host/app/HostFrame.cpp) 每个引擎帧结束后推进设备纪元。
  `Device::AdvanceScratchEpoch` 每 30 帧释放连续 180 帧未使用的快照、重采样、
  ping-pong、Area、BoxBlur、模板与高斯暂存纹理，交 SDL 延迟回收，不等待 GPU。
- `WarpMeshCopy` 按 float 化网格点、源矩形与网格尺寸查找 LRU。首次出现的几何走共享
  顶点/上传缓冲；第二次出现才升级为专用 GPU 顶点缓冲；之后命中跳过生成与上传并把绘制
  编入当前命令批次。专用缓冲上限 16 MiB、元数据上限 1024 项；淘汰缓冲进入空闲池按容量
  复用，池总占用超限才释放。逐帧变化的网格不分配专用缓冲。

新增诊断字段 `meshCacheHits/Misses/Promotions/Evictions`、`meshCacheKB/PeakKB/LastVertexKB`
与 `scratchReaps`，口径见[纹理呈现](../../../../docs/subsystems/render-presentation.md#gpu-stats-的计数口径)。

## 证据

[两轮原始数据与构建指纹](../../../reports/2026-12-17-gpu-resource-lifecycle.json)记录旧版
（`r4base` 与带弹窗抑制的 `r4basew`）和最终新版（`r4new/r4neww`）在 macOS Metal 的对照。
old 两轮先跑，new 两轮在网格缓冲池改动后跑，非严格交错。

- A 无头：进程 CPU 28.27→27.30 s（约 -3.4%），墙钟约 -2.3%，末段帧耗时约 -0.7%，
  末帧与首场景哈希和旧版一致。A 有头：CPU、墙钟基本持平（-0.4%、0.0%），末段帧耗时约 +1.3%；
  旧版两轮有头帧哈希已互不一致。
- B 有头：进程 CPU 13.90→12.40 s（约 -10.8%），两轮新版均低于旧版；末段墙钟一轮
  2.933 ms/帧受窗口节拍影响，另一轮 5.735 ms/帧，不能把均值当作稳定加速。B 无头新版
  一轮 CPU 7.954 s、另一轮 8.676 s，差异与系统换页同时出现，不能确认收益。
- 有头 B 新版首轮 GPU 回退 0；第二轮正式结果为一次无回退复跑。此前一次试跑出现两次
  `notHybrid Copy` 拒绝，未能复现，未定位原因。
- 常驻内存：本机测试期间内存压力高，B 同版本不同轮次 RSS 在 1.6～2.2 GiB 间跳动；
  `vmmap` 显示两版 MALLOC 分配总量均约 1.7 GiB、Metal graphics 约 330 MiB，不能据 RSS
  证明预算改善。A 两模式 RSS 变化约 +0.2%～+0.5%。临时纹理回收以 `scratchReaps`
  （B 两种模式 15 次、A 两种模式 3 次）和单测为准。
- A 无头新版网格缓存命中约 5.5k/50k 次，升级约 2.2k 次，峰值专用缓冲约 3.3 MiB：
  多数 Motion 网格逐帧变化，主要收益来自管线复用，缓存只覆盖重复几何。

Release 构建与新增 3 项专项用例、6 组 `sdlgpu_single_process`、Python smoke 44 项通过。
完整 CTest 并行 518 项中 517 项通过；`universal-transition-runtime` 因并行测试在
`tests/smoke/repros/fixtures/extrans-trans/savedata/krkr.console.log` 留下未跟踪文件触发
仓库清洁断言而失败，该夹具产物已删除，尚未单独复跑该用例。未验证其它平台。

## 后续

1. 在无内存压力环境复测 B 的 RSS 与 CPU，并单独复跑 `universal-transition-runtime`。
2. 追查 `notHybrid Copy` 瞬态拒绝；考虑将 Area 暂存扩容的最后一次 `SDL_WaitForGPUIdle`
   也改为延迟回收，并把 `WarpQuad` 的逐笔上传编入批次。
