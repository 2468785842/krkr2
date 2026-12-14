# Layer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/LayerIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 150 个成员：方法 91，属性 58，构造函数 1。

## Layer.Layer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/LayerIntf.cpp:8289`（BEGIN 在 :8284）
- 状态：未验证
- 签名（手册）：`Layer(window, parent)`
- 与原版差异：无记录

## Layer.adjustGamma

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9560`（BEGIN 在 :9527）
- 状态：未验证
- 签名（手册）：`adjustGamma(rgamma=1.0, rfloor=0, rceil=255, ggamma=1.0, gfloor=0, gceil=255, bgamma=1.0, bfloor=0, bceil=255)`
- 与原版差异：无记录

## Layer.affineBlend

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9419`（BEGIN 在 :9359）
- 状态：未验证
- 签名（手册）：`affineBlend(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.affineCopy

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9295`（BEGIN 在 :9225）
- 状态：未验证
- 签名（手册）：`affineCopy(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, type=stNearest, clear=false)`
- 与原版差异：无记录

## Layer.affinePile

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9357`（BEGIN 在 :9297）
- 状态：未验证
- 签名（手册）：`affinePile(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.assignImages

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9880`（BEGIN 在 :9858）
- 状态：未验证
- 签名（手册）：`assignImages(src)`
- 与原版差异：无记录

## Layer.beginTransition

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9846`（BEGIN 在 :9813）
- 状态：未验证
- 签名（手册）：`beginTransition(name, withchildren=true, transsrc=null, options=%[ ])`
- 与原版差异：无记录

## Layer.blendRect

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8890`（BEGIN 在 :8856）
- 状态：未验证
- 签名（手册）：`blendRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.bringToBack

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8394`（BEGIN 在 :8386）
- 状态：未验证
- 签名（手册）：`bringToBack()`
- 与原版差异：无记录

## Layer.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8404`（BEGIN 在 :8396）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Layer.colorRect

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8685`（BEGIN 在 :8670）
- 状态：未验证
- 签名（手册）：`colorRect(left, top, width, height, value, opa=255)`
- 与原版差异：无记录

## Layer.convertType

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9659`（BEGIN 在 :9646）
- 状态：未验证
- 签名（手册）：`convertType(from)`
- 与原版差异：无记录

## Layer.copy9Patch

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8937`（BEGIN 在 :8892）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyFromBitmapToMainImage

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9935`（BEGIN 在 :9914）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyRect

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8818`（BEGIN 在 :8777）
- 状态：未验证
- 签名（手册）：`copyRect(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.copyToBitmapFromMainImage

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9911`（BEGIN 在 :9890）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.doBoxBlur

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9525`（BEGIN 在 :9508）
- 状态：未验证
- 签名（手册）：`doBoxBlur(xblur=1, yblur=1)`
- 与原版差异：无记录

## Layer.doGrayScale

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9622`（BEGIN 在 :9614）
- 状态：未验证
- 签名（手册）：`doGrayScale()`
- 与原版差异：无记录

## Layer.drawGlyph

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8748`（BEGIN 在 :8718）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.drawText

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8716`（BEGIN 在 :8687）
- 状态：未验证
- 签名（手册）：`drawText(x, y, text, color, opa=255, aa=true, shadowlevel=0, shadowcolor=0x000000, shadowwidth=0, shadowofsx=0, shadowofsy=0)`
- 与原版差异：无记录

## Layer.dump

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9888`（BEGIN 在 :9882）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.fillRect

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8668`（BEGIN 在 :8656）
- 状态：未验证
- 签名（手册）：`fillRect(left, top, width, height, value)`
- 与原版差异：无记录

## Layer.flipLR

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9633`（BEGIN 在 :9624）
- 状态：未验证
- 签名（手册）：`flipLR()`
- 与原版差异：无记录

## Layer.flipUD

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9644`（BEGIN 在 :9635）
- 状态：未验证
- 签名（手册）：`flipUD()`
- 与原版差异：无记录

## Layer.focus

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9740`（BEGIN 在 :9724）
- 状态：未验证
- 签名（手册）：`focus(direction=true)`
- 与原版差异：无记录

## Layer.focusNext

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9776`（BEGIN 在 :9760）
- 状态：未验证
- 签名（手册）：`focusNext()`
- 与原版差异：无记录

## Layer.focusPrev

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9758`（BEGIN 在 :9742）
- 状态：未验证
- 签名（手册）：`focusPrev()`
- 与原版差异：无记录

## Layer.gaussianBlur

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9610`（BEGIN 在 :9563）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.getLayerAt

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8546`（BEGIN 在 :8518）
- 状态：未验证
- 签名（手册）：`getLayerAt(x, y, exclude_self=false, get_disabled=false)`
- 与原版差异：无记录

## Layer.getMainPixel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8464`（BEGIN 在 :8455）
- 状态：未验证
- 签名（手册）：`getMainPixel(x, y)`
- 与原版差异：无记录

## Layer.getMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8485`（BEGIN 在 :8476）
- 状态：未验证
- 签名（手册）：`getMaskPixel(x, y)`
- 与原版差异：无记录

## Layer.getProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8506`（BEGIN 在 :8497）
- 状态：未验证
- 签名（手册）：`getProvincePixel(x, y)`
- 与原版差异：无记录

## Layer.independMainImage

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8619`（BEGIN 在 :8610）
- 状态：未验证
- 签名（手册）：`independMainImage(copy=true)`
- 与原版差异：无记录

## Layer.independProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8631`（BEGIN 在 :8621）
- 状态：未验证
- 签名（手册）：`independProvinceImage(copy=true)`
- 与原版差异：无记录

## Layer.light

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8335`（BEGIN 在 :8299）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.loadImages

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8442`（BEGIN 在 :8420）
- 状态：未验证
- 签名（手册）：`loadImages(image, colorkey=clNone)`
- 与原版差异：见下方 overrides

## Layer.loadProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8453`（BEGIN 在 :8444）
- 状态：未验证
- 签名（手册）：`loadProvinceImage(image)`
- 与原版差异：无记录

## Layer.moveBefore

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8361`（BEGIN 在 :8340）
- 状态：未验证
- 签名（手册）：`moveBefore(layer)`
- 与原版差异：无记录

## Layer.moveBehind

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8384`（BEGIN 在 :8363）
- 状态：未验证
- 签名（手册）：`moveBehind(layer)`
- 与原版差异：无记录

## Layer.onBeforeFocus

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10447`（BEGIN 在 :10411）
- 状态：未验证
- 签名（手册）：`onBeforeFocus(layer, blurred, direction)`
- 与原版差异：无记录

## Layer.onBlur

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10204`（BEGIN 在 :10191）
- 状态：未验证
- 签名（手册）：`onBlur(focused)`
- 与原版差异：无记录

## Layer.onClick

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9982`（BEGIN 在 :9968）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Layer.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9998`（BEGIN 在 :9984）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Layer.onFocus

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10220`（BEGIN 在 :10206）
- 状态：未验证
- 签名（手册）：`onFocus(focused, direction)`
- 与原版差异：无记录

## Layer.onHitTest

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9966`（BEGIN 在 :9942）
- 状态：未验证
- 签名（手册）：`onHitTest(x, y, hit)`
- 与原版差异：无记录

## Layer.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10269`（BEGIN 在 :10250）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10317`（BEGIN 在 :10292）
- 状态：未验证
- 签名（手册）：`onKeyPress(key, process=true)`
- 与原版差异：无记录

## Layer.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10290`（BEGIN 在 :10271）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10016`（BEGIN 在 :10000）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10065`（BEGIN 在 :10053）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Layer.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10079`（BEGIN 在 :10067）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Layer.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10051`（BEGIN 在 :10036）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Layer.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10034`（BEGIN 在 :10018）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10335`（BEGIN 在 :10319）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Layer.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10189`（BEGIN 在 :10177）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onNodeDisabled

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10248`（BEGIN 在 :10236）
- 状态：未验证
- 签名（手册）：`onNodeDisabled()`
- 与原版差异：无记录

## Layer.onNodeEnabled

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10234`（BEGIN 在 :10222）
- 状态：未验证
- 签名（手册）：`onNodeEnabled()`
- 与原版差异：无记录

## Layer.onPaint

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10461`（BEGIN 在 :10449）
- 状态：未验证
- 签名（手册）：`onPaint()`
- 与原版差异：无记录

## Layer.onSearchNextFocusable

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10409`（BEGIN 在 :10374）
- 状态：未验证
- 签名（手册）：`onSearchNextFocusable(layer)`
- 与原版差异：无记录

## Layer.onSearchPrevFocusable

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10372`（BEGIN 在 :10337）
- 状态：未验证
- 签名（手册）：`onSearchPrevFocusable(layer)`
- 与原版差异：无记录

## Layer.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10098`（BEGIN 在 :10081）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10136`（BEGIN 在 :10119）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10175`（BEGIN 在 :10157）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10155`（BEGIN 在 :10138）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10117`（BEGIN 在 :10100）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTransitionCompleted

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:10479`（BEGIN 在 :10463）
- 状态：未验证
- 签名（手册）：`onTransitionCompleted(dest, src)`
- 与原版差异：无记录

## Layer.operateAffine

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9506`（BEGIN 在 :9421）
- 状态：未验证
- 签名（手册）：`operateAffine(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 16 到第 16 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateRect

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8998`（BEGIN 在 :8939）
- 状态：未验证
- 签名（手册）：`operateRect(dleft, dtop, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255)`
- 源码还读取了第 10 到第 10 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateStretch

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9223`（BEGIN 在 :9152）
- 状态：未验证
- 签名（手册）：`operateStretch(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 13 到第 13 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.piledCopy

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8775`（BEGIN 在 :8750）
- 状态：未验证
- 签名（手册）：`piledCopy(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.pileRect

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8854`（BEGIN 在 :8820）
- 状态：未验证
- 签名（手册）：`pileRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.releaseCapture

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9707`（BEGIN 在 :9699）
- 状态：未验证
- 签名（手册）：`releaseCapture()`
- 与原版差异：无记录

## Layer.releaseTouchCapture

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9722`（BEGIN 在 :9709）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.removeMode

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9796`（BEGIN 在 :9788）
- 状态：未验证
- 签名（手册）：`removeMode()`
- 与原版差异：无记录

## Layer.saveLayerImage

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8418`（BEGIN 在 :8406）
- 状态：未验证
- 签名（手册）：`saveLayerImage(name, type="bmp")`
- 与原版差异：无记录

## Layer.setAttentionPos

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9811`（BEGIN 在 :9798）
- 状态：未验证
- 签名（手册）：`setAttentionPos(left, top)`
- 与原版差异：无记录

## Layer.setClip

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8654`（BEGIN 在 :8633）
- 状态：未验证
- 签名（手册）：`setClip(left, top, width=void, height=void)`
- 与原版差异：无记录

## Layer.setCursorPos

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9697`（BEGIN 在 :9686）
- 状态：未验证
- 签名（手册）：`setCursorPos(x, y)`
- 与原版差异：无记录

## Layer.setImagePos

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8598`（BEGIN 在 :8590）
- 状态：未验证
- 签名（手册）：`setImagePos(left, top)`
- 与原版差异：无记录

## Layer.setImageSize

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8608`（BEGIN 在 :8600）
- 状态：未验证
- 签名（手册）：`setImageSize(width, height)`
- 与原版差异：无记录

## Layer.setMainPixel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8474`（BEGIN 在 :8466）
- 状态：未验证
- 签名（手册）：`setMainPixel(x, y, color)`
- 与原版差异：无记录

## Layer.setMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8495`（BEGIN 在 :8487）
- 状态：未验证
- 签名（手册）：`setMaskPixel(x, y, value)`
- 与原版差异：无记录

## Layer.setMode

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9786`（BEGIN 在 :9778）
- 状态：未验证
- 签名（手册）：`setMode()`
- 与原版差异：无记录

## Layer.setPos

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8570`（BEGIN 在 :8548）
- 状态：部分实现
- 签名（手册）：`setPos(left, top, width=void, height=void)`
- 与原版差异：见下方 overrides

## Layer.setProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8516`（BEGIN 在 :8508）
- 状态：未验证
- 签名（手册）：`setProvincePixel(x, y, value)`
- 与原版差异：无记录

## Layer.setSize

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8580`（BEGIN 在 :8572）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Layer.setSizeToImageSize

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:8588`（BEGIN 在 :8582）
- 状态：未验证
- 签名（手册）：`setSizeToImageSize()`
- 与原版差异：无记录

## Layer.stopTransition

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9856`（BEGIN 在 :9848）
- 状态：未验证
- 签名（手册）：`stopTransition()`
- 与原版差异：无记录

## Layer.stretchBlend

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9150`（BEGIN 在 :9102）
- 状态：未验证
- 签名（手册）：`stretchBlend(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchCopy

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9053`（BEGIN 在 :9000）
- 状态：未验证
- 签名（手册）：`stretchCopy(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, type=stNearest)`
- 源码还读取了第 11 到第 11 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchPile

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9100`（BEGIN 在 :9055）
- 状态：未验证
- 签名（手册）：`stretchPile(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.update

- 类型：方法
- 源码：`cpp/core/visual/LayerIntf.cpp:9684`（BEGIN 在 :9661）
- 状态：未验证
- 签名（手册）：`update(left, top, width, height)`
- 与原版差异：无记录

## Layer.absolute

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10569`（BEGIN 在 :10561）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.absoluteOrderMode

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10588`（BEGIN 在 :10580）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionLeft

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11263`（BEGIN 在 :11255）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionTop

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11281`（BEGIN 在 :11273）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cached

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10624`（BEGIN 在 :10616）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.callOnPaint

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11335`（BEGIN 在 :11327）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.children

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10531`（BEGIN 在 :10520）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.clipHeight

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10954`（BEGIN 在 :10946）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipLeft

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10900`（BEGIN 在 :10892）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipTop

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10918`（BEGIN 在 :10910）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipWidth

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10936`（BEGIN 在 :10928）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursor

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11029`（BEGIN 在 :11018）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorX

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11047`（BEGIN 在 :11039）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorY

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11065`（BEGIN 在 :11057）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.enabled

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11233`（BEGIN 在 :11225）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.face

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10864`（BEGIN 在 :10856）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focusable

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11137`（BEGIN 在 :11129）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focused

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11215`（BEGIN 在 :11205）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.font

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11348`（BEGIN 在 :11337）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.hasImage

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11402`（BEGIN 在 :11394）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.height

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10756`（BEGIN 在 :10748）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hint

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11083`（BEGIN 在 :11075）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitThreshold

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11008`（BEGIN 在 :11000）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitType

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10990`（BEGIN 在 :10982）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.holdAlpha

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10882`（BEGIN 在 :10874）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.ignoreHintSensing

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11119`（BEGIN 在 :11111）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.imageHeight

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10828`（BEGIN 在 :10820）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageLeft

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10774`（BEGIN 在 :10766）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageModified

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10972`（BEGIN 在 :10964）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageTop

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10792`（BEGIN 在 :10784）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageWidth

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10810`（BEGIN 在 :10802）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imeMode

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11317`（BEGIN 在 :11309）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.isPrimary

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10684`（BEGIN 在 :10674）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.joinFocusChain

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11191`（BEGIN 在 :11183）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.left

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10702`（BEGIN 在 :10694）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.mainImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11416`（BEGIN 在 :11404）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11431`（BEGIN 在 :11419）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11444`（BEGIN 在 :11433）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.name

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11366`（BEGIN 在 :11358）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.neutralColor

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11384`（BEGIN 在 :11376）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.nextFocusable

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11173`（BEGIN 在 :11157）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeEnabled

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11245`（BEGIN 在 :11235）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeFocusable

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11203`（BEGIN 在 :11193）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.nodeVisible

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10636`（BEGIN 在 :10626）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.opacity

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10654`（BEGIN 在 :10646）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.order

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10550`（BEGIN 在 :10542）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.parent

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10518`（BEGIN 在 :10499）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.prevFocusable

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11155`（BEGIN 在 :11139）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11458`（BEGIN 在 :11446）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11473`（BEGIN 在 :11461）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11487`（BEGIN 在 :11476）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.showParentHint

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11101`（BEGIN 在 :11093）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.top

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10720`（BEGIN 在 :10712）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.type

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10846`（BEGIN 在 :10838）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.useAttention

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:11299`（BEGIN 在 :11291）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.visible

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10606`（BEGIN 在 :10598）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.width

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10738`（BEGIN 在 :10730）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.window

- 类型：属性
- 源码：`cpp/core/visual/LayerIntf.cpp:10672`（BEGIN 在 :10656）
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
  源码 `cpp/core/visual/LayerIntf.cpp`。
- 待确认：需要单独测 `Layer.setPos` 的四个参数，确认 y、width、height 的行为后再改成"已验证"。
- 与原版差异：无记录。

## loadImages

状态：未验证
- 说明：手册有参数表（`loadImages(image, colorkey=clNone)`），但本次没有做运行时验证。

