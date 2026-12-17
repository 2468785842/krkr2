# 全平台 FPS 叠加层与遗留编码表清理

Status: implemented

## 问题

1. FPS 显示原先是 Android 专用：`settings.android.showFps`、`--show-fps` 条件注册，
   `SdlHost.cpp` 仅在 SDL_Renderer 路径调用 `SDL_RenderDebugTextFormat`，SDL_GPU 呈现路径
   （macOS 固定、其他平台可用 `KRKR2_GPU_PRESENT=1` 选开）没有叠加层。
2. `cpp/core/utils/encoding/` 有 `gbk2unicode.c` 与 `jis2unicode.c` 两张转换表，全仓无调用者。

## 实现

- `RenderSettings` 增加全平台共享的 `showFps = false`；从 `AndroidSettings` 删除同名字段。
  `--show-fps` 以 presence-only 布尔开关（`SettingSpec::booleanFlag`）在所有平台注册：
  出现即开启、不带值，不再接受 `--show-fps=1`/`=0`。`--list-settings` 输出
  `show_fps	--show-fps	bool	false`。Android 设置页把 `bool` 当开关，开启时才向 CLI
  追加 `--show-fps`；其他 Android 参数（`--fps-limit` 等）仍只在 Android 注册。
- `--log-file` 在 `LaunchParser` 中默认改为开启；解析后默认追加 `-forcelog=yes`
  （引擎参数 `-forcelog=clear` 仍清空后写入），显式传 `--log-file` 保持兼容。
- `SdlHost.cpp` 的 `TickFps` 在 `Present` 开头、`!dirty` 提前返回之前运行：只统计
  `swap=true` 且成功提交到窗口的呈现帧，约每 0.5 秒计算一次；整数变化才重画叠加文字、
  标记窗口脏并重传 GPU 纹理。无头、窗口截帧（`swap=false`）和引擎软件帧不参与统计或叠加。
- 两条呈现路径统一格式 `FPS: N`、黑色底条、荧光绿 `(57,255,20)` 和左上角固定位置，
  字体放大 2 倍（16×16 像素）。SDL_Renderer 临时把当前 render scale 乘 2，直接用
  `SDL_RenderDebugText` 绘制后恢复原 scale。
- SDL_GPU 路径新增 `GpuFpsOverlay`：256×32 RGBA32 离屏 surface + `SDL_CreateSoftwareRenderer`，
  按原生 8×8 用 `SDL_RenderDebugText` 绘制后 `SDL_FlushRenderer`（surface 软件 renderer 没有窗口，
  `SDL_RenderPresent` 会失败），随后在呈现命令缓冲的 copy pass 中用
  `SDL_UploadToGPUTexture` 上传到独立 RGBA8 采样纹理，呈现时用最近邻画成 512×64 的
  alpha quad。资源仅 `showFps && gpuMode` 时创建，
  在上一帧 fence 回收后复用，窗口关闭时先释放。
- `Device::PresentIntoPass` 从 `PresentInto` 拆出“在已有 render pass 内画 quad”的部分；
  `PresentInto` 保留为兼容包装。`PresentGpu` 只开一个 render pass（清屏 → 主画面 → 视频 →
  虚拟光标 → FPS alpha quad），复用现有按 `(format, blend)` 缓存的 present 管线与
  `gpu_present`/`gpu_texture` 着色器，不新增 shader。copy pass 在 render pass 之前结束；
  拿不到 swapchain 或窗口像素尺寸为 0 时整帧跳过并保留待上传状态，不在叠加前静默丢失更新。
- 删除 `cpp/core/utils/encoding/` 整个目录与 `cpp/core/utils/CMakeLists.txt` 的两个 C 源条目。
  现有外部编码转换已经由 `TextEncoding.cpp` / `TextStream.cpp` 使用 Boost.Locale 完成，
  本次不改转换实现；`tjs2/tjsEncoding.*` 的 WTF-8 往返与 `storage/text/TextEncoding.*`
  的识别逻辑保留。`docs/architecture.md` 删除该编码表 C 源例外。

## 验证证据

- 工作树 dirty（本任务改动）macOS arm64 Debug，`CMAKE_BUILD_TYPE=Debug`、`ENABLE_TESTS=ON`、
  `KRKR2_TEST_SCOPE=full`：构建 `krkr2 launch_tests settings_tests text_encoding_tests sdlgpu_tests`
  成功（仅已有 `getForm` override 警告）。
- CTest 定向最终复跑：launch/settings/文本编码/SDL_GPU/CLI smoke 共 24/24 通过，
  含 `PresentInto matches the destination format and honours the clip` 与
  `sdlgpu_single_process`。
- 真实窗口：自编 `out/` 临时动画夹具在 macOS Metal SDL_GPU 路径运行，最终二进制分别以
  `--show-fps` / 不带该开关截帧：开启时左上角显示放大的 `FPS: 54`；截图带 Display P3 ICC，
  转 sRGB 后文字有 556 个近荧光绿像素（bbox 高 14）、底条有 3540 个黑色像素
  （bbox 128×32，目标 `(57,255,20)` 经色彩管理舍入为约 `(58,255,22)`）；关闭时同区域
  20800 像素全是背景色，无绿色/黑色叠加像素。两种运行窗口游戏画面正常、无崩溃，进程由外层终止。
- 默认日志与参数 schema：不带 `--log-file` 运行在夹具存档目录生成非空 `krkr.console.log`；
  二进制 `--list-settings` 输出 `show_fps	--show-fps	bool	false`，`--help` 只列出
  `--show-fps` 开关；`--show-fps=1` 退出 2。

## 未验证与边界

- 未在本机构建/运行 Windows、Linux、Android 或非 Metal 的 SDL_GPU 驱动；SDL_Renderer 分支的
  绿色文字与 SDL_GPU 的跨平台上传时序需由对应平台 CI/窗口验收补证。
- 未验证真实大窗口、最小化恢复、多窗口同时显示 FPS 的性能开销；逻辑上缩放不重建资源、
  最小化/无 swapchain 时跳过并保留待上传。
- 清理两张无调用者的表不宣称包体或性能收益；Boost.Locale 依赖保持不变。
