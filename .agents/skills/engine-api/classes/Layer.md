# Layer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/layer/LayerIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 150 个成员：方法 91，属性 58，构造函数 1。

## Layer.Layer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8306`（BEGIN 在 :8301）
- 状态：未验证
- 签名（手册）：`Layer(window, parent)`
- 与原版差异：无记录

## Layer.adjustGamma

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9577`（BEGIN 在 :9544）
- 状态：未验证
- 签名（手册）：`adjustGamma(rgamma=1.0, rfloor=0, rceil=255, ggamma=1.0, gfloor=0, gceil=255, bgamma=1.0, bfloor=0, bceil=255)`
- 与原版差异：无记录

## Layer.affineBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9436`（BEGIN 在 :9376）
- 状态：未验证
- 签名（手册）：`affineBlend(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.affineCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9312`（BEGIN 在 :9242）
- 状态：未验证
- 签名（手册）：`affineCopy(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, type=stNearest, clear=false)`
- 与原版差异：无记录

## Layer.affinePile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9374`（BEGIN 在 :9314）
- 状态：未验证
- 签名（手册）：`affinePile(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.assignImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9897`（BEGIN 在 :9875）
- 状态：未验证
- 签名（手册）：`assignImages(src)`
- 与原版差异：无记录

## Layer.beginTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9863`（BEGIN 在 :9830）
- 状态：未验证
- 签名（手册）：`beginTransition(name, withchildren=true, transsrc=null, options=%[ ])`
- 与原版差异：无记录

## Layer.blendRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8907`（BEGIN 在 :8873）
- 状态：未验证
- 签名（手册）：`blendRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.bringToBack

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8411`（BEGIN 在 :8403）
- 状态：未验证
- 签名（手册）：`bringToBack()`
- 与原版差异：无记录

## Layer.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8421`（BEGIN 在 :8413）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Layer.colorRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8702`（BEGIN 在 :8687）
- 状态：未验证
- 签名（手册）：`colorRect(left, top, width, height, value, opa=255)`
- 与原版差异：无记录

## Layer.convertType

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9676`（BEGIN 在 :9663）
- 状态：未验证
- 签名（手册）：`convertType(from)`
- 与原版差异：无记录

## Layer.copy9Patch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8954`（BEGIN 在 :8909）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyFromBitmapToMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9952`（BEGIN 在 :9931）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8835`（BEGIN 在 :8794）
- 状态：未验证
- 签名（手册）：`copyRect(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.copyToBitmapFromMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9928`（BEGIN 在 :9907）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.doBoxBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9542`（BEGIN 在 :9525）
- 状态：未验证
- 签名（手册）：`doBoxBlur(xblur=1, yblur=1)`
- 与原版差异：无记录

## Layer.doGrayScale

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9639`（BEGIN 在 :9631）
- 状态：未验证
- 签名（手册）：`doGrayScale()`
- 与原版差异：无记录

## Layer.drawGlyph

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8765`（BEGIN 在 :8735）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.drawText

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8733`（BEGIN 在 :8704）
- 状态：未验证
- 签名（手册）：`drawText(x, y, text, color, opa=255, aa=true, shadowlevel=0, shadowcolor=0x000000, shadowwidth=0, shadowofsx=0, shadowofsy=0)`
- 与原版差异：无记录

## Layer.dump

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9905`（BEGIN 在 :9899）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.fillRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8685`（BEGIN 在 :8673）
- 状态：未验证
- 签名（手册）：`fillRect(left, top, width, height, value)`
- 与原版差异：无记录

## Layer.flipLR

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9650`（BEGIN 在 :9641）
- 状态：未验证
- 签名（手册）：`flipLR()`
- 与原版差异：无记录

## Layer.flipUD

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9661`（BEGIN 在 :9652）
- 状态：未验证
- 签名（手册）：`flipUD()`
- 与原版差异：无记录

## Layer.focus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9757`（BEGIN 在 :9741）
- 状态：未验证
- 签名（手册）：`focus(direction=true)`
- 与原版差异：无记录

## Layer.focusNext

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9793`（BEGIN 在 :9777）
- 状态：未验证
- 签名（手册）：`focusNext()`
- 与原版差异：无记录

## Layer.focusPrev

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9775`（BEGIN 在 :9759）
- 状态：未验证
- 签名（手册）：`focusPrev()`
- 与原版差异：无记录

