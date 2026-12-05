# motionplayer 立绘与五官不出画：子 motion 合并、参数表与 draw 拷贝

Status: implemented

『巧克力与兰香子』（NEKOPARA Vol.0，E-mote 3.0）进入正篇后立绘不出画；修好立绘后嘴、
眉等五官实体仍不显示。本 note 记录三个独立缺陷的现象、根因与修复，三处均已解决并留有
回归手段。与参考实现 `krkrsdl3` 的同机同帧对照仍未做，见「未证实」。逐簇像素数据、
数值闭环与构建身份见同名 `.log.md`。

## 一、立绘完全不出画：子 motion 渲染项没有合并

现象：对白、语音、背景正常，角色立绘完全不显示；插件不报错，`draw()` 不抛异常。

根因：`PlayerRenderItems.cpp` 的 `appendPreparedRenderItems` 里，`nodeType == 3` 的子
Player（`motion/body_parts/...` 这类交叉引用）只在 `!emoteLikePrepare` 时合并，而
`emoteLikePrepare = isEmoteLikeMotion(runtime)` 对带 `variableList` 的 E-mote PSB 恒为真。
这类 PSB 的图标全在子 motion 里，父 motion（`全体構造`）只有结构节点，13 个项 paintBox
全是 `[1,1,-1,-1]`，被 `computeAccurateSlaClipLike_0x6C9CA8` 全部判掉，一个子层都不创建。
原注释「参考 sdl3 单棵树 walk」的假设在本移植不成立：sdl3 把子 motion 展开进同一棵树，
本移植的子 motion 是独立 Player，必须靠合并取回。

修复：

- 合并改为默认执行（`nodeType 3` 与 `nodeType 4`），保留 `KRKR2_MOTION_DISABLE_CHILD_MERGE`
  仅供 A/B。
- `PlayerDrawDispatch.cpp::setDrawAffineTranslateMatrix` 改为**只对 2×2 线性部分取逆**，
  平移量原样保留。游戏传入的是「层→屏幕」映射（本作 stand zoom 为 1.8），渲染项活在层
  空间，须撤销该映射；平移量本身是屏幕锚点，反过来会把立绘推出画布。
- 子 Player 每帧补一次 `syncParameterEntriesFromVariablesLike_sdl3()`。

验证：正篇角色完整入画，比例位置与正常立绘一致（修复前 1.8 倍、头部被裁）；仓库样例
`tests/data/emote/e-mote3.0バニラパジャマa.psb` 从 0 个图标项变为 28 个。

## 二、参数表来源与 `parameterize` 索引

根因：`Player::loadMotionParameterTableLike_sdl3` 之前优先挑 `頭部変形基礎`（15 项）而不是
正在播放的 clip，`全体構造` 只有 9 项，节点索引与表不匹配。越界后回落到
`defaultParameterEntryPtr`（表首项 `head_UD`），五官跟着头部位移参数取帧。同类问题还有两处：

1. clip 有 `parameter[]` 但**没有 clip 级 `parameterize`** 时，代码擅自把
   `defaultParameterEntryIndex` 设成 0 并硬写进每个未标注节点。参考 sdl3
   （`emotefile.cpp:1896-1916`）只在 clip 级 `parameterize` 存在时才向下传播，否则节点走
   时间轴（`emotefile.cpp:1276-1280`）。被误绑的 layout / stencil / type=3 容器拿到
   `head_UD` 的 tick。
2. 越界处理原本 `throw std::out_of_range`。参考 sdl3（`emotefile.cpp:1946-1948`、
   `1264-1271`）是 `getTickByIdx` 返回 -1 → `isNeedDraw=false`。

修复要点（`cpp/plugins/motionplayer`）：

- `PlayerCore.cpp::loadMotionParameterTableLike_sdl3`：只解析当前 clip 自己的
  `parameter[]`，去掉跨 clip 的 `preferred`(頭部変形基礎/全体構造) 与 `largest` 兜底——
  节点索引只对本 clip 有效，跨 clip 借表必然错配（15 项 vs 9 项 vs 1~3 项）。缺失时退
  `motion.root` → `root.content`。对照 sdl3 `emotefile.cpp:1879-1892`。
