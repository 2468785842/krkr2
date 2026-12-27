# issue 64 剩余兼容修复：多点触控、返回键、psd://、SliceLoader/systemEx

Status: implemented

## 问题

预览版 3 反馈除存档格式外还有四类问题：

1. 部分游戏启动弹出提示信息后无法继续；
2. 触控只触发左键，游戏内右键/返回上一页无法操作，系统返回键直接要求退出；
3. `天色幻想岛` 主界面背景图不显示；
4. 部分游戏缺少 PackinOne 捆绑插件的成员（`SliceLayer`、`systemEx` 的 System 方法）。

前一轮先把 PackinOne 存档容器修好（见
`2026-12-27-packinone-tjs-datapack.md`）；本轮处理其余可定位部分。

## 已知事实与证据

- 旧 Android/桌面触摸路径在删除 Cocos 前曾由 `krkr::input::TouchButton` 按一/二/三触点选择
  左/右/中键；SDL3 宿主桥接只实现了单指左键，双指只调用 `CancelTouchMouse()` 和
  `OnMultiTouch()`。Android `GameActivity` 把 `KEYCODE_BACK` 交给 `requestGameClose()`，
  经 `NativeHost.cpp` 推入 `SDL_EVENT_QUIT`，不会投递游戏内 ESC。
- `docs/reference/plugin-parity.md` 已记录 `psdfile` 的 `psd://` 缺陷：
  `PSD::openLayerImage` 生成 BMP 后返回底层 PSD 文件流 `pStream`，`handle` 泄漏；
  `CheckExistentStorage`/`addToStorage` 用首个 `/` 而非末个 `/` 解析路径。
- 原版 `PackinOne.dll` 字符串表包含 `tlgSliceLoader.dll`、`systemEx.dll`（以及未实现的
  `process.dll`/`proxyfs.dll`）；`psdlayer.tjs` 在 `typeof SliceLayer == "Object"` 时读取
  `SliceLayer.Config.height`、构造 `SliceLayer.SliceLoader`、调用
  `loadImages`/`setSliceProp` 或静态 `loadNormalImage`/`loadSlicedImage`。缺失时标题层/立绘
  加载失败或走错分支，表现为背景或立绘不显示。
- `systemEx.dll` 提供 `System.getOSVersion/urlencode/urldecode/confirm/...` 与
  `dac*`/`lls*` 常量；`windowEx.dll` 已有 `readEnvValue`/`expandEnvString`/`getAboutString`，
  不应被覆盖。

## 修复

- `cpp/core/host/sdl3/SdlHost.cpp`：`tTVPMouseButton` 多点状态（`multiTouchActive/Moved/
  Button/Point`）接入 `DeliverTouch`。
  - `touchMouseEnabled=true` 且二/三指按下时取消单指左键按压，记录中点与按钮
    （2 指 `mbRight`，3 指 `mbMiddle`）；任何触点移动超过 16 px 或触发缩放/旋转/取消则
    不产生点击。
  - 全部触点抬起时，在最终中点 `SetPointerLayer` 后依次 `UpdateMouseButton` 按下/抬起，
    投递右键/中键 `OnMouseDown`/`OnMouseUp`（不投递 `OnClick`，与物理右键一致）。
  - `touchMouseEnabled=false` 仍只投递触点；隐藏/失焦/关闭触摸/销毁路径重置多点状态。
- `platforms/android/app/src/main/java/org/github/krkr2/GameActivity.kt` 与
  `cpp/core/host/sdl3/android/NativeHost.cpp`：返回键改调 `requestGameEscape()`，向键盘焦点
  窗口（无焦点时取首个 SDL 窗口）推入 `SDL_SCANCODE_ESCAPE` 的 down/up 事件；IME 可见时仍
  先收起输入法，只有没有视频窗口时才回退 `super.onBackPressed()`。
