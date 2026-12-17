# macOS 桌面宿主

macOS 接入正式 SDL3 宿主，使用 TJS2、生产 Window/Layer、存储和内建插件。
**渲染后端只有 GPU**（SDL_GPU `metal`）：合成与像素权威由 GPU 承担，CPU 镜像按需物化；未接管
算子显式拒绝，GPU 不可用时启动报错退出 1。`--renderer` 与软件渲染管理器已删除。
呈现固定走 SDL_GPU swapchain（没有 SDL_Renderer 回退；`KRKR2_GPU_PRESENT` 读取即忽略并提示，
`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 可诊断注入呈现初始化失败 → stderr `GPU presentation unavailable` +
退出 1），开关与拒绝语义见 [纹理呈现](render-presentation.md#sdl_gpu-呈现macos-固定开启)。
当前本机验收架构为 Apple Silicon arm64，也是本轮唯一复跑平台。

## 构建和启动

安装 Xcode 命令行工具、CMake 3.28+、Ninja、Bison 3、Python 3.11+、vcpkg；
依赖由仓库 manifest/overlay 提供。设置 `VCPKG_ROOT`，并确保 PATH 中优先使用新版 Bison。
默认使用本机架构 triplet，交叉编译和 universal bundle 尚未验收。

```sh
cmake --preset "macos-debug" -DBUILD_TOOLS=OFF -DKRKR2_ENABLE_SCRIPT_SMOKE=ON
cmake --build --preset "macos-debug" --parallel 8
ctest --test-dir out/macos/debug -N
ctest --test-dir out/macos/debug --output-on-failure --no-tests=error
out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2 --game /path/to/game/data.xp3
```

支持目录或 XP3 的 CLI 入口，与其他桌面平台相同；直接双击 `.app` 不会打开游戏选择器。
`--help` 和 `--list-settings` 可在无窗口环境使用。
Release 使用 `macos-release`，产物位于 `out/macos/release/bin/krkr2/krkr2.app`。
`package_native_runtime.py` 支持生成保留 `.app` 布局、应用图标和第三方许可的 macOS ZIP；
没有签名、公证或安装器流程。

FFmpeg overlay 在 macOS 禁止 XCB 自动探测，防止偶然链接 Homebrew 的 Linux 窗口库。
若复用曾启用 XCB 的旧构建缓存，可重新配置时加 `-U 'FFMPEG*'` 清除其库查找结果；
依赖检查会拒绝 bundle 外的非系统绝对动态库路径。

## 平台接线

- `platforms/macos/main.cpp` 使用 SDL main 接线进入通用 DesktopLaunch 和 SDL3 帧循环。
- `cpp/core/host/platform/Platform_macos.mm` 提供文件时间、Mach 内存统计、语言和平台接口，
  从 Git 基线 `c494ea0` 的同仓库 macOS 实现迁移并修正目录创建和内存统计。
- 根 `CMakeLists.txt` 将 `platforms/macos/krkr2.icns` 放入应用包 Resources 并设置 `CFBundleIconFile`，更新方式见[图标母版](../../branding/README.md)。
- `cpp/core/host/sdl3/macos/HostServices.mm` 只确定可写目录
  （用户 `Library/Application Support/krkr2`）；不读取 `.app/Contents/Resources` 中的字体或语言资源，
  不再写入偏好 JSON，游戏存档仍由游戏路径规则决定。字体由 CoreText 查询系统字族文件
  （优先 PingFang SC、Hiragino Sans GB 等，见[系统字体](host-resources.md#系统字体)），文案来自内嵌消息表；
  Resources 目录只保留应用图标 `krkr2.icns`。
- `NativeHost.mm` 提供 AppKit 菜单、打开/保存面板、消息框和文本输入框。
  菜单持有脚本对象直到原生菜单关闭，之后将点击交给引擎事件队列；取消不触发动作。
- 窗口、指针、键盘、文本提交、视口缩放和视频呈现复用 `sdl3/SdlHost.cpp`。
  GPU-only 下 GPU 承担像素权威，CPU 位图（`HybridTexture` 镜像/`CpuTexture2D`）仅按需物化；
  Cocoa 只改变最终呈现驱动。
- GPU 呈现（macOS 固定开启）没有 `SDL_Renderer`，留边、窗口↔图层坐标换算、视频 YUV→RGBA 上传与
  虚拟光标位图都由宿主自带实现；呈现初始化失败直接 error + stderr + exit 1（不回退 SDL_Renderer），
  见[纹理呈现](render-presentation.md#sdl_gpu-呈现macos-固定开启)，引擎与宿主共用的唯一一台
  SDL_GPUDevice 见[共享设备与多窗口](render-presentation.md#共享设备与多窗口)。

## 验证范围

CI 覆盖范围：`tests.yml` 的 `macos` job（`macos-15`，arm64）配置 `macos-release`
构建普通应用，运行 CTest 与 `cli_smoke.py`；
`build-macos.yml` 的 `macos` job 只构建并用 `package_native_runtime.py` 打包 ZIP 上传。
该 job 由 `macos.yml`（`format-check` → `test` → `build`）调用，也可用 `gh workflow run macos.yml` 手动分发。
该 job 不创建窗口、不跑 X11 探针，AppKit 对话框、菜单和真实游戏验收仍需本机执行。

本机证据见 [macOS 恢复记录](../../.agents/notes/implemented/simplification/2026-11-27-macos-sdl3-runtime.md)。
已检查完整构建、单元/脚本测试、软件图像场景、AppKit 对话框、菜单和真实 `tslm` 标题、
开始点击、键盘推进、关闭取消/确认。原始游戏及存档未修改。

未覆盖 Intel Mac、跨机发行、中文 IME 组合、物理手柄、完整剧情和存读档回归；
音频设备日志不等于实际音轨验收，FFmpeg 初始化测试不等于视频播放验收。

GPU 呈现的当前数据（2026-12-15，t22/t23；最终树 t29 复测三场景仍 0/0）：`window_parity` 的
blend-matrix/stretch-matrix/nekopara-vol0 三场景 reference 与 window 均 `max_delta=0`/超阈 0
（同 GPU 后端两次运行对比）；t24 独立复跑 blend-matrix 20 帧同样 0/0 PASS。正常窗口日志 `presenter=sdlgpu(metal)` 退出 0；
`KRKR2_GPU_PRESENT_FORCE_FAIL=1` 时 stderr `GPU presentation unavailable` + 退出 1（t23/F8）。
历史双后端时期的窗口帧 `max_delta=20`/超阈 198/3543040（0.006%）属于旧 SDL_Renderer 呈现对照
口径，不再作为当前门限。判据与命令见[游戏与交互测试](../guides/game-testing.md#窗口呈现对拍有头)。

历史双后端时期的视频叠加层是已知例外：探针场景（96x64 YV12 放大 3 倍）整窗 `max_delta=61`、
超阈 0.6%，全部落在 8 列宽的硬边界带——CPU 路径先把整帧转成 RGB 再缩放、SDL 路径逐 texel 转换后
插值，极端硬边放大必然出现这圈差异。真实视频没有这种硬边，但含视频的场景矩阵仍需独立阈值
（`video-overlay-runtime` 用独立阈值/常量验证）。
