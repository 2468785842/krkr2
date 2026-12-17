# Area 权重缓存与帧内 GPU 命令合批

Status: implemented

## 决定

- 在 [SdlGpu.cpp](../../../../cpp/core/visual/backend/sdlgpu/SdlGpu.cpp) 中用两组不可变纹理保存 Area
  权重，按轴查找。源裁剪起点不影响权重。只改另一个轴也可能切换整数取整分支，所以两轴的键都要带该分支。
  表项轮换后交 SDL 延迟释放，避免原来表尺寸交替时反复等待设备空闲。
- [HostFrame.cpp](../../../../cpp/core/host/app/HostFrame.cpp) 把合批限定在主线程帧推进作用域。
  复制、填充和无模板双采样绘制共用命令缓冲，仍按调用顺序编码，保留快照与各自 pass。
  读回、上传、呈现等独立提交之前先提交已有绘制。范围及计数见[纹理呈现](../../../../docs/subsystems/render-presentation.md)。
- [SDL_GPU 测试](../../../../tests/unit/core/visual/backend/sdlgpu/sdlgpu_test.cpp) 覆盖权重跨裁剪复用、
  混合缩放比例、绘制后复制、批内读回、容量边界与作用域退出提交。

## 证据与限制

[同机测量记录](../../../reports/2026-12-17-gpu-draw-batch.json) 保存了两个 dirty working tree
构建的 SHA-256、命令与每次运行数据。两者以同一个 Git 提交为基础，保留已有的日志、定时器与几何改动。
原始数据与独立副本在忽略目录 `out/pair/`。测试程序包括六种顺序的整套 SDL_GPU 用例，均通过。
B 全部步骤通过。A 在新旧版本均未通过仓库的 macOS 区域黄金值，旧版四次复跑出现四种区域哈希，
其中一次与新版开场 BMP 逐字节相同。保留黄金值不变，不能据此宣称动画全程一致。
两组 CPU 用时均下降，图层上传次数未减少。合批会延长在途资源的持有时间，RSS 仍需单独评估。
