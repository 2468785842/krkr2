# KAG3 系统结构

KAG3 是用 TJS 写的应用，不在引擎的 C++ 里。引擎提供 `KAGParser`、`Window`、`Layer` 等原生类；
解析标签、维护图层、存读档都由 KAG3 的系统脚本完成。

本文依据 `krkrz/kag3` 的系统脚本，提交 `1f3ab30`，缓存在 `.docs-cache/kag3/data/system/`。
标注"实测"的条目由 `krkr2 --headless --script-backend=tjs2` 加载这套系统脚本运行得到。

## 分工：引擎做什么，KAG3 做什么

| 层 | 位置 | 负责 |
|---|---|---|
| 引擎 | `cpp/core/script/kag/KAGParserEx.cpp` | 读 `.ks` 文件；展开宏；处理 `if`/`ignore`、`jump`/`call`/`return`；切出 `[iscript]` 的内容 |
| Conductor | `Conductor.tjs` | 循环取下一个标签，交给对应的处理函数 |
| KAGWindow | `MainWindow.tjs` | 每个标签的实际处理；图层、声音、栞 |

- **`.ks` 不是 TJS。** 不能用 `Scripts.execStorage` 直接执行，必须经过 `KAGParser`。
- 引擎直接处理的标签清单在 `cpp/core/script/kag/KAGParserEx.cpp:1624-1644`，共 16 个：
  `if`、`elsif`、`else`、`endif`、`ignore`、`endignore`、`emb`、`macro`、`endmacro`、`macropop`、
  `erasemacro`、`pmacro`、`erasepmacro`、`jump`、`call`、`return`。
- `[iscript]` 到 `[endscript]` 的内容也由引擎切出来（`KAGParserEx.cpp:1155-1173`），再交给 KAG3 执行。
- 其余标签都交给 KAG3 的处理函数。

## Conductor

`Conductor.tjs`，类定义在 `:331`，构造函数在 `:345`。

```text
KAGWindow (MainWindow.tjs)
  ├─ mainConductor ─┐
  └─ extraConductor ─┴─> tagHandlers (标签名 → 处理函数)
```

- **一个 `tagHandlers`，两个 Conductor。** `MainWindow.tjs:420-424` 里 `getHandlers()` 只调用一次，
  主 Conductor 和额外的 Conductor 共用同一张表。
- **取标签与分发**（`Conductor.tjs:76-90`、`:432-441`）：
  1. 从 `pendings` 队列取被推迟的标签；没有则调用引擎的 `getNextTag()`。
  2. `getNextTag()` 过程中产生的 `[iscript]` 内容先放进 `pendings`，下次优先执行。
  3. 按标签名查 `handlers[tagname]`，找到就调用 `handler(elm)`；找不到则调用 `onUnknownTag`。
- **`elm` 是标签属性的字典**，由引擎的 `getNextTag()` 返回（`KAGParserEx.cpp:2394-2410`）。
  另外带一个 `tagname` 成员。
- **`cond` 属性由引擎求值**，不会出现在 `elm` 里。为假时该标签直接被跳过，处理函数不会被调用
  （`KAGParserEx.cpp:2287-2294`）。
- **处理函数的返回值**决定 Conductor 下一步的动作（`Conductor.tjs:104-160`）：

  | 返回值 | 动作 |
  |---|---|
  | `void` | 抛出异常 `onTag が void を返しました`。处理函数必须返回一个值 |
  | `0` | 不等待，直接处理下一个标签 |
  | `> 0` | 等待这些毫秒后继续 |
  | `-1` | 场景结束 |
  | `-2` | 退出本次处理循环 |
  | `-3` | 把当前标签放回队列，再退出 |
  | `-4` | 先处理待办事件，再退出 |
  | `-5` | 把当前标签放回队列，处理待办事件，再退出 |

- **状态**（`Conductor.tjs:334-336`）：`mStop = 0`、`mRun = 1`、`mWait = 2`，用 `conductor.status` 读取。
  实测启动刚完成时 `status` 为 0。
