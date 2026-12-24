---
name: engine-api
description: 在 TJS/KAG 脚本里调用引擎内置类（Layer、Window、System、Storages、Scripts、Bitmap、Timer 等），或修改这些类的原生绑定时使用。提供每个类的方法、属性、签名、源码位置和实现状态，避免按其他引擎或 JS 的习惯猜 API。
---

# 引擎内置类 API

引擎用 C++ 实现了一批原生类，脚本里直接用 `new Layer(...)`、`System.inform(...)` 这样的形式调用。
本技能的类参考由脚本从引擎源码生成，每条都带源码位置。

## 最关键规则

1. **先查类参考，不要凭印象写 API。** `classes/<类名>.md` 列出该类的全部成员，带源码的 `文件:行号`。
2. **成员名和签名是两个来源。** 成员名来自引擎源码；参数签名来自吉里吉里2 的手册页面，手册没有的写"未记载"。
3. **"未验证"是默认状态，不等于"未实现"。** 它只表示还没有做过运行时验证。绝大多数成员目前都是这个状态。
4. **手册的签名可能比实际少。** 引擎的实现有时会读取手册没写的后续参数，类参考里会标出来；用之前先读源码。
5. **有"编译条件"的成员不一定存在。** 它们在某个 `#ifdef` 之内，条件不成立时这个成员不会被编译进来。
6. **不要直接改 `classes/` 下的文件。** 它们由 `tools/gen-api-docs.py` 生成。要补充或修改状态，写 `overrides/<类名>.md`。
7. **用 ncbind 注册的插件类不在这里。** 插件类见 `plugin-api` 技能。

## 按需读取

- [index.md](index.md)：类名到文件的索引，列出每个类的成员数。
- [status.md](status.md)：想先知道某个类或整个引擎的验证程度时读。
- [classes/<类名>.md](classes/)：查某个类的成员、签名和源码位置时读。例如 [classes/Layer.md](classes/Layer.md)、[classes/System.md](classes/System.md)。
- `overrides/<类名>.md`：人工补充。目前有 `Layer.md` 和 `Window.md`，可作为写新 overrides 的格式参考。

## 查一个成员的顺序

1. 在 `classes/<类名>.md` 里找到 `## <类名>.<成员名>`，看类型、签名、源码位置和状态。
2. 签名一行写"手册未记载"时，到给出的源码位置读实现：参数是按位置读取的（`param[0]`、`param[1]`……），
   并用 `numparams < N` 检查最少需要几个参数。
3. 需要更多信息时查手册页面：`.docs-cache/krkr2doc/docs/kr2doc/contents/f_<类名>_<成员名>.html`
   （由 `python tools/fetch-docs.py` 下载）。属性页面没有"構文"，只有说明读写权限的"タイプ"。
4. 仍不确定时，按下面的方法实测。

## 实测一个成员

用无头模式跑一个只含 `startup.tjs` 和 `AfterStartup.tjs` 的目录，写法见 `tjs-semantics` 技能的「最小复现」。
两点与本技能相关：

- 用 `Debug.message("S 结果 => " + typeof 值 + ":" + 值)` 输出，每个表达式单独包在 `try/catch` 里。
- 要列出一个类在运行时实际有哪些成员，用 `Array.assign` 把类对象复制到数组，名称和值交替存放：

  ```tjs
  var a = [];
  (Array.assign incontextof a)(System);
  // a[0]、a[2]、a[4]… 是成员名
  ```

  运行时的成员可能比 `classes/<类名>.md` 列出的多：继承来的成员（如每个类都有的 `finalize`）
  和在类的外部注册的成员（如 `Window.BasicDrawDevice`）不在扫描范围内。

## 重新生成

引擎的原生绑定代码变化之后重跑，结果应当稳定（第二次运行报告 0 个文件需要更新）：

```sh
python tools/gen-api-docs.py            # 生成 classes/、index.md、status.md
python tools/gen-api-docs.py --check    # 只比较；有差异时退出码为 1
```

扫描范围与合并规则写在脚本开头的注释里。目前扫描到 33 个类、794 个成员。
