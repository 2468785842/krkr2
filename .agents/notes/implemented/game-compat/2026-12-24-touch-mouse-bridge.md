# 触摸游戏的触摸转鼠标与 kztouch/k2compat 兼容

Status: implemented

## 问题

Android SDL3 宿主上，依赖 `Window.enableTouch=true` 并加载 `kztouch.dll` 的触摸游戏标题菜单点击无效：
脚本把 `enableTouch` 设为 true 后，宿主只投递 `SDL_EVENT_FINGER_*` 并过滤 SDL 由触摸合成的
`SDL_TOUCH_MOUSEID` 鼠标事件；游戏原本依赖 `kztouch.dll` / `k2compat.dll` 把触点转成鼠标点击，
但 krkr2 没有这两个内建插件，日志出现 `Loading Plugin: kztouch.dll Failed`。同时关闭
`touchMouseEnabled` 时，主指针坐标不随触点更新，脚本自行合成点击会命中旧坐标。

## 已知事实与证据

以下结论来自 dirty working tree 上的 Ghidra 12.1.4 反编译与游戏脚本字节码/明文脚本核对，
分析产物在 `out/plugin-analysis/`（不入库）。

- `kztouch.dll` 只导出 `V2Link`/`V2Unlink`，用 ncbind 给 `Window` 登记 `enableTouch`、
  `touchMouseEnabled`（默认 true）、`touchPointCount`、`getTouchPoint`、缩放/旋转阈值与
  `onTouch*` 事件；给 `System` 登记 `touchDevice` 与 `checkTouchMouseLeftClick`（返回 true）。
  它通过窗口消息接收器处理 `WM_TOUCH (0x240)`，并按 `GetMessageExtraInfo() & 0xFFFFFF00
  == 0xFF515700` 识别触摸合成的鼠标消息；`touchMouseEnabled` 为 true 时放行，为 false 时消费。
- `k2compat.dll` 登记 `System.ModelessOwnerWindow`（`HWND`、`stayOnTop`、`show`）和
  `Window.TouchMouse`。后者的构造参数是 `Window`，构造时把 `enabled`（默认 true）同步到
  `window.touchMouseEnabled`；`onTouchMouseMove/Down/Up/Click/DblClick` 把事件投递给窗口的
  `onMouse*`/`onClick` 并调用 `drawDevice.interface` 的 `OnMouse*`/`OnClick`。
- 游戏的手势脚本在 `!kirikiriz` 分支执行 `Plugins.link("kztouch.dll")`，在 `MouseGestureBase`
  构造时若存在 `Window.TouchMouse` 则创建实例，随后设置 `enableTouch = true` 和
  `touchMouseEnabled = true`。触摸 UI 与系统脚本会在触屏状态切换 `touchMouseEnabled`；关闭时
  `invokeLeftClickOnIgnoreTouchMouse` 读取 `primaryCursorX/Y` 命中图层并合成 `onMouseDown/onMouseUp`。

## 实现

- `Window.touchMouseEnabled`：`WindowLayer.h` 保存默认 true 的字段与虚接口，`WindowImpl.*`
  转发并登记原生属性；无头宿主也保留可读写状态。
- SDL3 宿主（`cpp/core/host/sdl3/SdlHost.cpp`）：`enableTouch=true` 时保留原有触点事件投递，
  并过滤 `SDL_TOUCH_MOUSEID` 鼠标事件；`touchMouseEnabled=true` 时把单指按下/移动/抬起桥接为
  左键按下/移动/抬起、单击和双击；双指/三指轻点（16 px 内且未缩放/旋转）投递右键/中键
  按下与抬起，拖动、取消、关闭触摸、隐藏或失焦取消当前按压且不产生多点点击；
  `false` 时只投递触点，并把主指针坐标同步到触点位置供脚本自行命中。
  （多点右键/中键与 Android 返回键 ESC 的后续实现见
  [issue 64 剩余修复](2026-12-27-issue64-remaining-compat.md)。）
- 内建插件 `kztouch.dll`（`cpp/plugins/kztouch.cpp`）：补齐 `System.checkTouchMouseLeftClick`；
  `Window` 触摸属性/事件由核心实现。
- 内建插件 `k2compat.dll`（`cpp/plugins/k2compat.cpp`）：提供 `System.ModelessOwnerWindow` 与
  `Window.TouchMouse`；`enabled` 读写同步 `window.touchMouseEnabled`。

## 验证

- 构建：`cmake --build out/windows/debug --target krkr2`（Debug，`KRKR2_ENABLE_UI_TEST_DRIVER=ON`，
  `VCPKG_MANIFEST_INSTALL=OFF`）成功。
- 无头插件探针（`out/plugin-analysis/probe_plugins`）：`kztouch.dll`、`k2compat.dll` 均为
  `Success`；`System.checkTouchMouseLeftClick()==1`；`Window.touchMouseEnabled` 可切换 0/1；
  `new Window.TouchMouse(win).enabled` 切换同步到窗口；`System.ModelessOwnerWindow` 属性可读写。
- SDL 触摸契约驱动（`-sdl-touch-contract=yes`）：单击产生 touch-down/up、mouse-down、click、
  mouse-up；双击产生 double-click；双指产生 mouse-down 后取消且无 click；拖动产生
  mouse-down/move/up 且无 click；`touchMouseEnabled=false` 只产生 touch 事件且 `Layer.cursorX/Y`
  跟随触点坐标。
- 真实游戏副本（`<GAME>`，解包目录，`AfterStartup.tjs` 仅记录状态与事件）：日志显示
  `Loading Plugin: kztouch.dll Success`、`enableTouch: 1`、`touchMouseEnabled=1`；触摸标题
  START 按钮后 `onTouchDown/Up`、`onMouseDown`、`onClick`、`onMouseUp` 依次到达 KAG，随后加载
  `start.ks` 并到达既有冒烟步骤预期的章节位置。该次无头冒烟的区域检查点哈希与黄金值不符，
  未作为本次改动通过依据。
- 未验证：Android 模拟器/真机实际触摸（本次仅 Windows Debug + SDL 触摸契约驱动）；其他
  使用 `kztouch.dll`/`k2compat.dll` 的游戏与桌面 Linux/macOS 平台未跑。

## 风险与边界

- `k2compat.dll` 的 `ModelessOwnerWindow.HWND` 在非 Win32 平台返回 0，`stayOnTop`/`show` 仅保存
  状态；若脚本把该 HWND 交给 Win32 API，跨平台路径仍需单独兼容。
- `Window.TouchMouse` 的 `onTouchMouse*` 方法只转发到窗口事件与 DrawDevice；正常 SDL 触摸由宿主
  直接桥接，不依赖脚本调用这些方法。
- 双击阈值采用 500 ms / 4 px；触摸滚轮与 `enableTouch` 默认值未改变。`kztouch.dll` 的
  `touchDevice`、`getTouchPoint` 等核心已有属性保持现状，未额外扩展。