- **未知标签**：`MainWindow.tjs:2636-2638` 抛出 `タグ/マクロ "<标签名>" は存在しません`（实测）。

## 标签处理函数

全部定义在 `MainWindow.tjs` 的 `getHandlers()` 里（`:4733` 起），共 148 个。写法（见该函数开头的注释）：

```tjs
name : function(elm)
{
    // 处理
    return 0;
} incontextof this,
```

- **`incontextof this` 不能省**，否则函数里的 `this` 不是 KAGWindow。
- **名字是保留字时**（如 `if`、`s`、`p`），要写成 `"名字" => function(elm) {...}`。
- `cond` 属性在引擎里求值，处理函数不会被调用，见上一节。
- **每个处理函数都要 `return` 一个数值**，通常写 `return 0;`。漏写会让 Conductor 抛异常。

## 扩展点

### 新增一个标签

在 `AfterInit.tjs` 里往 `tagHandlers` 加一项（实测可用）：

```tjs
kag.tagHandlers.mytag = function(elm)
{
    Debug.message("mytag n=" + elm.n);
    return 0;
} incontextof kag;
```

之后脚本里就可以写 `[mytag n=7]`。引擎不知道这个标签，它只会把标签交给 KAG3。

### 自定义脚本钩子

KAG3 在初始化的固定阶段执行几个脚本（`Initialize.tjs:201-204`、`:261-264`）：

| 时机 | 文件 |
|---|---|
| `MainWindow.tjs 加载之后 | `Override.tjs` |
| 所有初始化结束、`first.ks` 执行之前 | `AfterInit.tjs` |

两个都可选，不存在时跳过。实测在 `AfterInit.tjs` 里注册插件和标签都能生效。

**`Override.tjs` 里不能用 `kag`。** 它执行时 KAGWindow 对象还不存在，实测引用 `kag` 抛出
`Member "kag" does not exist`。要访问 `kag`，把代码放在 `AfterInit.tjs` 里。

### KAGPlugin

`Plugin.tjs` 定义了基类 `KAGPlugin`。子类重写下面的方法，再用 `kag.addPlugin(插件)` 注册
（`MainWindow.tjs:627-630`，插件保存在 `kagPlugins` 数组里）。

| 方法 | 何时调用 | 位置 |
|---|---|---|
| `onStore(f, elm)` | 保存状态到字典时 | `:1325` |
| `onRestore(f, clear, elm)` | 从字典恢复状态时 | `:1508` |
| `onSaveSystemVariables()` | 保存系统变量时 | `:1174` |
| `onStableStateChanged(stable)` | 在 `[s]`/`[l]`/`[p]` 处停下或恢复运行时 | `:2653`、`:2670` |
| `onMessageHiddenStateChanged(hidden)` | 消息层被隐藏或重新显示时 | `:3027` |
| `onCopyLayer(toback)` | 表页与背页之间复制画面时 | `:3214`、`:3326` |
| `onExchangeForeBack()` | 表页与背页交换时 | `:3338` |

调度方式是 `forEachEventHook(方法名, 函数, 参数)`（`MainWindow.tjs:606-625`）：依次取 `kagPlugins` 里的
每个插件，调用它的同名方法。基类里这些方法都是空的，所以重写时不需要调用父类的方法。

**`onStore` 的触发时机要注意**（实测）：

- `kag.tempSave(n)` 会触发 `onStore`。
- `kag.saveBookMark(n)` **不会**触发。写栞文件的函数 `saveBookMarkToFile`（`MainWindow.tjs:1843-1852`）
  直接把已有的 `pcflags` 字典写进文件，不重新保存状态。
- `pcflags` 由 `storeFlags()` 刷新，它在启动时（`:2432`）和每通过一个带页面名的标签之后（`:2518`）调用。
  所以栞里保存的是最近一次刷新时的状态。

因此，插件自己的数据如果要进栞，应在 `onStore` 里写进收到的 `f`，并保证调用 `saveBookMark` 之前
状态已经刷新过。

## 真实项目是怎样扩展 KAG3 的

以上各节是标准 KAG3 的机制。真实项目通常不满足于 `AfterInit.tjs`，会直接改系统脚本。
下面是一个真实项目的做法，只作示例。它的脚本不入库，位置是 `games-local/<项目>/system/`，
换一台机器时这个路径可能不存在。

| 做法 | 位置 | 说明 |
|---|---|---|
| 直接往 `getHandlers()` 里加标签处理函数 | `system/MainWindow.tjs` | 该项目有 237 个处理函数，标准 KAG3 是 148 个 |
| 把插件写成单独的文件 | `system/bishamon.tjs`、`system/world.tjs` | `class KAGBishamonPlugin extends KAGPlugin`，重写 `onStore`、`onRestore` |
| 在初始化脚本里注册插件 | `system/Initialize.tjs` | `kag.addPlugin(new KAGWorldPlugin(kag))` |
| 加一层回调机制 | `data/sysscn/Override.tjs` | 自己实现了 `addAfterInitCallback`，把注册推迟到初始化完成之后 |

读一个真实项目的扩展时，按这个顺序找：

1. 先看 `startup.tjs` 和 `system/Initialize.tjs`，确认它加载了哪些脚本、注册了哪些插件。
2. 在 `system/MainWindow.tjs` 里搜索 `function getHandlers`，看它在标准处理函数之外加了什么。
3. 用到的插件类一般单独成文件，搜索 `extends KAGPlugin`。
4. 项目自己加的机制（例如上面的回调）定义在它自己的 `Override.tjs` 里，不是 KAG3 的功能。

**不要把某个项目的扩展写法当成 KAG3 的标准做法。** 判断依据是：标准做法能在
`krkrz/kag3` 的系统脚本里找到出处；找不到出处的，就是项目自己加的。

## KAGEX（不是 KAG3 原生功能）

KAGEX 是在 KAG3 之上做的扩展，主要扩展图层功能。以下内容**不属于 KAG3**，标准 KAG3 里没有这些标签。

资料：

- 站点 `https://biscrat.com/krkr/docs/kagex/contents/`，本地缓存在 `.docs-cache/kagex/`。
- 这份文档是个人整理的，基于 2011 年 3 月 3 日公开的 KAGEX 版本，页面自己也写明 KAGEX 是开发版。
- 它没有公开的源码仓库。想确认实际行为，要看具体项目自带的 KAGEX 脚本。

