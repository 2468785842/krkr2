# Window
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/window/WindowImpl.cpp, cpp/core/visual/window/WindowIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 90 个成员：方法 48，属性 41，构造函数 1。

## Window.Window（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/window/WindowIntf.cpp:741`（BEGIN 在 :736）
- 状态：未验证
- 签名（手册）：`Window()`
- 与原版差异：无记录

## Window.add

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:818`（BEGIN 在 :809）
- 状态：未验证
- 签名（手册）：`add(object)`
- 与原版差异：无记录

## Window.beginMove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:760`（BEGIN 在 :754）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 签名（手册）：`beginMove()`
- 与原版差异：无记录

## Window.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:769`（BEGIN 在 :763）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Window.close

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:751`（BEGIN 在 :745）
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
- 源码：`cpp/core/visual/window/WindowIntf.cpp:913`（BEGIN 在 :907）
- 状态：未验证
- 签名（手册）：`hideMouseCursor()`
- 与原版差异：无记录

## Window.onActivate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1233`（BEGIN 在 :1224）
- 状态：未验证
- 签名（手册）：`onActivate()`
- 与原版差异：无记录

## Window.onClick

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:980`（BEGIN 在 :969）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Window.onCloseQuery

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1211`（BEGIN 在 :1197）
- 状态：未验证
- 签名（手册）：`onCloseQuery(canclose)`
- 与原版差异：无记录

## Window.onDeactivate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1244`（BEGIN 在 :1235）
- 状态：未验证
- 签名（手册）：`onDeactivate()`
- 与原版差异：无记录

## Window.onDisplayRotate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1260`（BEGIN 在 :1246）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:993`（BEGIN 在 :982）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Window.onFileDrop

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1195`（BEGIN 在 :1185）
- 状态：未验证
- 签名（手册）：`onFileDrop(files)`
- 与原版差异：无记录

## Window.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1158`（BEGIN 在 :1147）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift)`
- 与原版差异：无记录

## Window.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1183`（BEGIN 在 :1173）
- 状态：未验证
- 签名（手册）：`onKeyPress(key)`
- 与原版差异：无记录

## Window.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1171`（BEGIN 在 :1160）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift)`
- 与原版差异：无记录

## Window.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1008`（BEGIN 在 :995）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Window.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:956`（BEGIN 在 :947）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Window.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:967`（BEGIN 在 :958）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Window.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1037`（BEGIN 在 :1025）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Window.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1023`（BEGIN 在 :1010）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Window.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1052`（BEGIN 在 :1039）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Window.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1144`（BEGIN 在 :1135）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onPopupHide

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1222`（BEGIN 在 :1213）
- 状态：未验证
- 签名（手册）：`onPopupHide()`
- 与原版差异：无记录

## Window.onResize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:945`（BEGIN 在 :936）
- 状态：未验证
- 签名（手册）：`onResize()`
- 与原版差异：无记录

## Window.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1068`（BEGIN 在 :1054）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1100`（BEGIN 在 :1086）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1133`（BEGIN 在 :1118）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1116`（BEGIN 在 :1102）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1084`（BEGIN 在 :1070）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.postInputEvent

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:932`（BEGIN 在 :915）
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
- 源码：`cpp/core/visual/window/WindowIntf.cpp:829`（BEGIN 在 :820）
- 状态：未验证
- 签名（手册）：`remove(object)`
- 与原版差异：无记录

## Window.removeMaskRegion

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:807`（BEGIN 在 :801）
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
- 源码：`cpp/core/visual/window/WindowIntf.cpp:895`（BEGIN 在 :887）
- 状态：未验证
- 签名（手册）：`setInnerSize(width, height)`
- 与原版差异：无记录

## Window.setLayerPos

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:884`（BEGIN 在 :874）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 签名（手册）：`setLayerPos(left, top)`
- 与原版差异：无记录

## Window.setMaskRegion

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:799`（BEGIN 在 :790）
- 状态：未验证
- 签名（手册）：`setMaskRegion(threshold=1)`
- 与原版差异：无记录

## Window.setMaxSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:859`（BEGIN 在 :851）
- 状态：未验证
- 签名（手册）：`setMaxSize(width, height)`
- 与原版差异：无记录

## Window.setMinSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:849`（BEGIN 在 :841）
- 状态：未验证
- 签名（手册）：`setMinSize(width, height)`
- 与原版差异：无记录

## Window.setPos

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:871`（BEGIN 在 :861）
- 状态：未验证
- 签名（手册）：`setPos(left, top)`
- 与原版差异：无记录

## Window.setSize

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:839`（BEGIN 在 :831）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Window.setZoom

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:905`（BEGIN 在 :897）
- 状态：未验证
- 签名（手册）：`setZoom(numer, denom)`
- 与原版差异：无记录

## Window.showModal

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:788`（BEGIN 在 :782）
- 状态：未验证
- 签名（手册）：`showModal()`
- 与原版差异：无记录

## Window.update

- 类型：方法
- 源码：`cpp/core/visual/window/WindowIntf.cpp:780`（BEGIN 在 :771）
- 状态：未验证
- 签名（手册）：`update(type=tutNormal)`
- 源码还读取了第 2 到第 2 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Window.borderStyle

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1608`（BEGIN 在 :1600）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.caption

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1300`（BEGIN 在 :1292）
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
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1462`（BEGIN 在 :1454）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.focusedLayer

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1789`（BEGIN 在 :1767）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.fullScreen

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1737`（BEGIN 在 :1729）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.height

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1336`（BEGIN 在 :1328）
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
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1701`（BEGIN 在 :1693）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.innerHeight

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1554`（BEGIN 在 :1546）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.innerSunken

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1517`（BEGIN 在 :1509）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.innerWidth

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1536`（BEGIN 在 :1528）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.layerLeft

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1481`（BEGIN 在 :1473）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.layerTop

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1499`（BEGIN 在 :1491）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.layerTreeOwnerInterface

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1839`（BEGIN 在 :1829）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.left

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1426`（BEGIN 在 :1418）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.mainWindow

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1753`（BEGIN 在 :1740）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Window.maxHeight

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1408`（BEGIN 在 :1400）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.maxWidth

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1390`（BEGIN 在 :1382）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.minHeight

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1372`（BEGIN 在 :1364）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.minWidth

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1354`（BEGIN 在 :1346）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.mouseCursorState

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1719`（BEGIN 在 :1711）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.primaryLayer

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1808`（BEGIN 在 :1791）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Window.showScrollBars

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1645`（BEGIN 在 :1637）
- 编译条件：`#ifdef USE_OBSOLETE_FUNCTIONS` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.stayOnTop

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1626`（BEGIN 在 :1618）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.top

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1444`（BEGIN 在 :1436）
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
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1682`（BEGIN 在 :1674）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.useMouseKey

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1664`（BEGIN 在 :1656）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.visible

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1280`（BEGIN 在 :1272）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.waitVSync

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1826`（BEGIN 在 :1818）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Window.width

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1318`（BEGIN 在 :1310）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.zoomDenom

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1590`（BEGIN 在 :1582）
- 状态：未验证
- 属性（手册）：Windowクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Window.zoomNumer

- 类型：属性
- 源码：`cpp/core/visual/window/WindowIntf.cpp:1572`（BEGIN 在 :1564）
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

