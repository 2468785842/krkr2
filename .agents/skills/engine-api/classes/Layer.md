# Layer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/layer/LayerIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 150 个成员：方法 91，属性 58，构造函数 1。

## Layer.Layer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8302`（BEGIN 在 :8297）
- 状态：未验证
- 签名（手册）：`Layer(window, parent)`
- 与原版差异：无记录

## Layer.adjustGamma

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9573`（BEGIN 在 :9540）
- 状态：未验证
- 签名（手册）：`adjustGamma(rgamma=1.0, rfloor=0, rceil=255, ggamma=1.0, gfloor=0, gceil=255, bgamma=1.0, bfloor=0, bceil=255)`
- 与原版差异：无记录

## Layer.affineBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9432`（BEGIN 在 :9372）
- 状态：未验证
- 签名（手册）：`affineBlend(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.affineCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9308`（BEGIN 在 :9238）
- 状态：未验证
- 签名（手册）：`affineCopy(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, type=stNearest, clear=false)`
- 与原版差异：无记录

## Layer.affinePile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9370`（BEGIN 在 :9310）
- 状态：未验证
- 签名（手册）：`affinePile(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, opa=255, type=stNearest)`
- 源码还读取了第 15 到第 15 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.assignImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9893`（BEGIN 在 :9871）
- 状态：未验证
- 签名（手册）：`assignImages(src)`
- 与原版差异：无记录

## Layer.beginTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9859`（BEGIN 在 :9826）
- 状态：未验证
- 签名（手册）：`beginTransition(name, withchildren=true, transsrc=null, options=%[ ])`
- 与原版差异：无记录

## Layer.blendRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8903`（BEGIN 在 :8869）
- 状态：未验证
- 签名（手册）：`blendRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.bringToBack

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8407`（BEGIN 在 :8399）
- 状态：未验证
- 签名（手册）：`bringToBack()`
- 与原版差异：无记录

## Layer.bringToFront

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8417`（BEGIN 在 :8409）
- 状态：未验证
- 签名（手册）：`bringToFront()`
- 与原版差异：无记录

## Layer.colorRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8698`（BEGIN 在 :8683）
- 状态：未验证
- 签名（手册）：`colorRect(left, top, width, height, value, opa=255)`
- 与原版差异：无记录

## Layer.convertType

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9672`（BEGIN 在 :9659）
- 状态：未验证
- 签名（手册）：`convertType(from)`
- 与原版差异：无记录

## Layer.copy9Patch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8950`（BEGIN 在 :8905）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyFromBitmapToMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9948`（BEGIN 在 :9927）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.copyRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8831`（BEGIN 在 :8790）
- 状态：未验证
- 签名（手册）：`copyRect(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.copyToBitmapFromMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9924`（BEGIN 在 :9903）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.doBoxBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9538`（BEGIN 在 :9521）
- 状态：未验证
- 签名（手册）：`doBoxBlur(xblur=1, yblur=1)`
- 与原版差异：无记录

## Layer.doGrayScale

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9635`（BEGIN 在 :9627）
- 状态：未验证
- 签名（手册）：`doGrayScale()`
- 与原版差异：无记录

## Layer.drawGlyph

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8761`（BEGIN 在 :8731）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.drawText

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8729`（BEGIN 在 :8700）
- 状态：未验证
- 签名（手册）：`drawText(x, y, text, color, opa=255, aa=true, shadowlevel=0, shadowcolor=0x000000, shadowwidth=0, shadowofsx=0, shadowofsy=0)`
- 与原版差异：无记录

## Layer.dump

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9901`（BEGIN 在 :9895）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.fillRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8681`（BEGIN 在 :8669）
- 状态：未验证
- 签名（手册）：`fillRect(left, top, width, height, value)`
- 与原版差异：无记录

## Layer.flipLR

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9646`（BEGIN 在 :9637）
- 状态：未验证
- 签名（手册）：`flipLR()`
- 与原版差异：无记录

## Layer.flipUD

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9657`（BEGIN 在 :9648）
- 状态：未验证
- 签名（手册）：`flipUD()`
- 与原版差异：无记录

## Layer.focus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9753`（BEGIN 在 :9737）
- 状态：未验证
- 签名（手册）：`focus(direction=true)`
- 与原版差异：无记录

## Layer.focusNext

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9789`（BEGIN 在 :9773）
- 状态：未验证
- 签名（手册）：`focusNext()`
- 与原版差异：无记录

## Layer.focusPrev

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9771`（BEGIN 在 :9755）
- 状态：未验证
- 签名（手册）：`focusPrev()`
- 与原版差异：无记录

