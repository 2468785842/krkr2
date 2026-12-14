# 插件加载

本文件依据引擎源码与实测。实测方式：`krkr2 --headless --script-backend=tjs2`，脚本里调用 `Plugins.link`，
结果取日志里的 `Loading Plugin: <名字> Success/Failed`。

## 最重要的区别

**krkr2 的内建插件不使用原版的 DLL 导出约定。** 它们是和引擎一起编译的静态代码，通过 ncbind 的
自动注册机制登记，`Plugins.link` 只是在启动时触发的登记里按名字查找。

依据：

- `cpp/plugins/CMakeLists.txt:4` 用 `add_library(... STATIC)`，没有任何插件被编成动态库。
- 原版的插件接口（`iTVPFunctionExporter`、`V2Link`、`V2Unlink`）在 `cpp/core/plugin/PluginImpl.h:20-84`
  整段位于 `#if 0` 之内，不参与编译。
- 整个仓库里加载动态库的只有 `dsound.dll`、`dinput.dll`、`d3d9.dll` 三个系统库，没有加载插件的代码。

所以**不能把一个外部的 `.dll` 或 `.so` 插件放进游戏目录来扩展 krkr2**。要加功能，只能在 `cpp/plugins/`
里加源码并重新编译引擎。

## `Plugins.link` 的流程

依据：`cpp/core/plugin/PluginImpl.cpp:92-157`、`cpp/core/plugin/ncbind.cpp:12-29`。

1. 脚本调用 `Plugins.link("xxx.dll")`。
2. `TVPGetPluginModuleId` 把名字规范化成 `xxx.dll`（规则见下一节）。
3. `ncbAutoRegister::LoadModule` 用规范化后的名字在内建模块表里查找。
   - 已登记过：直接返回成功。
   - 找到：依次调用该模块登记的回调（`PreRegist`、`ClassRegist`、`PostRegist` 三组），加入已登记集合，返回成功。
   - 没找到：返回失败。

**加载失败不会抛异常。** `TVPLoadPlugin` 只写一条日志 `Loading Plugin: xxx Failed`，脚本继续执行。
所以不能靠"脚本没报错"判断插件已生效，要看日志，或者检查插件提供的类或方法是否存在。

实测：`Plugins.link("nosuchplugin.dll")` 正常返回，日志为 `Failed`。

## 模块名的规范化规则

依据：`cpp/core/plugin/PluginImpl.cpp:56-89`。实测结果：

| 脚本里写的名字 | 规范化结果 | 能否加载 |
|---|---|---|
| `fstat` | `fstat.dll` | 成功 |
| `fstat.dll` | `fstat.dll` | 成功 |
| `FSTAT.DLL` | `fstat.dll` | 成功 |
| `fstat.tpm` | `fstat.dll` | 成功 |
| `fstat.dll.so` | `fstat.dll.so.dll` | **失败** |
| `libfstat.dll.so` | `fstat.dll.so.dll` | **失败** |
| `libfstat.so` | `fstat.so.dll` | **失败** |

规则按顺序是：

1. 取存储名部分并转成小写。
2. 如果以 `.tpm` 或 `.dll` 结尾，去掉它。**只去掉一个。** `.so` 不在列表里。
3. 如果以 `lib` 开头且长度大于 3，去掉 `lib`。
4. 末尾补上 `.dll`。

`fstat.dll.so` 不以 `.tpm` 或 `.dll` 结尾，所以什么都不去掉，直接补成 `fstat.dll.so.dll`。

**内建模块的名字永远是 `xxx.dll`。** 脚本里统一写 `xxx.dll` 最稳妥。

`docs/engine-concepts.md` 写的是 `TVPGetPluginModuleId()` 会把 `fstat`、`FSTAT.DLL`、`libfstat.so`、`fstat.dll.so`
归一成同一个 id。其中 `fstat.dll.so` 这一项与源码和实测都不符，见 [krkr2-divergences 说明](#与文档不一致的地方)。

## 启动时的自动加载

依据：`cpp/core/plugin/PluginImpl.cpp:147-188`。

- 启动时 `TVPLoadInternalPlugins` 先调用 `ncbAutoRegister::AllRegist()`，把所有内建模块**登记到表里但不执行**。
  之后立即执行 `xp3filter.dll` 的登记。
- 然后它把每个内建模块登记成一个虚拟存储条目 `<项目目录>plugin/<模块名>`，这样 KAG 的
  `CanLoadPlugin("xxx.dll")` 能通过。实测 `Storages.isExistentStorage("plugin/fstat.dll")` 为真，
  `plugin/nosuch.dll` 为假。虚拟条目没有内容，不能打开。
- `tvpLoadPlugins` 接着在**项目目录**（`TVPNativeProjectDir`，不是可执行文件所在目录）及其 `system/`、`plugin/`
  三个位置搜索 `*.tpm` 文件，按文件名排序加载。
  由于没有加载动态库的代码，这一步在当前实现里找不到可以加载的东西，日志里会出现
  `Failed to list directory: .../system` 和 `.../plugin`。

## `Plugins` 类的成员

由 `cpp/core/plugin/PluginImpl.cpp:302-365` 注册，实测可用：

| 成员 | 行为 |
|---|---|
| `Plugins.link(name)` | 加载模块，见上文。失败不抛异常 |
| `Plugins.unlink(name)` | 实测返回 1，**但不做任何事**：`TVPUnloadPlugin` 是空实现（`PluginImpl.cpp:102-105`） |
| `Plugins.getList()` | 返回已登记模块名的数组，小写。实测初始只有 `xp3filter.dll` |

注意 `getList` 返回的是**已登记**的模块，不是全部内建模块。没有 `link` 过的模块不会出现在里面。

## 与文档不一致的地方

`docs/engine-concepts.md`「插件」一节有两处与源码不符：

1. 它说 `libfstat.so`、`fstat.dll.so` 都会被归一成 `fstat` 的 id。实测两者都加载失败，
   规范化结果分别是 `fstat.so.dll` 和 `fstat.dll.so.dll`。
2. 它说 Android 的物理产物带 `lib` 前缀、名为 `xxx.dll.so`。当前仓库里插件都是静态编译的，没有这样的产物。

本文件以源码和实测为准。
