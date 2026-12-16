---
name: kag-syntax
description: 编写、审查或调试 KAG3 脚本（.ks 文件、宏、标签、[iscript]），或排查 KAG 相关的标签处理、存读档、Conductor 行为时使用。提供有依据的语法规则、标签索引和 KAG3 系统结构。
---

# KAG3 语法与系统

KAG3 是用 TJS 写的应用，不是引擎的一部分。引擎只负责解析 `.ks` 和展开宏；标签的实际行为由 KAG3 的系统脚本决定。

## 最关键规则

1. **`.ks` 不是 TJS。** 不能用 `Scripts.execStorage` 直接执行 `.ks`，必须经过 `KAGParser`。
2. **标签名和属性名都用小写半角字母。** 宏的属性名用大写不能正常工作。
3. **`if`、`elsif`、`ignore` 的 `exp` 必填。** 省略会报 `Syntax error.'[' match to ']' ...`。
4. **`[ignore]` 是 `if` 的反义**，`exp` 为真时跳过中间内容，为假时执行。
5. **标签的 `exp` 在 `global` 上下文求值。** 在里面直接写没传入的属性名会抛 `Member "..." does not exist`；宏里读属性用 `mp`。
6. **宏内不能写标签行**（`*label`）；**`[iscript]` 的内容必须从下一行开始**，不能和标签写在同一行。
7. **只有带页面名的标签**（`*label|name`）是存档点。
8. **不要把某个真实项目的扩展写法当成 KAG3 的标准做法。** 标准做法能在 `krkrz/kag3` 的系统脚本里找到出处。

## 按需读取

- [tags.md](tags.md)：查某个标签之前读。包含语法规则、由引擎直接处理的结构标签，以及 159 个标签的索引。
- [macro-and-flow.md](macro-and-flow.md)：写宏、用 `jump`/`call`/`return`、写 `[eval]` 或 `[iscript]`、使用 `f`/`sf`/`tf` 变量之前读。
- [kag3-system.md](kag3-system.md)：要加标签处理函数、写 KAGPlugin、理解 Conductor 或存读档时读；遇到 KAGEX（在 KAG3 之上做的图层扩展，不是 KAG3 原生功能）时也读这一份的「KAGEX」一节。

## 查证顺序

1. 本技能的三个子文件。
2. KAG3 手册，本地缓存在 `.docs-cache/krkr2doc/docs/kag3doc/contents/`（由 `python tools/fetch-docs.py` 下载）。标签的参数表在 `Tags.html`；宏在 `Macro.html`；子程序在 `SubRoutine.html`；变量在 `Var.html`；TJS 与 KAG 的关系在 `TJSTips.html`。手册是日文原版。
3. 标准 KAG3 的系统脚本，缓存 在 `.docs-cache/kag3/data/system/`，提交 `1f3ab30`。标签的实际行为看 `MainWindow.tjs` 的 `getHandlers()`；流程看 `Conductor.tjs`；插件基类看 `Plugin.tjs`。
4. 引擎的解析逻辑 `cpp/core/script/kag/KAGParserEx.cpp`。宏、`if`/`ignore`、`jump`/`call`/`return` 和 `[iscript]` 都在这里处理。
5. 真实项目的脚本（`games-local/<项目>/system/`，不入库）。只用来了解项目自己的扩展，不作为标准依据。

## 最小复现

准备一个目录，放入标准 KAG3 的系统脚本和一个剧本文件，用无头模式运行：

```sh
mkdir -p out/kag-probe/system out/kag-probe/scenario
cp .docs-cache/kag3/data/system/*.tjs .docs-cache/kag3/data/system/*.png out/kag-probe/system/
cp .docs-cache/kag3/data/startup.tjs out/kag-probe/
# out/kag-probe/scenario/first.ks 写要验证的标签
out/windows/debug/bin/krkr2.exe --headless --frames 120 --script-backend=tjs2 out/kag-probe
```

- 剧本和 `.tjs` 都保存为 **UTF-8（带 BOM）**。引擎能识别 UTF-8、GBK、Shift_JIS，新写的文件统一用 UTF-8。
- 输出用 `[eval exp="Debug.message('K 内容')"]`，在日志里按 `K ` 检索。
- 要注册插件或自定义标签，写在 `out/kag-probe/system/AfterInit.tjs` 里。
- 剧本第一行写一个标签行（如 `*start|start`），最后用 `[s]` 停下。
- 出错时日志里有 `タグ/マクロ "<名字>" は存在しません`、`Member "..." does not exist` 等，按消息定位。
- 探针放在 `out/` 下，不入库。

## 补充新知识

确认一条新的规则之后：

1. 写进对应的子文件，注明依据（手册页面、`.docs-cache/kag3` 里的 `文件:行号`、引擎源码位置，或实测输出）。
2. 只有真实项目里见到、在标准 KAG3 里找不到出处的写法，归入 [kag3-system.md](kag3-system.md) 的「真实项目是怎样扩展 KAG3 的」，不要写成标准做法。
3. 不抄手册的参数表和系统脚本的原文，只写"去哪里看"和提炼后的要点。日文的标签名、属性名、类名保持原样。