## Layer.gaussianBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9627`（BEGIN 在 :9580）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.getLayerAt

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8563`（BEGIN 在 :8535）
- 状态：未验证
- 签名（手册）：`getLayerAt(x, y, exclude_self=false, get_disabled=false)`
- 与原版差异：无记录

## Layer.getMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8481`（BEGIN 在 :8472）
- 状态：未验证
- 签名（手册）：`getMainPixel(x, y)`
- 与原版差异：无记录

## Layer.getMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8502`（BEGIN 在 :8493）
- 状态：未验证
- 签名（手册）：`getMaskPixel(x, y)`
- 与原版差异：无记录

## Layer.getProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8523`（BEGIN 在 :8514）
- 状态：未验证
- 签名（手册）：`getProvincePixel(x, y)`
- 与原版差异：无记录

## Layer.independMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8636`（BEGIN 在 :8627）
- 状态：未验证
- 签名（手册）：`independMainImage(copy=true)`
- 与原版差异：无记录

## Layer.independProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8648`（BEGIN 在 :8638）
- 状态：未验证
- 签名（手册）：`independProvinceImage(copy=true)`
- 与原版差异：无记录

## Layer.light

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8352`（BEGIN 在 :8316）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.loadImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8459`（BEGIN 在 :8437）
- 状态：未验证
- 签名（手册）：`loadImages(image, colorkey=clNone)`
- 与原版差异：见下方 overrides

## Layer.loadProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8470`（BEGIN 在 :8461）
- 状态：未验证
- 签名（手册）：`loadProvinceImage(image)`
- 与原版差异：无记录

## Layer.moveBefore

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8378`（BEGIN 在 :8357）
- 状态：未验证
- 签名（手册）：`moveBefore(layer)`
- 与原版差异：无记录

## Layer.moveBehind

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8401`（BEGIN 在 :8380）
- 状态：未验证
- 签名（手册）：`moveBehind(layer)`
- 与原版差异：无记录

## Layer.onBeforeFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10464`（BEGIN 在 :10428）
- 状态：未验证
- 签名（手册）：`onBeforeFocus(layer, blurred, direction)`
- 与原版差异：无记录

## Layer.onBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10221`（BEGIN 在 :10208）
- 状态：未验证
- 签名（手册）：`onBlur(focused)`
- 与原版差异：无记录

## Layer.onClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9999`（BEGIN 在 :9985）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Layer.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10015`（BEGIN 在 :10001）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Layer.onFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10237`（BEGIN 在 :10223）
- 状态：未验证
- 签名（手册）：`onFocus(focused, direction)`
- 与原版差异：无记录

## Layer.onHitTest

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9983`（BEGIN 在 :9959）
- 状态：未验证
- 签名（手册）：`onHitTest(x, y, hit)`
- 与原版差异：无记录

## Layer.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10286`（BEGIN 在 :10267）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10334`（BEGIN 在 :10309）
- 状态：未验证
- 签名（手册）：`onKeyPress(key, process=true)`
- 与原版差异：无记录

## Layer.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10307`（BEGIN 在 :10288）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10033`（BEGIN 在 :10017）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10082`（BEGIN 在 :10070）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Layer.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10096`（BEGIN 在 :10084）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Layer.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10068`（BEGIN 在 :10053）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Layer.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10051`（BEGIN 在 :10035）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10352`（BEGIN 在 :10336）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Layer.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10206`（BEGIN 在 :10194）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onNodeDisabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10265`（BEGIN 在 :10253）
- 状态：未验证
- 签名（手册）：`onNodeDisabled()`
- 与原版差异：无记录

## Layer.onNodeEnabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10251`（BEGIN 在 :10239）
- 状态：未验证
- 签名（手册）：`onNodeEnabled()`
- 与原版差异：无记录

## Layer.onPaint

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10478`（BEGIN 在 :10466）
- 状态：未验证
- 签名（手册）：`onPaint()`
- 与原版差异：无记录

## Layer.onSearchNextFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10426`（BEGIN 在 :10391）
- 状态：未验证
- 签名（手册）：`onSearchNextFocusable(layer)`
- 与原版差异：无记录

## Layer.onSearchPrevFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10389`（BEGIN 在 :10354）
- 状态：未验证
- 签名（手册）：`onSearchPrevFocusable(layer)`
- 与原版差异：无记录