## Layer.gaussianBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9623`（BEGIN 在 :9576）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.getLayerAt

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8559`（BEGIN 在 :8531）
- 状态：未验证
- 签名（手册）：`getLayerAt(x, y, exclude_self=false, get_disabled=false)`
- 与原版差异：无记录

## Layer.getMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8477`（BEGIN 在 :8468）
- 状态：未验证
- 签名（手册）：`getMainPixel(x, y)`
- 与原版差异：无记录

## Layer.getMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8498`（BEGIN 在 :8489）
- 状态：未验证
- 签名（手册）：`getMaskPixel(x, y)`
- 与原版差异：无记录

## Layer.getProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8519`（BEGIN 在 :8510）
- 状态：未验证
- 签名（手册）：`getProvincePixel(x, y)`
- 与原版差异：无记录

## Layer.independMainImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8632`（BEGIN 在 :8623）
- 状态：未验证
- 签名（手册）：`independMainImage(copy=true)`
- 与原版差异：无记录

## Layer.independProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8644`（BEGIN 在 :8634）
- 状态：未验证
- 签名（手册）：`independProvinceImage(copy=true)`
- 与原版差异：无记录

## Layer.light

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8348`（BEGIN 在 :8312）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.loadImages

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8455`（BEGIN 在 :8433）
- 状态：未验证
- 签名（手册）：`loadImages(image, colorkey=clNone)`
- 与原版差异：见下方 overrides

## Layer.loadProvinceImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8466`（BEGIN 在 :8457）
- 状态：未验证
- 签名（手册）：`loadProvinceImage(image)`
- 与原版差异：无记录

## Layer.moveBefore

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8374`（BEGIN 在 :8353）
- 状态：未验证
- 签名（手册）：`moveBefore(layer)`
- 与原版差异：无记录

## Layer.moveBehind

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8397`（BEGIN 在 :8376）
- 状态：未验证
- 签名（手册）：`moveBehind(layer)`
- 与原版差异：无记录

## Layer.onBeforeFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10460`（BEGIN 在 :10424）
- 状态：未验证
- 签名（手册）：`onBeforeFocus(layer, blurred, direction)`
- 与原版差异：无记录

## Layer.onBlur

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10217`（BEGIN 在 :10204）
- 状态：未验证
- 签名（手册）：`onBlur(focused)`
- 与原版差异：无记录

## Layer.onClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9995`（BEGIN 在 :9981）
- 状态：未验证
- 签名（手册）：`onClick(x, y)`
- 与原版差异：无记录

## Layer.onDoubleClick

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10011`（BEGIN 在 :9997）
- 状态：未验证
- 签名（手册）：`onDoubleClick(x, y)`
- 与原版差异：无记录

## Layer.onFocus

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10233`（BEGIN 在 :10219）
- 状态：未验证
- 签名（手册）：`onFocus(focused, direction)`
- 与原版差异：无记录

## Layer.onHitTest

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9979`（BEGIN 在 :9955）
- 状态：未验证
- 签名（手册）：`onHitTest(x, y, hit)`
- 与原版差异：无记录

## Layer.onKeyDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10282`（BEGIN 在 :10263）
- 状态：未验证
- 签名（手册）：`onKeyDown(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onKeyPress

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10330`（BEGIN 在 :10305）
- 状态：未验证
- 签名（手册）：`onKeyPress(key, process=true)`
- 与原版差异：无记录

## Layer.onKeyUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10303`（BEGIN 在 :10284）
- 状态：未验证
- 签名（手册）：`onKeyUp(key, shift, process=true)`
- 与原版差异：无记录

## Layer.onMouseDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10029`（BEGIN 在 :10013）
- 状态：未验证
- 签名（手册）：`onMouseDown(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseEnter

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10078`（BEGIN 在 :10066）
- 状态：未验证
- 签名（手册）：`onMouseEnter()`
- 与原版差异：无记录

## Layer.onMouseLeave

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10092`（BEGIN 在 :10080）
- 状态：未验证
- 签名（手册）：`onMouseLeave()`
- 与原版差异：无记录

## Layer.onMouseMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10064`（BEGIN 在 :10049）
- 状态：未验证
- 签名（手册）：`onMouseMove(x, y, shift)`
- 与原版差异：无记录

## Layer.onMouseUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10047`（BEGIN 在 :10031）
- 状态：未验证
- 签名（手册）：`onMouseUp(x, y, button, shift)`
- 与原版差异：无记录

## Layer.onMouseWheel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10348`（BEGIN 在 :10332）
- 状态：未验证
- 签名（手册）：`onMouseWheel(shift, delta, x, y)`
- 与原版差异：无记录

## Layer.onMultiTouch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10202`（BEGIN 在 :10190）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onNodeDisabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10261`（BEGIN 在 :10249）
- 状态：未验证
- 签名（手册）：`onNodeDisabled()`
- 与原版差异：无记录

