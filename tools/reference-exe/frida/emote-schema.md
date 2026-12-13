# E-mote 调用/状态差分格式（JSONL）

与 [schema.md](schema.md)（TJS 执行轨迹）和 tjsdiff.py（TJS 表达式对拍）同一套约定：
一行一个事件、UTF-8 无 BOM、类型名用引擎自己的拼写、不带用户名与对白原文。
本格式只服务 motionplayer / emoteplayer 的原生调用与结构体差分：原版 exe 用 Frida 读内存，
本仓库插件用 KRKR2_MOTION_STATE_DUMP=<file> 写同名事件，emotediff.py 按帧对齐比对。

## 公共字段

| 字段 | 类型 | 说明 |
|---|---|---|
| seq | int | 会话内递增序号，从 1 开始 |
| kind | string | C 调用前 / R 返回 / S 帧状态快照 |
| frame | int | 引擎帧序号（两侧同源：progress() 被调用一次记一帧） |
| func | string | 原生函数名，统一用 Player.playTimeline 形式（类名.方法名） |

## kind = C：调用前

| 字段 | 必填 | 说明 |
|---|---|---|
| args | 是 | [类型, 值] 数组，顺序与 C++ 形参一致 |
| self | 否 | 可选自述（如 player=0x1234），仅调试用，不参与断言 |

## kind = R：返回

| 字段 | 必填 | 说明 |
|---|---|---|
| ret | 是 | [类型, 值]；void 写 ["void",""] |
| out | 否 | 出参/被改写字段的前后对照：{"字段":["before","after"]} |
| memory | 否 | 函数读写的关键结构体字段快照 |

## kind = S：帧状态快照

一帧一条，只在两侧都处于"立绘在画面内"的帧采。

    {"seq":42,"kind":"S","frame":120,"params":[["body_UD",-9.7]],
     "nodes":[{"i":7,"label":"body","pos":[12.5,340.0,0.0],"angle":0.5,"scale":[1.0,1.0],"opacity":255}]}

| 字段 | 说明 |
|---|---|
| params | [变量名, 值]，值统一为原始值（非归一化刻度）；顺序按 PSB 声明序 |
| nodes | 按 DFS 序的数组，i 为节点下标；pos 三项按 PSB 的 x/y/z |
| label | 可选；原版侧 ttstr 读取失败时省略，不写空串 |

## 数值与类型约定

- Real 统一保留 6 位有效数字（%.6g），两侧同规则归一化后再比，避免浮点尾差；
- Integer 用十进制整数；String 用原值，超过 40 字符截断并以 ... 结尾；
- 缺失值与 void 不同：缺失省略该字段，void 写 ["void",""]；
- 节点下标 i 是 DFS 序，不是内存顺序：原版侧按 child 链走，我方侧按 runtime.nodes（已是 DFS 序）。

## 原版侧取值来源（vol0 emoteplayer.dll）

| 语义 | 来源 |
|---|---|
| 参数表 | player+0x2E8 / player+0x2EC，entry stride 0x30，id +0x00、value +0x20 |
| 节点到参数 entry | node+0x4 |
| 节点位置 | node+0x4D8/0x4E0/0x4E8 |
| 节点矩阵 | node+0x68/0x70/0x78/0x80 |
| origin / clip | node+0xD8/0xE0、node+0xC8/0xD0 |
| 顶点遍历入口 | RVA 0x2ECD0（每帧一次，作为 frame 计数点） |

以上按 vol0 实测；换作品必须重新定位并用 r2_psbprobe.js 一类探针验证首帧合理再采信。


## this 指针与对象结构（关键）

C++ 成员函数的第一个参数是 `this`，指向类实例。**地址本身跨进程不可比**，所以差分把它拆成两件事：

1. **对象身份**：两侧各自给实例分配一个稳定 id（按构造序，如 `Player#1`），差分按 id 对齐，
   而不是按地址。指针字段一律记成"指向哪个对象 id"或 `null`，绝不记原始地址。
