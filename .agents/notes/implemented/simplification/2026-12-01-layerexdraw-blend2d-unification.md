# layerExDraw 统一到 Blend2D 后端并删除 Windows GDI+ 实现

Status: implemented

## 问题

`cpp/plugins/layerExDraw` 原本按平台分叉：Windows 用 GDI+（`windows/`），其他平台用
Blend2D（`blend2d/`）。两套实现的脚本 API 相同但能力差距很大，Blend2D 侧存在影响基本
正确性的缺陷，因此不能简单地把 Windows 也切到 Blend2D。

## 已知事实与证据（改动前，2026-12-01 dirty 状态）

逐行对比 `windows/LayerExDraw.cpp`（2071 行）与 `blend2d/LayerExDraw.cpp`（3772 行），
确认的 Blend2D 侧缺陷：

1. `_drawPath` 的 `bounds` 从未赋值，`updateRect` 收到零面积矩形；
   `tTJSNI_BaseLayer::Update`（`cpp/core/visual/LayerIntf.cpp:6347`）经
   `TVPIntersectRect` 得到空交集直接 return。除 `clear()` 外所有绘制都不触发图层刷新。
2. `draw()` 中 `context->setStrokeOptions` 被注释，只有线宽生效；
   `lineJoin` 映射后又被 `pen->strokeOptions.join = (LineJoin)(tjs_int)var` 覆盖成
   GDI+ 枚举值。
3. `rotateTransform`/`rotateViewTransform` 用 `BLMatrix2D::makeRotation(angle)` 直接
   传度数（Blend2D 期望弧度），且用赋值覆盖而非累积，与 GDI+ 的
   `MatrixOrderAppend` 语义不同。
4. `commonBrushParameter` 未接入渐变；`LinearGradientMode`、`focusScales`、
   `centerPoint` 均为 TODO；HatchStyle 53 种里只实现十余种，其余落到前向对角线。
5. `smoothingMode` / `textRenderingHint` 只注册不生效；`hasBLFontFace` 只查默认字体与
   `addPrivateFont` 的字体，导致几乎全部系统字体被判为不支持并走路径渲染；
   `getBLFont()` 找不到时静默回退到 `bl_font_face_vec[0]`（画错字体）。
6. `record`：`drawString` / `drawImageAffine` 记录分支是 `// unsupport`；
   `saveRecord`/`loadRecord` 恒返回 false；`redraw` 对矢量记录只清屏不重放。
7. `context->begin()` 每次 `end()` 都会丢弃状态，`reset()` 里设置的 clip 从未生效
   （原实现用 `kLayerClipInkPad = 3` 和 `kPathDrawEmSizeScale = 0.94` 掩盖）。
8. `blend2d/LayerExDraw.hpp` 用 `M_PI` 但没有 `_USE_MATH_DEFINES`，`RectF::Union` 用
   `std::min/max` 但没包含 `<algorithm>`；MSVC 下无法编译，说明该实现从未在 Windows 上
   编译过。
9. `operator GdipImage*()` 每次转换都 `new` 且不释放（`ImageConvertor` 走这条）。

## 实际改动

- `blend2d/LayerExDraw.hpp`
  - 自备 `kPi` 常量，补 `<algorithm>/<cmath>/<cstring>/<memory>/<string>`。
  - `GdipImage` 改为值语义深拷贝；`Info` 持有 `Appearance`/`BLPath` 所有权（原来泄漏），
    拷贝定义放到 `Appearance` 完整定义之后。
  - 删除泄漏的 `operator GdipImage*()`，改为 `createImageFromLayer()`。
  - `RotateFlip` 用真实变换实现 0..7 全部组合（位图重建 / 路径变换）。
  - 删除未使用的 `getPathExtents`。
- `blend2d/LayerExDraw.cpp`
  - 新增 `beginContext()`：每次 `begin()` 后重新应用 clip 与 `calcTransform`；clip 用
    整数图层坐标，去掉 3px 补边。
  - 新增 `computePathBounds()`，用 `getBoundingBox` + 线宽外扩 + 变换四角求更新区域；
    `updateRect` 再与 clip 求交后交给 `_this->Update`。
  - `draw()` 应用完整 `BLStrokeOptions`；自定义键帽按首/末顶点与切线方向单独绘制。
  - `rotate*/scale*/translate*` 改为累积语义，角度按度数换算。
  - 渐变：`commonBrushParameter` 把 blend / bell / triangular / interpolationColors /
    gammaCorrection 转成 stops；线性渐变支持 `mode` 与 `angle`；路径渐变支持
    `centerPoint`、`focusScales`、`wrapMode` 与多 stop。
  - HatchStyle 覆盖全部 53 种（各自独立图案，近似而非像素级一致）。
  - 字体：`findFontFace()` 按需从 `TVPFindFont` + `TVPCreateFontStream` 懒加载系统字体并
    登记；`gdiPlusUnsupportedFont` 改用 `TVPFindFont` 判定，与 GDI+ 的
    `FontFamily::IsAvailable()` 对齐；去掉 0.94 字号缩放。
  - record：记录时把当时的 `transform` 烘焙进路径，`redraw` 用 `viewTransform` 重放；
    `saveRecord`/`loadRecord` 改为按扩展名保存/读取光栅图并返回真实结果。
  - `drawImage*` 统一按「源矩形 → 目标平行四边形」构造矩阵并左乘 `calcTransform`，
    修正了 `sleft/stop` 偏移丢失和覆盖全局变换的问题；`drawImage` 尊重 `GetBounds()`。
  - `clear()` 用 `BL_COMP_OP_SRC_COPY` 全量替换。
  - 缓冲不可用时（非软件渲染）不创建 `BLImage`/`BLContext`，避免无效上下文。
