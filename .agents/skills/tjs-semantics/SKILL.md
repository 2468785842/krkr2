---
name: tjs-semantics
description: 编写、审查或调试 TJS2 脚本，或修改 krkr2 的 TJS2 解释器（cpp/core/tjs2）时使用。脚本语法像 JavaScript 但语义不同，按 JS 习惯写会出错；本技能提供有证据的差异清单和最小复现方法。
---

# TJS2 语义

TJS2 是独立语言，不是 JavaScript。下面的规则都有手册、KiriKiri Z 源码或实测作依据。

## 最关键规则

1. **不要凭对 JS 的了解推断 TJS2 的行为。** 查手册或源码；仍不确定时，用"最小复现"实测。
2. **没有 `undefined` 和布尔类型。** 未赋值的变量是 `void`；`true` 和 `false` 是整数 1 和 0。
3. **字符串方法只能直接调用。** 写 `var f = 'abc'.charAt;` 会抛 `Member "charAt" does not exist`。
4. **字符串的真假按转成的整数判断。** `'0'`、`'abc'`、`' '` 都是假，只有能转成非零整数的字符串才是真。
5. **字典字面量用 `=>`。** 写 `%["a" => 1]`。冒号形式 `%[a: 1]` 只接受裸标识符作键。
6. **字典对象创建后没有方法。** 要写 `(Dictionary.assign incontextof d)(src)`，不能写 `d.assign(src)`。
7. **`null` 是对象，不能转成数值。** `+null`、`null + 1` 会抛异常；JS 里分别得到 0 和 1。
8. **Ciallang 后端不作为依据。** 它是可选后端，尚未与原版对齐；默认后端是 TJS2。

## 按需读取

- [js-differences.md](js-differences.md)：写 TJS2 代码之前读。按类型、字符串、数组与字典、函数与类、运算符分类，每条都注明依据。
- [krkr2-divergences.md](krkr2-divergences.md)：排查"和原版表现不一样"时读。记录手册与 KiriKiri Z 源码不一致的地方、待确认事项，以及 Ciallang 后端的现状。
- [pitfalls.md](pitfalls.md)：写探针脚本或排查脚本输出之前读。记录排查过程中踩过的坑。

## 查证顺序

遇到不确定的行为，按下面的顺序查，前一步能回答就不再往下走：

1. 本技能的三个子文件。
2. TJS2 手册，本地缓存在 `.docs-cache/krkr2doc/docs/tjs2doc/contents/`（由 `python tools/fetch-docs.py` 下载）。先用 `grep` 找关键词，再读对应的 `.html`。手册是日文原版。
3. KiriKiri Z 源码 `external/krkrz/tjs2/`。类型转换看 `tjsVariant.h`，运算符看 `expr_and_op` 对应的实现，字符串成员看 `tjsInterCodeExec.cpp` 的 `GetStringProperty` 和 `ProcessStringFunction`。
4. 按下面的方法实测。

手册和源码不一致时以源码为准，并把不一致记入 [krkr2-divergences.md](krkr2-divergences.md)。

## 最小复现

用无头模式跑一个只含 `startup.tjs` 和 `AfterStartup.tjs` 的目录。两个文件都保存为 **UTF-8（带 BOM）**。

```sh
mkdir out/tjs-probe
# out/tjs-probe/startup.tjs    内容为空或一行注释
# out/tjs-probe/AfterStartup.tjs  写要验证的表达式
out/windows/debug/bin/krkr2.exe --headless --frames 10 --script-backend=tjs2 out/tjs-probe
```

写 `AfterStartup.tjs` 时遵守以下几点，否则很容易得到错误结论：

- 用 `Debug.message("S 标签 => " + typeof 值 + ":" + 值)` 输出结果，在日志里按 `S ` 检索。
- 每个表达式单独包在 `try/catch` 里，异常时输出 `"THROW " + e.message`。
- 脚本第一行写 `Debug.message("MARK start")`，最后一行写 `Debug.message("PROBE_DONE")`。
  - 有 `MARK start`、没有 `PROBE_DONE`：脚本执行到中途失败，看 `An exception occurred at afterstartup.tjs(<行号>)`。
  - 连 `MARK start` 都没有：脚本在编译阶段就被拒绝，整个脚本一行都没执行，`try/catch` 包不住。
- 直接对 `null` 字面量做运算（如 `+null`、`(int)null`）会触发编译期失败。要验证这类行为时，先赋给变量再用：`var n = null; +n`。
- `AfterStartup.tjs` 的异常会被引擎吞掉，进程照常退出并以 0 结束。不能以进程退出码判断脚本是否执行完。
- 判断某条语句是否通过，只看它自己的输出和这两个标记。不要把前一条语句的输出当成它的结果。

更完整的排查经验见 [pitfalls.md](pitfalls.md)。

探针脚本放在 `out/` 下，不入库。

## 补充新知识

确认一条新的差异或坑之后：

1. 把结论写进对应的子文件，并注明依据（手册页面、源码的 `文件:行号`，或实测输出）。
2. 只有 krkr2 实测、没有核对原版的，放进 [krkr2-divergences.md](krkr2-divergences.md) 的「待确认」，不要写成定论。
3. 不要抄手册原文和源码片段，只写"去哪里看"和提炼后的要点。日文的标签名、方法名、类名保持原样。
