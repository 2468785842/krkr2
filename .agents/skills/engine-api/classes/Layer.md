# Layer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/layer/LayerIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 150 个成员：方法 91，属性 58，构造函数 1。

## Layer.Layer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8247`（BEGIN 在 :8242）
- 状态：未验证
- 签名（手册）：`Layer(window, parent)`
- 与原版差异：无记录

## Layer.adjustGamma

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9518`（BEGIN 在 :9485）
- 状态：未验证
- 签名（手册）：`adjustGamma(rgamma=1.0, rfloor=0, rceil=255, ggamma=1.0, gfloor=0, gceil=255, bgamma=1.0, bfloor=0, bceil=255)`
- 与原版差异：无记录

## Layer.affineBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9377`（BEGIN 在 :9317）
- 状态：未验证
- 签名（手册）：`affineBlend(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.affineCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9253`（BEGIN 在 :9183）
- 状态：未验证
- 签名（手册）：`affineCopy(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, type=stNearest, clear=false)`
- 与原版差异：无记录

## Layer.affinePile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9315`（BEGIN 在 :9255）
- 状态：未验证
- 签名（手册）：`affinePile(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.assignImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9838`（BEGIN 在 :9816）
- 状态：未验证
- 签名（手册）：`assignImages(src)`
- 与原版差异：无记录

## Layer.beginTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9804`（BEGIN 在 :9771）
- 状态：未验证
- 签名（手册）：`beginTransition(name, withchildren=true, transsrc=null, options=%[ ])`
- 与原版差异：无记录

## Layer.blendRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8848`（BEGIN 在 :8814）
- 状态：未验证
- 签名（手册）：`blendRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.bringToBack

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8352`（BEGIN 在 :8344）
- 状态：未验证
- 签名（手册）：`bringToBack()`
- 与原版差异：无记录

## Layer.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8362`（BEGIN 在 :8354）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Layer.colorRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8643`（BEGIN 在 :8628）
- 状态：未验证
- 签名（手册）：`colorRect(left, top, width, height, value, opa=255)`
- 与原版差异：无记录

## Layer.convertType

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9617`（BEGIN 在 :9604）
- 状态：未验证
- 签名（手册）：`convertType(from)`
- 与原版差异：无记录

## Layer.copy9Patch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8895`（BEGIN 在 :8850）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyFromBitmapToMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9893`（BEGIN 在 :9872）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8776`（BEGIN 在 :8735）
- 状态：未验证
- 签名（手册）：`copyRect(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.copyToBitmapFromMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9869`（BEGIN 在 :9848）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.doBoxBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9483`（BEGIN 在 :9466）
- 状态：未验证
- 签名（手册）：`doBoxBlur(xblur=1, yblur=1)`
- 与原版差异：无记录

## Layer.doGrayScale

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9580`（BEGIN 在 :9572）
- 状态：未验证
- 签名（手册）：`doGrayScale()`
- 与原版差异：无记录

## Layer.drawGlyph

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8706`（BEGIN 在 :8676）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.drawText

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8674`（BEGIN 在 :8645）
- 状态：未验证
- 签名（手册）：`drawText(x, y, text, color, opa=255, aa=true, shadowlevel=0, shadowcolor=0x000000, shadowwidth=0, shadowofsx=0, shadowofsy=0)`
- 与原版差异：无记录

## Layer.dump

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9846`（BEGIN 在 :9840）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.fillRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8626`（BEGIN 在 :8614）
- 状态：未验证
- 签名（手册）：`fillRect(left, top, width, height, value)`
- 与原版差异：无记录

## Layer.flipLR

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9591`（BEGIN 在 :9582）
- 状态：未验证
- 签名（手册）：`flipLR()`
- 与原版差异：无记录

## Layer.flipUD

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9602`（BEGIN 在 :9593）
- 状态：未验证
- 签名（手册）：`flipUD()`
- 与原版差异：无记录

## Layer.focus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9698`（BEGIN 在 :9682）
- 状态：未验证
- 签名（手册）：`focus(direction=true)`
- 与原版差异：无记录