- `cpp/plugins/psdfile/psdclass.cpp`、`main.cpp`：
  - `openLayerImage` 用拥有内存的 `tTVPMemoryStream` 写入 32bpp BMP，再经
    `TVPCreateIStream` 包装为 `IStream*`，`unique_ptr` 处理异常所有权；
  - `CheckExistentStorage` 与 `addToStorage` 用最后一个 `/` 解析路径。
- 新增 `cpp/plugins/tlgSliceLoader.cpp`（模块 `tlgSliceLoader.dll`）：提供 `SliceLoader`、
  `SliceLayer`；静态 `loadNormalImage`/`loadSlicedImage` 与实例 `loadImages` 将整图载入目标
  Layer（`loadImages`+`setSizeToImageSize`+`update`），`setSliceProp` 转发属性，
  `SliceLayer.Config.width/height=16384` 使普通图层不进入切片分支；`SliceLayer.SliceLoader`
  指向 `SliceLoader` 类。构造函数以 `tTJSVariant` 透传参数，接受 `void`/整数第二参数。
- 新增 `cpp/plugins/systemEx.cpp`（模块 `systemEx.dll`）：补齐 `System.confirm`
  （Yes/No 原生对话框，返回 `answer==0`）、`getOSVersion`、`urlencode`/`urldecode`、空/无操作
  环境与 DLL 目录方法以及 `dac*/lls*` 常量；不覆盖 `windowEx` 已有的 `readEnvValue`/
  `expandEnvString`/`getAboutString`。
- `cpp/plugins/packinone.cpp`/`CMakeLists.txt`：`BundledPlugins` 增加
  `tlgSliceLoader.dll`/`systemEx.dll`/`tjsDataPack.dll` 并保留 `process.dll`/`proxyfs.dll`
  名字（后两者尚无独立模块，`LoadModule` 静默返回 false）；`loadDataPack` 在精确名称不存在时
  补试 `.pbd` 后缀。
- 新增 `cpp/plugins/tjsDataPack.cpp` + `packinone_native.h`：`tjsDataPack.dll` 可单独链接，
  与 PackinOne 共享 `SaveDataPack/LoadDataPack/MakeDataPackDigest/MakeDataPackThumb` 实现及
  不可覆盖成员安装。

## 验证

- 构建：`cmake --build --preset windows-debug --target krkr2 packinone_tests` 退出 0。
- 多点触控：`-sdl-touch-contract=yes` 的临时窗口 fixture：
  - 单指：`down:0/click/up:0`；
  - 双指：左键按下/取消后 `down:1/up:1`（中点 `160,120`）；
  - 三指：`down:2/up:2`；
  - 双指移动 32 px：无右键事件；
  - `touchMouseEnabled=false`：只有 `touch-down/touch-up`，无鼠标事件。
- `SliceLoader/systemEx`：无头场景 `Plugins.link("PackinOne.dll")` 后
  `typeof SliceLayer/SliceLoader == Object`、`SliceLayer.Config.height=16384`，
  `loadNormalImage/loadSlicedImage/loadImages` 将 12x7 PNG 载入 Layer 得 `12x7`；
  `System.urlencode("a b/あ")` 往返得到原串，`getOSVersion().platform=2`。
- 直接链接 `tjsDataPack.dll`：`Scripts.saveDataPack`（`compress=1,cryptmode=2`）写 60 字节
  `TJS/4s0` 文件，`loadDataPack` 读回 `a=1,b=x`，`makeDataPackDigest` 可用。
- `psd://`：合成的 2x2 单层 PSD 经 `Plugins.link("psd.dll")` 后
  `Layer.loadImages("psd://sample.psd/root/l.bmp")` 成功，结果 `ok=2x2:3302600`
  （原实现返回 PSD 源流，无法作为 BMP 解码）。
- 未验证：Android 真机返回键与双指触控（仅 Windows 构建/SDL 契约驱动）；真实
  `天色幻想岛` 的非最小 PSD/切片 TLG 场景；`process.dll`/`proxyfs.dll` 未实现；
  问题 1 的具体报错仍建议取预览版 3 的 `savedata/krkr.console.log` 确认。
