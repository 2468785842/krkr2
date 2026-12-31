# Window
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/window/WindowImpl.cpp, cpp/core/visual/window/WindowIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 90 个成员：方法 48，属性 41，构造函数 1。

## Window.Window（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/window/WindowIntf.cpp:777`（BEGIN 在 :772）
- 状态：未验证
- 签名（手册）：`Window()`
- 与原版差异：无记录

## Window.add

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:854`（BEGIN 在 :845）
- 状态：未验证
- 签名（手册）：`add(object)`
- 与原版差异：无记录

## Window.beginMove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:796`（BEGIN 在 :790）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 签名（手册）：`beginMove()`
- 与原版差异：无记录

## Window.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:805`（BEGIN 在 :799）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Window.close

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:787`（BEGIN 在 :781）
- 状态：未验证
- 签名（手册）：`close()`
- 与原版差异：无记录

## Window.findFullScreenCandidates

- 类型：方法
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2168`（BEGIN 在 :2149）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.getMouseVelocity

- 类型：方法
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2298`（BEGIN 在 :2275）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.getTouchPoint

- 类型：方法
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2247`（BEGIN 在 :2185）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.getTouchVelocity

- 类型：方法
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2273`（BEGIN 在 :2249）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.hideMouseCursor

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:949`（BEGIN 在 :943）
- 状态：未验证
- 签名（手册）：`hideMouseCursor()`
- 与原版差异：无记录

## Window.onActivate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1269`（BEGIN 在 :1260）
- 状态：未验证
- 签名（手册）：`onActivate()`
- 与原版差异：无记录

## Window.onClick

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1016`（BEGIN 在 :1005）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Window.onCloseQuery

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1247`（BEGIN 在 :1233）
- 状态：未验证
- 签名（手册）：`onCloseQuery(canclose)`
- 与原版差异：无记录

## Window.onDeactivate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1280`（BEGIN 在 :1271）
- 状态：未验证
- 签名（手册）：`onDeactivate()`
- 与原版差异：无记录

## Window.onDisplayRotate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1296`（BEGIN 在 :1282）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1029`（BEGIN 在 :1018）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Window.onFileDrop

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1231`（BEGIN 在 :1221）
- 状态：未验证
- 签名（手册）：`onFileDrop(files)`
- 与原版差异：无记录

## Window.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1194`（BEGIN 在 :1183）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift)`
- 与原版差异：无记录

## Window.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1219`（BEGIN 在 :1209）
- 状态：未验证
- 签名（手册）：`onKeyPress(key)`
- 与原版差异：无记录

## Window.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1207`（BEGIN 在 :1196）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift)`
- 与原版差异：无记录

## Window.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1044`（BEGIN 在 :1031）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Window.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:992`（BEGIN 在 :983）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Window.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1003`（BEGIN 在 :994）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Window.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1073`（BEGIN 在 :1061）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Window.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1059`（BEGIN 在 :1046）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Window.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1088`（BEGIN 在 :1075）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Window.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1180`（BEGIN 在 :1171）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onPopupHide

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1258`（BEGIN 在 :1249）
- 状态：未验证
- 签名（手册）：`onPopupHide()`
- 与原版差异：无记录

## Window.onResize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:981`（BEGIN 在 :972）
- 状态：未验证
- 签名（手册）：`onResize()`
- 与原版差异：无记录

## Window.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1104`（BEGIN 在 :1090）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1136`（BEGIN 在 :1122）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1169`（BEGIN 在 :1154）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1152`（BEGIN 在 :1138）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1120`（BEGIN 在 :1106）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.postInputEvent

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:968`（BEGIN 在 :951）
- 状态：未验证
- 签名（手册）：`postInputEvent(eventname, params=null)`
- 与原版差异：无记录

## Window.registerMessageReceiver

- 类型：方法
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2183`（BEGIN 在 :2170）
- 状态：未验证
- 签名（手册）：`registerMessageReceiver(mode, func, userdata)`
- 与原版差异：无记录

## Window.remove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:865`（BEGIN 在 :856）
- 状态：未验证
- 签名（手册）：`remove(object)`
- 与原版差异：无记录

