# MenuItem
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/visual/window/MenuItemIntf.cpp, cpp/core/visual/window/MenuItemImpl.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 22 个成员：方法 6，属性 15，构造函数 1。

## MenuItem.MenuItem（构造函数）

- 类型：构造函数
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:245`（BEGIN 在 :241）
- 状态：未验证
- 签名（手册）：`MenuItem(window, caption='')`
- 与原版差异：无记录

## MenuItem.add

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:260`（BEGIN 在 :251）
- 状态：未验证
- 签名（手册）：`add(item)`
- 与原版差异：无记录

## MenuItem.fireClick

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:326`（BEGIN 在 :319）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## MenuItem.insert

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:272`（BEGIN 在 :262）
- 状态：未验证
- 签名（手册）：`insert(item, index)`
- 与原版差异：无记录

## MenuItem.onClick

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:317`（BEGIN 在 :305）
- 状态：未验证
- 签名（手册）：`onClick()`
- 与原版差异：无记录

## MenuItem.popup

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:299`（BEGIN 在 :285）
- 状态：未验证
- 签名（手册）：`popup(flags, x, y)`
- 与原版差异：无记录

## MenuItem.remove

- 类型：方法
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:283`（BEGIN 在 :274）
- 状态：未验证
- 签名（手册）：`remove(item)`
- 与原版差异：无记录

## MenuItem.caption

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:350`（BEGIN 在 :342）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.checked

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:368`（BEGIN 在 :360）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.children

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:491`（BEGIN 在 :480）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.enabled

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:386`（BEGIN 在 :378）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.group

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:404`（BEGIN 在 :396）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.HMENU

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemImpl.cpp:420`（BEGIN 在 :410）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.index

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:551`（BEGIN 在 :543）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.keycodeToText

- 类型：属性，static
- 源码：`cpp/core/visual/window/MenuItemImpl.cpp:440`（BEGIN 在 :432）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## MenuItem.parent

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:478`（BEGIN 在 :462）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.radio

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:422`（BEGIN 在 :414）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.root

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:512`（BEGIN 在 :494）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## MenuItem.shortcut

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:442`（BEGIN 在 :434）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.textToKeycode

- 类型：属性，static
- 源码：`cpp/core/visual/window/MenuItemImpl.cpp:430`（BEGIN 在 :422）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## MenuItem.visible

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:460`（BEGIN 在 :452）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## MenuItem.window

- 类型：属性
- 源码：`cpp/core/visual/window/MenuItemIntf.cpp:532`（BEGIN 在 :514）
- 状态：未验证
- 属性（手册）：MenuItemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

