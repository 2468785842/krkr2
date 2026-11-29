# visual legacy sources

这些源文件保留用于查阅旧实现，**不参与当前构建**，也不应被新的代码路径包含：

| 文件 | 原用途 | 现状 |
|---|---|---|
| `GDIFontRasterizer.*` | Windows GDI 字体栅格化 | 当前使用 FreeType 字体路径 |
| `TVPSysFont.*` | GDI 字体与设备上下文封装 | 仅被 GDI 栅格化器使用 |
| `NativeFreeTypeFace.*` | 旧 FreeType 原生 face 直连实现 | `visual/FreeType.cpp` 已有当前路径 |
| `VSyncTimingThread.*` | 旧垂直同步计时线程 | 窗口实现中的调用已注释 |

恢复某一平台/后端前先确认当前构建目标、include 路径和生命周期契约，不要直接把这些文件加回
`visual/CMakeLists.txt`。当前软件渲染与 SDL3 宿主的实际实现见
[`docs/subsystems/render-presentation.md`](../../../../docs/subsystems/render-presentation.md)。
