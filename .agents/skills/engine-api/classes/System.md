# System
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/system/SystemIntf.cpp, cpp/core/system/impl/SystemImpl.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 50 个成员：方法 23，属性 26，构造函数 1。

## System.System（构造函数）

- 类型：构造函数
- 源码：`cpp/core/system/SystemIntf.cpp:103`（BEGIN 在 :99）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.addContinuousHandler

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:177`（BEGIN 在 :164）
- 状态：未验证
- 签名（手册）：`addContinuousHandler(callback)`
- 与原版差异：无记录

## System.assignMessage

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:301`（BEGIN 在 :285）
- 状态：未验证
- 签名（手册）：`assignMessage(id, msg)`
- 与原版差异：无记录

## System.clearGraphicCache

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:218`（BEGIN 在 :212）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.createAppLock

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:769`（BEGIN 在 :754）
- 状态：未验证
- 签名（手册）：`createAppLock(key)`
- 与原版差异：无记录

## System.createUUID

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:283`（BEGIN 在 :256）
- 状态：未验证
- 签名（手册）：`createUUID()`
- 与原版差异：无记录

## System.doCompact

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:315`（BEGIN 在 :303）
- 状态：未验证
- 签名（手册）：`doCompact(level=clAll)`
- 与原版差异：无记录

## System.dumpHeap

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:777`（BEGIN 在 :773）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.exit

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:133`（BEGIN 在 :121）
- 状态：未验证
- 签名（手册）：`exit()`
- 源码还读取了第 1 到第 1 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## System.getArgument

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:735`（BEGIN 在 :720）
- 状态：未验证
- 签名（手册）：`getArgument(name)`
- 与原版差异：无记录

## System.getKeyState

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:661`（BEGIN 在 :645）
- 状态：未验证
- 签名（手册）：`getKeyState(code)`
- 源码还读取了第 2 到第 2 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## System.getTickCount

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:641`（BEGIN 在 :633）
- 状态：未验证
- 签名（手册）：`getTickCount()`
- 与原版差异：无记录

## System.inform

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:629`（BEGIN 在 :581）
- 状态：未验证
- 签名（手册）：`inform(text, caption="")`
- 源码还读取了第 3 到第 3 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## System.inputString

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:162`（BEGIN 在 :135）
- 状态：未验证
- 签名（手册）：`inputString(caption, prompt, initialString)`
- 与原版差异：无记录

## System.nullpo

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:791`（BEGIN 在 :781）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.readRegValue

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:716`（BEGIN 在 :704）
- 状态：未验证
- 签名（手册）：`readRegValue(key)`
- 与原版差异：无记录

## System.removeContinuousHandler

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:193`（BEGIN 在 :180）
- 状态：未验证
- 签名（手册）：`removeContinuousHandler(callback)`
- 与原版差异：无记录

## System.setArgument

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:750`（BEGIN 在 :739）
- 状态：未验证
- 签名（手册）：`setArgument(name, value)`
- 与原版差异：无记录

## System.shellExecute

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:681`（BEGIN 在 :665）
- 状态：未验证
- 签名（手册）：`shellExecute(target, param="")`
- 与原版差异：无记录

## System.showVersion

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:799`（BEGIN 在 :795）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.system

- 类型：方法，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:700`（BEGIN 在 :685）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.terminate

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:119`（BEGIN 在 :109）
- 状态：未验证
- 签名（手册）：`terminate()`
- 源码还读取了第 1 到第 1 个参数（手册的签名里没有）；是否可用未验证，用前先读源码
- 与原版差异：无记录

## System.toActualColor

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:210`（BEGIN 在 :196）
- 状态：未验证
- 签名（手册）：`toActualColor(color)`
- 与原版差异：无记录

## System.touchImages

- 类型：方法，static
- 源码：`cpp/core/system/SystemIntf.cpp:254`（BEGIN 在 :221）
- 状态：未验证
- 签名（手册）：`touchImages(storages, limitbytes=0, timeout=0)`
- 与原版差异：无记录

## System.appDataPath

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:837`（BEGIN 在 :830）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.dataPath

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:847`（BEGIN 在 :840）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.desktopHeight

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:946`（BEGIN 在 :939）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.desktopLeft

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:916`（BEGIN 在 :909）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.desktopTop

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:926`（BEGIN 在 :919）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.desktopWidth

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:936`（BEGIN 在 :929）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.drawThreadNum

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:415`（BEGIN 在 :409）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## System.eventDisabled

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:353`（BEGIN 在 :347）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## System.exeBits

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:439`（BEGIN 在 :427）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.exeName

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:858`（BEGIN 在 :849）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.exePath

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:817`（BEGIN 在 :810）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.exitOnNoWindowStartup

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:463`（BEGIN 在 :457）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.exitOnWindowClose

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:401`（BEGIN 在 :395）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## System.graphicCacheLimit

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:367`（BEGIN 在 :361）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## System.osBits

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:449`（BEGIN 在 :442）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.osName

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:387`（BEGIN 在 :380）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.personalPath

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:827`（BEGIN 在 :820）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.platformName

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:377`（BEGIN 在 :370）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.processorNum

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:425`（BEGIN 在 :418）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.savedGamesPath

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:868`（BEGIN 在 :861）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.screenHeight

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:906`（BEGIN 在 :899）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.screenWidth

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:896`（BEGIN 在 :889）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.title

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:886`（BEGIN 在 :879）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## System.touchDevice

- 类型：属性，static
- 源码：`cpp/core/system/impl/SystemImpl.cpp:956`（BEGIN 在 :949）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## System.versionInformation

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:339`（BEGIN 在 :332）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## System.versionString

- 类型：属性，static
- 源码：`cpp/core/system/SystemIntf.cpp:329`（BEGIN 在 :322）
- 状态：未验证
- 属性（手册）：Systemクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

