# win32dialog 跨平台后端与截图/缩略图问题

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

## 首次修复（macOS）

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

## 首次验证（macOS）

- 构建：`cmake --build out/macos/debug --target krkr2 -j 8` 通过。
- 无头：真实游戏副本从标题进入正文后调用 `SaveSnapshotLayer()`，无 `WS_BORDER`/
  `finalize`/回调异常，返回并写出 `<GAME_ROOT>/screenshot.jpg`；
  `WIN32Dialog.messageBox(null, ..., MB_YESNO|MB_ICONINFORMATION)` 返回 `IDYES(6)`，
  `MB_OK` 返回 `IDOK(1)`；`CanLoadPlugin("win32dialog.dll")` 为 1。
- 窗口：`windowed=True` 下截图保存对话框正常显示缩略图、路径输入框、单选按钮、
  `高级设置`/`Twitter帖子的提示`/`保存并关闭`/`取消`；点击 `保存并关闭` 后保存成功并返回路径。
- 标题页缩略图：带 `data_continue.jpg` 的副本重复显示/隐藏 Continue 弹窗两次，
  缩略图区域帧逐像素一致；`run_game.py ... --fresh` 25/25 通过。

## 后续移植与预览色差

基线为 `18c6a02e`，验证源为 dirty working tree。基线只有 Cocoa 后端，Windows、
Linux、Android 打开模板时抛错。原 `ExtractLayerImage` 把引擎 RGBA 误当成 BGRA。
从基线提取转换循环在本机 MSVC 复现，输入单像素 `e1 52 13 80`，输出
`13 52 e1 80`。PNG 原样写行，JPEG 使用 `JCS_EXT_RGBX`，BMP 写文件时才交换红蓝。

- 取图改为 `Win32DialogImage.h` 读取实际行，保留 RGBA，处理灰度与不透明图层。
  [插件专题](../../../../docs/reference/plugin-parity.md#win32dialog)记录各后端的 UI 和消息边界。
- 用本机 Windows SDK 对照修订 57 个常量，含错误的 `BM_GETSTATE`、`DS_MODALFRAME` 和
  `SS_LEFTNOWORDWRAP`。NDK 首次编译发现 `Variant` 的 `long long` 转换歧义，
  常量注册显式转 `tjs_int64` 后双 ABI 均可编译。
- Windows Debug，`KRKR2_ENABLE_UI_TEST_DRIVER=OFF`，构建 `krkr2 win32dialog_tests pixel_authority_tests`。
  `ctest --test-dir out/windows/debug -R win32dialog --output-on-failure --no-tests=error`
  7 项通过，另 6 项像素单测和 `pixel-authority-runtime` 通过。
  自制窗口脚本用 `--frames 30 --script-backend=tjs2` 和 `SDL_JOYSTICK_DIRECTINPUT=0`，
  保存返回 57，初始化关闭返回 0，非模态开关和回调中 finalize 正常，退出 0。
  可执行文件 SHA-256 为 `bf9619a6bb4ee79f281974ae2dcde89d7c48bdaa1a476b832d840a0881d7a0f5`。
- Windows 默认环境首次窗口探针完成保存后在 SDL 退出断言框等待，40 秒超时强停。
  去掉插件和弹窗的对照同样在 `WIN_QuitDeviceNotification` 断言
  `s_DeviceNotificationsRequested == 0`，设置 `SDL_ASSERT=abort` 时退出 3。
  此次未修改宿主输入配置。后续可用无插件对照独立调查 SDL 的 DirectInput 初始化与退出。
- WSL 中独立编译 GTK3 后端，Broadway 隔离显示下验证四轮模态与非模态回调、编辑、
  列表、滑块、单选、多选及位图。Cairo 采样为 `ffff2208` 和 `80000080`。
  ASan、UBSan 复跑通过，未启用泄漏检测。
- Gradle `:app:assembleDebug :app:testDebugUnitTest :win32dialog:assembleDebug :win32dialog:testDebugUnitTest`
  生成 arm64-v8a、x86_64 和双架构 APK 及 AAR，应用 31 项、库 2 项单测通过。
  API 30 x86_64 临时只读模拟器验证原生弹窗和 JNI，覆盖返回、暂停、单选、复选、非模态关闭。
  完整应用用自制 128×64 图层打开弹窗并点击保存，脚本返回 57。预览两块颜色为
  `(225,82,19)` 和 `(19,82,225)`。Windows 与 Android 保存 PNG/BMP 的中心像素一致，
  JPEG 两色块取样最大通道偏差为 1。最终 x86_64 APK 的 SHA-256 为
  `15e9150382b1997b7f693ec87d501206aeffa555f780746988c943f15ce979f2`，
  复测时弹窗截图及三种保存文件均与首轮逐字节一致。原始证据在
  `out/dialog-check/`、`out/android/dialog-test/final/`。

## 边界与下一步

- 本次未跑商业游戏、ARM64 真机、Linux 完整引擎和 macOS。Linux 环境的
  `pkg-config --modversion gtk+-3.0 sdl3` 缺开发包，GTK 探针单独使用临时开发头和系统运行库。
  后续在 X11、Wayland 和 ARM64 上复跑同一色块并核对模态返回、暂停与保存路径。
- 独立进度窗、Tab、属性表、滚动条信息、颜色选择仍未完整移植。
- macOS 非模态对话框未做真实窗口交互验证；分组框边框目前只显示标题文字。
