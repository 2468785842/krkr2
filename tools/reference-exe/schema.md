# reference-exe 事件格式（JSONL）

一行一个事件，UTF-8，不写 BOM。字段尽量与引擎自身的执行轨迹一致，
使 `tools/game-smoke/core/diff_exec_trace.py` 能直接消费。

## 公共字段

| 字段 | 类型 | 说明 |
|---|---|---|
| `seq` | int | 会话内递增序号，从 1 开始 |
| `kind` | string | `C` 调用前 / `R` 返回 / `N` 原生调用 / `B` 条件分支 |
| `file` | string | 引擎报告的源码名，与 `TJS_TRACE_EXEC` 的 `<文件:行>` 同源 |
| `line` | int | 行号；未知时省略而不是写 0 |
| `pc` | string | 可选，形如 `module+RVA`（`0x4306B40`），用于回查反汇编 |

## 按 kind 的字段

| kind | 必填 | 可选 |
|---|---|---|
| `C` | `func`、`argc` | `this`、`args`（`[类型, 值]` 数组）、`file`、`line` |
| `R` | `value` | `func` |
| `N` | `argc` | `name`、`args`、`file`、`line` |
| `B` | `taken` | `cond`、`file`、`line` |

类型名用引擎自己的拼写（`Integer`、`Real`、`String`、`Octet`、`Object`、`void`、`undefined`），
不要翻译成 JSON 原生类型——对拍就是比这些词。

## 示例

```json
{"seq":1,"kind":"C","file":"mainwindow.tjs","line":10864,"func":"processLink","argc":1,"args":[["String","custom.ks"]]}
{"seq":2,"kind":"N","file":"mainwindow.tjs","line":10864,"name":"Scripts.eval","argc":1}
{"seq":3,"kind":"R","func":"processLink","value":["void",""]}
{"seq":4,"kind":"B","file":"conductor.tjs","line":657,"taken":1,"cond":["Integer","1"]}
```

## 约束

- 不写对白原文：`String` 值超过 40 字符时截断并以 `…` 结尾。
- 不写文件内容、图像字节或路径中的用户名；路径统一相对游戏根。
- 会话元信息（exe 大小与哈希、模块基址、窗口尺寸）放在同目录 `session.json`，不混进事件流。
