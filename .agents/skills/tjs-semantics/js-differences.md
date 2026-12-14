# TJS2 与 JavaScript 的差异

TJS2 的语法外形像 JavaScript，但语义是独立的。下面每条都有依据：
**手册**指 `.docs-cache/krkr2doc/docs/tjs2doc/contents/` 下的页面，
**Z** 指 `external/krkrz/tjs2/`，**实测**指 `krkr2.exe --script-backend=tjs2` 的输出。
没有依据的条目不写。

## 类型与值

### `void` 不是 `undefined`

- TJS2：`void` 表示"没有值"，是一个独立的类型；`typeof void` 得到 `"void"`。
- JS：没有 `void` 值，未赋值是 `undefined`。
- 依据：手册 `types.html`；实测 `typeof (void)` → `String:void`。
- `void` 当作字符串是 `''`，当作数值是 `0`：实测 `"a" + void` → `"a"`，`1 + void` → `1`。手册 `factor.html`「void」。

### 没有 Boolean 类型

- TJS2：`true` 和 `false` 是整数 1 和 0。`typeof true` 得到 `"Integer"`，`true === 1` 为真。
- JS：`true === 1` 为假。
- 依据：手册 `factor.html`「true と false」；实测 `true === 1` → `Integer:1`。
- 写法：判断真假用 `if(x)`，不要写 `if(x === true)`。

### `null` 是对象，不能转成数值

- TJS2：`null` 表示"不指向任何对象的对象"，`typeof null` 得到 `"Object"`。对它做数值转换会失败。
- JS：`+null` 是 0，`null + 1` 是 1。
- 依据：手册 `factor.html`「null」；Z `tjsVariant.h` 的 `AsReal`/`AsInteger` 对 `tvtObject` 抛 `TJSThrowVariantConvertError`。
- 失败的方式取决于 `null` 从哪里来：
  - **运行时才拿到的 `null`**（例如来自变量或函数返回值）：抛出 `Cannot convert the variable type ((object)(object 0x0:0x0) to int/real)`，可以被 `try/catch` 捕获，脚本继续执行。
  - **直接写 `null` 字面量**，如 `+null`、`(int)null`：编译器在折叠常量表达式时就失败，**整个脚本都不执行**，`try/catch` 包不住，放在函数里也一样。
- 实测：`var n = null; +n` 在 `try/catch` 里被捕获；`+null` 让脚本连第一行都不执行。
- 排查时如果脚本完全没有输出，先检查有没有直接对 `null` 字面量做运算。

### 整数是 64 位，溢出会回绕

- 实测：`9223372036854775807 + 1` 得到 `-9223372036854775808`。
- 依据：手册 `types.html`「整数型」。
- JS 的普通数字是双精度，超过 `2^53` 就不精确。

## 字符串

### 字符串的真假按数值判断

- TJS2：字符串转成整数后，结果为 0 则为假。
- JS：只有空字符串为假。
- 依据：Z `tjsVariant.h:895-909`，`case tvtString: return AsInteger() != 0;`
- 实测：`if('0')`、`if('abc')`、`if(' ')` 都走假分支；`if('1')` 走真分支。
- 注意：手册 `expr_and_op.html`「真と偽」的描述与此不同，以源码为准，见 [krkr2-divergences.md](krkr2-divergences.md)。

### 字符串方法不能单独取出

- TJS2：字符串的方法只有**直接调用**时才存在。把方法本身作为值读取会抛 `Member "..." does not exist`。
- JS：`'abc'.charAt` 得到一个函数对象，可以保存和传递。
- 依据：Z `tjsInterCodeExec.cpp` 中 `GetStringProperty` 只识别 `length` 和数字下标，其余成员抛错；方法表在 `ProcessStringFunction`，只有调用时才走到。
- 实测：`'abcdef'.charAt(3)` → `"d"`；`return 'abc'.charAt;` 抛异常。
- 可用的方法见手册 `string.html`：`charAt`、`indexOf`、`toLowerCase`、`toUpperCase`、`substring`、`substr`、`sprintf`、`replace`、`split`、`escape`、`trim`、`reverse`、`repeat`。没有 `charCodeAt`。