## Window.removeMaskRegion

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:843`（BEGIN 在 :837）
- 状态：未验证
- 签名（手册）：`removeMaskRegion()`
- 与原版差异：无记录

## Window.resetMouseVelocity

- 类型：方法
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2306`（BEGIN 在 :2300）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.setInnerSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:931`（BEGIN 在 :923）
- 状态：未验证
- 签名（手册）：`setInnerSize(width, height)`
- 与原版差异：无记录

## Window.setLayerPos

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:920`（BEGIN 在 :910）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 签名（手册）：`setLayerPos(left, top)`
- 与原版差异：无记录

## Window.setMaskRegion

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:835`（BEGIN 在 :826）
- 状态：未验证
- 签名（手册）：`setMaskRegion(threshold=1)`
- 与原版差异：无记录

## Window.setMaxSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:895`（BEGIN 在 :887）
- 状态：未验证
- 签名（手册）：`setMaxSize(width, height)`
- 与原版差异：无记录

## Window.setMinSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:885`（BEGIN 在 :877）
- 状态：未验证
- 签名（手册）：`setMinSize(width, height)`
- 与原版差异：无记录

## Window.setPos

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:907`（BEGIN 在 :897）
- 状态：未验证
- 签名（手册）：`setPos(left, top)`
- 与原版差异：无记录

## Window.setSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:875`（BEGIN 在 :867）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Window.setZoom

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:941`（BEGIN 在 :933）
- 状态：未验证
- 签名（手册）：`setZoom(numer, denom)`
- 与原版差异：无记录

## Window.showModal

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:824`（BEGIN 在 :818）
- 状态：未验证
- 签名（手册）：`showModal()`
- 与原版差异：无记录

## Window.update

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:816`（BEGIN 在 :807）
- 状态：未验证
- 签名（手册）：`update(type=tutNormal)`
- 源码还读取了第 2 到第 2 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Window.borderStyle

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1644`（BEGIN 在 :1636）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.caption

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1336`（BEGIN 在 :1328）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.displayOrientation

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2450`（BEGIN 在 :2440）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.displayRotate

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2462`（BEGIN 在 :2452）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.drawDevice

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2336`（BEGIN 在 :2328）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.enableTouch

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2420`（BEGIN 在 :2412）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.focusable

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1498`（BEGIN 在 :1490）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.focusedLayer

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1825`（BEGIN 在 :1803）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.fullScreen

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1773`（BEGIN 在 :1765）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.height

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1372`（BEGIN 在 :1364）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.hintDelay

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2402`（BEGIN 在 :2394）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.HWND

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2318`（BEGIN 在 :2309）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Window.imeMode

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1737`（BEGIN 在 :1729）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.innerHeight

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1590`（BEGIN 在 :1582）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.innerSunken

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1553`（BEGIN 在 :1545）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.innerWidth

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1572`（BEGIN 在 :1564）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.layerLeft

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1517`（BEGIN 在 :1509）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.layerTop

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1535`（BEGIN 在 :1527）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.layerTreeOwnerInterface

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1875`（BEGIN 在 :1865）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.left

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1462`（BEGIN 在 :1454）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.mainWindow

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1789`（BEGIN 在 :1776）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Window.maxHeight

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1444`（BEGIN 在 :1436）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.maxWidth

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1426`（BEGIN 在 :1418）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.minHeight

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1408`（BEGIN 在 :1400）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.minWidth

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1390`（BEGIN 在 :1382）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.mouseCursorState

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1755`（BEGIN 在 :1747）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.primaryLayer

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1844`（BEGIN 在 :1827）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Window.showScrollBars

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1681`（BEGIN 在 :1673）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.stayOnTop

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1662`（BEGIN 在 :1654）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.top

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1480`（BEGIN 在 :1472）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.touchMouseEnabled

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2438`（BEGIN 在 :2430）
- 状态：已验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：见下方 overrides

## Window.touchPointCount

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2384`（BEGIN 在 :2374）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.touchRotateThreshold

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2372`（BEGIN 在 :2364）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.touchScaleThreshold

- 类型：属性
- 源码：`cpp/core/visual/window/WindowImpl.cpp:2354`（BEGIN 在 :2346）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.trapKey

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1718`（BEGIN 在 :1710）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.useMouseKey

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1700`（BEGIN 在 :1692）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.visible

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1316`（BEGIN 在 :1308）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.waitVSync

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1862`（BEGIN 在 :1854）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.width

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1354`（BEGIN 在 :1346）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.zoomDenom

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1626`（BEGIN 在 :1618）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.zoomNumer

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1608`（BEGIN 在 :1600）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

---

## 人工补充（来自 overrides/Window.md，原样附加）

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

