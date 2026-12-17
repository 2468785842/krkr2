# Layer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/layer/LayerIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 150 个成员：方法 91，属性 58，构造函数 1。

## Layer.Layer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8168`（BEGIN 在 :8163）
- 状态：未验证
- 签名（手册）：`Layer(window, parent)`
- 与原版差异：无记录

## Layer.adjustGamma

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9439`（BEGIN 在 :9406）
- 状态：未验证
- 签名（手册）：`adjustGamma(rgamma=1.0, rfloor=0, rceil=255, ggamma=1.0, gfloor=0, gceil=255, bgamma=1.0, bfloor=0, bceil=255)`
- 与原版差异：无记录

## Layer.affineBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9298`（BEGIN 在 :9238）
- 状态：未验证
- 签名（手册）：`affineBlend(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.affineCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9174`（BEGIN 在 :9104）
- 状态：未验证
- 签名（手册）：`affineCopy(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, type=stNearest, clear=false)`
- 与原版差异：无记录

## Layer.affinePile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9236`（BEGIN 在 :9176）
- 状态：未验证
- 签名（手册）：`affinePile(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.assignImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9759`（BEGIN 在 :9737）
- 状态：未验证
- 签名（手册）：`assignImages(src)`
- 与原版差异：无记录

## Layer.beginTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9725`（BEGIN 在 :9692）
- 状态：未验证
- 签名（手册）：`beginTransition(name, withchildren=true, transsrc=null, options=%[ ])`
- 与原版差异：无记录

## Layer.blendRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8769`（BEGIN 在 :8735）
- 状态：未验证
- 签名（手册）：`blendRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.bringToBack

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8273`（BEGIN 在 :8265）
- 状态：未验证
- 签名（手册）：`bringToBack()`
- 与原版差异：无记录

## Layer.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8283`（BEGIN 在 :8275）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Layer.colorRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8564`（BEGIN 在 :8549）
- 状态：未验证
- 签名（手册）：`colorRect(left, top, width, height, value, opa=255)`
- 与原版差异：无记录

## Layer.convertType

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9538`（BEGIN 在 :9525）
- 状态：未验证
- 签名（手册）：`convertType(from)`
- 与原版差异：无记录

## Layer.copy9Patch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8816`（BEGIN 在 :8771）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyFromBitmapToMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9814`（BEGIN 在 :9793）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8697`（BEGIN 在 :8656）
- 状态：未验证
- 签名（手册）：`copyRect(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.copyToBitmapFromMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9790`（BEGIN 在 :9769）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.doBoxBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9404`（BEGIN 在 :9387）
- 状态：未验证
- 签名（手册）：`doBoxBlur(xblur=1, yblur=1)`
- 与原版差异：无记录

## Layer.doGrayScale

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9501`（BEGIN 在 :9493）
- 状态：未验证
- 签名（手册）：`doGrayScale()`
- 与原版差异：无记录

## Layer.drawGlyph

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8627`（BEGIN 在 :8597）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.drawText

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8595`（BEGIN 在 :8566）
- 状态：未验证
- 签名（手册）：`drawText(x, y, text, color, opa=255, aa=true, shadowlevel=0, shadowcolor=0x000000, shadowwidth=0, shadowofsx=0, shadowofsy=0)`
- 与原版差异：无记录

## Layer.dump

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9767`（BEGIN 在 :9761）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.fillRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8547`（BEGIN 在 :8535）
- 状态：未验证
- 签名（手册）：`fillRect(left, top, width, height, value)`
- 与原版差异：无记录

## Layer.flipLR

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9512`（BEGIN 在 :9503）
- 状态：未验证
- 签名（手册）：`flipLR()`
- 与原版差异：无记录

## Layer.flipUD

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9523`（BEGIN 在 :9514）
- 状态：未验证
- 签名（手册）：`flipUD()`
- 与原版差异：无记录

## Layer.focus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9619`（BEGIN 在 :9603）
- 状态：未验证
- 签名（手册）：`focus(direction=true)`
- 与原版差异：无记录