## Layer.onNodeEnabled

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10247`（BEGIN 在 :10235）
- 状态：未验证
- 签名（手册）：`onNodeEnabled()`
- 与原版差异：无记录

## Layer.onPaint

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10474`（BEGIN 在 :10462）
- 状态：未验证
- 签名（手册）：`onPaint()`
- 与原版差异：无记录

## Layer.onSearchNextFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10422`（BEGIN 在 :10387）
- 状态：未验证
- 签名（手册）：`onSearchNextFocusable(layer)`
- 与原版差异：无记录

## Layer.onSearchPrevFocusable

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10385`（BEGIN 在 :10350）
- 状态：未验证
- 签名（手册）：`onSearchPrevFocusable(layer)`
- 与原版差异：无记录

## Layer.onTouchDown

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10111`（BEGIN 在 :10094）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchMove

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10149`（BEGIN 在 :10132）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchRotate

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10188`（BEGIN 在 :10170）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchScaling

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10168`（BEGIN 在 :10151）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTouchUp

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10130`（BEGIN 在 :10113）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.onTransitionCompleted

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10492`（BEGIN 在 :10476）
- 状态：未验证
- 签名（手册）：`onTransitionCompleted(dest, src)`
- 与原版差异：无记录

## Layer.operateAffine

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9519`（BEGIN 在 :9434）
- 状态：未验证
- 签名（手册）：`operateAffine(src, sleft, stop, swidth, sheight, affine, A, B, C, D, E, F, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 16 到第 16 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9011`（BEGIN 在 :8952）
- 状态：未验证
- 签名（手册）：`operateRect(dleft, dtop, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255)`
- 源码还读取了第 10 到第 10 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.operateStretch

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9236`（BEGIN 在 :9165）
- 状态：未验证
- 签名（手册）：`operateStretch(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, mode=omAuto, opa=255, type=stNearest)`
- 源码还读取了第 13 到第 13 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.piledCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8788`（BEGIN 在 :8763）
- 状态：未验证
- 签名（手册）：`piledCopy(dleft, dtop, src, sleft, stop, swidth, sheight)`
- 与原版差异：无记录

## Layer.pileRect

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8867`（BEGIN 在 :8833）
- 状态：未验证
- 签名（手册）：`pileRect(dleft, dtop, src, sleft, stop, swidth, sheight, opa=255)`
- 源码还读取了第 9 到第 9 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.releaseCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9720`（BEGIN 在 :9712）
- 状态：未验证
- 签名（手册）：`releaseCapture()`
- 与原版差异：无记录

## Layer.releaseTouchCapture

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9735`（BEGIN 在 :9722）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.removeMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9809`（BEGIN 在 :9801）
- 状态：未验证
- 签名（手册）：`removeMode()`
- 与原版差异：无记录

## Layer.saveLayerImage

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8431`（BEGIN 在 :8419）
- 状态：未验证
- 签名（手册）：`saveLayerImage(name, type="bmp")`
- 与原版差异：无记录

## Layer.setAttentionPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9824`（BEGIN 在 :9811）
- 状态：未验证
- 签名（手册）：`setAttentionPos(left, top)`
- 与原版差异：无记录

## Layer.setClip

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8667`（BEGIN 在 :8646）
- 状态：未验证
- 签名（手册）：`setClip(left, top, width=void, height=void)`
- 与原版差异：无记录

## Layer.setCursorPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9710`（BEGIN 在 :9699）
- 状态：未验证
- 签名（手册）：`setCursorPos(x, y)`
- 与原版差异：无记录

## Layer.setImagePos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8611`（BEGIN 在 :8603）
- 状态：未验证
- 签名（手册）：`setImagePos(left, top)`
- 与原版差异：无记录

## Layer.setImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8621`（BEGIN 在 :8613）
- 状态：未验证
- 签名（手册）：`setImageSize(width, height)`
- 与原版差异：无记录

## Layer.setMainPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8487`（BEGIN 在 :8479）
- 状态：未验证
- 签名（手册）：`setMainPixel(x, y, color)`
- 与原版差异：无记录

## Layer.setMaskPixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8508`（BEGIN 在 :8500）
- 状态：未验证
- 签名（手册）：`setMaskPixel(x, y, value)`
- 与原版差异：无记录

## Layer.setMode

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9799`（BEGIN 在 :9791）
- 状态：未验证
- 签名（手册）：`setMode()`
- 与原版差异：无记录

## Layer.setPos

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8583`（BEGIN 在 :8561）
- 状态：部分实现
- 签名（手册）：`setPos(left, top, width=void, height=void)`
- 与原版差异：见下方 overrides

## Layer.setProvincePixel

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8529`（BEGIN 在 :8521）
- 状态：未验证
- 签名（手册）：`setProvincePixel(x, y, value)`
- 与原版差异：无记录

## Layer.setSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8593`（BEGIN 在 :8585）
- 状态：未验证
- 签名（手册）：`setSize(width, height)`
- 与原版差异：无记录