## Layer.focusNext

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9734`（BEGIN 在 :9718）
- 状态：未验证
- 签名（手册）：`focusNext()`
- 与原版差异：无记录

## Layer.focusPrev

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9716`（BEGIN 在 :9700）
- 状态：未验证
- 签名（手册）：`focusPrev()`
- 与原版差异：无记录

## Layer.gaussianBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9568`（BEGIN 在 :9521）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.getLayerAt

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8504`（BEGIN 在 :8476）
- 状态：未验证
- 签名（手册）：`getLayerAt(x, y, exclude_self=false, get_disabled=false)`
- 与原版差异：无记录

## Layer.getMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8422`（BEGIN 在 :8413）
- 状态：未验证
- 签名（手册）：`getMainPixel(x, y)`
- 与原版差异：无记录

## Layer.getMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8443`（BEGIN 在 :8434）
- 状态：未验证
- 签名（手册）：`getMaskPixel(x, y)`
- 与原版差异：无记录

## Layer.getProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8464`（BEGIN 在 :8455）
- 状态：未验证
- 签名（手册）：`getProvincePixel(x, y)`
- 与原版差异：无记录

## Layer.independMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8577`（BEGIN 在 :8568）
- 状态：未验证
- 签名（手册）：`independMainImage(copy=true)`
- 与原版差异：无记录

## Layer.independProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8589`（BEGIN 在 :8579）
- 状态：未验证
- 签名（手册）：`independProvinceImage(copy=true)`
- 与原版差异：无记录

## Layer.light

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8293`（BEGIN 在 :8257）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.loadImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8400`（BEGIN 在 :8378）
- 状态：未验证
- 签名（手册）：`loadImages(image, colorkey=clNone)`
- 与原版差异：见下方 overrides

## Layer.loadProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8411`（BEGIN 在 :8402）
- 状态：未验证
- 签名（手册）：`loadProvinceImage(image)`
- 与原版差异：无记录

## Layer.moveBefore

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8319`（BEGIN 在 :8298）
- 状态：未验证
- 签名（手册）：`moveBefore(layer)`
- 与原版差异：无记录

## Layer.moveBehind

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8342`（BEGIN 在 :8321）
- 状态：未验证
- 签名（手册）：`moveBehind(layer)`
- 与原版差异：无记录

## Layer.onBeforeFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10405`（BEGIN 在 :10369）
- 状态：未验证
- 签名（手册）：`onBeforeFocus(layer, blurred, direction)`
- 与原版差异：无记录

## Layer.onBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10162`（BEGIN 在 :10149）
- 状态：未验证
- 签名（手册）：`onBlur(focused)`
- 与原版差异：无记录

## Layer.onClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9940`（BEGIN 在 :9926）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Layer.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9956`（BEGIN 在 :9942）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Layer.onFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10178`（BEGIN 在 :10164）
- 状态：未验证
- 签名（手册）：`onFocus(focused, direction)`
- 与原版差异：无记录

## Layer.onHitTest

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9924`（BEGIN 在 :9900）
- 状态：未验证
- 签名（手册）：`onHitTest(x, y, hit)`
- 与原版差异：无记录

## Layer.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10227`（BEGIN 在 :10208）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10275`（BEGIN 在 :10250）
- 状态：未验证
- 签名（手册）：`onKeyPress(key, process=true)`
- 与原版差异：无记录

## Layer.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10248`（BEGIN 在 :10229）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9974`（BEGIN 在 :9958）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10023`（BEGIN 在 :10011）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Layer.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10037`（BEGIN 在 :10025）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Layer.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10009`（BEGIN 在 :9994）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Layer.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9992`（BEGIN 在 :9976）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10293`（BEGIN 在 :10277）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Layer.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10147`（BEGIN 在 :10135）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onNodeDisabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10206`（BEGIN 在 :10194）
- 状态：未验证
- 签名（手册）：`onNodeDisabled()`
- 与原版差异：无记录

## Layer.onNodeEnabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10192`（BEGIN 在 :10180）
- 状态：未验证
- 签名（手册）：`onNodeEnabled()`
- 与原版差异：无记录

