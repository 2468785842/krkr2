# OpenCV 生产依赖剔除

Status: implemented

## 问题

`core_imageops` 的多数操作仍调用 OpenCV（`ImageOps_opencv.cpp`），vcpkg 清单与 overlay port
把 opencv4 带进生产闭包；同时需要用固定样本证明替换后的像素结果不变，并给出性能取舍。

## 决定

- 剩余操作迁入独立 C++17 实现：Nearest/Linear 保留原公式与 x86 SSE2；Area、Cubic、blur、
  Affine/Perspective、LU 与行调度不再调用 OpenCV。ARM Linear 用固定标量公式，删除原 OpenCV 回退。
- 删除 `ImageOps_opencv.cpp`、vcpkg 的 opencv4 override、engine/imageops 依赖与 overlay port；
  空 `imageops` feature 作为配置兼容入口保留。生产 `core_imageops` 只链接 `Threads::Threads`。
- 默认测试只依赖 Catch2；原实时对照保存在默认关闭的 `KRKR2_IMAGEOPS_OPENCV_REFERENCE` 开关中，
  可选 generator/benchmark 只用于开发验证。
- 移植来源为 OpenCV 4.7.0 提交 `725e440d278aca07d35a5e8963ef990572b07316`，许可与修改说明见
  [UPSTREAM](../../../../cpp/core/imageops/UPSTREAM.md)，五份许可保存在 `licenses/imageops/`
  （2026-12-17 随 `assets/` 移除从 `assets/licenses/imageops/` 迁入）。
- 固定样本由只链接 OpenCV 的生成器产出，共 3,096 组，覆盖四种 resize、blur、两种 warp、
  通道数、短行尾部、极端轴形状、奇偶/超视图核、奇异变换与零边界；默认测试分别以 1/3 线程校验，
  另查源不变、padding 与前后保护区。

当前 API、命令与消费者说明见 [ImageOps](../../../../docs/subsystems/imageops.md)。

## 结果与证据入口

- 三平台独立 ImageOps 各 7 项 / 25,403 断言，实际安装闭包只有 catch2 与两个 vcpkg CMake 辅助包；
  完整 Windows/Linux 应用构建、链接与无 OpenCV 检查通过，软件/OpenGL 自制场景正常退出 0 并已人工查看截图。
- Android x86_64 与 ARM64 完整 Debug APK 构建通过，APK 内 ELF 架构与动态依赖无 OpenCV，许可资源齐全。
- 标量（`-U__SSE2__`）与 ASan/UBSan/leak 各 7 项通过；原有实时对照 16 项、Python 场景控制器 46 项、
  无 OpenCV 检查器 5 项、11 个 foundation 依赖约束通过。
- 性能（320×240 RGBA、1 线程、三轮中位数，首版独立→优化）：9x9 blur 592→185 µs（3.21×）、
  Affine Linear 1090→498（2.19×）、Perspective Linear 1971→638（3.09×）、
  Affine Cubic 3434→1224（2.81×）、Perspective Cubic 5337→1346（3.96×）；
  Gray8/Nearest 与部分 Linear、大图仍慢于 OpenCV。完整 38 组见
  [性能报告](../../../reports/imageops-native-performance-2026-11-20.json)。
- 软件透视首个点按 `TVPAlphaBlend_a` 的 RGB×255/256 截断给固定期望，未改混合算法或放宽容差。
- 跨平台身份与环境见[跨平台报告](../../../reports/imageops-native-ci-2026-11-20.json)。

## 完成条件

生产闭包与安装闭包都不含 OpenCV（`scripts/check_no_opencv.py`、`nm`、`ldd`、APK 检查），
固定样本逐字节/摘要一致，且三平台构建与自制场景各有证据。性能数据只作取舍依据，不作游戏性能承诺。

## 未验证与边界

macOS 完整应用与 Android 设备运行未做；真实游戏回归按用户要求暂缓。ARM 统一公式相对旧 OpenCV 的
自动向量化/FMA 可能存在 ±LSB 差异，不能宣称旧 ARM 输出全量逐字节保持。blur 的完整中间缓冲为
O(宽×高×通道)，大图内存需继续评估。
