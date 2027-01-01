# win32dialog macOS 后端与截图/缩略图问题

Status: implemented

## 问题

1. 标题页有存档时，`继续游戏` 缩略图第一次显示正常，移出再移入后缩略图缩小并叠加在左上角。
2. 开始游戏后调用截图保存功能报
   `Member "WS_BORDER" does not exist at win32dialog.tjs(1)[(class) WIN32DialogEX]`，
   随后报 `Member "finalize" does not exist`。

## 已知事实与证据

- `qlpopup.tjs` 的 `_shrinkThumbnail()` 对 `window.temporaryLayer` 原地 `shrinkCopy`。
  `loadImages()` 命中图形缓存时图层与缓存共享纹理；`tTVPMainImageWriteScope` /
  `BeginMainImagePixelBufferWrite` 只写 CPU 镜像，未做 copy-on-write，第一次缩略图改写了
  缓存里的图像，第二次 `loadImages()` 取到被改小的缓存继续缩小。
- 游戏归档内带闭源 `others/win32dialog.dll` 与 `system/win32dialog.tjs`。`startup.tjs`
  先执行 `WARGBM.tjs`，其顶层无条件定义脚本版 `WIN32Dialog` 占位类；随后
  `system/win32dialog.tjs` 仅在 `typeof global.WIN32Dialog == "undefined"` 时调用
  `Plugins.link("win32dialog.dll")`，所以原生插件从未加载，`WS_BORDER` 等常量缺失。
- `WIN32DialogEX` 继承原生 `WIN32Dialog`；只有原生类先注册，脚本里的
  `WIN32DialogEX.onInit/onCommand/finalize` 才能工作。
- `BS_GROUPBOX=7`、`BS_AUTOCHECKBOX=3`、`BS_DEFPUSHBUTTON=1` 等按钮类型占用低 4 位
  （`BS_TYPEMASK=15`），不是可独立测试的位标志；用位与判断会把普通按钮误判为分组框。
- POSIX 的 `tTVPFileMedia::GetLocallyAccessibleName` 遍历路径时跳过末尾 `/`，导致
  `Storages.getLocalName` 对目录路径丢掉分隔符；截图对话框用 `getLocalName(dir) +
  文件名` 组合本地路径，最终把截图写到游戏目录外并丢失 `/`。

## 修复

- `cpp/core/visual/layer/LayerIntf.cpp`：`BeginMainImagePixelBufferWrite` 在取写缓冲前
  调用 `IndependMainImage(true)`，共享纹理先分离再写。回归用例在
  `tests/unit/core/semantics/pixel_authority_test.cpp`。
- `cpp/plugins/win32dialog/`：按 `motionplayer` 的组织方式拆成独立插件静态库，
  `main.cpp` 负责 TJS 类、常量、模板、消息语义与 `MemoryDialogBackend`（无头/抑制模态），
  `Win32DialogBackend.h` 是平台适配接口，`Win32DialogBackend_macos.mm` 是 Cocoa 实现，
  `Win32DialogBackend_stub.cpp` 供其他平台在运行时抛出明确错误。
- `cpp/plugins/packinone.cpp`：`BundledPlugins` 加入 `win32dialog.dll`，由
  `InitPlugin_PackinOne` 自动 `LoadModule`，不再在启动脚本流程里做特殊 hook。
- `cpp/plugins/win32dialog/main.cpp`：
  - 注册 4 参数 `WIN32Dialog.messageBox(owner, message, caption, type)`，按 Win32
    `MB_*` 映射按钮并返回 `IDOK/IDYES/...`；
  - `CallTJS` 对返回值显式调用 `tTJSVariant::operator bool()`，避免
    `static_cast<bool>` 选中 `operator iTJSDispatch2*` 对 void 结果抛转换异常；
  - 按钮类型按 `style & BS_TYPEMASK` 分类；
  - `setItemBitmap`/`makeTemplate` 容忍脚本传入的 void 值。
- `cpp/core/storage/impl/FileMedia.cpp`：POSIX 分支保留目录路径末尾的 `/`。

## 验证

- 构建：`cmake --build out/macos/debug --target krkr2 -j 8` 通过。
- 无头：真实游戏副本从标题进入正文后调用 `SaveSnapshotLayer()`，无 `WS_BORDER`/
  `finalize`/回调异常，返回并写出 `<GAME_ROOT>/screenshot.jpg`；
  `WIN32Dialog.messageBox(null, ..., MB_YESNO|MB_ICONINFORMATION)` 返回 `IDYES(6)`，
  `MB_OK` 返回 `IDOK(1)`；`CanLoadPlugin("win32dialog.dll")` 为 1。
- 窗口：`windowed=True` 下截图保存对话框正常显示缩略图、路径输入框、单选按钮、
  `高级设置`/`Twitter帖子的提示`/`保存并关闭`/`取消`；点击 `保存并关闭` 后保存成功并返回路径。
- 标题页缩略图：带 `data_continue.jpg` 的副本重复显示/隐藏 Continue 弹窗两次，
  缩略图区域帧逐像素一致；`run_game.py ... --fresh` 25/25 通过。

## 未验证/剩余

- Windows/Linux/Android 仅保留 stub，未编译验证；打开对话框会运行时抛错。
- 进度框、Tab、属性表、滚动条信息、颜色选择仍是 API 兼容 stub。
- macOS 非模态对话框未做真实窗口交互验证；分组框边框目前只显示标题文字。
