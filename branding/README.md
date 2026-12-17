# KrKr2 图标

- 应用图标采用 C 版[粉蓝交叠双 k](kk.svg)。画布不超过 32 像素时导出[简化版](kk-small.svg)。
- 中英文 README 采用 D 版[双色 krkr](krkr.svg) 导出的 [PNG](krkr.png)。另保留[小尺寸字标](krkr-small.svg)供窄幅展示。

两款均为纯白底。调整轮廓时同步编辑对应的简化版和交叠区域的蒙版。

在独立 Python 环境中从仓库根运行以下命令。常规构建直接使用已导出的文件。

```sh
python -m pip install Pillow==11.3.0 resvg-py==0.3.2
python branding/export.py
```

Windows 的 `platforms/windows/game.rc` 引用 `res/game.ico`。macOS 由根 CMake 将
`platforms/macos/krkr2.icns` 放入应用包。Android 沿用五档 `mipmap-*/ic_launcher.png`。
运行时不随包分发通用图标资源；Linux 可直接使用 `branding/krkr.png` 或从矢量母版导出图标。
