# ImageOps 接口与验证

CPU 图像操作统一通过 `cpp/core/imageops/ImageOps.h`。`core_imageops` 仅依赖 C++17 与系统线程库，
生产代码和 vcpkg engine/imageops features 均不再依赖 OpenCV；默认测试仅额外需要 Catch2。
当前生产链路在 GPU 后端复用本库的系数、查表与单应求解辅助，MotionPlayer 曲面几何使用
`ForRanges` 调度独立网格任务；整像素 `Resize`/`BoxBlur`/`WarpAffine`/`WarpPerspective`
作为独立 CPU 库与测试 oracle 保留，不再由引擎合成路径调用。

`ImageOps.cpp` 实现视图校验、输出所有权、Nearest/Linear resize；`ImageOps_native.cpp`
实现 Area/Cubic resize、box blur、仿射/透视、矩阵求解及同步行调度。
后者提取改写自 OpenCV 4.7.0 的相关算法，已移除 Mat、HAL、IPP、OpenCL 与 OpenMP 框架。
来源提交、修改范围及 BSD/Apache-2.0 许可见 [来源说明](../../cpp/core/imageops/UPSTREAM.md)。
原版权/许可同时保存在源码旁和 `licenses/imageops/`，随发布包与 `licenses/` 一起分发。

## 消费者与内存契约

| 调用方 | 操作 |
|---|---|
| `cpp/core/visual/backend/sdlgpu/SdlGpu.cpp` | `MakeAxisFilter`/`AxisFilter`（Linear/Cubic 重采样权重）与 `CubicWarpTable`（warp 三次采样表）；Nearest/Area 的索引/取整分支仍按同源公式在 GPU 侧实现 |
| `cpp/core/visual/backend/sdlgpu/SdlGpuRenderManager.cpp` | `Point`/`Quad`/`PerspectiveTransform` 解算任意四边形/透视单应，供 `gpu_warp.*` 使用 |
| `cpp/plugins/motionplayer/PlayerUpdateGeometry.cpp` | `GetThreadCount`/`ForRanges` 并行生成相互独立的曲面网格与形状网格；结果按节点顺序写回，不借用输入视图 |
| `tests/unit/core/visual/backend/sdlgpu/sdlgpu_test.cpp` | 把 `Resize`/`BoxBlur` 等当逐字节 CPU oracle，与 GPU 算子对拍 |
| `tests/unit/core/imageops/` | 独立 CPU 算法测试与固定摘要（golden） |

`Resize`/`BoxBlur`/`WarpAffine`/`WarpPerspective` 的整像素实现当前在 `cpp/` 生产代码中没有调用者；
`layerExDraw` 使用 blend2d 绘制，不引用 ImageOps。

视图借用调用方内存，支持 Gray8/RGBA8、裁剪起点、未对齐地址和非紧密正向 pitch；
pitch=0 表示紧密行。四通道按原始字节独立处理，不转换颜色顺序，不预乘或反预乘 alpha。
Resize 输入输出应独立，仅相同视图的恒等请求支持原位；BoxBlur 支持原位操作。
Warp 返回独立持有紧密像素的可移动、不可复制缓冲区，零边界也写满；软件临时纹理只借用其生命周期内的数据。
非法尺寸、格式、pitch、采样模式和非有限变换顶点抛 `std::invalid_argument`。
内存和线程资源错误按标准 C++ 异常传播。

## 算法语义

- 采样模式顺序仍为 Nearest/Area/Linear/Cubic。Nearest 保留旧 double 两次除法的索引舍入，
  如 6→34 的位置 17 仍取源位置 2；恒等请求只复制有效行字节。
- Linear 使用中心坐标、Q11 系数及原 8 位垂直截断公式；2x2 整数缩小使用 `(和+2)>>2`。
  x86 保留行缓存和 SSE2；ARM 也使用相同独立标量公式。
- Area 同时缩小时使用面积权重，整数缩小使用整数累加；放大或混合方向缩放保留原 Area 的两点坐标公式。
  scale 保留先算目标/源比例再取倒数的顺序，避免整数边界处选错系数。
- Cubic 使用 A=-0.75、Q11 系数；8 字节组采用原基线 SIMD 的浮点垂直合成，尾部保留 Q22 整数公式。
  系数运算关闭浮点收缩，固定运算顺序。