## Layer.setSizeToImageSize

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:8601`（BEGIN 在 :8595）
- 状态：未验证
- 签名（手册）：`setSizeToImageSize()`
- 与原版差异：无记录

## Layer.stopTransition

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9869`（BEGIN 在 :9861）
- 状态：未验证
- 签名（手册）：`stopTransition()`
- 与原版差异：无记录

## Layer.stretchBlend

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9163`（BEGIN 在 :9115）
- 状态：未验证
- 签名（手册）：`stretchBlend(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchCopy

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9066`（BEGIN 在 :9013）
- 状态：未验证
- 签名（手册）：`stretchCopy(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, type=stNearest)`
- 源码还读取了第 11 到第 11 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.stretchPile

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9113`（BEGIN 在 :9068）
- 状态：未验证
- 签名（手册）：`stretchPile(dleft, dtop, dwidth, dheight, src, sleft, stop, swidth, sheight, opa=255, type=stNearest)`
- 源码还读取了第 12 到第 12 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Layer.update

- 类型：方法
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:9697`（BEGIN 在 :9674）
- 状态：未验证
- 签名（手册）：`update(left, top, width, height)`
- 与原版差异：无记录

## Layer.absolute

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10582`（BEGIN 在 :10574）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.absoluteOrderMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10601`（BEGIN 在 :10593）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11276`（BEGIN 在 :11268）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.attentionTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11294`（BEGIN 在 :11286）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cached

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10637`（BEGIN 在 :10629）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.callOnPaint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11348`（BEGIN 在 :11340）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.children

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10544`（BEGIN 在 :10533）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.clipHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10967`（BEGIN 在 :10959）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10913`（BEGIN 在 :10905）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10931`（BEGIN 在 :10923）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.clipWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10949`（BEGIN 在 :10941）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11042`（BEGIN 在 :11031）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorX

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11060`（BEGIN 在 :11052）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.cursorY

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11078`（BEGIN 在 :11070）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.enabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11246`（BEGIN 在 :11238）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.face

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10877`（BEGIN 在 :10869）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11150`（BEGIN 在 :11142）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.focused

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11228`（BEGIN 在 :11218）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.font

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11361`（BEGIN 在 :11350）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.hasImage

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11415`（BEGIN 在 :11407）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.height

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10769`（BEGIN 在 :10761）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11096`（BEGIN 在 :11088）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitThreshold

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11021`（BEGIN 在 :11013）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.hitType

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11003`（BEGIN 在 :10995）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.holdAlpha

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10895`（BEGIN 在 :10887）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.ignoreHintSensing

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11132`（BEGIN 在 :11124）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.imageHeight

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10841`（BEGIN 在 :10833）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageLeft

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10787`（BEGIN 在 :10779）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageModified

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10985`（BEGIN 在 :10977）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageTop

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10805`（BEGIN 在 :10797）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imageWidth

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10823`（BEGIN 在 :10815）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.imeMode

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11330`（BEGIN 在 :11322）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.isPrimary

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10697`（BEGIN 在 :10687）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.joinFocusChain

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11204`（BEGIN 在 :11196）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.left

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10715`（BEGIN 在 :10707）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.mainImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11429`（BEGIN 在 :11417）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11444`（BEGIN 在 :11432）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.mainImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11457`（BEGIN 在 :11446）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.name

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11379`（BEGIN 在 :11371）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.neutralColor

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11397`（BEGIN 在 :11389）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.nextFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11186`（BEGIN 在 :11170）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeEnabled

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11258`（BEGIN 在 :11248）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.nodeFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11216`（BEGIN 在 :11206）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Layer.nodeVisible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10649`（BEGIN 在 :10639）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.opacity

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10667`（BEGIN 在 :10659）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.order

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10563`（BEGIN 在 :10555）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.parent

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10531`（BEGIN 在 :10512）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.prevFocusable

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11168`（BEGIN 在 :11152）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBuffer

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11471`（BEGIN 在 :11459）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferForWrite

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11486`（BEGIN 在 :11474）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.provinceImageBufferPitch

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11500`（BEGIN 在 :11489）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## Layer.showParentHint

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11114`（BEGIN 在 :11106）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.top

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10733`（BEGIN 在 :10725）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.type

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10859`（BEGIN 在 :10851）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.useAttention

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:11312`（BEGIN 在 :11304）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.visible

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10619`（BEGIN 在 :10611）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.width

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10751`（BEGIN 在 :10743）
- 状态：未验证
- 属性（手册）：Layerクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## Layer.window

- 类型：属性
- 源码：`cpp/core/visual/layer/LayerIntf.cpp:10685`（BEGIN 在 :10669）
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