- 构建：`cpp/plugins/layerExDraw/CMakeLists.txt` 只保留 Blend2D；删除
  `cpp/plugins/layerExDraw/windows/`；`vcpkg.json` 去掉 blend2d 的
  `"platform": "!windows"`。
- 文档：`docs/subsystems/dependency-audit.md`、`cpp/plugins/layerExDraw/readme.txt`
  同步后端与已知差异。`manual.tjs` 未改（`GdiPlus.*` 是脚本 API 命名空间，必须保持兼容）。

## 验证

环境：Windows x64 Debug（Ninja，MSVC 19.44，`x64-windows-static-md`），
`VCPKG_ROOT=D:\cpp_tool\vcpkg`。

- `cmake --preset "Windows Debug Config" -DENABLE_TESTS=ON` + `Windows Debug Build`：
  全部目标编译通过；`ctest --test-dir out/windows/debug --output-on-failure
  --no-tests=error` → 111/111 通过。
- `python scripts/check_core_module_deps.py` → 通过。
- 真实游戏：`D:\krkr\tslm`（天神乱漫，YuzuSoft）经
  `tools/game-smoke/game_smoke.py prepare` 复制到 `out/game-smoke/layerex-01`
  （只改这份副本的 `AfterStartup.tjs`，使其每次请求都写 KAG 快照）。
  - 确认该游戏走 layerExDraw：`data.xp3` 内含 `Plugins.link("layerExDraw.dll")` 与
    KAG `drawTextToLayer` 中的 `typeof lay.drawPathString != "undefined"` 分支；
    消息窗口正文即 `drawPathString` 输出。
  - 最终 blend2d-only 构建：`game_smoke.py run ... --seconds 45 --launch-style game`
    → `passed: true`，KAG 到 `１.ks` 第 45 行，`heartbeat_age_seconds: 0.25`。
  - 逐帧截图（`PrintWindow`，窗口被浏览器遮挡时仍可抓）+ KAG `snapshotLayer`：
    splash → 标题 → 消息窗口 → CG 全流程正常，
    `out/game-smoke/final-01/`。
- 与 GDI+ 参考版对拍：临时 `git checkout --` 恢复旧 `CMakeLists.txt` 编出
  `out/game-smoke/krkr2-gdiplus.exe`，同一副本同一场景截图后还原。
  - 同一句台词的整帧差异：平均绝对误差约 1/255，差异集中在字形抗锯齿边缘，
    字形位置/字号/描边一致（`out/game-smoke/cmp-blend2d-text.png` 与
    `cmp-gdiplus-text.png`、`cmp-diff.png`）。
  - CG + 消息窗口帧：整帧平均误差 2.5/2.05/2.2，消息窗口区域 10.8/8.9/9.5，
    肉眼无差异；余量来自樱花粒子动画相位与抗锯齿。

## 未验证与已知差异

- 只验证了 Debug 构建与软件渲染（日志 `renderer=software`）。OpenGL 渲染下
  `layerExBase_GL` 拿不到像素缓冲，layerExDraw 不绘制；GDI+ 版同样受此限制，未单独复现。
- Pen 的 `alignment`、`compoundArray`、`dashCap` 未实现（Blend2D 无对应能力）。
- HatchStyle 是近似图案，不是 GDI+ 的固定像素图案。
- `record` 的 `saveRecord`/`loadRecord` 从 EMF 改为光栅，格式语义变化；
  `drawImage` 绘制记录矢量图是近似。
- `drawImage` 加载图片走 Blend2D 内置编解码器（BMP/JPEG/PNG/QOI），GIF/TIFF/ICO/WMF/EMF
  不可用。引擎自带解码器尚未接入（代码内已有 TODO 注释）。
  引擎原生格式表见 `cpp/core/visual/GraphicsLoaderIntf.cpp:169-207`：BMP/DIB、PNG、
  JPEG/JIF、TLG/TLG5/TLG6、WebP、JXR、BPG、PVR。接入引擎能补上 TLG 系列、WebP、JXR、
  BPG、PVR、DIB，但**补不上 GIF/TIFF/ICO**——引擎同样不支持这些。
  接入有两条路线：`TVPLoadGraphic`（`GraphicsLoaderIntf.cpp:1878`，约 15 行，但会经图形
  缓存并调 `TVPGetRenderManager()->CreateTexture2D` 建纹理）或
  `TVPGetGraphicLoadHandler` + 自有 size/scanline 回调（约 60-80 行，纯 CPU、不进缓存）。
  两条都需要直通 alpha→预乘 alpha 转换（引擎位图是 0xAARRGGBB 直通，
  `LoadPVRv3.cpp:413` 注释 "no premultiply alpha"；Blend2D 只有 PRGB32）和
  `eTJSError` 捕获。是否实施取决于是否有游戏真的用 `GdiPlus.Image("*.tlg")`；
  `drawImage` 传 Layer 或已加载图像时并不解码。
- 未测试 Linux/macOS/Android 构建；这些平台原本就走 Blend2D，本次改动只增加依赖解析
  （`find_package(blend2d)` 现在无条件执行）。

## 完成条件

已完成：Blend2D 为唯一后端、Windows 上编译与 111 项测试通过、真实游戏全流程渲染正常、
与 GDI+ 参考帧对拍无明显视觉回归。剩余差异项已记入 `readme.txt`。
