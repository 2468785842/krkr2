# 对话框宿主与外部协议

[Core 提示框](../../cpp/core/host/dialog/SimpleDialogs.cpp)和
[WIN32Dialog 插件](../../cpp/plugins/win32dialog/main.cpp)共用
[宿主工厂](../../cpp/core/host/dialog/BuiltinDialogHost.cpp)与
[DialogBackend](../../cpp/core/host/dialog/Win32DialogBackend.h)。
桌面端的 `Platform_windows.cpp`、`Platform_linux.cpp`、`Platform_macos.mm`
和 Android 的 `Platform_android.cpp` 把运行期间的
消息框和输入框转换为模板。游戏仍可用 `Plugins.link("win32dialog.dll")`、`makeTemplate`、
`open()`、`messageBox` 和 `chooseColor`。脚本对象、回调和连续事件钩子由插件维护。

## 选择宿主

| [命令行](desktop-cli.md#win32dialog-宿主) | 行为 |
|---|---|
| `--dialog=auto` | Android 默认用 [Compose](#gpui-和-android)。独立桌面引擎在主线程、SDL 宿主和共享设备就绪时使用 TGUI。无法使用 TGUI 或模板不受支持时，在初始化前选择平台实现。 |
| `--dialog=tgui` | 显式选择启用 [TGUI 构建选项](../guides/building.md) 的桌面路径。模板检查同上，不能与 `--headless` 同用。 |
| `--dialog=native` | 使用[平台原生实现](../reference/plugin-parity.md#win32dialog)，便于对照和兼容特殊控件。 |
| `--dialog=headless` | 使用内存控件，可配合 `--dialog-result=2` 模拟取消。游戏窗口、时钟、音频等沿用各自设置。 |
| `--dialog=stdio` | 游戏使用窗口宿主，模板交给独占 stdin/stdout 的客户端。协议见下文。 |

`--headless` 或宿主抑制模态时使用内存后端。启动诊断、系统文件选择器和系统菜单仍走平台服务。
Core 返回从 0 开始的按钮序号，输入框仅确认时写回文字。插件消息框把序号转换成
`IDOK`、`IDYES` 等 Win32 结果。内存模式中插件消息框按 `MB_DEFBUTTON*` 返回默认按钮，
指定 `--dialog-result` 时直接返回该值。颜色选择器用 RGB 滑块、十进制编辑和预览联动，取消返回 void。

[内存模型](../../cpp/core/host/dialog/Win32DialogMemory.h)按模板维护坐标、样式、编辑文本、
勾选、选择项与滑块范围。模态 `open()` 先调用 `onInit`，仍未关闭时向 `onCommand` 发送一次
`WM_COMMAND`，命令为指定的有符号 32 位整数，默认 `IDOK`。脚本显式 `close(id)` 的结果优先，
包括 `0`。非模态 `open()` 返回 0，存活期间可继续更新控件。C++ 测试可通过 `DispatchInput`
注入类型化事件，覆盖禁用控件、输入长度、回调内读值和关闭。

## 桌面截图保存

[TGUI 适配器](../../cpp/core/host/dialog/Win32DialogTgui.cpp)支持模态和非模态模板。
[控件映射](../../cpp/core/host/dialog/Win32DialogTguiWidgets.h)覆盖普通和默认按钮、单行和多行编辑、
静态文字、位图、复选、单选、分组、单选及多选列表、可编辑及只读组合框、滑块、滚动条、进度条、标签页和基础 ListView。
[模板检查](../../cpp/core/host/dialog/Win32DialogTgui.h)在 `onInit` 前将重复 ID、数字编辑、多列 ListBox、
无数据列表等未覆盖的模板交回原生实现。脚本开始执行后不会换宿主重试。
窗口支持显示、隐藏、激活、移动和调整大小。模板按 8×16 基准单位布局，调整窗口尺寸不会自动重排控件。

- [SDL3 宿主](../../cpp/core/host/sdl3/SdlHost.cpp)优先选中获得焦点的可见游戏窗口作为父窗，
  没有可见游戏窗口时创建独立窗口。窗口按显示比例布局，与游戏共用 GPU 设备，单独认领交换链。
  使用系统明暗主题和引擎默认字体。可通过引擎字体选项选择含中文、日文字符的字体。
- `setItemBitmap` 将 Layer 的顶行优先 RGBA8 上传到预览控件。编辑完成一个 SDL 输入事件后，
  模型先更新文本，再由引擎线程派发 `EN_CHANGE`。回调可校验文件名或禁用保存。
  编辑框按 Enter 触发默认按钮，Esc 或关闭窗口触发 `IDCANCEL`。脚本负责写文件并用
  `close(id)` 决定结果。隐藏整个模态窗口或在回调中关闭父窗口会取消未完成的等待。
- 模态期间不推进游戏帧，保留主窗口关闭与退出请求，隔离键盘、鼠标、触摸和手柄输入。
  退出时先释放控件与字体，再释放子窗口交换链并恢复仍可见的父窗焦点。
- 非模态设置 `modeless = true`，`open()` 返回 0。SDL 按窗口分流事件并复制文本，
  在连续事件钩子内更新控件并派发回调。多个窗口可独立隐藏和重开。控件命令的 `lParam`
  是控件 ID，窗口关闭请求为 0。允许回调内 `close` 或 `finalize`。
- `setScrollInfo(id,pos,min,max,page)` 会按可见页约束位置，`getScrollInfo(id)` 返回同名四字段。
  `insertTab/deleteTab/deleteAllTab/getCurSel/setCurSel` 操作标签，用户切换先发
  `TCN_SELCHANGING`，未否决时再发 `TCN_SELCHANGE`。ListView 单行选择发 `LVN_ITEMCHANGED`。
  插入列、行或标签时 `sendItemMessage` 的第四参为字符串，不能把整数当作结构体地址。
- `selectTab` 显示嵌入页。[属性表](../../cpp/plugins/win32dialog/Win32DialogPropertySheet.h)
  将子页控件映射到同一个宿主，支持延迟初始化、切换验证、应用与取消。
  `openProgress(id)` 可复用现有窗口或打开独立非模态进度窗，进度值为 0 到 100。
  取消只标记 `progressCanceled`，脚本用 `closeProgress()` 收尾。
- Windows 的 [loadResource](../../cpp/plugins/win32dialog/Win32DialogResource.cpp)
  从本地文件只读映射标准或扩展 RT_DIALOG，接受资源名称或整数编号。其他平台没有 PE 资源加载器。
  平台原生适配器的控件支持各异，TGUI 的字体、装饰、控件消息和属性表向导也未完全覆盖 Win32。

Windows 交互回归见[桌面截图保存探针](../../tests/smoke/repros/README.md#桌面截图保存)。
在临时副本中运行[自制场景](../../tests/smoke/repros/fixtures/dialog-tgui/startup.tjs)时，
F2 打开对话框，F3 切换全屏，F4 退出。只接受未占用的简单 `.png` 文件名，保存到副本目录。

## 多选列表、组合框和自绘

[共享模型](../../cpp/core/host/dialog/Win32DialogMemory.h)负责消息返回值和通知顺序。
[TGUI 列表控件](../../cpp/core/host/dialog/Win32DialogTguiLists.h)用相同的行边界绘制和命中测试。

- `LBS_MULTIPLESEL` 单击切换，方向键只移动焦点行。`LBS_EXTENDEDSEL` 支持 Ctrl 增减、Shift 连选。
  `LB_GETCURSEL` 返回焦点行，`LB_GETANCHORINDEX` 返回选区锚点。用 `LB_GETSELCOUNT` 取数量，
  `sendItemMessage(id, LB_GETSELITEMS, max, rows)` 将至多 max 个升序索引写入数组，从下标 0 开始，
  返回实际写入数。它不会清空数组中多余的旧值。支持 `LB_SETSEL`、`LB_SELITEMRANGE`、
  `LB_SELITEMRANGEEX` 和插入、删除、清空后的索引更新。用户选择按 `LBS_NOTIFY` 发送 `LBN_SELCHANGE`。
- `CBS_SIMPLE` 保持列表展开，`CBS_DROPDOWN` 带可编辑输入区，`CBS_DROPDOWNLIST` 只读。
  编辑时先发 `CBN_EDITUPDATE` 再发 `CBN_EDITCHANGE`，两次回调均可读新文字和原选择。
  点击弹出项依次发 `CBN_SELENDOK`、`CBN_CLOSEUP`、`CBN_SELCHANGE`，可编辑区在回调后同步。
  Esc 取消展开，先发 `CBN_SELENDCANCEL` 再发 `CBN_CLOSEUP`。下拉框转移焦点时也会发取消通知。`CB_GETEDITSEL` 与 `CB_SETEDITSEL`
  的起止偏移各占 16 位，单位为 UTF-16 码元。直接设置文字或选择不会伪造用户编辑通知。
- 本仓库为 [WIN32Dialog](../../cpp/plugins/win32dialog/main.cpp) 增加两个可选脚本回调。
  `onMeasureItem(id, info)` 可写 `info.itemHeight`（1 到 255）。固定高度列表、组合框及报表
  ListView 使用 `itemID = -1`，可变高度列表和组合框在插入时逐行测量。
  `onDrawItem(id, info)` 用于自绘按钮、静态文字、列表、组合框、标签页和报表 ListView。
  `info` 包含 `ctlID/ctlType/itemID/itemAction/itemState/itemData/rcItem/itemHeight`。
  修改 `text`、`foreground`、`background` 只改变显示。颜色为 `0xRRGGBB`，-1 沿用默认配色。
  列表与组合框通过 `LB_*` 或 `CB_*` 的 `SETITEMDATA/GETITEMDATA` 保存和读取整数。
  [Windows 适配器](../../cpp/core/host/dialog/Win32DialogBackend_windows.cpp)为自绘列表与组合框
  启用字符串存储，使用 GDI 绘制。TGUI 和 stdio 在发布状态时求值，绘制次数与原生重绘次数可以不同。
  接口不传 HDC、原生指针或任意 GDI 指令。

### 绘制图片、线条和矩形

[脚本绑定](../../cpp/plugins/win32dialog/main.cpp)为每次 `onDrawItem` 提供空数组 `info.commands`。
可以替换整个数组或用 `add` 追加字典。每个坐标相对于当前行或控件的左上角，单位为逻辑像素。
宿主先画背景，按数组顺序叠加操作，再画文字和焦点提示。将 `info.text` 设为空字符串可仅显示图形。

```tjs
function onDrawItem(id, info) {
    info.commands = [
        %[op:"rect", x:2, y:1, width:24, height:18, fill:0xffffff, color:0x225588, stroke:2],
        %[op:"image", x:5, y:4, width:18, height:12, bitmap:global.badge],
        %[op:"line", x1:2, y1:20, x2:25, y2:20, color:0xff6600]
    ];
    return true;
}
```

- `bitmap` 接受 `new WIN32Dialog.Bitmap(layer)` 或有图像的 Layer。读取回调结束时的像素，
  宽高省略时使用源图尺寸。修改源图后可用 `invalidateAll(false)` 请求重绘。
- `line` 包含两个端点。`rect` 由左上角和正宽高定义，右、下边界不包含在内。
  `fill` 填充矩形，`color` 控制线条或内描边，格式为 `0xRRGGBB`，-1 表示省略。
  只给填充色时不画边框，两种颜色均省略时使用黑色描边。`stroke` 默认为 1，可取 1 到 64。
- 每次回调读取前 256 条操作。位置在 -65535 到 65535 之间，宽高在 1 到 65535 之间。
  未知操作、无效尺寸和无法读取的图片会跳过。单张源图或绘制图层上限为 4194304 像素。
- Win32 和 TGUI 复用[绘图实现](../../cpp/core/host/dialog/Win32DialogDrawing.h)，
  按最近邻缩放图片，裁剪不改变采样起点，透明像素采用源覆盖混合。
  脚本示例见[高级控件夹具](../../tests/smoke/repros/fixtures/dialog-advanced/startup.tjs)。

## stdio v1

[传输实现](../../cpp/core/host/launch/DialogChannel.cpp)使用两条专用管道。禁止同时使用
`--rpc=stdio`、`--launcher-events=stdio`、`--headless`、探测或只打印信息的选项。
请将 stderr 单独接到日志或持续读取。外部 UI 可以看到游戏交给控件的文字及预览图，
只在信任该客户端时使用。可以参考 [Tk 客户端](../../tests/smoke/drivers/dialog_client.py)
自定义控件外观和布局。引擎传递控件状态、绘图指令和交互结果，具体样式由客户端实现。

### GPUI 和 Android

[GPUI](../../launcher/desktop/src/dialogs/mod.rs) 调用 [launch_with_dialogs](../../launcher/core/src/run.rs)，
传入 `--dialog=stdio --launcher-events=dialog`。引擎只启动一个读写端，所有输出共用
`session/seq`，输入共用递增的 `request`。握手与普通 stdio 客户端相同。
启动阶段、标题、菜单等放在 `launcher` 事件的 `data` 中。菜单点击通过 `menu_click` 命令提交，
菜单快照自己的会话号放在 `menu.session`，外层仍是对话框协议会话号。

```jsonl
{"v":1,"seq":3,"session":42,"event":"launcher","data":{"event":"started","version":"<version>"}}
{"v":1,"session":42,"request":2,"command":"menu_click","menu":{"session":9,"window":1,"version":3,"id":7}}
```

引擎在没有对话框的帧也会读取菜单命令。模态等待期间拒绝菜单点击，旧菜单和旧对话框代次分别验证。
点击的 `ack` 表示已入队，交付时再次检查脚本对象。退出只有一个外层 `exiting`。
底层 [Rust 客户端](../../launcher/core/src/run/dialogs.rs)维护每个游戏的窗口快照和图像，
GPUI 复用启动器的主题色。独立的 `--launcher-events=stdio` 仍可单独使用，格式不变。

Android 默认使用 [Compose](android-sdl3.md#win32dialog-原生弹窗)。
同一套 [Core 和插件协议处理](../../cpp/core/host/dialog/Win32DialogStdio.cpp)通过
[JNI](../../cpp/core/host/sdl3/android/ActivityDialogs.cpp) 直接传递完整 UTF-8 字节数组。
进程内每次调用有明确消息边界，省去换行和外部进程握手。首条 `create` 给出会话号，
后续快照、图片、命令、应答和关闭与下文一致。生命周期由 Activity 通知，不使用管道空闲心跳。
Android 游戏菜单仍走独立的 JNI 菜单接口。

### 握手

双方每行一条 UTF-8 JSON 对象，换行用 LF。引擎输出含 `v: 1`、`session`、递增的 `seq`
与 `event`；客户端输入含同一 `v` 和 `session`、正整数 `request`（整条连接严格递增）与
`command`。会话号取首次 `hello` 的值。以下为一次握手的字段示例，依次由引擎、客户端、引擎发送。

```jsonl
{"v":1,"session":42,"seq":1,"event":"hello","capabilities":["template","rgba8"]}
{"v":1,"session":42,"request":1,"command":"hello","capabilities":["template","rgba8"]}
{"v":1,"session":42,"seq":2,"event":"ready","request":1}
```

引擎发送 `hello` 后等待客户端握手回复的上限为 15 秒，当前要求两项能力均可用。
终端、普通文件或握手失败时启动返回 2。
打开对话框期间，空闲客户端每 10 秒发送一次 `ping`，无需对话框标识。
正常轮询时连续 60 秒无输入会断开，因输出积压暂停读取期间重置空闲计时。
会话号、版本、请求序号错误或 JSON 损坏会结束连接。正常退出前引擎发送 `exiting`。

### 对话框事件

[外部宿主](../../cpp/core/host/dialog/Win32DialogStdio.cpp)为每个脚本实例分配 `dialog`，
每次打开递增 `generation`。客户端用这两个整数及会话号定位实例，不能将旧窗口的延迟事件发给新窗口。
`onInit` 已经关闭或销毁的窗口不发布。

| 引擎事件 | 数据 |
|---|---|
| `create`、`update` | 完整快照，含标题 `title`、`modeless`、`visible`、`x/y/width/height`、`focus`、`style/exStyle`、`font/pointSize` 和 `items` |
| `image` | `id` 为目标控件，`width/height` 为像素尺寸，`offset` 为解码后的字节偏移，`data` 为标准 Base64。偏移 0 开始新图，按行从上到下，直通 RGBA8 |
| `close` | `result` 为脚本或默认处理确定的返回值。客户应释放此代次及未完成的图像 |
| `ack`、`error` | 携带对应 `request`，分别表示事件已接收处理或被拒绝。回调可在应答之前发出 `close` |

模板采用横向 8、纵向 16 的基准单位转换到逻辑像素。每个控件提供
`id/type/class/text`、`style/exStyle`、`enabled/visible`、`x/y/w/h`、`check`、`list/sel`、
`min/max/pos/page`、`limit/editSelection`。布局和点击位置使用同一 DPI 缩放。外部模板应使用唯一控件 ID。
`tab` 使用 `list/sel`，`listview` 使用 `columns/widths/rows/row`，`progress` 使用
`min/max/pos/progressState`，`topIndex` 为列表顶部索引。外部客户端应处理快照增删控件和
`activate` 请求。Core 消息框和输入框也发布模板，按钮 ID 以该次快照为准。

多选列表提供 `multiple/extended`、`selected`（完整升序数组）、`caret`、`anchor`。
组合框以 `editable` 和 `dropped` 表示能否输入及列表展开状态。自绘控件的 `ownerDraw` 为真，
`draw` 按原始行顺序给出 `text/foreground/background/height/state`，按钮和静态文字只有一项。
每项可带 `commands`，顺序和字段与[脚本绘图](#绘制图片线条和矩形)一致。图像指令以正整数
`resource` 代替 `bitmap`，宽高为目标尺寸。文字和原始数据仍由 `text/list/rows` 保留。
未提供逐行高度时使用 `itemHeight`。客户端不能直接指定绘制结果或通知码。

绘图资源使用同一 `image` 分块事件，另带 `resource`。先发布快照，再传资源，`id` 为首次引用的控件。
客户端按 `(dialog, generation, resource)` 拼接，收齐后重绘所有引用项。内容相同的源图共享资源，
后续快照继续引用时无需重发。资源内容变化时使用新编号。新快照里已无引用或对话框关闭时，
丢弃对应像素和未完成的分块。不带 `resource` 的 `image` 仍用于 `setItemBitmap` 控件预览。

[Tk 示例](../../tests/smoke/drivers/dialog_client.py)只需 Python 标准库和 Tk。
[绘图模块](../../tests/smoke/drivers/dialog_drawing.py)保留 alpha 并按序合成。
[列表与下拉控件](../../tests/smoke/drivers/dialog_rows.py)以累计行高做缩放、绘制、滚动和命中测试，
可编辑组合框的输入区保留原始文字。

### 客户端命令

除 `hello` 和 `ping` 外均须携带 `dialog`、`generation`。事件只传值，不接收脚本、地址或任意 Win32 消息。

| 命令 | 附加字段与规则 |
|---|---|
| `focus` | 焦点转到可见且启用的控件 `id`。列表和组合框按转入、转出派发焦点通知。输入或选择也会更新焦点 |
| `click` | 按钮或带 `SS_NOTIFY` 的静态控件 `id`。未由回调处理的 `IDOK`、`IDCANCEL` 按对应结果关闭 |
| `edit` | 编辑框或可编辑组合框的 `id`、完整 `text` 和可选光标 `caret`。禁止内嵌 NUL，正数 `EM_LIMITTEXT/CB_LIMITTEXT` 按 UTF-16 码元校验 |
| `selectText` | 编辑框或可编辑组合框的 `id/start/end`，范围从 0 到 UTF-16 长度，起点不大于终点。移动光标或拖选不会发文字变更通知 |
| `popup` | 可展开组合框的 `id` 和 `value`，1 展开，0 取消，2 确认当前项并收起 |
| `check` | 复选或单选 `id`、整数 `value` 为 0 或 1 |
| `select` | 单选列表、组合框、标签或 ListView 的 `id` 及索引 `value`。展开中可传 `keepOpen: true` 模拟方向键浏览，普通选择会确认并收起 |
| `select`（多选） | `id`、焦点行 `value`、无重复索引数组 `selected` 及可选 `anchor`（默认焦点行，-1 表示无锚点）。校验整组数据后才替换选择，空数组可清空选择 |
| `scroll` | 滚动条或滑块 `id`、范围内的整数 `value` |
| `resize` | 客户区 `width` 和 `height`，均为 1 到 65535 的整数，回调 `onSize` |
| `cancel` | 派发 `IDCANCEL`。脚本可处理请求或指定结果，默认返回 2。进度窗只标记取消 |

引擎线程先同步控件再回调 TJS。隐藏、禁用、类型不符及过期实例的输入被拒绝。
模态等待会泵 SDL 事件，清除游戏输入，退出或关闭请求保留给宿主处理。非模态更新使用连续事件钩子。
每次最多读取 16 条命令，每个实例排队上限 32 条，超限返回 `error`。单行输入上限 64 KiB，
输出上限 1 MiB。每个实例的绘图资源和待发控件预览合计不超过 16 MiB，每轮最多发 48 KiB 原始图像。

### 慢读与关闭

客户端应持续读取 stdout，在独立的 UI 线程显示窗口。用户等待 5 秒再操作不会导致消息过期。
引擎按顺序续写未完成的 JSON 行，保留已经开始发送的图片分块。积压时暂缓下一块图片，
合并还未发布的控件状态。待写数据达到 1 MiB 时暂停读取新命令，给回调产生的关闭、应答等事件留出空间。
待写缓冲上限为 4 MiB，继续写入会超限时先等待排空。正常退出前也会排空，含 `exiting`。

管道连续 15 秒无法写入任何字节时断开，每次写入有进展都会重新计时。同步等待排空每次最多 30 秒。
客户端提交最后一条完整命令后可以关闭 stdin 并继续读取 stdout。引擎会先处理收到的命令，
其余仍在等待输入的对话框按取消结束。断连或超时时不会重新弹出原生窗口重试保存。
若收到半行后遇到 EOF，应视为传输中断，不能据此推断保存是否执行。

## 验证

```sh
python tests/smoke/drivers/dialog_client.py --engine out/windows/debug/bin/krkr2/krkr2.exe
python tests/smoke/repros/dialog_stdio.py --engine out/windows/debug/bin/krkr2/krkr2.exe
python tests/smoke/repros/dialog_core.py --engine out/windows/debug/bin/krkr2/krkr2.exe --windows
python tests/smoke/repros/dialog_controls.py --engine out/windows/debug/bin/krkr2/krkr2.exe
ctest --test-dir out/windows/debug -R "win32dialog|dialog selection|dialog options|dialog local|launch_cli_smoke|launcher_probe_smoke" --output-on-failure --no-tests=error
```

第一条使用 [Tk 示例](../../tests/smoke/README.md#外部对话框示例)，可查看红蓝预览和编辑文件名。
第二条使用[自制场景](../../tests/unit/data/dialog_host/)验证管道、保存、断开和非模态多实例。
交互测试需要桌面和 GPU，Windows 还可运行[高级控件回归](../../tests/smoke/repros/README.md#高级控件)对比三个宿主。CTest 另有无头脚本、Core 提示框和握手拒绝用例。

Windows 上先将 `KRKR_ENGINE` 设为同一次构建的引擎绝对路径，再运行以下命令。
实窗测试需要交互式桌面。它通过 GPUI 的编辑和按键处理路径提交文件名，验证脚本返回值和保存次数。

```sh
cargo test --locked --manifest-path launcher/Cargo.toml -p launcher-core --test library -- --ignored --test-threads=1
cargo test --locked --manifest-path launcher/Cargo.toml -p krkr-launcher gpui_plugin_preview_edit_save -- --ignored --test-threads=1
```

Android 在仓库根执行 `platforms/android/gradlew -p platforms/android :app:testDebugUnitTest :win32dialog:testDebugUnitTest :app:assembleDebug`。
单测覆盖会话、图片、控件与布局计算。实机可在独立测试目录放入[预览夹具](../../tests/unit/data/dialog_host/startup.tjs)，
在游戏库中打开，编辑文件名、收起键盘并点保存，检查日志中 `DIALOG_RESULT=57 saved=1` 及文件名。
该夹具只记录结果，不写入截图文件。