## Layer.focusNext

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9655`（BEGIN 在 :9639）
- 状态：未验证
- 签名（手册）：`focusNext()`
- 与原版差异：无记录

## Layer.focusPrev

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9637`（BEGIN 在 :9621）
- 状态：未验证
- 签名（手册）：`focusPrev()`
- 与原版差异：无记录

## Layer.gaussianBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9489`（BEGIN 在 :9442）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.getLayerAt

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8425`（BEGIN 在 :8397）
- 状态：未验证
- 签名（手册）：`getLayerAt(x, y, exclude_self=false, get_disabled=false)`
- 与原版差异：无记录

## Layer.getMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8343`（BEGIN 在 :8334）
- 状态：未验证
- 签名（手册）：`getMainPixel(x, y)`
- 与原版差异：无记录

## Layer.getMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8364`（BEGIN 在 :8355）
- 状态：未验证
- 签名（手册）：`getMaskPixel(x, y)`
- 与原版差异：无记录

## Layer.getProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8385`（BEGIN 在 :8376）
- 状态：未验证
- 签名（手册）：`getProvincePixel(x, y)`
- 与原版差异：无记录

## Layer.independMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8498`（BEGIN 在 :8489）
- 状态：未验证
- 签名（手册）：`independMainImage(copy=true)`
- 与原版差异：无记录

## Layer.independProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8510`（BEGIN 在 :8500）
- 状态：未验证
- 签名（手册）：`independProvinceImage(copy=true)`
- 与原版差异：无记录

## Layer.light

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8214`（BEGIN 在 :8178）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.loadImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8321`（BEGIN 在 :8299）
- 状态：未验证
- 签名（手册）：`loadImages(image, colorkey=clNone)`
- 与原版差异：见下方 overrides

## Layer.loadProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8332`（BEGIN 在 :8323）
- 状态：未验证
- 签名（手册）：`loadProvinceImage(image)`
- 与原版差异：无记录

## Layer.moveBefore

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8240`（BEGIN 在 :8219）
- 状态：未验证
- 签名（手册）：`moveBefore(layer)`
- 与原版差异：无记录

## Layer.moveBehind

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8263`（BEGIN 在 :8242）
- 状态：未验证
- 签名（手册）：`moveBehind(layer)`
- 与原版差异：无记录

## Layer.onBeforeFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10326`（BEGIN 在 :10290）
- 状态：未验证
- 签名（手册）：`onBeforeFocus(layer, blurred, direction)`
- 与原版差异：无记录

## Layer.onBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10083`（BEGIN 在 :10070）
- 状态：未验证
- 签名（手册）：`onBlur(focused)`
- 与原版差异：无记录

## Layer.onClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9861`（BEGIN 在 :9847）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Layer.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9877`（BEGIN 在 :9863）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Layer.onFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10099`（BEGIN 在 :10085）
- 状态：未验证
- 签名（手册）：`onFocus(focused, direction)`
- 与原版差异：无记录

## Layer.onHitTest

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9845`（BEGIN 在 :9821）
- 状态：未验证
- 签名（手册）：`onHitTest(x, y, hit)`
- 与原版差异：无记录

## Layer.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10148`（BEGIN 在 :10129）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10196`（BEGIN 在 :10171）
- 状态：未验证
- 签名（手册）：`onKeyPress(key, process=true)`
- 与原版差异：无记录

## Layer.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10169`（BEGIN 在 :10150）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9895`（BEGIN 在 :9879）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9944`（BEGIN 在 :9932）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Layer.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9958`（BEGIN 在 :9946）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Layer.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9930`（BEGIN 在 :9915）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Layer.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9913`（BEGIN 在 :9897）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10214`（BEGIN 在 :10198）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Layer.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10068`（BEGIN 在 :10056）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onNodeDisabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10127`（BEGIN 在 :10115）
- 状态：未验证
- 签名（手册）：`onNodeDisabled()`
- 与原版差异：无记录

## Layer.onNodeEnabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10113`（BEGIN 在 :10101）
- 状态：未验证
- 签名（手册）：`onNodeEnabled()`
- 与原版差异：无记录

