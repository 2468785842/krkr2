# 超分与 overlay 视频补帧

Status: implemented

## 问题与范围

KRKR2 的窗口呈现此前只在主画面阶段做线性过滤，视频 overlay 也按源帧 PTS 直接
上传显示。目标是在不引入新运行时依赖、默认关闭且不影响既有帧哈希/无头行为的前提下，
提供窗口主画面超分（FSR1 或 Lanczos）与 overlay 视频补帧（blend/flow，首期 60 Hz）。
逐层超分、引擎整帧补帧、`vomLayer`/`layerExMovie`/`AlphaMovie` 补帧、HDR/10-bit
和 D3D12/DXIL 不在范围内。

## 决定与实现

- 设置：`cpp/core/host/settings/RenderSettings.h` 新增 `superResolution`
  （`off|fsr1|lanczos`）、`srSharpness`、`frameInterpolation`（`off|blend|flow`）、
  `fiTarget`；`SettingsArguments.cpp` 注册 `--sr-mode`、`--sr-sharpness`、
  `--fi-mode`、`--fi-target`（只接受 60）。
- 超分：`SdlGpu.cpp` 的 `Device::SuperResolution` 使用独立离屏 pass。FSR1 为
  `gpu_sr_easu.frag` + 可选 `gpu_sr_rcas.frag`（`--sr-sharpness=0` 跳过 RCAS）；
  Lanczos 为可分离两趟 `gpu_sr_lanczos.frag`。`SdlHost.cpp` 仅在窗口内容区同时大于
  源纹理宽高时启用，主画面在同一个 command buffer 中放大后再按 1:1 绘制，视频/光标/
  FPS 顺序不变；`CaptureGpu` 复用同一路径。等尺寸/缩小完全走原线性路径。
- 补帧：`VideoPresentation.h` 扩展 `FrameTiming`（当前/下一帧 PTS、播放时钟、相位、
  是否运行），只有 `VideoOverlay` 提供该数据。`VideoPresentOverlay` 保留当前/下一帧，
  暂停/seek/停止时清理历史；宿主缓存前后两帧 RGBA 纹理，`blend` 用
  `gpu_fi_blend.frag`，`flow` 用 `gpu_fi_flow_field.frag`（16x16 块、7x7 搜索）
  + `gpu_fi_flow_warp.frag` 做运动补偿。硬切通过 `RenderPostProcess.h` 的 8x8 亮度
  签名检测并回退当前帧。`flow` 是轻量块匹配近似，不是 RIFE/深度学习光流。
- 观测：`KRKR2_RENDER_METRICS` 的 `present` 对象新增 `sr_passes`、`sr_cpu_us`、
  `sr_texture_bytes`、`fi_frames`、`fi_passes`、`fi_cpu_us`、`fi_texture_bytes`；
  计时为 CPU 提交耗时，不是 GPU 硬件时间。`tools/trace/render_metrics.py` 已把字段
  加入默认对比列表。
- 依赖与许可：FSR1 着色器改编自 AMD FidelityFX FSR 1.0（MIT，v1.20210629），
  许可文本在 `licenses/FidelityFX-FSR.txt`；没有新增第三方运行时依赖。
- Android 设置页：`SettingsScreen.kt` 直接消费共享 schema，`sr_mode`/`sr_sharpness`/
  `fi_mode`/`fi_target` 归入「画面与显示」，补上锐化/目标帧率预设、值显示与四种语言
  文案；默认值仍为关闭，设置按全局或游戏级配置保存。

## 验证证据（dirty working tree，Windows x64 Debug + Vulkan）

- 构建：`cmake --build out/windows/debug --target krkr2 launch_tests settings_tests
  sdlgpu_tests` 成功；`gen_shaders.py` 同时以 `--spirv-cross` 生成 MSL 通过。
- 单测：`launch_tests` 17 项、`settings_tests` 5 项、`sdlgpu_tests` 245 项全部通过
  （含新增的等尺寸判定、相位/硬切辅助函数、FSR1/Lanczos 常量色与确定性、blend/flow
  GPU 结果）。
- 窗口回归：`python tests/smoke/repros/render_postprocess_repro.py --engine
  out/windows/debug/bin/krkr2/krkr2.exe --output-dir out/render-postprocess` PASS：
  等尺寸 FSR1 与关闭逐像素一致；2 倍放大 FSR1/Lanczos 与线性基线有差异且重复一致；
  blend/flow 中间色约 `(110,40,40)`（源帧 `(80,40,40)`/`(160,40,40)`）；黑白硬切
  回退 `(0,0,0)`；render-metrics 记录 SR/FI 计数。
- 回归：`video_overlay_repro.py` PASS（默认路径逐像素差异 0）；`cli_smoke.py`
  16 项 CLI 检查通过；`ctest -R render-postprocess-runtime` PASS（24s）。
- Android：`gradlew.bat :app:compileDebugKotlin` 与 `:app:testDebugUnitTest` 成功
  （Windows 构建机；未在 Android 设备上验证设置页交互与运行时画质）。

## 复核（Windows x64 Debug + Vulkan）

- `e77693f3` 修正 RCAS 锐化系数、Lanczos 临时纹理边界和视频刷新时待插值帧的生命周期。
  使用合入启动器菜单改动后的工作树（dirty working tree）在独立目录重建引擎和上述三个测试程序。
  分别执行三个程序，17、5、245 项全部通过。
- `ctest --test-dir out/windows/menu-check -R "video-overlay-runtime|render-postprocess-runtime"`
  覆盖的两项均通过。关闭、blend、flow 的中心像素依次为 `(81,40,40)`、`(110,40,40)`、
  `(110,40,40)`，黑白硬切保持 `(0,0,0)`。等尺寸、放大差异、重复捕获和渲染计数检查通过。

## 未验证与风险

- macOS Metal 真机与 Android Vulkan 真机只做了 SPIR-V/MSL 生成检查，未做设备性能与
  画质验收；Windows 本机为 Debug 构建，未做 Release 帧率/显存测量。
- `flow` 块匹配在快速复杂运动、文字/UI 滚动和重复纹理下仍可能出现伪影；硬切检测
  基于 8x8 签名，对低对比度切镜可能漏判。
- 补帧依赖播放器时钟并保留下一帧，可能增加约一帧显示延迟；Android `--fps-limit`
  低于 60 时无法达到 60 Hz 输出。
