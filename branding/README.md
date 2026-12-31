# KrKr2 图标

- 应用图标采用 C 版[粉蓝交叠双 k](kk.svg)。画布不超过 32 像素时导出[简化版](kk-small.svg)。
- 中英文 README 采用 D 版[双色 krkr](krkr.svg) 导出的 [PNG](krkr.png)。另保留[小尺寸字标](krkr-small.svg)供窄幅展示。

README 字标使用透明背景，应用图标保留白底。调整轮廓时同步编辑对应的简化版和交叠区域的蒙版。

在独立 Python 环境中从仓库根运行以下命令。常规构建直接使用已导出的文件。

```sh
python -m pip install Pillow==11.3.0 resvg-py==0.3.2
python branding/export.py
```

桌面图标只用于 Rust 启动器，C++ 核心不带应用图标。Windows 的 `launcher/desktop/launcher.rc`
将 `platforms/windows/res/game.ico` 嵌入启动器。带启动器的发布包由 `scripts/package_native_runtime.py`
在 macOS 上安装 `platforms/macos/krkr2.icns`，在 Linux 上搭配 `krkr-launcher.desktop` 分发
[`kk.svg`](kk.svg)。Android 沿用五档 `mipmap-*/ic_launcher.png`。
