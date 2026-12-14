# 原生接口：ncbind

在 krkr2 里写插件，就是把 C++ 的类、方法、属性用 ncbind 的宏登记到 TJS 的全局对象上。
本文的依据是 `cpp/core/plugin/ncbind.hpp` 的宏定义和 `cpp/plugins/` 里的实际用法。

## 最小结构

每个插件源文件的开头写模块名，这是 `Plugins.link` 使用的名字（见 [loading.md](loading.md)）：

```cpp
#include "ncbind.hpp"

#define NCB_MODULE_NAME TJS_W("myplugin.dll")
```

然后把要暴露的内容用宏登记。下面是 `fstat.dll` 的实际写法（`cpp/plugins/fstat/main.cpp`）：

```cpp
NCB_REGISTER_CLASS(TemporaryFiles) {
    Constructor();
    NCB_METHOD(entry);
    NCB_METHOD(entryFolder);
}
```

这段代码声明了一个脚本可见的类 `TemporaryFiles`，可以 `new`，有两个方法。

## 登记类及其成员

在一个 `NCB_REGISTER_CLASS(类名) { ... }` 块里可以用下面的宏（定义在 `ncbind.hpp:2180-2276`）：

| 宏 | 作用 |
|---|---|
| `Constructor(参数类型列表)` | 登记构造函数。括号里写 C++ 的成员函数参数类型，如 `Constructor(TypeWrap<void (Class::*)(int, ttstr)>())` |
| `NCB_METHOD(方法名)` | 登记成员方法，脚本里的名字与 C++ 的名字相同 |
| `NCB_METHOD_DIFFER(脚本名, C++名)` | 登记成员方法，并指定脚本里的名字 |
| `NCB_PROPERTY(名, get, set)` | 登记可读写的属性 |
| `NCB_PROPERTY_RO(名, get)` | 登记只读属性 |

类的名字与 C++ 类名不同时，用 `NCB_REGISTER_CLASS_DIFFER(C++类名, 脚本类名)`。

**`NCB_METHOD` 的参数类型靠重载推导**，所以被登记的 C++ 方法如果重载，必须能唯一确定，
否则要用 `NCB_METHOD_RAW_CALLBACK` 自己写参数转换。`cpp/plugins/` 里有 47 处使用了它。

## 往已有的类上添加成员

有两种做法，区别在于添加的是一个函数，还是一整组成员。

**添加单个函数**：用 `NCB_ATTACH_FUNCTION`（`ncbind.hpp:2369`）。参数顺序是
`(脚本里的名字, 附加到哪个类, C++ 函数)`。

```cpp
NCB_ATTACH_FUNCTION(shrinkCopy, Layer, LayerShrinkCopy);
```

`cpp/plugins/shrinkCopy.cpp:602-603` 用这种方式给 `Layer` 加了 `shrinkCopy` 和 `shrinkCopyFast`。
实测 `typeof Layer.shrinkCopy` 为 `"Object"`，脚本里调用是 `obj.shrinkCopy(...)`。

**添加一组成员**：用 `NCB_ATTACH_CLASS(标签, 类名) { ... }`（`ncbind.hpp`，仓库里用了 14 处）。
块里用 `NCB_METHOD`、`RawCallback` 等登记成员，可以用 `TJS_STATICMEMBER` 标成静态成员。

```cpp
NCB_ATTACH_CLASS(DictAdd, Dictionary) {
    RawCallback("saveStruct2", &DictAdd::saveStruct2, TJS_STATICMEMBER);
    RawCallback("toStructString", &DictAdd::toStructString, TJS_STATICMEMBER);
}
```

**注意静态成员挂在类上，不在实例上。** `saveStruct.dll`（`cpp/plugins/saveStruct.cpp:310-367`）就是这样登记的。
实测 `Dictionary.saveStruct` 是对象，而 `var d = %[]; d.saveStruct` 是 `undefined`。
调用时要写 `Dictionary.saveStruct(...)`，不能写 `d.saveStruct(...)`。原因见 `tjs-semantics` 技能里
"字典对象创建后没有方法"一节。

## 从已有的原生类派生脚本类

`NCB_SUBCLASS(脚本类名, C++类)`（`ncbind.hpp:2294`）声明一个脚本可见的类，
它继承自某个原生类，可以 `new`，并在 C++ 侧持有该原生类的实例。

- `layerExDraw.dll` 用它定义了 `GdipWrapper`、`Path`、`FontInfo` 等。
- `motionplayer.dll` 用它定义了十几个类，是仓库里最大的一个 ncbind 用户。

