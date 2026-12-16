# 宏、标签与流程控制

依据：KAG3 手册 `Macro.html`、`SubRoutine.html`、`Var.html`（`.docs-cache/krkr2doc/docs/kag3doc/contents/`），
以及 `krkrz/kag3` 的系统脚本（`.docs-cache/kag3/data/system/`，提交 `1f3ab30`）。
标注"实测"的条目由 `krkr2 --headless --script-backend=tjs2` 运行标准 KAG3 系统脚本得到。

## 宏

```kag3
[macro name=Hello][font color=%color|0xff0000]文字[resetfont][endmacro]
[Hello color=0x00ff00]
```

- 定义用 `[macro name=...]` 和 `[endmacro]` 包住。单行和多行写法都可以（实测）。
- 宏名和属性名只用小写半角英文字母，大写不能正常工作（手册 `Macro.html` 的 Note）。
- **`%属性名`**：展开时替换为调用时传入的属性值。
- **`%属性名|默认值`**：未传入时用默认值。
- **`*`**：把调用时的全部属性原样传给该标签，例如 `[macro name=transwait][trans *][wt][endmacro]`。
- **`mp`**：宏体内读取传入属性的字典。`mp.name` 是传入的值；没传入的属性读出来是 `void`，
  `typeof mp.missing` 得到 `"undefined"`（实测）。
- **省略 `=值` 的属性**：在 `mp` 里是字符串 `"true"`。`[t flag]` 时 `mp.flag` 为 `"true"`（实测）。
- **`&` 开头的属性值**：按 TJS 式求值。`[t n=&(1+2)]` 时 `mp.n` 为 3（实测）。
- 宏可以嵌套，但不能引用它自己（手册）。
- **宏内不能有标签行**（`*label`）。实测写了会报错，脚本停在宏定义处；
  判定位置在 `cpp/core/script/kag/KAGParserEx.cpp:1123-1124`。
- `[erasemacro name=...]` 删除宏。

宏是在引擎里展开的，不是在 KAG3 的脚本里。依据：`cpp/core/script/kag/KAGParserEx.cpp:1624-1644`
把 `macro`、`endmacro`、`erasemacro` 列为引擎直接处理的特殊标签。

## 标签

标签行以 `*` 开头，写在行首。格式是 `*名字` 或 `*名字|页面名`。

- `|` 后面是页面名，用于栞（存档）和「既読」（已读）记录。带页面名的标签是可以存档的位置。
- `[jump]` 和 `[call]` 的 `target` 指向 `*` 后面的名字，包含 `*`。
- 引擎扫描到标签行时记录当前位置。依据：`cpp/core/script/kag/KAGParserEx.cpp:1121-1133`。
- 宏内不能有标签行，见上一节。

## 跳转与子程序

```kag3
[call target=*sub]
返回到这里
[s]

*sub
子程序内容
[return]
```

| 标签 | 作用 |
|---|---|
| `[jump target=*label]` | 跳转，不记录返回位置 |
| `[jump storage=other.ks target=*label]` | 跳到另一个脚本文件 |
| `[call target=*label]` | 调用子程序，把返回位置压入调用栈 |
| `[return]` | 从子程序返回，弹出调用栈 |
| `[return storage=... target=...]` | 不回到调用处，而是回到指定位置 |

依据：手册 `SubRoutine.html`；`cpp/core/script/kag/KAGParserEx.cpp:1960`（`jump`）、`:1991`（`call`）、`:2025`（`return`）。

手册里要特别注意的几点：

- **调用栈里只记录有限的信息**：脚本文件名、之前的标签、到 `call` 所在行为止的行数、该行的内容和行内位置。
  调试时如果改动了调用处之前的脚本内容，`return` 可能回到错误的位置。
- **子程序里不要用带页面名的标签**，否则存档可能落在子程序内部。
- `call` 和 `return` 必须配对。跳到没有 `return` 的地方会让调用栈失衡，之后可能无法返回。
- 调用深度没有限制，但 `call` 自己会造成无限循环。

## 条件与忽略