与 KAG3 的关系：

- 文档列出 220 个标签。其中 158 个与 KAG3 同名，62 个是 KAGEX 增加的。
- KAG3 手册里有、KAGEX 文档里没有列出的只有 `cclick` 一个。
- `parse`、`voice`、`sysuiload`、`uiload` 这四个标签在文档里只有名字，没有说明。
- 上面的"用途"分类是本技能为了便于查找做的归纳，不是文档原有的分类；标签在文档里按日文的类别排列。
- KAGEX 以「ワールド拡張」插件被加载为前提，文档说默认会自动加载。这个插件的实现不在 `krkrz/kag3` 里。

KAGEX 增加的标签按用途归类（名称保持日文文档的原样）：

| 用途 | 标签 |
|---|---|
| 图层动作与层级 | `action`、`stopaction`、`wact`、`wat`、`laylevel`、`layback`、`layfront`、`ltbegin`、`ltend`、`syncmsg` |
| 多重选择与分支 | `mselect`、`mselinit`、`mseladd`、`mselopt`、`mselpos`、`mselbutton`、`select`、`seladd`、`selopt`、`seldone`、`branch`、`bradd`、`brdone` |
| 跳过、自动与回想 | `beginskip`、`endskip`、`nowaitmode`、`cancelnowaitmode`、`notextmode`、`recollection`、`endrecollection`、`stoprecollection`、`noeffect`、`showwait` |
| 延迟执行 | `td`、`wd`、`waituntil` |
| 文字与版面 | `autoindent`、`linemode`、`craftername`、`erafterpage`、`autolabel`、`next`、`nor`、`noer` |
| 界面部件 | `panel`、`slider`、`sysbutton`、`csysbutton`、`sysuiload`、`uiload` |
| 清理与其他 | `clearlayers`、`clearhistory`、`clearallmacro`、`clearplaytime`、`freesnapshot`、`func`、`img`、`forelay`、`wbl`、`set`、`parse`、`voice` |

