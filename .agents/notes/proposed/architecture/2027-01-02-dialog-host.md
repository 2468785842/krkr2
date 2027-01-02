# 跨平台模板对话框的宿主选择与迁移

Status: proposed

## 问题与本轮决定

桌面原生后端和 Android 适配器分别维护控件。先把脚本生命周期、宿主选择和可测试的交互协议分开，
桌面默认 TGUI，Core 提示框和模板共享工厂，文件选择器沿用系统服务。已实现部分见[宿主与协议](../../../../docs/subsystems/dialog-host.md)。
外部宿主与内存复用状态，带窗口测试可单独模拟命令。UI 只传值，脚本回调留在引擎线程。
版本与能力握手失败即终止启动，断开后禁止自动换另一个宿主重做保存。

## 内存与 stdio 阶段证据

- `a36e1216` 上方 dirty working tree，Windows x64 MSVC Debug，`ENABLE_TESTS=ON`、
  `KRKR2_TEST_SCOPE=full`、`KRKR2_ENABLE_UI_TEST_DRIVER=OFF`。最终验证引擎 SHA-256
  `35971f659c49bcd816785cf2ec45ce9c3b122c3ef3a074bb36d373a2c35f7a16`。
- `cmake --build --preset windows-debug --target krkr2 win32dialog_tests sdlgpu_tests launch_tests pixel_authority_tests`
  通过。使用 `tests/unit/data/dialog_host/startup.tjs`，窗口宿主单独选择内存模式，默认得到 57，
  指定 -23 或 0 各自原样返回。引擎无头配合 auto 得到 57。均正常退出。
- 通过 `ctest --test-dir out/windows/debug --show-only=json-v1` 选取上述四个测试可执行文件、
  `win32dialog-*`、`window-safe-area-runtime`、`pixel-authority-runtime`、
  `sd-transition-runtime`、`render-postprocess-runtime`。以 `--tests-from-file`、
  `--output-on-failure --no-tests=error` 执行，294 项全部通过。该批启用 `SDL_ASSERT=ignore`
  以免旧版也可复现的 Windows 退出断言阻塞。以下独立 stdio 和 Tk 回归未设置此变量。
- `python tests/smoke/repros/dialog_stdio.py --engine <ENGINE>` 通过 7 项。覆盖错误版本、过长消息、
  握手超时、拆分 UTF-8 及红蓝 RGBA 预览、非模态多实例与旧代次、断开和慢读端。
- 使用 `tests/smoke/drivers/dialog_client.py` 与真实引擎建立管道。通过 Tk 控件调用检查 180×80
  左红右蓝预览、清空输入后禁用保存、连续中日文编辑与保存返回 57、取消及关闭均返回 2。
  三次进程退出码均为 0，无强停。未覆盖物理输入、系统输入法、其他桌面平台或商业游戏。
- 当前 vcpkg 基线 `aa40adda5352e87655b8583cfb2451d5e9e276fd` 的 `ports/tgui/vcpkg.json`
  与 `portfile.cmake` 中，TGUI 1.8.0 的 sdl3 特性启用 SDL_Renderer 并依赖桌面 OpenGL。
  此端口没有选择 SDL_GPU 的选项，桌面实验改用独立 overlay。

## 桌面截图保存

- `a36e1216` 上方 dirty working tree，同一 Windows x64 MSVC Debug 配置，
  `cmake --preset windows-debug -DENABLE_TESTS=ON`，启用 `KRKR2_ENABLE_TGUI_DIALOG`。
  [独立端口](../../../../vcpkg/ports/tgui/portfile.cmake)使用 TGUI 1.13.0、C++17、
  SDL3_ttf 3.2.2，只启用 SDL_GPU。核对了 SDK 的后端宏和打包许可清单。上述五个目标构建成功。
  引擎 SHA-256 `88fdc2e69d56d522cdbd0144802a3978480f37bf2bc21f0e4920621872ac6160`。
  同配置 Debug 可执行文件从 89,107,968 增至 97,649,152 字节，增加约 8.15 MiB。未测发布包增量。
