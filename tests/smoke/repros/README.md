# repros

Role: 按 bug 或能力的最小复现；每项只验证一个可观察行为，失败要能指出具体断言。
Lifecycle: 修复并稳定后保留为回归；一旦被 ctest/CI 覆盖，只在此登记、不再单独执行。
Platform: 多数需要显示服务；GPU-only 后端下 Linux 用 Xvfb + Mesa lavapipe 跑（见 `tests.yml`），Windows 探针要交互式桌面。
Needs: 对应平台的 `krkr2`；Windows 探针需要 Pillow 与可交互桌面；Linux 无头/窗口探针需要 Xvfb（GPU 呈现需要 Mesa lavapipe 等可用 Vulkan 设备）。

## 分类

| 类别 | 脚本 |
|---|---|
| Android 启动器语言 | [android_launcher_locale.py](android_launcher_locale.py)（英文系统、竖屏、独立测试安装，需 adb；验证切换语言时各区域刷新且 Activity 保持不变） |
| Android 屏幕安全区 | [window_safe_area.py](window_safe_area.py)（CTest `window-safe-area-runtime`）检查源帧和脚本点击，系统栏与物理触摸见[设备验收](#android-安全区与画幅切换) |
| 外部对话框 | [dialog_stdio.py](dialog_stdio.py) 用 `--engine <ENGINE>` 检查握手、中文/日文编辑、预览颜色、非模态重开、延迟 5.5 秒回复或读图、积压时保存、单向关闭和断连。其中 `launcher` 用例检查启动器事件与插件窗口共用一条连接时的消息顺序。CTest `win32dialog-stdio-handshake` 仅运行无显示依赖的握手检查。 |
| Core 对话框 | [dialog_core.py](dialog_core.py) 用 `--engine <ENGINE>` 验证无头和 stdio 的消息、输入、颜色选择，`--windows` 增测默认 TGUI 与原生窗口。CTest `win32dialog-core-prompts` 使用 `--headless-only`。 |
| 桌面截图保存 | [dialog_tgui.py](dialog_tgui.py) 在 [Windows 交互式桌面](#桌面截图保存)检查 TGUI 的 SDL_GPU 模态窗口和 Win32 原生基线。 |
| 高级控件 | [dialog_advanced.py](dialog_advanced.py) 用[同一夹具](#高级控件)验证 stdio、TGUI 和 Win32 的自绘、列表多选和可编辑组合框。 |
| 非模态对话框 | [dialog_controls.py](dialog_controls.py) 在 [Windows 交互式桌面](#非模态多窗口和控件)对比 TGUI 和 Win32 的通知参数、控件状态、窗口生命周期和游戏输入。 |
| 字体文件替换 | [font_replace_repro.py](font_replace_repro.py)（Windows CTest `font-replace-runtime`；仅修改临时副本，验证同大小原地改写及同时间戳原子替换） |
| GPU 窗口呈现 | [gpu_present.py](gpu_present.py)（单帧与双帧截图对比，可选 `--stress` 测量交换链等待） |
| 窗口重复更新 | [window_update_coalescing.py](window_update_coalescing.py) 用 `--engine <ENGINE>` 对比空更新与 `onPaint` 再次请求更新的合成次数、回调次数和逐帧哈希。 |
| KAG 图片预测 | [kag_prefetch.py](kag_prefetch.py)（CTest 登记为 `kag-prefetch-runtime`，可选 `--benchmark` 计时） |
| 资源加载 | [resource_perf.py](resource_perf.py)（Pillow，六阶段自制场景、预加载回归及日志摘要）、[resource_async.py](resource_async.py)（Pillow，无头批量加载与普通窗口异步交付） |
| 脚本/引擎行为 | `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` |
| 插件与像素 | `imageops_repro`、`layer_alpha`、`windowex_lifetime_repro`、`glyph_clip_repro`、`colored_glyph_repro`、`text_clip_alpha_repro`、`fillcolor_opa_repro` |
| MotionPlayer | [motion_lifetime.py](motion_lifetime.py) 用公开 PSB 复测跨管理器清理、旧模块、共享捕获和 SLA 目标切换。运行 `python tests/smoke/repros/motion_lifetime.py --engine <ENGINE>`，可用 `--output-dir` 指定日志目录。 |
| 混合方法覆盖 | `fixtures/blend-matrix`（配合 `tools/trace/window_parity.py` 做窗口对拍，含颜色填充带） |
| 缩放重采样覆盖 | `fixtures/stretch-matrix`（配合 `tools/trace/window_parity.py`；5 种几何 × 4 种 StretchType，裁剪边缘单列） |
| 转场 SD 覆盖 | `sd_transition_probe.py` + `fixtures/sd-transition`（RPC 逐帧驱动；两次都跑同一 GPU 后端，证据分级见 `core/backend_evidence.py`：有 `[gpu] 接管`/`[text] fast-path` 记 gpu 级、只有 `[text] route=` 路径记录记 software 级（工具标签，仅文字路径诊断），`--require-gpu` 才硬要求接管；已注册 ctest `sd-transition-runtime`） |
| 视频叠加层 | `video_overlay_repro.py` + `fixtures/video-overlay`（`KRKR2_CAPTURE_OVERLAY=1` 截帧含 overlay；素材由 `core/raw_yv12_avi.py` 生成，不需 ffmpeg；窗口门限单列：delta≤80、超阈≤1%、差异限 8px 边界带） |
| SDL3 平台验收 | `sdl_windows_repro` |
| 旧宿主遗留（不用于当前验收） | `focus_repro`、`interaction_repro`、`pointer_repro`、`pointer_windows_repro`、`text_repro`、`video_repro` |

`interaction_smoke.py` 是共享脚手架（准备场景、读事件日志），不是独立用例。
`fixtures/blend-matrix`、`fixtures/dialog-tgui`、`fixtures/dialog-advanced`、`fixtures/dialog-controls`、`fixtures/sd-transition`、`fixtures/window-safe-area` 带 `.gitignore`（兜底 `savedata/`）；工具应先复制到
临时目录再启动引擎（`window_parity.py`/`cli_smoke.py` 已如此），避免引擎在夹具目录写入
`savedata/krkr.console.log` 污染仓库。

## 桌面截图保存

使用 Windows 交互式桌面、Python 3.11+、Pillow 11.2.1+ 和 pywin32。运行时让测试窗口保持前台、无遮挡，逐条执行以下命令。

```powershell
python tests/smoke/repros/dialog_tgui.py --engine out/windows/debug/bin/krkr2/krkr2.exe
python tests/smoke/repros/dialog_tgui.py --engine out/windows/debug/bin/krkr2/krkr2.exe --dialog=native
```

首条使用桌面默认宿主并断言窗口由 TGUI 创建，第二条使用 Win32 原生对话框。探针把[自制夹具](fixtures/dialog-tgui/startup.tjs)
复制到 `out/dialog-tgui/` 下的独立目录，仅向自己启动的窗口发送 Win32 消息。每轮验证模态归属、父窗禁用与焦点恢复，
按当前 DPI 下的客户区尺寸检查红蓝预览。窗口和全屏模式各打开五次，覆盖点击保存、文件名中间连续插字后按 Enter、
点击取消、Esc 和 `WM_CLOSE`。确认返回 57，取消返回 2。只有确认才由 TJS 保存 180×80 的 PNG，逐像素检查左红右蓝。
每次运行保留 `engine.log`、对话框客户区图像和 `game/` 下的 PNG。用 `window-enter-edited.png` 核对中日文编辑结果的显示。

中文与日文通过 `WM_CHAR` 提交。验证真实输入法组合、候选窗和跨屏缩放时，单独拷贝夹具到空目录启动。
按 F2 打开对话框，输入未使用的 `.png` 文件名，检查候选窗定位、回车选词和最终保存。按 F3 切换全屏，F4 退出。

## 非模态多窗口和控件

使用 Windows 交互式桌面和 Python 3.11+，逐条执行。运行时让测试窗口保持前台。

```powershell
python tests/smoke/repros/dialog_controls.py --engine out/windows/debug/bin/krkr2/krkr2.exe
python tests/smoke/repros/dialog_controls.py --engine out/windows/debug/bin/krkr2/krkr2.exe --dialog=native
```

[双窗口夹具](fixtures/dialog-controls/startup.tjs)在游戏启动时打开非模态窗口 A，在 A 的按钮回调里打开 B。
探针仅向测试进程的窗口投递 Win32 消息，日志保存在 `out/dialog-controls/` 的独立子目录。
首条命令验证默认 TGUI，第二条验证 Win32。两者都检查以下行为。

- `open()` 返回 0，窗口仍有效。单选、复选、单行和多行编辑、列表及下拉框在 `WM_COMMAND` 内可读到新值。
  检查消息、控件 ID、通知码和 `lParam`，初始化时读取进度条位置。
- 在水平滑块右侧点击会收到 `WM_HSCROLL`，`TBM_GETPOS` 返回增大且未越界的位置。
  原生控件按页前进，TGUI 按点击位置定位。
- B 隐藏后仍有效。游戏窗口接收 F3 并恢复 B，同时能读到 A 的独立文本。
  关闭 B 后用同一脚本实例重新打开，在按钮回调中 `finalize()`，确认窗口销毁且共享 GPU 设备只销毁一次。

启用 `-DKRKR2_ENABLE_UI_TEST_DRIVER=ON` 构建时，可运行
`python tests/smoke/repros/dialog_controls.py --engine <ENGINE> --sdl-driver`。
该模式在带 GPU 的桌面上打开实际 TGUI 窗口，使用[隔离夹具的 SDL 驱动](../drivers/SdlDialogContractDriver.cpp)
按窗口投递鼠标、文本、焦点和按键事件。它检查相同的控件回调与生命周期，不验证系统前台、原生输入法和窗口遮挡。

使用 `python tests/smoke/repros/dialog_stdio.py --engine <ENGINE>` 运行包含 `controls` 的管道回归。
它复用同一夹具，对照回调参数与 `create`、`update` 控件状态，验证禁用和越界输入被拒绝、
回调中创建第二个实例、关闭后重开及旧代次命令被拒绝。管道模式仍需带显示服务的窗口宿主。
其中 `pages` 使用[属性页夹具](../../unit/data/dialog_property_sheet/startup.tjs)检查重名控件隔离、
初始页选择、切换否决、初始化期间取消和嵌入页显示。对应无头测试为 `win32dialog-property-sheet`。

只验证脚本调用和内存宿主时，在启用测试的构建目录运行以下命令。

```powershell
ctest --test-dir out/windows/debug -R win32dialog-controls-api --output-on-failure --no-tests=error
```

[无头夹具](../../unit/data/dialog_host_controls/startup.tjs)检查选项卡增删和选中、滚动条范围与页大小、
列表视图插入删除，以及独立和嵌入进度条的打开、取消、重置和关闭。全部断言通过后输出 `DIALOG_API_PASS`。

## 高级控件

```sh
python tests/smoke/repros/dialog_advanced.py --engine <ENGINE>
python tests/smoke/repros/dialog_advanced.py --engine <ENGINE> --native
python tests/smoke/repros/dialog_advanced.py --engine <ENGINE> --sdl-driver
```

[高级控件夹具](fixtures/dialog-advanced/startup.tjs)在副本中启动一个非模态窗口。
三条路径都检查行高、整数行数据、选中集合、焦点行、锚点、中日文输入和选项确认，
并确认自绘标题未覆盖脚本读取的原文。日志与临时副本存放在 `out/dialog-advanced/`。

- 默认使用 stdio，检查样式、行高、颜色、下拉状态、UTF-16 选区和非法事件拒绝。
  六类控件共用一张图片，探针逐字节检查两块 RGBA 数据，确认图片变化后资源编号更新。
- `--native` 在 Windows 上只操作测试进程的原生控件。
- `--sdl-driver` 需要 `KRKR2_ENABLE_UI_TEST_DRIVER=ON`。通过 SDL 事件队列操作真实 TGUI 控件，
  补验 Shift 连选、Ctrl 移动焦点、空格切换、Esc 取消、方向键浏览和 Enter 确认。
  Windows 交互桌面可追加 `--check-pixels`，仅在测试进程的客户端位于前台且无遮挡时，
  检查六类控件的矩形描边、线条和图片左右色块，并验证更新后的颜色。

纯模型消息测试与 Windows 控件测试由 [win32dialog_tests](../../unit/plugins/win32dialog/) 注册。
独立检查 Tk 示例可用 `python -m unittest discover -s tests/python/smoke -p "test_dialog_client.py" -v`，
需要 Tk 能连接桌面显示服务。

## Android 安全区与画幅切换

将 [startup.tjs](fixtures/window-safe-area/startup.tjs) 单独复制到设备上的空目录，从 Android 启动器打开。
在手势和三键导航下分别测试两个横屏方向，记录系统版本、机型、导航模式、截图和 `[SafeArea]` 日志。

1. 首帧为 1280×720，四条白边应连续完整。点击四角橙块，只有对应方块变绿。正常等比黑边允许存在，
   点黑边不应触发方块。
2. 点中央蓝块切到 960×720。检查白边和四角全部重置，右侧无上一画幅残留。再点蓝块应恢复 1280×720。
3. 在两种画幅下分别试切后台再返回、滑出系统栏再等其隐藏。在悬浮菜单的虚拟键盘或硬件键盘上，
   用 F2 切换输入法，用 F3 打开游戏弹窗并确认关闭。
   每轮再次点四角，核对位置和 `click` 日志，确认安全区随遮挡恢复。

自动回归通过 RPC 在图层坐标点击并读回引擎源帧。它不覆盖 Android 导航栏、刘海或实际输入分发。

## 后端不可用时的判据降级

有些用例要证明"这条 GPU 分支真的跑了"，判据是引擎日志里的 `[gpu] 接管 <方法名>`。
Linux CI 的构建往往没有可用 GPU 路径，这类行永远不会出现——如果不分级，用例会
**因为环境**失败而不是因为缺陷失败（t44 的问题）。

统一规则（实现见 [backend_evidence.py](../core/backend_evidence.py)）：

| 证据级别 | 判据 | 能声称什么 |
|---|---|---|
| `gpu` | 日志出现 `[gpu] 接管 <方法名>`，或文字快速路径命中计数 `[text] fast-path` | 该算子确实由 GPU 接管；像素比对覆盖了 GPU 分支 |
| `software` | 日志出现引擎的 `[text] route=… reason=…`（t30 起）的路径记录 | 只能说明引擎自己记录了文字路径选择；当前没有 software 渲染后端，**不能**声称 GPU 分支自证 |
| 无 | 两类都没有 | 判失败——这才是要防的"两侧都没画" |

降级不等于关掉检查：像素判据（`max_delta<=1` 且超阈 0，或夹具自带的逐列/逐带判据）
在任何级别下都照跑；降级只影响"能声称覆盖了哪条分支"。有证据的每一侧都必须通过像素
判据，不允许被另一侧的通过掩盖；`--require-gpu` / `--require-takeover` 留给确定有 GPU
的 CI，把 `gpu` 级恢复成硬门。

## 已被 ctest 或 CI 覆盖

只登记，不删除；不要在本目录重复实现判定。

| 脚本 | 覆盖位置 |
|---|---|
| `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` | ctest（`KRKR2_ENABLE_SCRIPT_SMOKE`），CI 三平台实跑 |
| `imageops_repro`（Linux，单一 `hardware` 配置，Mesa lavapipe 步骤）、`sdl_windows_repro`（Windows） | CI `tests.yml` 直接调用 |
| `windowex_lifetime_repro`、`layer_alpha` | 默认 ctest / `KRKR2_ENABLE_PSBFILE_SMOKE` |
| `glyph_clip_repro` | 默认 ctest `glyph-clip-runtime`（同一字形裁剪/不裁剪两行逐列比对） |
| `colored_glyph_repro` | 默认 ctest `colored-glyph-runtime`（彩色字形在 ltAlpha/ltAddAlpha/ltOpaque 三种 DrawFace 上的 GPU 合成与接管日志） |
| `fillcolor_opa_repro` | 默认 ctest `fillcolor-opa-runtime`（不透明图层 colorRect 的 opa 取值与可复现性） |
| `text_clip_alpha_repro` | 默认 ctest `text-clip-alpha-runtime`（alpha 图层文字路径：合成帧里裁剪行/参考行逐列比对） |
| `render_postprocess_repro.py` | 默认 ctest `render-postprocess-runtime`（等尺寸、放大、插帧、硬切与统计） |
| `menu_item_repro.py` + `fixtures/menu-item` | 默认 ctest `menu-item-runtime`（菜单树、窗口切换与启动器点击） |

未覆盖且仍需要人工执行的：`focus_repro`、`interaction_repro`、`pointer_*`、`text_repro`、`video_repro`。
