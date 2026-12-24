# Window 的人工补充

本文件由人维护。`tools/gen-api-docs.py` 重新生成 `classes/Window.md` 时会把本文件原样附在该文件末尾，
并按 `## <成员名>` 小节把「状态」写进对应成员。修改本文件后重跑脚本即可。

格式：每个小节以 `## <成员名>` 开头，正文里写一行 `状态：已实现|部分实现|未实现|已验证`，
以及需要说明的差异。没有对应小节的成员保持「未验证」。

## touchMouseEnabled

状态：已验证
- 说明：默认 `true`。`Window.enableTouch=true` 时，单指按下、移动、抬起映射为鼠标左键按下、移动、
  抬起与单击；500 ms 内且 4 px 内的第二次抬起产生双击。双指、取消、关闭触摸、隐藏或失焦取消当前
  按压且不产生点击；设为 `false` 时只投递触点事件，并同步主指针坐标供脚本自行命中。
- 实测：2026-12-24，Windows Debug 构建，无头插件探针与 SDL 触摸契约驱动。`kztouch.dll` 的
  `KzTouchWindow` 与本属性同名同默认值。
- 源码：`cpp/core/visual/window/WindowImpl.cpp`、`cpp/core/visual/window/WindowLayer.h`、
  `cpp/core/host/sdl3/SdlHost.cpp`。
- 与原版差异：原版由 `kztouch.dll` 通过 Win32 触摸消息实现；krkr2 由 SDL3 宿主事件实现。
