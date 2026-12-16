# WaveSoundBuffer
<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->

- 源码：cpp/core/sound/WaveIntf.cpp, cpp/core/sound/backend/WaveImpl.cpp
- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。

共 33 个成员：方法 11，属性 21，构造函数 1。

## WaveSoundBuffer.WaveSoundBuffer（构造函数）

- 类型：构造函数
- 源码：`cpp/core/sound/WaveIntf.cpp:1070`（BEGIN 在 :1065）
- 状态：未验证
- 签名（手册）：`WaveSoundBuffer(owner)`
- 与原版差异：无记录

## WaveSoundBuffer.fade

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1126`（BEGIN 在 :1108）
- 状态：未验证
- 签名（手册）：`fade(to, time, delay=0)`
- 与原版差异：无记录

## WaveSoundBuffer.freeDirectSound

- 类型：方法
- 源码：`cpp/core/sound/backend/WaveImpl.cpp:3203`（BEGIN 在 :3195）
- 状态：未验证
- 签名（手册）：`freeDirectSound()`
- 与原版差异：无记录

## WaveSoundBuffer.getVisBuffer

- 类型：方法
- 源码：`cpp/core/sound/backend/WaveImpl.cpp:3226`（BEGIN 在 :3206）
- 状态：未验证
- 签名（手册）：`getVisBuffer(buffer, numsamples, channel, ahead=0)`
- 与原版差异：无记录

## WaveSoundBuffer.onFadeCompleted

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1189`（BEGIN 在 :1177）
- 状态：未验证
- 签名（手册）：`onFadeCompleted()`
- 与原版差异：无记录

## WaveSoundBuffer.onLabel

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1204`（BEGIN 在 :1191）
- 状态：未验证
- 签名（手册）：`onLabel(name)`
- 与原版差异：无记录

## WaveSoundBuffer.onStatusChanged

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1175`（BEGIN 在 :1162）
- 状态：未验证
- 签名（手册）：`onStatusChanged(status)`
- 与原版差异：无记录

## WaveSoundBuffer.open

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1086`（BEGIN 在 :1076）
- 状态：未验证
- 签名（手册）：`open(storage)`
- 与原版差异：无记录

## WaveSoundBuffer.play

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1096`（BEGIN 在 :1088）
- 状态：未验证
- 签名（手册）：`play()`
- 与原版差异：无记录

## WaveSoundBuffer.setPos

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1156`（BEGIN 在 :1138）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.stop

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1106`（BEGIN 在 :1098）
- 状态：未验证
- 签名（手册）：`stop()`
- 与原版差异：无记录

## WaveSoundBuffer.stopFade

- 类型：方法
- 源码：`cpp/core/sound/WaveIntf.cpp:1136`（BEGIN 在 :1128）
- 状态：未验证
- 签名（手册）：`stopFade()`
- 与原版差异：无记录

## WaveSoundBuffer.bits

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1501`（BEGIN 在 :1489）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.channels

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1515`（BEGIN 在 :1503）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.filters

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1557`（BEGIN 在 :1545）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.flags

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1529`（BEGIN 在 :1517）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.frequency

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1486`（BEGIN 在 :1476）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.globalFocusMode

- 类型：属性，static
- 源码：`cpp/core/sound/WaveIntf.cpp:1591`（BEGIN 在 :1583）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.globalVolume

- 类型：属性，static
- 源码：`cpp/core/sound/WaveIntf.cpp:1574`（BEGIN 在 :1567）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.labels

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1543`（BEGIN 在 :1531）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.looping

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1318`（BEGIN 在 :1308）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.pan

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1384`（BEGIN 在 :1374）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.paused

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1274`（BEGIN 在 :1264）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.position

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1230`（BEGIN 在 :1220）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.posX

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1406`（BEGIN 在 :1396）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.posY

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1428`（BEGIN 在 :1418）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.posZ

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1450`（BEGIN 在 :1440）
- 状态：未验证
- 手册：未记载（krkr2 的实现见上方源码位置）
- 与原版差异：无记录

## WaveSoundBuffer.samplePosition

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1252`（BEGIN 在 :1242）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.status

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1464`（BEGIN 在 :1452）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.totalTime

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1296`（BEGIN 在 :1286）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み出し専用)
- 与原版差异：无记录

## WaveSoundBuffer.useVisBuffer

- 类型：属性
- 源码：`cpp/core/sound/backend/WaveImpl.cpp:3252`（BEGIN 在 :3242）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.volume

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1340`（BEGIN 在 :1330）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

## WaveSoundBuffer.volume2

- 类型：属性
- 源码：`cpp/core/sound/WaveIntf.cpp:1362`（BEGIN 在 :1352）
- 状态：未验证
- 属性（手册）：WaveSoundBufferクラスのプロパティ (読み書き可能)
- 与原版差异：无记录