- BoxBlur 归一化、中心 anchor（偶数核向下取整）、REFLECT_101；边界属于当前裁剪视图。
  小核使用 16 位行缓存和 Q23 归一化，保留旧 16 字节区段饱和与标量尾部行为；
  最多保留核高+1 行，原位请求串行滑动，其他重叠视图使用完整中间结果。
  大核保留两遍宽累加。
- Warp 保留正向矩阵、逆向采样、零常量边界。Nearest 采用旧坐标舍入，Linear/Area 采用 1/32 子像素，
  Cubic 使用 Q15 表与系数和修正；Affine 只使用前三个顶点。Perspective 顶点乘积先以 float 求值，再进入 double LU。
  奇异求解沿用零系数行为，透视矩阵末项为 1。

早期 macOS/ARM64 的 OpenCV 自动向量化/FMA 曾相对源码标量公式产生 ±LSB 差异。
现在统一采用固定公式，无 OpenCV 回退；不能据 Linux 对照宣称旧 ARM 后端逐字节一致。
当前平台验证范围见[移除记录](../../.agents/notes/implemented/simplification/2026-11-20-opencv-removal.md)。

## 线程行为

`SetThreadCount(0)` 自动选择最多 8 个线程；1 为串行，其他正数为上限。
公开 `ForRanges(count, maxWorkers, task)` 对互不依赖的半开区间同步调度，所有任务结束后再重抛异常；
MotionPlayer 用它将独立曲面网格分给最多 4 个工作区间，再在调用线程写回缓存与 GPU 描述。
小于约 128K 像素的任务串行，大图按 64K 像素与高度限制分片；线程数不会改变输出。
大图任务使用最多 7 个常驻工作线程和调用线程，按请求上限分片，避免每次创建线程。
并发调用各自等待自己的批次；嵌套行区间任务在当前线程串行执行，避免池内等待死锁。
调用同步完成，不保留回调或借用视图；工作线程异常在调用线程重抛，退出前等待所有任务结束。
不再读取 `cv::setNumThreads` 或 OpenMP 的线程设置。

## 独立构建与默认测试

设置 `VCPKG_ROOT`，选择平台 triplet，使用新目录验证闭包：

```sh
cmake -S . -B out/imageops -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON -DKRKR2_TEST_SCOPE=imageops -DCMAKE_DISABLE_FIND_PACKAGE_OpenCV=ON
cmake --build out/imageops --target image_ops_tests
ctest --test-dir out/imageops -N
ctest --test-dir out/imageops --output-on-failure --no-tests=error
```

未使用 vcpkg 时可通过 `CMAKE_PREFIX_PATH` 提供 Catch2 3。默认注册 7 项用例；
3,096 组独立生成的 OpenCV 4.7.0 固定输出摘要分别以 1/3 线程验证，包含所有操作、随机数据/尺寸、
短行尾部、单像素轴、非紧密 pitch、奇偶/大核、奇异矩阵和零边界。
另有手算像素、alpha、ROI/前后哨兵、原位/恒等、输出所有权、参数拒绝、线程异常与并发调用检查。
固定摘要只描述有效像素；保护区与源缓冲区单独断言。

项目只编译 `ImageOps.cpp`、`ImageOps_native.cpp` 和 `image_ops_test.cpp`。
闭包检查拒绝实际安装的 opencv ports、编译参数和生成链接元数据中的 OpenCV；
它不代替目标平台完整应用构建或包内动态依赖检查。

## 历史对照构建（已删除）

早期在独立目录通过 `OpenCV_DIR` 提供原版 4.7.0 的实时对照构建、`image_ops_reference_test.cpp`、
`image_ops_generate_golden` 与 `image_ops_benchmark 1|3` 已随 OpenCV 移除删除；当前树不再提供
这些 CMake 选项或目标，默认只构建 `image_ops_tests`（`tests/unit/core/imageops/CMakeLists.txt`
只登记 `image_ops_test.cpp`）。历史测量保留原配置值：

- [移除测量](../../.agents/reports/imageops-removal-2026-11-20.json)
- [性能收敛报告](../../.agents/reports/imageops-native-performance-2026-11-20.json)
- [跨平台验证报告](../../.agents/reports/imageops-native-ci-2026-11-20.json)

这些是 GPU-only 迁移前的历史验证，不是当前平台/性能结论；独立实现部分操作仍慢于 OpenCV，
不能把依赖移除解释为游戏帧率提升。