BGM 和音效有单独的简写规则（`.docs-cache/kagex/Bgm.html`、`Se.html`）。两者都是把引擎不认识的标签名或属性名当作播放参数：

- **BGM**：以 `bgm` 开头的不认识的标签名，被当作 `[bgm]` 的 `play` 属性。例如 `@bgm01` 等同于 `[bgm play=bgm01]`。
  `[bgm]` 上不认识的属性名，同样被当作 `play` 的值。
- **音效**：以 `se` 开头的不认识的标签名，被同时当作 `[se]` 的 `name` 和 `play` 属性。
  例如 `@se01 stop=1000` 等同于 `[se name=se01 play=se01 stop=1000]`。

这些写法依赖 KAGEX 的处理，标准 KAG3 会把未知标签报成 `タグ/マクロ "..." は存在しません`。

**krkr2 对 KAGEX 有一处专门的兼容处理**：`KAGParser` 在每个标签的属性字典上加了一个隐藏成员 `taglist`。
KAGEX 用它区分"带参数的标签"和"只有名字的标签"，缺了它会拒绝创建图层对象。
依据：`cpp/core/script/kag/KAGParserEx.cpp:1414-1423`。该成员是隐藏的，脚本用 `for-in` 遍历属性时看不到它。

遇到 KAGEX 相关的问题时：

1. 先确认项目确实带了 KAGEX 脚本，以及「ワールド拡張」是否加载成功。
2. 标签的参数查 `.docs-cache/kagex/Tags.html`，不要套用 KAG3 同名标签的参数。
3. 标准做法与 KAGEX 的做法冲突时，以项目自带的脚本为准。

## 存读档

- **栞由 KAG3 写**，不是引擎的功能。文件名由 `getBookMarkFileNameAtNum` 决定，放在 `System.dataPath` 下。
- 相关方法（`MainWindow.tjs`）：`saveBookMark`（`:1930`）、`loadBookMark`（`:2015`）、
  `restoreBookMark`（`:2234`）、`storeBookMark`（`:2243`）。实测 `saveBookMark` 成功时返回 1。
- 栞的数据分两部分（`saveBookMarkToFile`，`:1849-1851`）：`core` 是引擎和 KAG3 的状态，`user` 是游戏变量 `f`。
- **只有带页面名的标签**（`*label|name`）是存档点。
- `[tempsave]`/`[tempload]` 用 `tempBookMarks` 数组，不写文件（`tempSave` 在 `:2221`）。

## KAG 的全局对象

脚本里可以直接访问（手册 `TJSTips.html`「KAG のオブジェクト構造」）：

| 名字 | 含义 |
|---|---|
| `kag` | KAGWindow 对象 |
| `kag.fore.base`、`kag.back.base` | 表页、背页的背景层 |
| `kag.fore.layers[n]`、`kag.back.layers[n]` | 前景层 |
| `kag.fore.messages[n]`、`kag.back.messages[n]` | 消息层 |
| `kag.current` | 当前操作的消息层 |
| `kag.bgm`、`kag.se[n]` | BGM、音效缓冲 |
| `kag.conductor` | 主 Conductor |

- `kag.fore.messages[0].links[n]` 可以访问消息层里的按钮、输入框等对象。
- 手册提醒：**直接修改 KAG 管理的对象后，栞不一定能恢复这些修改**。KAG 只记录图层加载了哪张图，
  不记录之后的绘制操作。需要持久化的状态要写进游戏变量 `f`。
