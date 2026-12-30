# Metal 曲面计算着色器缺失导致的 Debug 断言

Status: implemented

## 问题

macOS arm64 Debug 运行七人场景时，SDL 在 `METAL_INTERNAL_CompileShader`
（`SDL_gpu_metal.m:880`）触发断言：

`Assertion failure at METAL_INTERNAL_CompileShader ... '!"SDL_gpu.c should have already validated this!"'`

随后 RPC 通道关闭。Release 下断言被编译掉，表现为相应 Metal 路径静默回退。

## 定位

`gpu_motion_surface.comp` 被 `gen_shaders.py` 列为 `vulkan_only`，没有生成 MSL；
[MotionGpuSurface.cpp](../../../../cpp/plugins/motionplayer/MotionGpuSurface.cpp) 的
`preparePipeline` 仍以 `SDL_GPU_SHADERFORMAT_SPIRV` 创建计算管线。SDL Metal 后端只接受
MSL/METALLIB，Debug 断言拒绝 SPIR-V。同一原因使 `sdlgpu_tests` 的 7 项 `motion_surface_test`
与 `motionplayer_blink_tests` 的 1 项 `DrawQuad` 混合用例失败。

## 修复

- `gen_shaders.py` 不再跳过 `gpu_motion_surface.comp` 的 MSL；它同样经过 buffer、texture、
  sampler 槽位重排（SDL_GPU Metal 顺序）。
- `MotionGpuSurface.cpp` 在 macOS 选择 `kGpuMotionSurfaceCompMsl`、入口 `main0` 与 MSL 格式，
  其他平台继续 SPIR-V。

## 验证

- macOS arm64 Debug 重建后运行七人场景短探针：退出码 0，日志无
  `Assertion failure` 与 `METAL_INTERNAL_CompileShader`。
- Release `sdlgpu_tests`：241 项中 239 通过、2 跳过、0 失败；`motionplayer_blink_tests`
  182/182 通过（含此前失败的曲面/遮罩与 `DrawQuad` 混合用例）。
- 未验证其他平台；Vulkan 路径沿用原 SPIR-V 分支。