### `substring` 的第二个参数是长度

- TJS2：`substring(<起始位置>, <字符数>)`。`'abc'.substring(1,2)` 得到 `"bc"`。
- JS：第二个参数是结束位置，`'abc'.substring(1,2)` 得到 `"b"`。
- 依据：手册 `string.html`「substring」；实测 `'abc'.substring(1,2)` → `String:bc`。

### 用下标读字符，越界会抛异常

- TJS2：`'abc'[1]` 得到 `"b"`。位置正好等于长度时得到空字符串，超过则抛 `The value is out of the range`。
- JS：越界得到 `undefined`。
- 依据：手册 `string.html`「'数値' プロパティ」；实测 `'abc'[3] === ''` 为真，`'abc'[9]` 抛异常。
- `charAt` 越界始终返回空字符串，不抛异常：实测 `'abcdef'.charAt(99)` → `""`。

### 没有 `charCodeAt`

- 实测：访问 `'abc'.charCodeAt` 抛 `Member "charCodeAt" does not exist`。
- 取字符编码用 `#`，按编码取字符用 `$`：`#'A'` → 65，`$65` → `"A"`。依据：手册 `expr_and_op.html` 的 `# 演算子` 与 `$ 演算子`。

### `length` 是属性，不是方法

- TJS2：`'abc'.length`，不加括号。
- 依据：手册 `string.html`「length」。

## 数组与字典

### 字典字面量的两种写法

- TJS2：`%["a" => 1, "b" => 2]`，或者对**裸标识符**键使用冒号 `%[a: 1, b: 2]`。
- `=>` 在词法层就是逗号（`cpp/core/tjs2/tjsLex.cpp:1312`），所以字典元素的实际形式是"键, 值"。冒号形式只接受裸标识符作为键（`cpp/core/tjs2/bison/tjs.y:779-780`）。
- JS：`{a: 1}`，键可以是数字或字符串。
- 实测：`%[a:1, b:2]` 正常；`%[1:9]` 与 `%["x" : 5]` 是语法错误；`%[1 => 9]`、`%["x" => 5]` 正常。
- 建议：统一用 `=>`，手册的例子也是这种写法。

### 字典对象创建后没有方法

- TJS2：`var d = %[]; d.assign(b)` 抛异常，因为字典对象没有 `assign` 成员。要写成 `(Dictionary.assign incontextof d)(b)`。
- 依据：手册 `dictionary.html`「Dictionary クラスのメソッドへのアクセス」。
- 实测：`a.assign(b)` 抛 `Member "assign" does not exist`；`(Dictionary.assign incontextof a)(b)` 正常。

### 读取不存在的字典成员得到 `void`，不抛异常

- TJS2：`d["none"]` 得到 `void`，`typeof d.nope` 得到 `"undefined"`。
- JS：得到 `undefined`，`typeof` 也是 `"undefined"`。这一点两者相同，容易误以为其他地方也相同。
- 依据：手册 `dictionary.html`；实测 `typeof d.nope` → `String:undefined`。

### 数组用负数下标从末尾取

- TJS2：`a[-1]` 是最后一个元素。
- JS：`a[-1]` 是 `undefined`。
- 依据：手册 `array.html`；实测 `[ "a","b",void,"d" ][-1]` → `"d"`。

### 数组长度用 `count`

- TJS2：`a.count`，可以赋值来改变长度。未赋值的元素是 `void`。
- JS：`a.length`。
- 依据：手册 `array.html`「count」；实测 `b[5] = 1` 后 `b.count` 为 6。

## 函数与类

### 方法的上下文