2. **对象结构内容**：按字段映射表逐字段取语义值。结构不同（一侧有、一侧无）必须显式报出，
   不能当作"缺失忽略"。

### C 事件的 self 字段

```json
{"seq":7,"kind":"C","frame":120,"func":"Player.setVariable",
 "self":{"id":"Player#1","class":"EmotePlayer","fields":{"playing":1,"animating":0,"tick":120.0,"nodeCount":26}},
 "args":[["String","body_UD"],["Real",-9.7],["Real",0],["Real",0]]}
```

| 字段 | 说明 |
|---|---|
| id | 稳定身份，两侧同规则生成（按构造序），不含地址 |
| class | 语义类名：EmotePlayer / Player / emotemotionref / emotevar |
| fields | 该对象的结构体关键字段，按映射表的语义名 |

### 新增 kind = O：被引用对象快照

当入参或字段是指向另一个对象的指针时，单独出一条 `O`，用 id 串起来，便于比对对象图形状：

```json
{"seq":8,"kind":"O","frame":120,"id":"entry#5","class":"emotevar",
 "fields":{"id":"body_UD","rangeBegin":-30.0,"rangeEnd":30.0,"value":-9.7,"mode":1}}
```

### 字段映射表（vol0 emoteplayer.dll 到本仓库实现）

差分按"语义名"对齐；原版偏移与我方字段的对应关系必须写进本表，改布局后同步更新。

| 语义名 | 原版 emoteplayer.dll（vol0） | 本仓库字段 |
|---|---|---|
| player 参数表头 | player+0x2E8 / +0x2EC（begin/end） | `PlayerRuntime::parameterEntries` |
| player 节点数组 | player+0x64 / +0x68（begin/end，stride 0x8A0） | `PlayerRuntime::nodes`（`std::deque<MotionNode>`） |
| player tick | 待定位 | `Player::_frameTickCount` |
| player playing | 待定位 | `Player::_allplaying` |
| entry id | entry+0x00（ttstr） | `MotionParameterEntry::id` |
| entry rangeBegin/End | 待定位（+0x08/+0x10/+0x18/+0x28 候选） | `rangeBegin` / `rangeEnd` / `rangeScale` |
| entry value | entry+0x20（f64） | `MotionParameterEntry::value` |
| node 到 entry | node+0x4（指针） | `MotionNode::parameterEntry` |
| node pos | node+0x4D8 / 0x4E0 / 0x4E8 | `AccumulatedState::posX/posY/posZ` |
| node 矩阵 | node+0x68 / 0x70 / 0x78 / 0x80 | `AccumulatedState::m11/m12/m21/m22` |
| node origin | node+0xD8 / 0xE0 | `MotionNode::originX/originY` |
| node clip | node+0xC8 / 0xD0 | `MotionNode::clipW/clipH` |
| node angle/scale/opacity | 待定位 | `AccumulatedState::angle/scaleX/scaleY/opacity` |

标注"待定位"的项，在原版侧第一次采集时必须先用 `r2_psbprobe.js` 一类探针验证
（首帧数值合理、随参数变化方向正确）再写进报告，不能凭偏移猜。

### 结构一致性判定

- 字段齐全且语义值一致 ⇒ 结构一致；
- 一侧缺失该字段 ⇒ 报 `structure_gap`，这是最严重的差异类型（往往是"方法没实现/结构没建"）；
- 类型不同（如原版 int、我方 double）登记为 `type_mismatch` 并归一化后继续比，不静默放过；
- 数组类字段（nodes/entries）先比**长度**，长度不同直接判分歧，不逐元素比。

## 对齐与判定

- 按 (frame, kind, func, ordinal) 对齐 C/R；S 按 frame 对齐。
- 第一处不一致就是根因点，报告要落到四项：函数、入参、内存字段、原版值 vs 我方值。
- 允许的差异必须在比对报告里显式登记（例如原版 animating 用 int、我方用 bool），不得静默归一化。