- [桌面适配器](../../../../cpp/core/host/dialog/Win32DialogTgui.cpp)初次写入后退出报
  `Backend must still exist when font is destroyed`。控件表比 GUI 晚释放，持有字体。
  调整成员析构顺序后反复开关正常。每次同步都设密码掩码会重置插入点，现仅在掩码改变时设置。
- [交互探针](../../../../tests/smoke/repros/README.md#桌面截图保存)分别运行
  `--dialog=tgui` 和 `--dialog=auto`，未设置 `SDL_ASSERT`。Windows Vulkan，120 DPI，
  TGUI 客户区 475×275，窗口与全屏各五次。两种宿主均通过 10 项，保存与 Enter 各返回 57，
  取消、Esc 和关窗各返回 2。每种宿主产生四张 180×80 左红右蓝 PNG，逐像素一致。
  实际核对中日文编辑画面、扩展名前连续插入、禁用保存、所有者、输入隔离、父窗恢复。
  每个进程只创建和销毁一次共享 GPU 设备。前台被占时探针可超时，需要无遮挡的交互桌面。
- 用同一夹具临时变体复测，关窗回调隐藏父窗、销毁父窗或 `finalize()` 均只回调一次且返回 2。
  无可见父窗时独立弹窗可取消，`onInit` 内 `close(0)` 不开窗并返回 0。
  多行及非模态模板在初始化前选择 Win32，均只初始化一次。
- 上述 CTest 范围加新登记的模板路由测试与 `launch_cli_smoke` 共 296 项。
  `SDL_ASSERT=ignore` 下首轮 287 项通过，系统临时目录拒绝访问导致 `std::tmpfile` 和
  `create_directory` 失败。将本进程 TEMP/TMP 指到可写构建目录后，
  `ctest --test-dir out/windows/debug --rerun-failed --output-on-failure --no-tests=error`
  余下 9 项全过。独立 stdio 7 项通过。关闭应用和工具单独构建 `launch` 范围不引入 TGUI，
  两项命令行测试通过。

## 默认 TGUI 与常用控件

- 在同一基线上将桌面模板、运行中消息框与输入框迁入
  [Core 宿主](../../../../cpp/core/host/dialog/BuiltinDialogHost.cpp)。原生对照改用
  `--dialog=native`。Windows x64 MSVC Debug，TGUI 1.13.0、Vulkan，应用与 full 测试打开。
  `cmake --build --preset windows-debug --target krkr2 win32dialog_tests launch_tests sdlgpu_tests pixel_authority_tests`
  通过。关闭测试驱动的主验证引擎 SHA-256 为
  `f2e2d12f3eea7aad836531acf4c6e2fdaf0634c85d48b368c52f085161641bd7`。
- 上述 CTest 范围通过实际命令路径和集成用例名筛选，在 687 个注册测试中执行 310 个。
  `ctest --test-dir out/windows/debug --tests-from-file out/tgui-cases.txt --output-on-failure --no-tests=error -j 3`
  全部通过。该批沿用进程级可写 TEMP/TMP 与 `SDL_ASSERT=ignore`。桌面探针单独执行。
- Windows 已跑 [dialog_controls.py](../../../../tests/smoke/repros/dialog_controls.py)
  默认和原生各三组。覆盖勾选、单选、单行和多行中日文输入、列表、下拉、滑块、进度，
  A 的回调打开 B，隐藏 B 后由游戏 F3 恢复，关窗再开及回调里销毁。另在测试驱动打开时
  使用 `--sdl-driver` 验证 SDL 窗口 ID 分流与相同脚本行为。三种路径均确认共享设备只销毁一次。
- Win32 消息探针遇到过前台切换、动画期丢字符和错位点击。用进程级 `SDL_EVENT_LOGGING=2`
  确认真实指针在窗外时，SDL 可在模拟按下与松开之间产生离窗事件，松开被发给窗口 0。
  修正探针的焦点等待和点击批次，仅移动夹具子窗，不移动指针。原生 Enter 按下即可能销毁窗口，
  松开前重新验证窗口归属。截图保存两种宿主各 10 项通过，窗口与全屏保存 PNG 逐像素一致。
- `dialog_core.py --windows` 通过无头默认与取消、stdio 共用会话及两种宿主各 7 个实窗。
  `dialog_stdio.py` 通过 9 项，其中 `controls` 和 `pages` 覆盖双窗口、属性页及嵌入子页。
  在临时副本中另验原生与 TGUI 属性页的确认路径，均输出 `DIALOG_PROPERTY_SHEET_PASS`。
  Windows 用 RC 生成的无入口资源模块验证整数与名称两种 `loadResource`，脚本读到中文和日文控件。

## 高级控件首轮验证（Windows Debug）

- 以 [原生后端测试](../../../../tests/unit/plugins/win32dialog/windows_dialog_test.cpp)
  和 [TJS 夹具](../../../../tests/smoke/repros/fixtures/dialog-advanced/startup.tjs)为对照。
  多选框 101 选中 0、2 时，`LB_GETCURSEL` 为 2，`LB_GETSELITEMS` 复制两个升序索引，
  锚点为 0。点击第二行后三个宿主都读到 `[0,1,2]`、焦点 1、锚点 1。
  自绘行 1 的 `itemData` 为 701、测量高度为 22。按钮和静态文字的原文仍可读取。
- [高级控件探针](../../../../tests/smoke/repros/dialog_advanced.py) 默认 stdio、`--native` 和
  `--sdl-driver` 均通过。可编辑组合框的展开、Esc 取消、再展开、点击和转移焦点，
  依次读到通知 7、10、8、7、8、选择 0、10。SDL 另测 Ctrl、Shift、方向键和 Enter。
  [共享模型测试](../../../../tests/unit/plugins/win32dialog/model_test.cpp)覆盖编辑回调中的旧选择、
  确认回调中的旧文字、回调销毁、越界选择及 UTF-16 长度。输出在 `out/dialog-advanced/`。
- 关闭 UI 测试驱动后用默认桌面和原生分别回归截图保存（各 10 项）及双窗口，
  Core 提示、stdio 9 项和高级控件的 stdio、原生路径也通过。当时 Tk 示例的多选 Listbox
  使用测量最大行高，自绘只支持文字、颜色和测量值。这两项限制在后续绘图回归中处理。

- 本轮最终构建为 `windows-debug`、`KRKR2_ENABLE_TGUI_DIALOG=ON`、
  `KRKR2_ENABLE_UI_TEST_DRIVER=OFF`。698 个已注册测试中按实际可执行文件和集成名称选取
  321 项，用 `ctest --test-dir out/windows/debug --tests-from-file out/tgui-cases.txt --output-on-failure --no-tests=error -j 3`
  全部通过，沿用进程级可写 TEMP/TMP 与 `SDL_ASSERT=ignore`。另行不设置该断言变量运行
  `ctest --test-dir out/windows/debug -R "win32dialog|dialog selection|dialog options" --output-on-failure --no-tests=error`，
  39 项通过。`python -m unittest discover -s tests/python/smoke -p "test_*.py" -v`
  通过 305 项，含 8 项 Tk 测试。未验收其他平台及商业游戏。

## 图片、图形与可变行高（Windows Debug）

- 接续 #82，在 `onDrawItem(id, info)` 增加 `info.commands`，详见[绘图约定](../../../../docs/subsystems/dialog-host.md#绘制图片线条和矩形)。
  Win32 与 TGUI 用同一份透明 RGBA 栅格，stdio 发布按序指令和按对话框代次管理的图片编号。
  Tk 以累计行高绘制、滚动和命中，保留选中集合、焦点和锚点。
- [高级控件探针](../../../../tests/smoke/repros/dialog_advanced.py)验证 160×96 图片供六类控件复用，
  每张资源只发 48 KiB 与 12 KiB 两块。更新原 Layer 后仅替换左侧色带，编号改变。
  在 `KRKR2_ENABLE_UI_TEST_DRIVER=ON` 下跑 `--sdl-driver --check-pixels`，
  对照六个控件的描边、线段、图像及半透明青叠橙的混色。一次检查未取得无遮挡的前台窗口，
  单独复跑通过。将组合框的缺字箭头换成几何三角形，图片保存在 `out/dialog-advanced/`。
- Tk 回放 17 个真实快照，两次资源均验证六类控件像素，包括混色 (127, 207, 128)。
  实窗验证了下拉展开、滚动、点击和模态抓取恢复。修正只读组合框刷新后图片导致的高度累加。
  [Tk 单测](../../../../tests/python/smoke/test_dialog_client.py)覆盖行界、滚动、多选、资源释放及无绘图时的旧路径。
- `windows-debug` 已恢复 `KRKR2_ENABLE_UI_TEST_DRIVER=OFF`、`VCPKG_MANIFEST_INSTALL=TRUE`。
  `win32dialog_tests.exe --reporter compact` 通过 32 项、1123 个断言。
  `python -m unittest discover -s tests/python/smoke -p "test_*.py" -v` 通过 310 项，含 13 项 Tk 与绘图测试。
  另跑双窗口、截图保存（默认和原生各 10 项）、Core 实窗以及 stdio 9 项均通过。
- 从 699 个注册测试中选取相同模块共 322 项。首次并行执行有 1 项失败，
  `sdlgpu_tests.exe` 的 `mesh clear rejects unsafe draws without changing the destination`
  在 10 个成功断言后出现 SIGSEGV。保留 `out/draw-ctest.log`，以
  `--rng-seed 592073813` 单独重跑 12 次均通过，每轮 16 个断言。未复现，未认定根因或修复。
- 使用相同的 `--tests-from-file out/tgui-cases.txt -j 3` 和进程级 `SDL_ASSERT=ignore` 整组复跑，
  322 项全部通过，见 `out/draw-ctest-repeat.log`。
- 另跑对话框专项时，Win32 多选用例曾在点击第 2 行后只保留第 4 行。独立 ListBox 探针复现了
  `LBS_EXTENDEDSEL` 在 Ctrl 和 Shift 同时按下时的这个结果。模拟普通点击前清空当前测试线程的键盘状态，
  点击后恢复，保留原断言。`--repeat until-fail:60` 连跑 60 次通过。不设置 `SDL_ASSERT` 的对话框专项
  40 项全部通过，见 `out/draw-dialog-verified.log`。
- 本轮仅在 Windows 上执行。Linux、macOS、Android 和商业游戏没有新增实测。

## stdio 慢读和单向关闭（Windows Debug）

- 当时 GPUI 用 `--launcher-events=stdio`，Android 用 JNI 和原有 Java/Kotlin 对话框。
  两者尚未接入协议。Tk 的 `process.wait(timeout=5)` 发生在主循环退出后。
- 在 [截图夹具](../../../../tests/unit/data/dialog_host/startup.tjs)上分别延迟 5.5 秒。
  原先延迟回复握手返回 2，读完图再等待后保存返回 57，暂停读图则出现半行 JSON、返回 2 且未保存。
  原因是启动等待 3 秒、同步写单帧最多 2 秒。改用[有界缓冲和续写](../../../../docs/subsystems/dialog-host.md#慢读与关闭)。
  另测写完保存命令立即关闭 stdin，之前 3 次都因先处理 EOF 而未保存，修正后 3 次都返回 57 且仅保存一次。
- 使用常规 `windows-debug` 重建 `krkr2 win32dialog_tests launch_tests`。
  [stdio 探针](../../../../tests/smoke/repros/dialog_stdio.py) 13 项通过。缓冲积压时在恢复读图前
  通过独立日志确认脚本已完成保存，再按序收到图片尾部、关闭结果、应答和退出消息。
  每 4 秒读 8192 字节，16 秒后读完的 57600 字节与预期完全一致。停读约 15 秒取消一次。
  原始记录见 `out/dialog-delay-before.log`、`out/dialog-delay-long2.log` 和 `out/dialog_stdio-delay-final.log`。
- `ctest --test-dir out/windows/debug -R "win32dialog|dialog selection|dialog options" --output-on-failure --no-tests=error -j 2`
  通过 40 项。Tk 单测 13 项、高级控件与 Core 共享会话的 stdio 探针均通过。未重跑其他平台及商业游戏。

## GPUI 和 Android 共用 v1（#82）

- [GPUI 和 Android](../../../../docs/subsystems/dialog-host.md#gpui-和-android)接收 Core 消息与输入、
  插件消息、颜色选择及模板窗口。GPUI 启动游戏时传 `--dialog=stdio --launcher-events=dialog`。
  只有一个读取端，启动器事件放在 `launcher.data`，菜单点击保留内层的菜单会话和版本。
  旧启动器的独立通道仍可用。Android 通过 JNI 传整帧 UTF-8，游戏菜单保留原 JNI 调用。
- Rust 客户端对实际引擎运行 6 个集成用例，覆盖旧通道、共享通道、过期菜单、点击后弹窗、
  Core 和插件返回值、预览与非模态绘图。见 `out/mux82/rust-engine.log`。
  Windows GPUI 实窗探针 `gpui_plugin_preview_edit_save` 验证红蓝预览纹理、全选、输入
  `g.png`、回车和释放，返回 57 且仅保存一次。见 `out/mux82/real-gpui.log`。
- Kotlin 回放 51 条真实事件，包含 17 个快照、六类自绘控件和两张 160×96 图片。
  两次解码结果与原图逐像素一致。记录在 `out/android-dialog-replay.log`。
  API 30 小屏模拟器上验证了输入法伸缩、点击保存和连续七个 Core 与插件窗口。
  保存回传 `DIALOG_RESULT=57 saved=1 text=android-截图.png`，第二个用例回传
  `CORE_DIALOG=1|原始値|<void>|7|2|1193046|<void>`。见 `out/mux82/`。
- 1280×720 非模态自绘窗口点选第 2 行后，`ADV_SEL=101/3/3/[0,1,2]/1/1`，
  色带随图片更新。滑到下方选择第 2 个组合项、输入 `az` 后点击完成，
  日志为 `ADV_OK=az/緑/raw label/raw button` 和 `ADV_DONE`。
- 960×540、密度 320 时，软键盘占 392 px，顶部手势区 48 px，余下 50 dp。
  原布局只露出半行文件名。将标题和上下留白改为按剩余高度收起，复跑可见完整输入框。
  收起键盘后恢复标题和按钮，`DIALOG_RESULT=57 saved=1 text=tiny-截图.png`。
  打开窗口后切到后台验证了 `DIALOG_RESULT=2 saved=0`。相关截图与日志在 `out/mux82/`。
- Windows Debug 的 701 个注册用例中，选中 launch、win32dialog 和启动探针 61 项，全过。
  `dialog_stdio.py` 14 项、`dialog_core.py`、`dialog_advanced.py` 和 Python smoke 310 项通过。
  `cargo test --workspace` 34 项通过，另行运行上述 7 项交互与集成测试。
  Android `:app:testDebugUnitTest` 51 项、`:win32dialog:testDebugUnitTest` 2 项通过，
  `:app:assembleDebug` 生成 ARM64、x86_64 和通用 APK。只在 x86_64 模拟器做了运行验证。

## 下一步与完成条件

1. 在 Linux X11、Wayland 和 macOS 构建并验证父子关系、焦点、输入隔离和 GPU 生命周期。
   Windows 已验证 WM_CHAR 和非模态多窗口。真实 IME 组合与候选窗、跨屏 DPI、手柄和商业游戏仍待验收。
2. Android 真机复测旋转、刘海屏、第三方输入法和后台销毁。
3. 继续覆盖不同桌面平台的 GPUI 实窗、重复静态标签 ID、
   进度条跑马灯和向导式属性表。跨平台交互与回归达标前保留原生后端。
