# MenuItem
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/window/MenuItemImpl.cpp, cpp/core/visual/window/MenuItemIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 22 个成员：方法 6，属性 15，构造函数 1。

## MenuItem.MenuItem（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:228`（BEGIN 在 :224）
- 状态：未验证
- 签名（手册）：`MenuItem(window, caption='')`
- 与原版差异：无记录

## MenuItem.add

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:243`（BEGIN 在 :234）
- 状态：已实现
- 签名（手册）：`add(item)`
- 与原版差异：见下方 overrides

## MenuItem.fireClick

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:311`（BEGIN 在 :304）
- 状态：已实现
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：见下方 overrides

## MenuItem.insert

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:255`（BEGIN 在 :245）
- 状态：已实现
- 签名（手册）：`insert(item, index)`
- 与原版差异：见下方 overrides

## MenuItem.onClick

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:302`（BEGIN 在 :288）
- 状态：未验证
- 签名（手册）：`onClick()`
- 与原版差异：无记录

## MenuItem.popup

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:282`（BEGIN 在 :268）
- 状态：部分实现
- 签名（手册）：`popup(flags, x, y)`
- 与原版差异：见下方 overrides

## MenuItem.remove

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:266`（BEGIN 在 :257）
- 状态：已实现
- 签名（手册）：`remove(item)`
- 与原版差异：见下方 overrides

## MenuItem.caption

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:335`（BEGIN 在 :327）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.checked

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:353`（BEGIN 在 :345）
- 状态：已实现
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：见下方 overrides

## MenuItem.children

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:476`（BEGIN 在 :465）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.enabled

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:371`（BEGIN 在 :363）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.group

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:389`（BEGIN 在 :381）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.HMENU

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemImpl.cpp:427`（BEGIN 在 :417）
- 状态：未实现
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：见下方 overrides

## MenuItem.index

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:536`（BEGIN 在 :528）
- 状态：已实现
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：见下方 overrides

## MenuItem.keycodeToText

- 类型：属性，static
- 源码：`cpp/core/visual/window/MenuItemImpl.cpp:447`（BEGIN 在 :439）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## MenuItem.parent

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:463`（BEGIN 在 :447）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.radio

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:407`（BEGIN 在 :399）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.root

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:497`（BEGIN 在 :479）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.shortcut

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:427`（BEGIN 在 :419）
- 状态：部分实现
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：见下方 overrides

## MenuItem.textToKeycode

- 类型：属性，static
- 源码：`cpp/core/visual/window/MenuItemImpl.cpp:437`（BEGIN 在 :429）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## MenuItem.visible

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:445`（BEGIN 在 :437）
- 状态：已实现
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：见下方 overrides

## MenuItem.window

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:517`（BEGIN 在 :499）
- 状态：已实现
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：见下方 overrides

---

## 人工补充（来自 overrides/MenuItem.md，原样附加）

# MenuItem 的人工补充

源码见 `cpp/core/visual/window/MenuItemImpl.cpp`、`MenuItemIntf.cpp`、`WindowIntf.cpp`
及 `cpp/core/host/sdl3/MenuBridge.cpp`。自制脚本为
`tests/smoke/repros/fixtures/menu-item/startup.tjs`，由 CTest 的
`menu-item-runtime` 分别经无头脚本和窗口启动器通道检查。

## add

状态：已实现
- 重复追加同一子项不改变顺序。移动到另一个父项时先解除原父子关系。
  禁止挂入窗口根菜单、失效项或构造父子循环。

## insert

状态：已实现
- 接受从零到子项数的索引，末端表示追加。已有子项可在同一父项内移动。

## remove

状态：已实现
- 解除直接子项的父子关系，保留子树。移除非直接子项会抛出异常。
  显式 `invalidate` 子项也会从父菜单移除，销毁父项则递归失效子项。

## index

状态：已实现
- 以零为起点，赋值后重新排列同级子项并刷新 `children`。有父项时拒绝越界索引。

## window

状态：已实现
- 从当前菜单根获取所属脚本窗口。不同窗口拥有独立菜单树，脱离窗口的子树返回 `null`。

## checked

状态：已实现
- 同父项、同 `group` 且 `radio` 为真的子项互斥。勾选、改组、开启单选和挂入
  已选中的子项都会维护该约束。点击后是否改变勾选状态由脚本决定。

## visible

状态：已实现
- 设置 `Window.menu.visible = false` 保留菜单树。Android 悬浮球和桌面启动器的独立面板
  仍可展示、点击可用的可见子项。隐藏子菜单会隐藏其整棵子树。
  见 `MenuBridge.cpp` 的 `Poll`、`MenuItemImpl.cpp` 的 `IsSelectable` 和 `menu-item-runtime`。

## shortcut

状态：部分实现
- 支持大小写不敏感的字母、数字、F1 至 F24、方向键及其他常用虚拟键，
  可组合 Ctrl、Shift、Alt。空串、未知键或重复修饰键会清除绑定。
  当前窗口按菜单顺序选择首个可见、可用的叶子项，命中后消费对应按键事件。
- 可用键名以 `CreateShortCutKeyCodeTable` 为准，尚未按各平台键盘布局枚举全部键名。

## fireClick

状态：已实现
- 保持同步脚本调用。禁用的菜单或祖先、已脱离窗口的菜单不触发回调。
  主机界面提交的点击还会检查窗口、菜单版本、可见性、分隔线与子项，
  通过输入事件队列触发 `onClick`。

## popup

状态：部分实现
- 沿用宿主原生弹窗，支持现有脚本的 `win.menu.popup(0, 0, 0)` 用法。
  `TrackPopup` 尚未完整处理 Win32 定位参数和命令返回值。

## HMENU

状态：未实现
- `GetMenuItemHandleForPlugin` 返回空指针，脚本读取为整数 0。
  快照中的菜单 ID 仅用于引擎事件投递。

