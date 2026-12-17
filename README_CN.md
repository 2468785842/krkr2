# KrKr2 模拟器

<p align="center">
  <img src="branding/krkr.png" width="224" alt="KrKr2"><br>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/linux.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/linux.yml?branch=main&label=linux&logo=linux&logoColor=white" alt="Linux CI"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/windows.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/windows.yml?branch=main&label=windows" alt="Windows CI"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/macos.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/macos.yml?branch=main&label=macos&logo=apple&logoColor=white" alt="macOS CI"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/android.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/android.yml?branch=main&label=android&logo=android&logoColor=white" alt="Android CI"></a>
</p>

用 C++17 实现的跨平台吉里吉里（T Visual Presenter）游戏运行环境。当前构建使用 SDL3，渲染后端只有 SDL_GPU（CPU 只做命令提交、资源供给与按需读像素）。

**语言 / Language**: 中文 | [English](README.md)

## 支持平台

| 平台 | 架构 | 宿主 |
|---|---|---|
| Windows | x86_64 | SDL3 |
| Linux | x86_64 | SDL3 |
| macOS | arm64 | SDL3 |
| Android | arm64-v8a、x86_64 | SDL3 + Material 3 启动器 |

## 运行游戏

```sh
krkr2 --game /path/to/game
krkr2 --help
krkr2 --list-settings
```

## 开发

- 构建、测试与格式要求：[CONTRIBUTING.md](CONTRIBUTING.md)（英文）
- 架构与子系统文档：[docs/README.md](docs/README.md)

## 许可证

KrKr2 自身代码采用 MIT 许可证，详见 [LICENSE](LICENSE)。

KrKr2 是源自 KiriKiri / KiriKiri Z（krkrz）生态的独立运行时。来自这些上游项目或基于其改写的
文件仍遵循原始 BSD 风格许可证与版权声明，完整文本保存在
[licenses/krkrz.txt](licenses/krkrz.txt)。移植的插件与第三方组件保留各自的许可证，列在
[licenses/](licenses/) 目录及对应源文件头部（例如源自 OpenCV 的图像操作、PVRTCDecoder 与
xxHash）。

SDL3、FreeType、FFmpeg 等构建/运行依赖不在 MIT 许可证覆盖范围内；发布包会在
`third-party-licenses/` 中附带这些依赖的许可声明。发布包同时包含根目录
[LICENSE](LICENSE)、[licenses](licenses/) 目录以及上述依赖声明。本项目不包含游戏内容，
请用户自行合法获取游戏。