登记时机由 `NCB_REGISTER_SUBCLASS_DELAY` 控制，用于目标类在别的模块里、加载顺序不确定的情况。

## 登记回调

模块被 `Plugins.link` 时，ncbind 按固定顺序执行该模块登记的回调
（`ncbind.hpp:2390-2393`，调度在 `ncbind.cpp:12-29`）：

| 宏 | 何时执行 | 典型用途 |
|---|---|---|
| `NCB_PRE_REGIST_CALLBACK(f)` | 登记类和函数之前 | 先加载依赖的模块 |
| `NCB_POST_REGIST_CALLBACK(f)` | 登记完成之后 | 取得其他类的引用、执行初始化脚本 |
| `NCB_PRE_UNREGIST_CALLBACK(f)` | 卸载、注销之前 | 释放持有的对象 |
| `NCB_POST_UNREGIST_CALLBACK(f)` | 卸载、注销之后 | 清理 |

实测例子：

- `emoteplayer.dll` 的全部内容就是一个 `NCB_PRE_REGIST_CALLBACK`，它只做一件事：
  加载 `motionplayer.dll`。所以 `Plugins.link("emoteplayer.dll")` 实际提供的是 motionplayer 的功能。
- `fstat.dll` 在 `NCB_POST_REGIST_CALLBACK` 里用 `TVPExecuteExpression(TJS_W("Date"), ...)` 取得 `Date` 类，
  因为登记类的时候 `Date` 还不一定可用。

**只登记回调、不登记任何类或函数的模块也能加载成功**，例如 `dirlist.dll`、`lzfs.dll`、`varfile.dll`。
这类插件的功能是在回调里通过脚本或 C++ 直接实现的。

## 注册发生的时间

内建插件的登记分两步（见 [loading.md](loading.md)）：

1. 程序启动时，所有 `NCB_*` 宏产生的静态对象被收集到一张表里，**不执行**。
2. 脚本调用 `Plugins.link("xxx.dll")` 时，才执行该模块的回调。

所以插件代码不能依赖"启动时就已初始化"，需要在回调里完成初始化。

## 与原版插件的兼容性

| 原版约定 | krkr2 是否兼容 | 依据 |
|---|---|---|
| 导出 `V2Link(iTVPFunctionExporter*)` 和 `V2Unlink()` | **不兼容**。接口整段在 `#if 0` 里，引擎不加载动态库 | `cpp/core/plugin/PluginImpl.h:20-84` |
| 通过 `TVPGetFunctionExporter` 取得引擎函数 | **不兼容**，同上 | 同上 |
| 用 ncbind 的宏登记类、方法、属性 | **兼容**。宏在 `cpp/core/plugin/ncbind.hpp`，用法与原版一致 | `ncbind.hpp`；`cpp/plugins/` 里的实际用法 |
| 用 `NCB_ATTACH_FUNCTION` 或 `NCB_ATTACH_CLASS` 给已有类加成员 | **兼容** | 同上 |
| 把插件编成 `.dll` / `.so` / `.tpm` 放进游戏目录 | **不支持**。插件必须编进引擎 | `cpp/plugins/CMakeLists.txt:4`（`STATIC`） |

因此，原版插件的**源码**在多数情况下可以移植：保留 ncbind 的登记部分，去掉 `V2Link`/`V2Unlink`，
把文件加进 `cpp/plugins/CMakeLists.txt`。移植时注意下面两点：

- **静态库必须整体链接。** `krkr2plugin_impl` 以 `WHOLE_ARCHIVE` 的方式链入引擎
  （`cpp/plugins/CMakeLists.txt:86`）。登记靠的是静态对象，普通链接会把没人引用的目标文件丢掉，插件就不会被登记。
- **新文件要加进 `cpp/plugins/CMakeLists.txt` 的 `target_sources` 列表**，否则不会被编译。

## 改完之后怎么确认

1. 重新构建引擎。
2. 写一个只含 `AfterStartup.tjs` 的探针目录，内容为：
   ```tjs
   Plugins.link("myplugin.dll");
   Debug.message("S MyClass=" + typeof global.MyClass);
   ```
3. 用无头模式运行，在日志里找 `Loading Plugin: myplugin.dll Success` 和 `S MyClass=`。
   - 显示 `Failed`：模块没有被编译进来，或者模块名与 `NCB_MODULE_NAME` 不一致。
   - 显示 `Success` 但 `MyClass=undefined`：登记没有执行，检查 `NCB_REGISTER_CLASS` 是否在文件作用域、
     是否用到了尚未加载的依赖。
