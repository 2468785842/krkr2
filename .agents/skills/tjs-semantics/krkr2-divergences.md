# krkr2 与原版的行为差异

本文件只记录**有证据**的差异。每条都标明来源；缺证据时不写。

## 证据规则

| 一方 | 依据 |
|---|---|
| 原版 | KiriKiri Z 源码 `external/krkrz/tjs2/`，或 TJS2 手册（`.docs-cache/krkr2doc/docs/tjs2doc/contents/`） |
| krkr2 旧解释器 | `cpp/core/tjs2/` 源码位置，或 `krkr2.exe --script-backend=tjs2` 的实测输出 |
| Ciallang 后端 | 可选后端，**尚未与原版对齐，不作为任何一方的依据**。只记录已有文档里的现状，见最后一节 |

实测方法见 [SKILL.md](SKILL.md)。实测输出来自 2026-12-13 的 Debug 构建。

**目前没有发现 krkr2 旧解释器与 KiriKiri Z 的行为差异。** 下一节是"手册与原版源码不一致"，不属于 krkr2 的偏差。只查到 krkr2 一方、还没核对原版的事项放在「待确认」，目前为空。

## 手册与原版源码不一致

以下手册描述与 KiriKiri Z 源码不符。以源码为准，手册只作参考。

### 字符串的真假判断

- 行为：非空字符串按"转成整数后是否为 0"判断真假，不是按"能否转换"判断。
- 原版：`external/krkrz/tjs2/tjsVariant.h:895-909`，`case tvtString: return AsInteger() != 0;`
- 手册：`expr_and_op.html`「真と偽」写的是"空字符串为假，其余尝试转成数值，成功则按数值真假，失败则为假"。按这个说法 `'0'` 应为真，与源码不符。
- krkr2 旧解释器：`cpp/core/tjs2/tjsVariant.h:910-930`，与原版相同。
- 实测：`if('0')`、`if('abc')`、`if(' ')` 都走假分支；`if('1')` 走真分支。
- 影响：JS 里 `'0'` 和 `'abc'` 都是真。

## 待确认

目前没有待确认的条目。新增的条目在核实原版行为之前放在这一节，格式如下：

### <标题>

- 行为：<一句话>
- 原版：<尚未核实，写明还缺什么>
- krkr2 旧解释器：<实测现象>
- 下一步：<要查的手册页面或源码位置>

## Ciallang 后端的现状（可选后端，未对齐）

Ciallang 是可选后端，默认后端是 TJS2。以下不是 krkr2 的差异，只是该后端目前已知的状态。

来源：`.agents/notes/proposed/architecture/2026-11-25-ciallang-tjs-runtime.md` 的「差异与修复索引」表。

已修正并有记录的差异：

| 现象 | 根因 | 修复 |
|---|---|---|
| `Array.erase` 清空了命令队列 | `erase`/`splice` 语义与 TJS2 不一致 | 按 `tjsArray.cpp` 对齐 |
| 函数的隐式 void 返回没有补上 | `patchVoidRet` 只看最后一条指令 | 函数体结尾无条件补 void Ret |
| 类的静态成员不沿基类链解析 | 只查实例所属的类对象 | `classStaticInBases` 沿 `meta->extends` 解析 |
| `extends` 基类的求值时机不同 | 定义时就求值，且重复求值 | 只在构造时求值一次并缓存 |

未修正：只靠丢弃引用的层不会被回收，属于引用计数与 mark-sweep 之间的循环，见同一篇 note 的「生命周期」条目。

在 Ciallang 与原版对齐之前，不要用它的行为推断 TJS2 的语义。
