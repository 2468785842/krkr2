# motionplayer 立绘不出画：子 motion 渲染项没有合并

Status: implemented（合并已默认开启；头部组定位仍未解决）

## 现象与证据

『巧克力与兰香子』（NEKOPARA Vol.0，E-mote 3.0）进入正篇后，对白、语音、背景都正常，
角色立绘完全不显示；日志里没有插件报错，`draw()` 也不抛异常。

用无头 stdio 复现（`out/game-compat/neko0`，`--rpc=stdio`，逐帧点击到
`start.ks` 对白），在插件里加计数后得到：

| 指标 | 合并前 | 合并后 |
|---|---|---|
| `preparedRenderItems` | 17 | 299（游戏）/ 199（仓库样例） |
| 其中图标项 `src/...` | **0** | 39 / 28 |
| paintBox 有效项 | **0** | 255 / 155 |
| `renderAccurateSla` 实际绘制 | **0** | 31 / 5 |
| 目标图层子层数 | 0 | 440 |

父 motion（`全体構造`）只有结构节点，13 个项 paintBox 全是 `[1,1,-1,-1]`，
被 `computeAccurateSlaClipLike_0x6C9CA8` 全部判掉，一个子层都不创建，
屏幕上自然什么都没有。

## 根因

`cpp/plugins/motionplayer/PlayerRenderItems.cpp` 的 `appendPreparedRenderItems`
里，`nodeType == 3` 的子 Player（`motion/body_parts/...` 这类 `motion/` 交叉引用）
只有在 `!emoteLikePrepare` 时才合并。`emoteLikePrepare = isEmoteLikeMotion(runtime)`，
对带 `variableList` 的 E-mote PSB 恒为真，于是子 motion 的图标项一个都不进列表。

这类 PSB 的图标全在子 motion 里（父 motion 只有结构），所以列表里没有任何可画项。
注释里"参考 sdl3 单棵树 walk"的假设在本移植里不成立：sdl3 的节点树把子 motion
展开进同一棵树，而本移植的子 motion 是独立 Player，必须靠合并取回。

## 实现

- 合并改为默认执行（`nodeType 3` 子 Player 与 `nodeType 4` 粒子子节点都合并）；
  保留 `KRKR2_MOTION_DISABLE_CHILD_MERGE` 仅供 A/B。
- `PlayerDrawDispatch.cpp` 的 `setDrawAffineTranslateMatrix` 改为**只对 2×2 线性部分取逆**，
  平移量原样保留。游戏传进来的是「层→屏幕」映射（本作 stand zoom 表现为 1.8），
  渲染项活在层空间，必须撤销这个映射；平移量本身就是屏幕锚点，反过来会把立绘推出画布。
- 子 Player 每帧补一次 `syncParameterEntriesFromVariablesLike_sdl3()`。
- 诊断开关（默认关闭）：`KRKR2_MOTION_DEBUG_RECT` 打印路由/渲染项/裁剪拒绝原因/合并矩阵。

## 验证

- 游戏正篇截图里角色完整入画，比例与位置和正常立绘一致（修复前是 1.8 倍、头部被裁）。
- 仓库样例 `tests/data/emote/e-mote3.0バニラパジャマa.psb` 从 0 个图标项变为 28 个。
- `motionplayer_blink_tests` 18/18 通过。

## 未解决：脸部五官

参考实现（`D:\Users\LiDon\CLionProjects\krkrsdl3-main\out\windows\Debug\krkrsdl3.exe`，
参数直接用游戏目录里的 `data.xp3`）在同一个游戏里五官完整：标题 → GAME START →
对白，巧克力和香草的眼睛、腮红、嘴都正常。所以这是有明确对照目标的可修问题。

我们这边：脸部裁剪项从 157 降到 51，`_kage`（眼睑/阴影）系列已经画出来且位置正确
（`face_eye_kage_l [121,486,168,529]` 落在 `輪郭00 [121,421,216,539]` 内），
但实体五官在**后续帧**被裁剪（`face_mouth` clipped=3、`face_eyebrow_l` clipped=8、
`face_nose` clipped=4，框落在 `[-16..-2, 682..698]` 这类画布外坐标）。
首帧 item dump 里同一个嘴部件还在正确位置 `[154,510,191,537]`，
说明问题是逐帧变换/选帧，不是固定偏移。

`emote first eval` 显示这些参数化节点在 tick=0 时解析到的是结构源：

```
mouth_talk[p2 id=face_talk tick=0.00  src=blank/331:431:165:215]
face_eyebrow[p14 id=face_eyebrow tick=0.00 src=blank/158:208:79:104]
22 param nodes missing src
```

### 参数表来源错误（已修，2026-12-04）

`Player::loadMotionParameterTableLike_sdl3` 之前优先挑 `頭部変形基礎`（15 项）而不是正在
播放的 clip，导致 `全体構造`（9 项）的节点索引与表不匹配，越界节点回落到默认项
（`head_UD`），五官因此跟着头部位移参数走。

改为**优先使用当前 clip 的参数表**（`selectActiveClip()` 且有 `parameter` 时）。

效果（同一份游戏、同一段对白）：

- `emote init diag` 的 `params` 从 15 变成 9，与 PSB `全体構造.parameter` 一致；
- 眼睛出来了：`face_eye_*`（瞳、高光、睫毛）正常绘制，位置在头部框内；
- 仍缺嘴和眉（`face_mouth`、`face_eyebrow`），它们挂在其它子 Player 上，
  需要按同一原则核对该子 Player 的参数表（节点 dump 显示子 Player 的
  `tableSize` 有 3 和 1 两种，索引各自在范围内，但是否取到正确 id 还要再验）。


`emote init diag`（样例 `全体構造`，26 节点）：

```
params=15 paramNodes=25 paramOOR=25
paramTable=[head_UD=30.00, head_LR=30.00, face_talk=0.00, head_slant=30.00, ...]
```

- PSB 里 `全体構造.parameter` 只有 **9** 项（`move_UD/move_LR/body_slant/act_sp/body_UD/
  body_LR/head_slant/head_UD/head_LR`），节点 `parameterize` 取值 0..8 全部在范围内；
- 运行时表却有 15 项，且 25 个参数节点**全部越界**（`paramOOR=25`）；
- 越界节点回落到 `defaultParameterEntryPtr`（= 表首项 `head_UD=30`），
  于是节点 dump 里 `■鼻/■目/■口` 全部显示 `tick=30` —— 五官拿到的是头部位移参数，
  取到错误帧/错误变换，这正是首帧看似正常、之后漂走的表现。

下一步：修正参数表构建与 `parameterize` 索引解析（表长度、`defaultParameterEntryPtr`
的指向、子 Player 的参数表来源），使 25 个参数节点落到各自正确的 id 上。
节点级证据可用 `KRKR2_MOTION_DEBUG_RECT=1` 的 `motion debug: node[…]` 打印复现。

诊断命令：`KRKR2_MOTION_DEBUG_RECT=1` 会打印路由、渲染项、裁剪拒绝框、
参数化节点被丢弃的原因（`motion debug: reject`）、合并矩阵。