## Layer.onPaint

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10419`（BEGIN 在 :10407）
- 状态：未验证
- 签名（手册）：`onPaint()`
- 与原版差异：无记录

## Layer.onSearchNextFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10367`（BEGIN 在 :10332）
- 状态：未验证
- 签名（手册）：`onSearchNextFocusable(layer)`
- 与原版差异：无记录

## Layer.onSearchPrevFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10330`（BEGIN 在 :10295）
- 状态：未验证
- 签名（手册）：`onSearchPrevFocusable(layer)`
- 与原版差异：无记录

## Layer.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10056`（BEGIN 在 :10039）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10094`（BEGIN 在 :10077）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10133`（BEGIN 在 :10115）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10113`（BEGIN 在 :10096）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10075`（BEGIN 在 :10058）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTransitionCompleted

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10437`（BEGIN 在 :10421）
- 状态：未验证
- 签名（手册）：`onTransitionCompleted(dest, src)`
- 与原版差异：无记录

## Layer.operateAffine

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9464`（BEGIN 在 :9379）
- 状态：未验证
- 签名（手册）：`operateAffine(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 16 到第 16 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8956`（BEGIN 在 :8897）
- 状态：未验证
- 签名（手册）：`operateRect(dleft, dtop, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255)`
- 源码还读取了第 10 到第 10 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateStretch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9181`（BEGIN 在 :9110）
- 状态：未验证
- 签名（手册）：`operateStretch(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 13 到第 13 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.piledCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8733`（BEGIN 在 :8708）
- 状态：未验证
- 签名（手册）：`piledCopy(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.pileRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8812`（BEGIN 在 :8778）
- 状态：未验证
- 签名（手册）：`pileRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.releaseCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9665`（BEGIN 在 :9657）
- 状态：未验证
- 签名（手册）：`releaseCapture()`
- 与原版差异：无记录

## Layer.releaseTouchCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9680`（BEGIN 在 :9667）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.removeMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9754`（BEGIN 在 :9746）
- 状态：未验证
- 签名（手册）：`removeMode()`
- 与原版差异：无记录

## Layer.saveLayerImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8376`（BEGIN 在 :8364）
- 状态：未验证
- 签名（手册）：`saveLayerImage(name, type="bmp")`
- 与原版差异：无记录

## Layer.setAttentionPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9769`（BEGIN 在 :9756）
- 状态：未验证
- 签名（手册）：`setAttentionPos(left, top)`
- 与原版差异：无记录

## Layer.setClip

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8612`（BEGIN 在 :8591）
- 状态：未验证
- 签名（手册）：`setClip(left, top, width=void, height=void)`
- 与原版差异：无记录

## Layer.setCursorPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9655`（BEGIN 在 :9644）
- 状态：未验证
- 签名（手册）：`setCursorPos(x, y)`
- 与原版差异：无记录

## Layer.setImagePos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8556`（BEGIN 在 :8548）
- 状态：未验证
- 签名（手册）：`setImagePos(left, top)`
- 与原版差异：无记录

## Layer.setImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8566`（BEGIN 在 :8558）
- 状态：未验证
- 签名（手册）：`setImageSize(width, height)`
- 与原版差异：无记录

## Layer.setMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8432`（BEGIN 在 :8424）
- 状态：未验证
- 签名（手册）：`setMainPixel(x, y, color)`
- 与原版差异：无记录

## Layer.setMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8453`（BEGIN 在 :8445）
- 状态：未验证
- 签名（手册）：`setMaskPixel(x, y, value)`
- 与原版差异：无记录

## Layer.setMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9744`（BEGIN 在 :9736）
- 状态：未验证
- 签名（手册）：`setMode()`
- 与原版差异：无记录

## Layer.setPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8528`（BEGIN 在 :8506）
- 状态：部分实现
- 签名（手册）：`setPos(left, top, width=void, height=void)`
- 与原版差异：见下方 overrides

## Layer.setProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8474`（BEGIN 在 :8466）
- 状态：未验证
- 签名（手册）：`setProvincePixel(x, y, value)`
- 与原版差异：无记录

## Layer.setSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8538`（BEGIN 在 :8530）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Layer.setSizeToImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8546`（BEGIN 在 :8540）
- 状态：未验证
- 签名（手册）：`setSizeToImageSize()`
- 与原版差异：无记录

## Layer.stopTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9814`（BEGIN 在 :9806）
- 状态：未验证
- 签名（手册）：`stopTransition()`
- 与原版差异：无记录

## Layer.stretchBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9108`（BEGIN 在 :9060）
- 状态：未验证
- 签名（手册）：`stretchBlend(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9011`（BEGIN 在 :8958）
- 状态：未验证
- 签名（手册）：`stretchCopy(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, type=stNearest)`
- 源码还读取了第 11 到第 11 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchPile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9058`（BEGIN 在 :9013）
- 状态：未验证
- 签名（手册）：`stretchPile(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.update

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9642`（BEGIN 在 :9619）
- 状态：未验证
- 签名（手册）：`update(left, top, width, height)`
- 与原版差异：无记录

## Layer.absolute

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10527`（BEGIN 在 :10519）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.absoluteOrderMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10546`（BEGIN 在 :10538）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11221`（BEGIN 在 :11213）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11239`（BEGIN 在 :11231）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cached

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10582`（BEGIN 在 :10574）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.callOnPaint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11293`（BEGIN 在 :11285）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.children

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10489`（BEGIN 在 :10478）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.clipHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10912`（BEGIN 在 :10904）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10858`（BEGIN 在 :10850）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10876`（BEGIN 在 :10868）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10894`（BEGIN 在 :10886）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10987`（BEGIN 在 :10976）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorX

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11005`（BEGIN 在 :10997）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorY

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11023`（BEGIN 在 :11015）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.enabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11191`（BEGIN 在 :11183）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.face

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10822`（BEGIN 在 :10814）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11095`（BEGIN 在 :11087）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focused

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11173`（BEGIN 在 :11163）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.font

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11306`（BEGIN 在 :11295）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.hasImage

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11360`（BEGIN 在 :11352）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.height

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10714`（BEGIN 在 :10706）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11041`（BEGIN 在 :11033）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitThreshold

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10966`（BEGIN 在 :10958）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitType

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10948`（BEGIN 在 :10940）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.holdAlpha

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10840`（BEGIN 在 :10832）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.ignoreHintSensing

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11077`（BEGIN 在 :11069）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.imageHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10786`（BEGIN 在 :10778）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10732`（BEGIN 在 :10724）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageModified

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10930`（BEGIN 在 :10922）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10750`（BEGIN 在 :10742）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10768`（BEGIN 在 :10760）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imeMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11275`（BEGIN 在 :11267）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.isPrimary

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10642`（BEGIN 在 :10632）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.joinFocusChain

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11149`（BEGIN 在 :11141）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.left

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10660`（BEGIN 在 :10652）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.mainImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11374`（BEGIN 在 :11362）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11389`（BEGIN 在 :11377）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11402`（BEGIN 在 :11391）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.name

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11324`（BEGIN 在 :11316）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.neutralColor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11342`（BEGIN 在 :11334）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.nextFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11131`（BEGIN 在 :11115）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeEnabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11203`（BEGIN 在 :11193）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11161`（BEGIN 在 :11151）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.nodeVisible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10594`（BEGIN 在 :10584）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.opacity

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10612`（BEGIN 在 :10604）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.order

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10508`（BEGIN 在 :10500）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.parent

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10476`（BEGIN 在 :10457）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.prevFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11113`（BEGIN 在 :11097）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11416`（BEGIN 在 :11404）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11431`（BEGIN 在 :11419）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11445`（BEGIN 在 :11434）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.showParentHint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11059`（BEGIN 在 :11051）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.top

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10678`（BEGIN 在 :10670）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.type

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10804`（BEGIN 在 :10796）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.useAttention

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11257`（BEGIN 在 :11249）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.visible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10564`（BEGIN 在 :10556）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.width

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10696`（BEGIN 在 :10688）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.window

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10630`（BEGIN 在 :10614）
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

