# Scripts
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/script/ScriptMgnIntf.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 12 个成员：方法 10，属性 1，构造函数 1。

## Scripts.Scripts（构造函数）

- 类型：构造函数
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1347`（BEGIN 在 :1344）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Scripts.compileStorage

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1422`（BEGIN 在 :1395）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Scripts.dump

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1485`（BEGIN 在 :1479）
- 状态：未验证
- 签名（手册）：`dump()`
- 与原版差异：无记录

## Scripts.dumpStringHeap

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1509`（BEGIN 在 :1503）
- 编译条件：`#ifdef TJS_DEBUG_DUMP_STRING` 之内；条件不成立时这个成员不存在
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Scripts.eval

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1477`（BEGIN 在 :1451）
- 状态：未验证
- 签名（手册）：`eval(expression)`
- 源码还读取了第 2 到第 4 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Scripts.evalStorage

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1393`（BEGIN 在 :1374）
- 状态：未验证
- 签名（手册）：`evalStorage(storage)`
- 源码还读取了第 2 到第 3 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Scripts.exec

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1449`（BEGIN 在 :1424）
- 状态：未验证
- 签名（手册）：`exec(script)`
- 源码还读取了第 2 到第 4 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Scripts.execStorage

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1372`（BEGIN 在 :1353）
- 状态：未验证
- 签名（手册）：`execStorage(storage)`
- 源码还读取了第 2 到第 3 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## Scripts.getClassNames

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1571`（BEGIN 在 :1535）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Scripts.getTraceString

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1500`（BEGIN 在 :1487）
- 状态：未验证
- 签名（手册）：`getTraceString(limit=0)`
- 与原版差异：无记录

## Scripts.setCallMissing

- 类型：方法，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1530`（BEGIN 在 :1512）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## Scripts.textEncoding

- 类型：属性，static
- 源码：`cpp/core/script/ScriptMgnIntf.cpp:1588`（BEGIN 在 :1582）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