- TJS2：**类的方法**取出来再调用，`this` 仍是原来的实例。事后赋给字典对象的函数不这样，调用时 `this` 是调用处的上下文。
- JS：把方法取出来就丢失 `this`，两种情况都一样。
- 依据：手册 `class.html`「クロージャ」。
- 实测：类方法 `var w = c.who; w()` 返回实例的字段；字典成员函数抛 `Member "name" does not exist`。
- `incontextof` 用来改变上下文：`(w incontextof other)()` 让 `this` 变成 `other`。实测返回 `"other"`。

### 参数个数不匹配不报错

- TJS2：实参少于形参时，缺的参数是 `void`；多出来的实参被忽略。
- 依据：手册 `function.html`。
- 实测：`f(1)`，形参为 `(a,b)` 时得到 `Integer,void`。
- 默认参数在传入 `void` 时生效：`function f(a, b = 9)`，`f(1)` 和 `f(1, void)` 都让 `b` 为 9。

### `new` 后面的括号不能省

- TJS2：必须写 `new Test()`。
- JS：`new Test` 合法。
- 依据：手册 `class.html` 的 Note。

### 块级作用域

- TJS2：`var` 声明的变量只在所在的 `{}` 内有效。离开块以后再引用会抛 `Member "..." does not exist`，不是得到 `undefined`。
- JS：`var` 没有块级作用域，会提升到函数顶部。
- 依据：手册 `variable.html`「変数のスコープ」。
- 实测：块内 `var r = 7` 不影响块外的 `r`；块外引用块内变量抛异常。

### `delete` 可以删除成员，也可以删除局部变量

- TJS2：`delete d.a` 删除字典成员，返回 1。`delete x` 删除局部变量，返回 `void`；之后再引用 `x` 抛 `Member "x" does not exist`。
- JS：`delete` 返回布尔值，不能删除 `var` 声明的变量。
- 依据：手册 `expr_and_op.html`「delete 演算子」；手册 `class.html` 的 Note 说明 `delete` 不销毁对象本身，销毁对象用 `invalidate`。

### 重复声明会把变量重置为 `void`

- TJS2：`var a = 1; var a;` 之后 `a` 是 `void`。
- JS：重复声明保留原值。
- 依据：手册 `variable.html`「変数の２重宣言」；实测 → `String:void`。

### 函数表达式不能有名字

- TJS2：函数表达式只能写 `function(...) {...}`，`function` 后面不能跟名字。带名字的写法 `(function name(){...})()` 是语法错误，匿名形式正常。
- JS：具名函数表达式是合法的。
- 依据：`external/krkrz/tjs2/syntax/tjs.y:381-392`，函数表达式 `func_expr_def` 是 `"function"` 直接接参数表；带名字的只有语句形式 `func_def`（`:371-378`）。
- 实测：`(function name(){ return 1; })()` 报 `Syntax error`；`(function(){ return 1; })()` 正常。
- 需要名字时，用语句形式声明：`function name() {...}`，然后在同一作用域里调用。

## 运算符

| TJS2 | 含义 | 与 JS 的区别 |
|---|---|---|
| `\` | 整数除法，`7 \ 2` 得 3 | JS 没有这个运算符 |
| `%` | 整数取余 | 两边都按整数处理 |
| `/` | 实数除法，`7 / 2` 得 3.5 | 相同 |
| `<->` | 交换两个变量的值 | JS 没有 |
| `#` | 取字符串第一个字符的编码，`#'A'` 得 65 | JS 没有 |
| `$` | 按编码取一个字符，`$65` 得 `"A"` | JS 没有 |
| `!`（后置） | 把左边的结果当表达式求值 | JS 没有 |
| `===` | 类型和值都相同才为真 | `-1 === '-1'` 为假；`-1 == '-1'` 为真 |
| `instanceof` | 右边是类名的**字符串**，`x instanceof "Class"` | JS 右边是构造函数 |
| `delete` | 删除成员或局部变量 | 不销毁对象本身 |

依据：手册 `expr_and_op.html` 各运算符条目；实测 `7 \ 2` → `Integer:3`，`7 / 2` → `Real:3.5`，`-1 == '-1'` → 1，`-1 === '-1'` → 0。