- 新增 `Player::clipLevelParameterizeIndex`，直接读 clip 的 `parameterize` 决定是否传播，
  不再依赖 `defaultParameterEntryIndex`（跨 motion 重载时为 -1）。
- `NodeTree.cpp`、`PlayerInternal.h`：越界不再抛异常，返回 `nullptr` 并置
  `MotionNode::parameterEntryMissing`；`PlayerUpdateGeometry.cpp` 的
  `updateLayersPhase3_Visibility` 对该标记直接 `drawFlag=false`。

效果：`全体構造` 的 `params` 15 → 9（来自「只取当前 clip」）；`paramOOR` 25 → 0，
`頭部変形基礎` 子 Player `paramNodes` 118 → 81、`paramOOR` 118 → 0，`全身変形基礎`
`paramOOR` 58 → 0（后三条来自「不再伪造默认索引」）；`■鼻`/`鼻_le` 等未标注容器变回
`p=-1`（走时间轴）。

易误读：`logEmoteInitDiagnosticsOnce` 曾把 `emptySrc` 与越界累加进同一个 `paramOOR`，
所以旧记录的「`paramOOR=25`」**不等于** 25 个节点全部越界。现已拆成 `paramOOR={}` 与
`emptySrc={}`。

## 三、五官实体不显示：draw 阶段拷贝失败

先把两个过期结论纠正掉。早期把「`face_mouth` 后续帧被裁剪、框落在 `[1255,727,...]`
这类画布外坐标、每帧 -3px」当作参数表或矩阵 bug，**这个归因是错的**：

- 那些框是 **dam（游戏每帧传入的 层→屏幕 仿射）作用在正确的子 Player 局部四边形上的
  正确结果**，数值可闭环复现（见 `.log.md`）。
- 之所以「首帧看着对、后续跑出画布」，是**开场 dam 平移动画化**：`0.5556 = 1/1.8`，平移
  从左 `190,594 → 10,774`、右 `1090,630 → 1270,810`。嘴是脸上最低元素，先越过边界，
  眼睛与腮红仍在内——这就是「只看得见眼睛+腮红」。且 -3px/帧**不是矩阵累加**：
  `accurate items=191` 恒定，框步长恰等于 dam 平移步长 2.88，同一 dam 下重算稳定。

**这是正确行为，未修，也不应修。** 用户可见性判据应取「开场 dam 动画结束后的稳定帧」，
而不是逐帧 clip reject 计数。

真正根因：item 已 prepare、框在画布内、`renderable=1`，但每帧有 5~6 个 item 在拷贝阶段
失败（`skipCopy`）→ 图层已 `SetVisible(true)` 但位图为空。加打印后确认失败的正是
`face_mouth`、`face_nose`、`face_eyebrow_l`、`face_eyebrow_r`、`face_eye_mabuta_l`、
`face_eye_mabuta_r`：全部 `meshType=1` 但 `meshDiv=(0,0)`、`meshPoints=0`，而 `corners`
是有效值。黄金 JSON 佐证：这些节点 `meshTransform=1`（能力上限），但**被选中帧的
`mesh.bp` 为空**；参考 sdl3 按帧决定（`emotefile.cpp:1359-1414`、`1526-1568`：
`frame->hasbp` → `isNeedBp`，`isNeedBp` 才走 type=1 贝塞尔，否则 type=2 仿射四边形）。本移植
把 PSB 的 `meshType` 当成无条件网格，三个拷贝分支全不满足 → `copied=false`。

修复：

- `PlayerRenderItems.cpp:647-664`：网格几何不可用（`meshControlPoints` 为空或
  `meshDivX<2` 或 `meshDivY<2`）时把 `entry.meshType` 降级为 0（仿射），与该帧 sdl3 的
  `isNeedBp=false` 一致；在 prepare 阶段统一处理，一次覆盖全部 4 个拷贝调用点。
- `PlayerRenderItems.cpp:700-710`：`bounds` 回退分支同时填 `entry.corners`。原来只填
  `paintBox`，`corners` 留全 0，`AffineCopy` 用退化四点等于画不出东西。