```kag3
[if exp="f.flag == 1"]
  显示内容
[elsif exp="f.flag == 2"]
[else]
[endif]

[ignore exp="f.debug"]
  调试时跳过的内容
[endignore]
```

- `if`、`elsif`、`ignore` 的 `exp` 都是**必填**。省略 `exp` 时引擎报语法错误
  `Syntax error.'[' match to ']' ...`。依据：`cpp/core/script/kag/KAGParserEx.cpp:1768-1769`；实测。
- `ignore` 是 `if` 的反义：`exp` 为真时跳过中间的内容，为假时执行（实测）。
- 这两组标签由引擎处理，不经过 KAG3 的标签处理函数。

## `[eval]` 与 `[iscript]`

| 写法 | 作用 |
|---|---|
| `[eval exp="TJS 式"]` | 求值一个 TJS 式 |
| `[emb exp="TJS 式"]` | 求值并把结果显示为文本 |
| `[iscript]` ... `[endscript]` | 中间的内容作为 TJS 脚本执行 |

- **`exp` 里的表达式在 `global` 上下文运行**，不是在标签属性的上下文里。
  依据：`krkrz/kag3` 的 `MainWindow.tjs:5850-5854`，处理函数是 `Scripts.eval(elm.exp)`。
- 所以在 `exp` 里直接写没有传入的属性名会出错。例如 `[eval exp="typeof loop"]` 抛出
  `Member "loop" does not exist`（实测）。读标签属性要通过处理函数的 `elm`，读宏属性要通过 `mp`。
- `exp` 里可以写多条语句，用 `;` 或逗号分隔都可以（实测）。
- `[iscript]` 的内容由引擎切出来，再交给 KAG3 执行。依据：`cpp/core/script/kag/KAGParserEx.cpp:1155-1173`
  识别 `[iscript]` 到 `[endscript]`；`MainWindow.tjs:2614-2627` 的 `onConductorScript` 执行它。
- **`[iscript]` 的内容必须从下一行开始。** 写成一行 `[iscript]f.m=6;[endscript]` 会出错，
  连它前面的标签都不能正常执行（实测）。正确写法：

  ```kag3
  [iscript]
  f.m = 6;
  [endscript]
  ```

  `[iscript]` 和 `@iscript` 两种写法都可以（实测）。宏没有这个限制，单行的
  `[macro name=a][eval exp="..."][endmacro]` 可以正常使用。
- `[iscript]` 里出错时，KAG3 的报错带脚本名和起始行号，写成「... iscript ブロックでエラーが発生しました」。

## 变量

KAG3 提供三个全局字典，`exp` 和 `[iscript]` 里可以直接用。依据：手册 `Var.html`。

| 名字 | 作用 | 存档时 | 退出游戏后 |
|---|---|---|---|
| `f` | 游戏变量 | 随栞保存和读取 | 丢失 |
| `sf` | 系统变量 | 不随栞 | 保留 |
| `tf` | 临时变量 | 不随栞 | 丢失 |

- 用法：`[eval exp="f.flag1 = 1000"]`。
- **第一次使用的变量是特殊状态**：`typeof f.neverused` 得到 `"undefined"`，当数值用是 0，当字符串用是空字符串（实测）。
  先赋值再使用。
- 标签名和属性名都是小写；变量名可以用全角字符，但不能以半角数字开头（手册）。

## 常见错误

| 现象 | 原因 | 改法 |
|---|---|---|
| `タグ/マクロ "xxx" は存在しません` | 标签名拼错，或宏还没定义就调用 | 检查拼写；宏要先定义 |
| `Member "xxx" does not exist`，位置在 `global` | 在 `exp` 里把没传入的属性名当变量用 | 宏里用 `mp.xxx`；其他情况先 `[eval exp="f.xxx = ..."]` |
| `Syntax error.'[' match to ']' ...` | `if`、`elsif`、`ignore` 没写 `exp`；或括号、引号不配对 | 补上 `exp` |
| 脚本停在某个标签处，日志里只有通用的错误 | `[iscript]` 的内容和标签写在同一行 | 把内容移到 `[iscript]` 的下一行 |
| 脚本停在某个宏定义处 | 宏内写了标签行 | 把标签行移到宏外 |
