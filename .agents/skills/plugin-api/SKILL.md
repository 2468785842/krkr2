---
name: plugin-api
description: 在 krkr2 里新增或移植内建插件（cpp/plugins）、用 ncbind 把 C++ 类和函数登记给 TJS、排查 Plugins.link 加载失败，或确认某个插件名在 krkr2 里是否可用时使用。说明 krkr2 的插件是静态编译的，与原版的 DLL 插件约定不兼容。
---

# 插件接口

krkr2 的内建插件和引擎编译在一起，用 ncbind 的宏登记到 TJS。它**不使用**原版的 `V2Link`/`V2Unlink` 约定，
也不能加载外部的 `.dll`、`.so`、`.tpm`。

## 最关键规则

1. **插件是静态代码，不是动态库。** 要加功能，在 `cpp/plugins/` 加源码并重新编译引擎。把外部插件文件放进游戏目录没有用。
2. **`Plugins.link` 失败不抛异常。** 它只写一条日志 `Loading Plugin: xxx Failed`。判断插件是否生效要看日志，或检查它提供的类是否存在。
3. **模块名统一写成 `xxx.dll`。** 其他写法有的能被规范化，有的不能，例如 `fstat.dll.so` 会失败。
4. **新文件要加进 `cpp/plugins/CMakeLists.txt` 的源文件列表**，否则不会被编译。
5. **登记靠静态对象，插件库必须整体链接。** 引擎已经用 `WHOLE_ARCHIVE` 链入插件库，不要改。
6. **登记分两步：启动时收集，`Plugins.link` 时执行。** 插件的初始化要写在登记回调里，不能依赖启动时就已就绪。
7. **用 `TJS_STATICMEMBER` 登记的成员挂在类上，不在实例上。** 调用时写 `Dictionary.saveStruct(...)`，不是 `d.saveStruct(...)`。

## 按需读取

- [plugins.md](plugins.md)：查某个插件名在 krkr2 里是否存在、由哪个源文件提供、提供哪些类或函数时读。也列出了没有编入和没有内容的模块。
- [loading.md](loading.md)：排查 `Plugins.link` 的行为时读。包含加载流程、模块名的规范化规则、启动时的自动加载，以及与 `docs/engine-concepts.md` 不一致的两处。
- [native-interface.md](native-interface.md)：写或移植插件时读。包含 `NCB_REGISTER_CLASS`、`NCB_ATTACH_FUNCTION`、`NCB_ATTACH_CLASS`、`NCB_SUBCLASS` 的用法，四个登记回调，以及与原版插件的逐项兼容性。

## 写一个插件的最小步骤

1. 新建 `cpp/plugins/myplugin.cpp`，开头写：
   ```cpp
   #include "ncbind.hpp"
   #define NCB_MODULE_NAME TJS_W("myplugin.dll")
   ```
2. 用 `NCB_REGISTER_CLASS(类名) { Constructor(); NCB_METHOD(方法); }` 登记类，或者用
   `NCB_ATTACH_FUNCTION(脚本名, 已有的类, C++函数)` 往已有的类上加方法。
3. 把文件名加进 `cpp/plugins/CMakeLists.txt` 的 `target_sources` 列表。
4. 重新构建引擎。
5. 在一个只含 `AfterStartup.tjs` 的目录里写 `Plugins.link("myplugin.dll");` 和
   `Debug.message("S MyClass=" + typeof global.MyClass);`，用无头模式运行，在日志里找
   `Loading Plugin: myplugin.dll Success` 和 `S MyClass=`。

详细的宏用法和回调顺序见 [native-interface.md](native-interface.md)。

## 排查加载失败

| 现象 | 原因 | 处理 |
|---|---|---|
| 日志是 `Failed` | 模块没有被编译进来，或模块名与 `NCB_MODULE_NAME` 不一致 | 检查 CMake 的源文件列表和 `#define` |
| 日志是 `Success`，但类是 `undefined` | 登记没有执行 | 检查登记宏是否在文件作用域；是否依赖了尚未加载的模块 |
| 写的是 `libxxx.so` 或 `xxx.dll.so` | 这种写法规范化后对不上 | 改成 `xxx.dll` |
| 转场没有效果，也没有报错 | `method` 名字写错，引擎退回了 `crossfade` | 在日志里找 `Cannot find transition handler`，改成注册时用的名字 |

## 不要做的事

- 不要把原版插件的 `V2Link`、`V2Unlink`、`TVPGetFunctionExporter` 相关代码搬过来，它们在 krkr2 里被整段禁用。
- 不要在 `cpp/plugins/` 里查找不存在的插件后，就断定对应的功能不可用。先确认需要的是哪一部分功能，再看引擎的原生类或现有的内建插件能否替代（见 `engine-api` 技能）。