## Layer.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10115`（BEGIN 在 :10098）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10153`（BEGIN 在 :10136）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10192`（BEGIN 在 :10174）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10172`（BEGIN 在 :10155）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10134`（BEGIN 在 :10117）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTransitionCompleted

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10496`（BEGIN 在 :10480）
- 状态：未验证
- 签名（手册）：`onTransitionCompleted(dest, src)`
- 与原版差异：无记录

## Layer.operateAffine

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9523`（BEGIN 在 :9438）
- 状态：未验证
- 签名（手册）：`operateAffine(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 16 到第 16 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9015`（BEGIN 在 :8956）
- 状态：未验证
- 签名（手册）：`operateRect(dleft, dtop, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255)`
- 源码还读取了第 10 到第 10 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateStretch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9240`（BEGIN 在 :9169）
- 状态：未验证
- 签名（手册）：`operateStretch(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 13 到第 13 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.piledCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8792`（BEGIN 在 :8767）
- 状态：未验证
- 签名（手册）：`piledCopy(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.pileRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8871`（BEGIN 在 :8837）
- 状态：未验证
- 签名（手册）：`pileRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.releaseCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9724`（BEGIN 在 :9716）
- 状态：未验证
- 签名（手册）：`releaseCapture()`
- 与原版差异：无记录

## Layer.releaseTouchCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9739`（BEGIN 在 :9726）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.removeMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9813`（BEGIN 在 :9805）
- 状态：未验证
- 签名（手册）：`removeMode()`
- 与原版差异：无记录

## Layer.saveLayerImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8435`（BEGIN 在 :8423）
- 状态：未验证
- 签名（手册）：`saveLayerImage(name, type="bmp")`
- 与原版差异：无记录

## Layer.setAttentionPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9828`（BEGIN 在 :9815）
- 状态：未验证
- 签名（手册）：`setAttentionPos(left, top)`
- 与原版差异：无记录

## Layer.setClip

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8671`（BEGIN 在 :8650）
- 状态：未验证
- 签名（手册）：`setClip(left, top, width=void, height=void)`
- 与原版差异：无记录

## Layer.setCursorPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9714`（BEGIN 在 :9703）
- 状态：未验证
- 签名（手册）：`setCursorPos(x, y)`
- 与原版差异：无记录

## Layer.setImagePos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8615`（BEGIN 在 :8607）
- 状态：未验证
- 签名（手册）：`setImagePos(left, top)`
- 与原版差异：无记录

## Layer.setImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8625`（BEGIN 在 :8617）
- 状态：未验证
- 签名（手册）：`setImageSize(width, height)`
- 与原版差异：无记录

## Layer.setMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8491`（BEGIN 在 :8483）
- 状态：未验证
- 签名（手册）：`setMainPixel(x, y, color)`
- 与原版差异：无记录

## Layer.setMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8512`（BEGIN 在 :8504）
- 状态：未验证
- 签名（手册）：`setMaskPixel(x, y, value)`
- 与原版差异：无记录

## Layer.setMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9803`（BEGIN 在 :9795）
- 状态：未验证
- 签名（手册）：`setMode()`
- 与原版差异：无记录

## Layer.setPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8587`（BEGIN 在 :8565）
- 状态：部分实现
- 签名（手册）：`setPos(left, top, width=void, height=void)`
- 与原版差异：见下方 overrides

## Layer.setProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8533`（BEGIN 在 :8525）
- 状态：未验证
- 签名（手册）：`setProvincePixel(x, y, value)`
- 与原版差异：无记录

## Layer.setSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8597`（BEGIN 在 :8589）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Layer.setSizeToImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8605`（BEGIN 在 :8599）
- 状态：未验证
- 签名（手册）：`setSizeToImageSize()`
- 与原版差异：无记录

## Layer.stopTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9873`（BEGIN 在 :9865）
- 状态：未验证
- 签名（手册）：`stopTransition()`
- 与原版差异：无记录

## Layer.stretchBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9167`（BEGIN 在 :9119）
- 状态：未验证
- 签名（手册）：`stretchBlend(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9070`（BEGIN 在 :9017）
- 状态：未验证
- 签名（手册）：`stretchCopy(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, type=stNearest)`
- 源码还读取了第 11 到第 11 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchPile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9117`（BEGIN 在 :9072）
- 状态：未验证
- 签名（手册）：`stretchPile(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.update

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9701`（BEGIN 在 :9678）
- 状态：未验证
- 签名（手册）：`update(left, top, width, height)`
- 与原版差异：无记录

## Layer.absolute

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10586`（BEGIN 在 :10578）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.absoluteOrderMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10605`（BEGIN 在 :10597）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11280`（BEGIN 在 :11272）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11298`（BEGIN 在 :11290）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cached

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10641`（BEGIN 在 :10633）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.callOnPaint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11352`（BEGIN 在 :11344）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.children

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10548`（BEGIN 在 :10537）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.clipHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10971`（BEGIN 在 :10963）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10917`（BEGIN 在 :10909）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10935`（BEGIN 在 :10927）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10953`（BEGIN 在 :10945）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11046`（BEGIN 在 :11035）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorX

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11064`（BEGIN 在 :11056）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorY

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11082`（BEGIN 在 :11074）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.enabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11250`（BEGIN 在 :11242）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.face

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10881`（BEGIN 在 :10873）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11154`（BEGIN 在 :11146）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focused

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11232`（BEGIN 在 :11222）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.font

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11365`（BEGIN 在 :11354）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.hasImage

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11419`（BEGIN 在 :11411）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.height

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10773`（BEGIN 在 :10765）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11100`（BEGIN 在 :11092）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitThreshold

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11025`（BEGIN 在 :11017）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitType

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11007`（BEGIN 在 :10999）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.holdAlpha

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10899`（BEGIN 在 :10891）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.ignoreHintSensing

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11136`（BEGIN 在 :11128）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.imageHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10845`（BEGIN 在 :10837）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10791`（BEGIN 在 :10783）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageModified

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10989`（BEGIN 在 :10981）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10809`（BEGIN 在 :10801）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10827`（BEGIN 在 :10819）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imeMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11334`（BEGIN 在 :11326）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.isPrimary

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10701`（BEGIN 在 :10691）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.joinFocusChain

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11208`（BEGIN 在 :11200）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.left

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10719`（BEGIN 在 :10711）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.mainImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11433`（BEGIN 在 :11421）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11448`（BEGIN 在 :11436）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11461`（BEGIN 在 :11450）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.name

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11383`（BEGIN 在 :11375）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.neutralColor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11401`（BEGIN 在 :11393）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.nextFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11190`（BEGIN 在 :11174）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeEnabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11262`（BEGIN 在 :11252）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11220`（BEGIN 在 :11210）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.nodeVisible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10653`（BEGIN 在 :10643）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.opacity

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10671`（BEGIN 在 :10663）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.order

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10567`（BEGIN 在 :10559）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.parent

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10535`（BEGIN 在 :10516）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.prevFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11172`（BEGIN 在 :11156）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11475`（BEGIN 在 :11463）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11490`（BEGIN 在 :11478）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11504`（BEGIN 在 :11493）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.showParentHint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11118`（BEGIN 在 :11110）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.top

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10737`（BEGIN 在 :10729）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.type

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10863`（BEGIN 在 :10855）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.useAttention

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11316`（BEGIN 在 :11308）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.visible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10623`（BEGIN 在 :10615）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.width

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10755`（BEGIN 在 :10747）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.window

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10689`（BEGIN 在 :10673）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

---

## 人工补充（来自 overrides/Layer.md，原样附加）

# Layer 的人工补充

本文件由人维护。`tools/gen-api-docs.py` 重新生成 `classes/Layer.md` 时会把本文件原样附在该文件末尾，
并按 `## <成员名>` 小节把「状态」写进对应成员。修改本文件后重跑脚本即可。

格式：每个小节以 `## <成员名>` 开头，正文里写一行 `状态：已实现|部分实现|未实现|已验证`，
以及需要说明的差异。没有对应小节的成员保持「未验证」。

## setPos

状态：部分实现
- 实测：2026-12-13，在标准 KAG3 上执行 `[locate x=100 y=50]`，消息层的 x 从 8 变为 108，
  与 `100 + marginL(8)` 一致。**y 的变化没有验证**：那次实测里读取到的 y 前后都是 58，
  不能说明 y 是否移动过。
- 证据：`.agents/skills/kag-syntax` 的验证记录；边距定义在 `krkrz/kag3` 的 `MessageLayer.tjs:239`；
  源码 `cpp/core/visual/layer/LayerIntf.cpp`。
- 待确认：需要单独测 `Layer.setPos` 的四个参数，确认 y、width、height 的行为后再改成"已验证"。
- 与原版差异：无记录。

## loadImages

状态：未验证
- 说明：手册有参数表（`loadImages(image, colorkey=clNone)`），但本次没有做运行时验证。