- `PlayerRenderTargets.cpp:1072-1088`：在既有 `KRKR2_MOTION_DEBUG_RECT` 闸门内加
  `skipCopy` 明细打印，未新增环境变量。

验证：`skipCopy` 6 → 0；rendered 面部 key 11 → 17（新增正好那 6 个，原有 key 一个不少）；
8 个 face item 的 `paintBox` 与修复前逐值相同 → 只改「能否拷贝」，未动几何。同帧 A/B（只
stash 本修复的两份文件构建 baseline）三次抓帧落在完全相同的 frame serial，嘴线/鼻影/眼睑
描边由纯肤色变为可见笔画，非面部对照区两版逐像素相同。

## 四、测试与命令（更正过期数字）

- `motionplayer_blink_tests` 实际是 **37 个用例 / 413 个断言**（旧记录的 18/18 不成立）。
  直接运行 `out/windows/debug/tests/unit-tests/plugins/motionplayer/motionplayer_blink_tests.exe`。
- `ctest -R motionplayer` 匹配不到用例：测试按 Catch2 **逐用例名**注册，二进制名不是用例名
  （加 `--no-tests=error` 时 exit 8）。正确用法是按序号：`ctest -I 155,191`（blink，37 个）
  与 `ctest -I 151,154`（snapshot，4 个）。
- 构建必须先进入 MSVC 环境（`vcvars64.bat`），否则 `C1083: 'cstring'`；并行构建偶发
  `LNK1236: corrupt or invalid COFF sections`，删对应 `.obj` 重建即可。

## 五、已被否定的假设（勿再据此修）

| 假设 | 结论与依据 |
|---|---|
| 子 Player 时间硬编码 0 / 丢 `motion.timeOffset` | **否定**。三次 merge 快照里 `口_基礎` 的 `nodePos`/`nodeM` 完全相同，两次框差恰等于 dam 平移差。 |
| 2 帧占位节点被插值到终止帧 | **否定**。`PlayerUpdateLayerEval.cpp:306-309` 夹到 `size-2`，`:515` 夹 ratio；框尺寸全程恒定。 |
| 矩阵每帧重复相乘/累积 | **否定**。`accurate items=191` 恒定，框步长 = dam 平移步长。 |
| 「画布外框」= 位置算错 | **否定**。dam ∘ 局部四边形数值闭环。 |
| 嘴/眉不显示 = 几何错位 | **否定**。是 draw 拷贝阶段留空（框在画布内、图层可见、像素纯肤色、每帧 `skipCopy`）。 |

`motion.timeOffset` 仍是**保真度缺口**（游戏 PSB 若有非 0 `timeOffset` 需要它），但与本现象
无关，单独列为待办。

## 六、未证实 / 仍存在

- **与 `krkrsdl3` 的同机同帧对照未做**（无参考环境）。只证明「五官被绘制且位置在头部框
  内」，未证明与参考实现像素一致。
- `face_eyebrow_l` / `face_nose` 的 `clipped` 计数在本段对白**未复现**（未触发），不能算
  「已修」，只是本次没有观察到。
- 开场 dam 动画期 face 部件仍有画布外 clip reject，属正确结果。
- `hasImage=0` 属正常：`GetHasImage()` 判的是目标合成图层自身（`LayerIntf.cpp:2501`），
  立绘由数百子层合成，父层不持位图。
- 嘴线在 1280×720 只有约 20 px（1~2 行），只证明「已绘制」。

## 诊断开关

`KRKR2_MOTION_DEBUG_RECT=1` 打印路由、渲染项、裁剪拒绝原因、合并矩阵、`skipCopy` 明细
（注意它还会往目标图层写红块 `(330..397, 668..689)`，与面部区不重叠，做像素对照前仍须
确认）；`KRKR2_MOTION_DUMP_PARAMS=1` 额外打印逐节点参数绑定。两者默认关闭，无其它新增开关。
专题文档见 [`MOTIONPLAYER_HEAD_FACE_FIX.md`](../../../../cpp/plugins/motionplayer/docs/MOTIONPLAYER_HEAD_FACE_FIX.md)。
