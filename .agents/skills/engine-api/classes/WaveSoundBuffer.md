# WaveSoundBuffer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/sound/WaveIntf.cpp, cpp/core/sound/backend/WaveImpl.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 33 个成员：方法 11，属性 21，构造函数 1。

## WaveSoundBuffer.WaveSoundBuffer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/sound/WaveIntf.cpp:1103`（BEGIN 在 :1098）
- 状态：未验证
- 签名（手册）：`WaveSoundBuffer(owner)`
- 与原版差异：无记录

## WaveSoundBuffer.fade

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1159`（BEGIN 在 :1141）
- 状态：未验证
- 签名（手册）：`fade(to, time, delay=0)`
- 与原版差异：无记录

## WaveSoundBuffer.freeDirectSound

- 类型：方法
- 源码：`cpp/core/sound/backend/WaveImpl.cpp:3513`（BEGIN 在 :3505）
- 状态：未验证
- 签名（手册）：`freeDirectSound()`
- 与原版差异：无记录

## WaveSoundBuffer.getVisBuffer

- 类型：方法
- 源码：`cpp/core/sound/backend/WaveImpl.cpp:3536`（BEGIN 在 :3516）
- 状态：未验证
- 签名（手册）：`getVisBuffer(buffer, numsamples, channel, ahead=0)`
- 与原版差异：无记录

## WaveSoundBuffer.onFadeCompleted

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1222`（BEGIN 在 :1210）
- 状态：未验证
- 签名（手册）：`onFadeCompleted()`
- 与原版差异：无记录

## WaveSoundBuffer.onLabel

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1237`（BEGIN 在 :1224）
- 状态：未验证
- 签名（手册）：`onLabel(name)`
- 与原版差异：无记录

## WaveSoundBuffer.onStatusChanged

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1208`（BEGIN 在 :1195）
- 状态：未验证
- 签名（手册）：`onStatusChanged(status)`
- 与原版差异：无记录

## WaveSoundBuffer.open

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1119`（BEGIN 在 :1109）
- 状态：未验证
- 签名（手册）：`open(storage)`
- 与原版差异：无记录

## WaveSoundBuffer.play

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1129`（BEGIN 在 :1121）
- 状态：未验证
- 签名（手册）：`play()`
- 与原版差异：无记录

## WaveSoundBuffer.setPos

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1189`（BEGIN 在 :1171）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.stop

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1139`（BEGIN 在 :1131）
- 状态：未验证
- 签名（手册）：`stop()`
- 与原版差异：无记录

## WaveSoundBuffer.stopFade

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1169`（BEGIN 在 :1161）
- 状态：未验证
- 签名（手册）：`stopFade()`
- 与原版差异：无记录

## WaveSoundBuffer.bits

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1534`（BEGIN 在 :1522）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.channels

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1548`（BEGIN 在 :1536）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.filters

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1590`（BEGIN 在 :1578）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.flags

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1562`（BEGIN 在 :1550）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.frequency

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1519`（BEGIN 在 :1509）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.globalFocusMode

- 类型：属性，static
- 源码：`cpp/core/sound/WaveIntf.cpp:1624`（BEGIN 在 :1616）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.globalVolume

- 类型：属性，static
- 源码：`cpp/core/sound/WaveIntf.cpp:1607`（BEGIN 在 :1600）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.labels

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1576`（BEGIN 在 :1564）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.looping

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1351`（BEGIN 在 :1341）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.pan

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1417`（BEGIN 在 :1407）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.paused

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1307`（BEGIN 在 :1297）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.position

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1263`（BEGIN 在 :1253）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.posX

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1439`（BEGIN 在 :1429）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.posY

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1461`（BEGIN 在 :1451）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.posZ

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1483`（BEGIN 在 :1473）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.samplePosition

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1285`（BEGIN 在 :1275）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.status

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1497`（BEGIN 在 :1485）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.totalTime

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1329`（BEGIN 在 :1319）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.useVisBuffer

- 类型：属性
- 源码：`cpp/core/sound/backend/WaveImpl.cpp:3562`（BEGIN 在 :3552）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.volume

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1373`（BEGIN 在 :1363）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.volume2

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1395`（BEGIN 在 :1385）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