## Layer.onPaint

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10340`（BEGIN 在 :10328）
- 状态：未验证
- 签名（手册）：`onPaint()`
- 与原版差异：无记录

## Layer.onSearchNextFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10288`（BEGIN 在 :10253）
- 状态：未验证
- 签名（手册）：`onSearchNextFocusable(layer)`
- 与原版差异：无记录

## Layer.onSearchPrevFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10251`（BEGIN 在 :10216）
- 状态：未验证
- 签名（手册）：`onSearchPrevFocusable(layer)`
- 与原版差异：无记录

## Layer.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9977`（BEGIN 在 :9960）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10015`（BEGIN 在 :9998）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10054`（BEGIN 在 :10036）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10034`（BEGIN 在 :10017）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9996`（BEGIN 在 :9979）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTransitionCompleted

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10358`（BEGIN 在 :10342）
- 状态：未验证
- 签名（手册）：`onTransitionCompleted(dest, src)`
- 与原版差异：无记录

## Layer.operateAffine

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9385`（BEGIN 在 :9300）
- 状态：未验证
- 签名（手册）：`operateAffine(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 16 到第 16 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8877`（BEGIN 在 :8818）
- 状态：未验证
- 签名（手册）：`operateRect(dleft, dtop, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255)`
- 源码还读取了第 10 到第 10 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateStretch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9102`（BEGIN 在 :9031）
- 状态：未验证
- 签名（手册）：`operateStretch(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 13 到第 13 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.piledCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8654`（BEGIN 在 :8629）
- 状态：未验证
- 签名（手册）：`piledCopy(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.pileRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8733`（BEGIN 在 :8699）
- 状态：未验证
- 签名（手册）：`pileRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.releaseCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9586`（BEGIN 在 :9578）
- 状态：未验证
- 签名（手册）：`releaseCapture()`
- 与原版差异：无记录

## Layer.releaseTouchCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9601`（BEGIN 在 :9588）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.removeMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9675`（BEGIN 在 :9667）
- 状态：未验证
- 签名（手册）：`removeMode()`
- 与原版差异：无记录

## Layer.saveLayerImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8297`（BEGIN 在 :8285）
- 状态：未验证
- 签名（手册）：`saveLayerImage(name, type="bmp")`
- 与原版差异：无记录

## Layer.setAttentionPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9690`（BEGIN 在 :9677）
- 状态：未验证
- 签名（手册）：`setAttentionPos(left, top)`
- 与原版差异：无记录

## Layer.setClip

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8533`（BEGIN 在 :8512）
- 状态：未验证
- 签名（手册）：`setClip(left, top, width=void, height=void)`
- 与原版差异：无记录

## Layer.setCursorPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9576`（BEGIN 在 :9565）
- 状态：未验证
- 签名（手册）：`setCursorPos(x, y)`
- 与原版差异：无记录

## Layer.setImagePos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8477`（BEGIN 在 :8469）
- 状态：未验证
- 签名（手册）：`setImagePos(left, top)`
- 与原版差异：无记录

## Layer.setImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8487`（BEGIN 在 :8479）
- 状态：未验证
- 签名（手册）：`setImageSize(width, height)`
- 与原版差异：无记录

## Layer.setMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8353`（BEGIN 在 :8345）
- 状态：未验证
- 签名（手册）：`setMainPixel(x, y, color)`
- 与原版差异：无记录

## Layer.setMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8374`（BEGIN 在 :8366）
- 状态：未验证
- 签名（手册）：`setMaskPixel(x, y, value)`
- 与原版差异：无记录

## Layer.setMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9665`（BEGIN 在 :9657）
- 状态：未验证
- 签名（手册）：`setMode()`
- 与原版差异：无记录

## Layer.setPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8449`（BEGIN 在 :8427）
- 状态：部分实现
- 签名（手册）：`setPos(left, top, width=void, height=void)`
- 与原版差异：见下方 overrides

## Layer.setProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8395`（BEGIN 在 :8387）
- 状态：未验证
- 签名（手册）：`setProvincePixel(x, y, value)`
- 与原版差异：无记录

## Layer.setSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8459`（BEGIN 在 :8451）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Layer.setSizeToImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8467`（BEGIN 在 :8461）
- 状态：未验证
- 签名（手册）：`setSizeToImageSize()`
- 与原版差异：无记录

## Layer.stopTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9735`（BEGIN 在 :9727）
- 状态：未验证
- 签名（手册）：`stopTransition()`
- 与原版差异：无记录

## Layer.stretchBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9029`（BEGIN 在 :8981）
- 状态：未验证
- 签名（手册）：`stretchBlend(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8932`（BEGIN 在 :8879）
- 状态：未验证
- 签名（手册）：`stretchCopy(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, type=stNearest)`
- 源码还读取了第 11 到第 11 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchPile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8979`（BEGIN 在 :8934）
- 状态：未验证
- 签名（手册）：`stretchPile(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.update

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9563`（BEGIN 在 :9540）
- 状态：未验证
- 签名（手册）：`update(left, top, width, height)`
- 与原版差异：无记录

## Layer.absolute

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10448`（BEGIN 在 :10440）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.absoluteOrderMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10467`（BEGIN 在 :10459）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11142`（BEGIN 在 :11134）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11160`（BEGIN 在 :11152）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cached

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10503`（BEGIN 在 :10495）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.callOnPaint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11214`（BEGIN 在 :11206）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.children

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10410`（BEGIN 在 :10399）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.clipHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10833`（BEGIN 在 :10825）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10779`（BEGIN 在 :10771）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10797`（BEGIN 在 :10789）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10815`（BEGIN 在 :10807）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10908`（BEGIN 在 :10897）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorX

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10926`（BEGIN 在 :10918）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorY

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10944`（BEGIN 在 :10936）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.enabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11112`（BEGIN 在 :11104）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.face

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10743`（BEGIN 在 :10735）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11016`（BEGIN 在 :11008）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focused

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11094`（BEGIN 在 :11084）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.font

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11227`（BEGIN 在 :11216）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.hasImage

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11281`（BEGIN 在 :11273）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.height

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10635`（BEGIN 在 :10627）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10962`（BEGIN 在 :10954）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitThreshold

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10887`（BEGIN 在 :10879）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitType

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10869`（BEGIN 在 :10861）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.holdAlpha

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10761`（BEGIN 在 :10753）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.ignoreHintSensing

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10998`（BEGIN 在 :10990）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.imageHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10707`（BEGIN 在 :10699）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10653`（BEGIN 在 :10645）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageModified

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10851`（BEGIN 在 :10843）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10671`（BEGIN 在 :10663）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10689`（BEGIN 在 :10681）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imeMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11196`（BEGIN 在 :11188）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.isPrimary

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10563`（BEGIN 在 :10553）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.joinFocusChain

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11070`（BEGIN 在 :11062）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.left

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10581`（BEGIN 在 :10573）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.mainImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11295`（BEGIN 在 :11283）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11310`（BEGIN 在 :11298）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11323`（BEGIN 在 :11312）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.name

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11245`（BEGIN 在 :11237）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.neutralColor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11263`（BEGIN 在 :11255）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.nextFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11052`（BEGIN 在 :11036）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeEnabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11124`（BEGIN 在 :11114）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11082`（BEGIN 在 :11072）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.nodeVisible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10515`（BEGIN 在 :10505）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.opacity

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10533`（BEGIN 在 :10525）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.order

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10429`（BEGIN 在 :10421）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.parent

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10397`（BEGIN 在 :10378）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.prevFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11034`（BEGIN 在 :11018）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11337`（BEGIN 在 :11325）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11352`（BEGIN 在 :11340）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11366`（BEGIN 在 :11355）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.showParentHint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10980`（BEGIN 在 :10972）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.top

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10599`（BEGIN 在 :10591）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.type

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10725`（BEGIN 在 :10717）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.useAttention

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11178`（BEGIN 在 :11170）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.visible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10485`（BEGIN 在 :10477）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.width

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10617`（BEGIN 在 :10609）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.window

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10551`（BEGIN 在 :10535）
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

