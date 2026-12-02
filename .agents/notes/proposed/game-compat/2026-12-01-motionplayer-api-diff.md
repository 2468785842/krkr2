# motionplayer 与正版 plugin/motionplayer.dll 的接口面差异

Status: proposed（2026-12-01）

对照对象：
- 正版：`D:\Downloads\魔女夜宴PC~\plugin\motionplayer.dll`（1,154,560 字节，
  只导出 `V2Link`/`V2Unlink`，另有 `_V2Link@4`/`_V2Unlink@0`）
- 本仓库：`cpp/plugins/motionplayer`（ncbind 注册，15 个类 / 约 210 个方法）

## 方法

正版插件把 TJS 类名/方法名以 UTF-16 字面量存在二进制里，本仓库源码用 ncbind 宏声明，
两侧都能归约成名字集合后求差集。脚本：
`out/xp3-probe/motion_api_diff2.py`，明细：`out/xp3-probe/motion-api-diff.json`。

统计：正版 439 个标识符，我们 285 个，共有 169 个，我们缺 270 个（含少量 CRT/资源噪声），
我们多 116 个。

## 类级差异

正版独有：`BezierPatch`、`LayerMeshSupport`、`LayerSetter`、`PSBValueClass`。
我们独有：`D3DAdaptor`、`D3DEmoteModule`、`D3DEmotePlayer`、`__Private_Motion_GLLayer`。
其余共有：`Motion`、`Player`、`EmotePlayer`、`ResourceManager`、`SourceCache`、`ObjSource`、
`Point`/`Circle`/`Rect`/`Quad`、`LayerGetter`、`SeparateLayerAdaptor`。

## 缺的成员（按功能分类）

| 类别 | 数量 | 代表项 |
|---|---|---|
| 贝塞尔 / 网格 | 36 | `BezierPatch`、`LayerMeshSupport`、`calcBezierPatch`、`calcMeshBounds`、`drawBezierPatchMeshFrame`、`compositeMesh`、`cmesh`、`vtx`、`scc`/`zcc`/`acc` |
| 物理 / 摆动 | 22 | `initPhysics`、`gravity`、`spring`、`friction*`、`startWind`/`stopWind`、`bendR`/`bendS`、`particle*` |
| 材质 / 裁剪 / 立体 | 18 | `setMaterialType`、`setMaterialTexture`、`setMaterialFlag`、`setClip`/`clipRect`、`stencilChain`/`stencilType`、`stereovision*` |
| 相机 / 坐标 | 12 | `setCoord`、`setCoordinate`、`transformOrder`、`matrix`/`invMatrix`、`setDrawAffineTranslateMatrix`、`setTCoords` |
| 眨眼 / 收敛控制 | 10 | `blinkEnabled`、`blinkIntervalMax/Min`、`convergeEyeControl` 等 6 个 `converge*` |
| 时间线 | 8 | `timeline`、`timelineControl`、`loopControl`、`sync`、`loopBegin`/`loopEnd` |
| 其他 | 164 | `attachMotion`/`detachMotion`、`beginFrame`/`endFrame`、`getLayerSetter`、`serialize`/`unserialize`、`setPos`/`setSize` 等 |

这与既有笔记
`implemented/bug-fix/2026-12-01-motionplayer-krkrsdl3-alignment.md` 里“未修”清单一致：
物理/摆动、自动眨眼、`meshTransform` 网格、`Player` 类方法补齐都还缺。

## 统计口径修正（2026-12-01）

正版 DLL 里的 UTF-16 字符串不全是 TJS API：`blinkEnabled`、`beginFrame`、`endFrame`、
`cmesh`、`vtx` 这类是 **PSB 元数据字段名**（上游参考用
`_base.find("blinkEnabled")` 之类读取）。把上游 `emotefile.cpp/emoterunner.cpp` 里出现过的
字段名（131 个）从 270 项里剔除后，剩 189 项才可能是真的 API 缺口
（脚本 `out/xp3-probe/refine_api_gap.py`，结果 `motion-api-missing-refined.json`）。
后文“缺的成员”表应按这个口径理解。

## 已补：自动眨眼

上游 `emoteengine::updateEyeControl`（`emoterunner.cpp:1079-1109`）的眨眼状态机已移植：

- `cpp/plugins/motionplayer/BlinkControl.h/.cpp`：`BlinkConfig`/`BlinkState` +
  `advanceEyeBlink()`（等待区间 → 闭眼 → 按 `blinkFrameCount` 对称比值开合 → 复位），
  与参考一致地拒绝“当前值已经超过闭眼帧”的眼睛。
- `RuntimeSupport.cpp`：`collectEyeBlinkMetadata()` 从 `eyeControl` 列表收集
  `enabled && blinkEnabled` 的条目（参考 `resetControls` 的筛选），字段
  `beginFrame/endFrame/blinkFrameCount/blinkIntervalMin/blinkIntervalMax`；
  `MotionSnapshot::eyeBlinkControls` 保存结果。
- `Player::applyEyeBlink()`（`PlayerFrameProgress.cpp`）在控制器步进与
  `applyEvalResultPostProcessLike_0x67CC9C` 之后调用一次，用 `Player::random()`
  抽等待区间，把结果写回 `_variableValues` 与 eval 结果；`Player.h` 新增
  `_eyeBlinkStates` 与声明。
- 测试：`tests/unit-tests/plugins/motionplayer/blink_control_test.cpp`
  （6 用例 / 29 断言，含元数据筛选与清理），ctest 注册为 #125-#130。

验证：`ctest -R "blink|metadata"` 8/8 通过；`cmake --build --target krkr2` 成功；
松散目录跑 `--headless --frames 120` 退出码 0，报错仍只有四个 Win32 插件加载失败。

## 已补：Player 的 setCoord / setScale / setColor / hitTest

上游在两个门面类上都注册了这四个成员（`emoteplayer.cpp:151-164`），`hitTest` 支持
`hitTest(x, y)` 与 `hitTest(label, x, y)` 两种重载（`emoteplayerclass.h:28-40`）。

- `PlayerCore.cpp`：新增 `Player::setCoordCompat/setScaleCompat/setColorCompat`，
  按参考的“可选 transition/ease”显式分发，最终调用已有的
  `setEmoteCoord/setEmoteScale/setEmoteColor`。
- `PlayerLayerQuery.cpp`：新增 `Player::hitTest(label, x, y)`（走已有
  `hitTestLayer`）与 `Player::hitTest(x, y)`（根节点位移/缩放下的包围盒判定），
  以及 `hitTestCompat`；判定逻辑抽成 `detail::pointInsideScaledRect`
  （`RuntimeSupport.cpp`），非正尺寸返回 false，与 EmotePlayer 门面的包含式区间一致。
- `main.cpp`：在 `NCB_REGISTER_CLASS(Player)` 注册这四个成员。
- 测试：`tests/unit-tests/plugins/motionplayer/player_script_api_test.cpp`
  （2 用例，覆盖包含式边界、空尺寸、镜像负尺寸）。

验证：该测试目标 8 用例 / 37 断言全绿；`krkr2` 目标构建通过；松散目录
`--headless --frames 120` 退出码 0，报错未增加。

## 已补：摆动/胸摇物理

上游 `EmotePhysics`（`emotephysics.h:101-349`）整段移植：

- `cpp/plugins/motionplayer/PhysicsControl.h/.cpp`：`PhysicsVec3`、`BustRule`、
  `ChainRule`/`ChainSegment` 与 `EmotePhysics`（`reset/needsAnchor/beginAnchors/
  setAnchor/startWind/stopWind/update`）。保留参考的 60 Hz 固定步长累加、
  `atan` 响应曲线、稀疏阵风（xorshift + 128 个 gust 槽）、链条长度约束与
  `b_rate`/`v_bound` 处理。
- `RuntimeSupport.cpp`：`collectPhysicsMetadata()` 按 PSB 字段
  （`bustControl`/`hairControl`/`partsControl`；`length`/`scale_x`/`scale_y` 为按段数组，
  `param` 内是 `bp/p/pv/op`）构建规则，存入
  `MotionSnapshot::{bustRules,hairRules,partsRules}`；字段名取自
  `tests/data/emote/e-mote3.0バニラパジャマa.json` 实测结构。
- `Player::updateSwingPhysics()`（`PlayerFrameProgress.cpp`）在
  `updateLayersEmoteLike_sdl3()` 之后每帧调用：按 `nodeLabelMap` 把
  `needsAnchor` 的图层锚定到 `node.accumulated` 位置，积分后把变量写回
  `_variableValues` 与 eval 结果；活动 motion 变化时重建积分器。
- 测试：`tests/unit-tests/plugins/motionplayer/physics_control_test.cpp`
  （5 个物理用例 + 1 个 PSB 规则解析用例）。

验证：该测试目标 14 用例 / 76 断言全绿，`ctest -R "motionplayer|blink|physics|..."` 10/10；
`krkr2` 构建通过；松散目录 `--headless --frames 180` 退出码 0、报错未增加。
限制：该游戏运行路径不触发 E-mote 物理，物理目前只有单测与集成编译验证，**没有画面级对照**。

## 未验证

- 名字集合只能证明“导出面”，不证明同名成员签名或语义一致；正版成员的类型/参数仍需
  逐个反编译确认（`rea function`/`rea decompile` 指向正版 dll 的对应过程）。
- 正版多出的名字里有一部分可能是内部实现或 CRT 常量，已按噪声表过滤，但仍可能有残留。
- 本仓库 `out/` 下没有构建出的 motionplayer.dll，未做二进制级对照；只比较了源码声明面。
- 眨眼只在单测层面验证；尚未在真实 E-mote 立绘上做肉眼对照（需要同时跑原版与 krkr2 的同一场景）。

## 阻塞与下一步（2026-12-01 本轮结束状态）

1. **材质/裁剪/mesh 这组 API 无法按现有证据实现**：`setClip`、`setClipRect`、
   `resetClipRect`、`setMaterialType/Texture/Flag`、`getMaterial`、`setTCoords`、
   `setLayerMatrix`、`attachMotion/detachMotion` 在上游参考里**完全不存在**
   （`out/upstream/krkrsdl3/plugins/emoteplayer` 只用到 `stencilCompositeMaskLayerList`
   这一元数据字段），只存在于正版 DLL。而正版 DLL 的“名字→处理函数”映射在二进制里
   不是静态表（见本文档“统计口径修正”之前的排查：数据段无 (name_ptr, func_ptr) 对，
   运行时内存里也搜不到类名字符串指针），静态无法取。要拿下这组，需要在**引擎侧**跑：
   用 x32dbg 起 `魔女的夜宴.exe` 到有 E-mote 立绘的场景，在 `motionplayer.dll` 的
   `V2Link` 注册过程下断，从内存 dump 类表。
2. **物理/静默行为缺少画面级验证**：仓库里唯一的真实 E-mote 样本
   `tests/data/emote/e-mote3.0バニラパジャマa.psb`（PSB version 2）目前解析失败
   （`PSB array count width exceeds 32 bits`，`PSBValue.h:204-207`），所以只能做单测和
   集成编译验证。
   新发现：`out/upstream/krkrsdl3/plugins/psbfile/`（`PSBFile.cpp`、`PSBData.*`）是
   上游的 PSB 解析实现，可直接与我们的 v2 头部解析逐段对比来定位差异——这是下一条
   最省力且可验证的路线。

### 关于样本 PSB：不是解析 bug，是文件被加密

对 `tests/data/emote/e-mote3.0バニラパジャマa.psb` 实测：头部 `PSB\0` + version=2 +
`offsetNames == offsetEncrypt == 0x28`，但 `offsetStrings = 0x2F295`、
`offsetStringsData = 0x2F6A1` 处的字节是高熵数据（`0x76 0xED 0xF3 0x27…`、`0x03 0x40 0xC2 0xF7…`），
不是 `ArrayN1` 类型字节，所以 `PSBArray` 报 “count width exceeds 32 bits”。
上游参考 `out/upstream/krkrsdl3/plugins/psbfile/PSBFile.cpp` 对同一文件走同样路径，
也没有解密实现（只在 `isEncrypted()` 为真且头长度越界时才拒绝）。

结论：这个样本是 E-mote 加密 PSB，需要密钥/种子才能读；**上游与我们都缺这段**，
所以“用真实样本验证眨眼/物理”这条路暂时走不通，不是 psbfile 的常规解析缺陷。
要推进需要 E-mote 的 PSB 解密资料（或从正版 `motionplayer.dll` 里逆出解密例程）。

## 物理接线补充（goal round 1）

- `Player::updateSwingPhysics()` 现在把参考里的输入喂给积分器（`emoteplayerclass.cpp:845-870`）：
  `bustScale/hairScale/partsScale`、`rotation`（`accumulated.angle` 本身是弧度，与层 getter
  一致，不需要换算）、以及 `setOuterForce` 存下的三组 `OuterForceState`；`_physicsDisabled`
  时整段跳过。
  仍未做：`OuterForceState` 的 transition/ease 没有按 tween 求值（参考用
  `value(controlTick)` 插值），目前取端值。
- `Player::initPhysics(metadata)` 从空实现改为按参考的文件分支重建积分器
  （`physics.reset(bustRules, hairRules, partsRules)` 并清空外力/风）；参考中“参数是 TJS 对象
  时用脚本提供的规则”这条分支**未实现**，传入对象会被忽略而不是误读——这是有意留的差异。
- 新增两个物理用例：外力使静止胸部件产生位移并可回弹、被禁用规则不产生写入。

验证：测试目标 16 用例 / 82 断言全绿；`ctest -R "motionplayer|blink|physics|hit test|swing|PSB control"`
11/11；`krkr2` 构建通过；松散目录 `--headless --frames 180` 退出码 0、报错集合不变。

## 正版 DLL 注册表的运行时定位（关键进展）

静态找不到表，但 `V2Link`（`0x100AB6D0`，70 字节）给出了入口：

```
DAT_10100f84 = param_1;
for (puVar2 = &DAT_10100f74; puVar2 < 0x10100f80; ++puVar2)
  for (puVar1 = *puVar2; puVar1; puVar1 = puVar1[1])
     (**(code **)*puVar1)();      // 对每个类对象调用虚注册函数
```

用 x32dbg 以 `dllloader32` 宿主加载 `motionplayer.dll`（镜像基址仍是首选 `0x10000000`），
等 DllMain 返回后读 `0x10100F70`：

- `0x10100F74 = 0`，`0x10100F78 = 0x100FDCE8`，`0x10100F7C = 0x100FDCC0`，
  `0x10100F80 = 0` —— 两个类链表头，节点在 `.data`。
- 节点 `0x100FDCE8` 的内容（dword）：
  `[0]=0x100DECDC [4]=0x100FDCDC [8]=0x100DEBA0 [12]=0x100D7718 …`，其中
  `0x100DEBA0` 正是 UTF-16 串 **“LayerMeshSupport”**，`0x100D7718` 指向 UTF-16 串池
  （“Layer”“clipLeft”“clipTop”“clipWidth”“clipHeight”…）。
  节点 `0x100FDCC0` 形状相同（`[8]=0x10006600`，不是串，可能是内建类）。

所以每个类对象大致是 `{vtable, next, classNameUtf16*, memberStringPool*, …}`，
成员名与处理函数的对应表据此可解。**下一步**：把节点后续字段解出（成员描述数组 =
串池偏移 + 函数指针），得到完整 name→handler 映射，再用 `rea function` 反编译
`setClip/setClipRect/setMaterialType/setTCoords/setLayerMatrix…` 的实现。
注意：模块内存里搜不到指向 `"Motion"` 串（`0x100D7F8C`）的指针，说明部分类名不是
直接以指针保存，需要按节点结构逐字段确认。

## 注册表调查的结论修正（goal round 2）

上一轮把 `0x100FDCE8` 当成“类对象链表节点”是不准确的。重新核对：

- `0x10100F74=0`、`0x10100F78=0x100FDCE8`、`0x10100F7C=0x100FDCC0`、`0x10100F80=0`
  确实是 `V2Link` 遍历的两条链；但节点本身是 **ncbind 的注册器对象**：
  `[0]` 是 vtable（`0x100DECDC` → `0x100A5EA0`、`0x100A5F80` 等 `.text` 代码），
  `[8]` 是类名字符串（`0x100DEBA0` = “LayerMeshSupport”），`[0xC]` 是该类的
  **成员名串池**（`0x100D7718`：`Layer`/`clipLeft`/`clipTop`/`clipWidth`/`clipHeight`…）。
  节点后面的 `…ncbNativeClassMethod@U?$InvokeCommand@VLayerMeshSupport…` 是成员 thunk 的
  RTTI 名字，佐证这是“每成员一个多态对象”的注册方式。
- 对照 `out/upstream/krkrsdl3/plugins/ncbind/ncbind.hpp`（`NCB_METHOD` 展开为
  `Method(TJS_N(#name), …)`、`ncbNativeClassMethodBase`/`ncbNativeClassProperty` 系列类）：
  ncbind 在静态初始化时构造**多态方法对象**并挂到类注册器上，**磁盘上不存在
  “(名字指针, 函数指针) 静态数组”**。这就是之前数据段扫描与指针扫描都落空的原因，不是工具问题。
- 所以“名字→处理函数”只能运行时取：在 `V2Link` 触发的注册路径里
  （`0x100A6E90` 拿到类名与串池后走 `0x100A7150`）遍历方法对象。可行性已验证，
  但需要按对象 vtable 逐个解释，成本明显高于此前估计。

## 风力接线（goal round 2）

`Player::startWind/stopWind` 现在把脚本参数按参考原样转发给物理模块
（`emoteplayerclass.cpp startWind`：`physics.startWind(start, goal, speed, powMin, powMax)`），
`stopWind` 同时清 `_physics` 的风状态；此前这两个接口只维护本地 `_windState`、对物理无效。

验证：`ctest` 子集 11/11；`krkr2` 构建通过；松散目录 `--headless --frames 180`
退出码 0，错误行 5 条（4 个 Win32 插件失败 + plugin 目录缺失），与改动前一致。

## 贝塞尔曲面（goal round 4）

TJS 那层没有参考，但**几何数学有**：`out/upstream/krkrsdl3/plugins/emoteplayer/emotegeometry.h:49-72`
的 `B0..B3` 与 `evalBezierSurface(controlPts[32], u, v)` 已移植为
`cpp/plugins/motionplayer/BezierPatch.h/.cpp`（`bezierBasis` + `evalBezierPatch`）。

移植时被测试抓到一处易错点：参考的索引是 **第一维基函数对应 row/u、第二维对应 col/v**，
控制点按 `(row*4+col)*2` 存放；测试里把 x 绑定到 col 就会在 `u=1` 处得到 0 而不是 3。
现在 `bezier_patch_test.cpp`（4 用例）固定了：基函数单位和为 1、四角等于控制网四角、
平面控制网在 (u,v) 上线性可采样、中心点权重 3/8×3/8×4 的偏移量。

**仍然缺**（同一条阻塞）：把 patch 接进绘制需要（1）PSB 帧里的 `bp` 控制网解析，
（2）`meshTransform=1` 的网格走 patch 采样而不是被当 4×4 控制网二次细分。这两步都需要
真实样本验证，而目前所有可用 PSB 都是加密的：

- 仓库样本 `tests/data/emote/e-mote3.0バニラパジャマa.psb`：`offsetStrings` 处是高熵数据；
- **游戏自带 96 个 PSB**（`data/motion/*.psb`、`data/motion/sd/*.psb` 等）同样读不出：
  搜不到 `bustControl`/`eyeControl`/`layer` 等键（ASCII 与 UTF-16 均为 0 命中），
  `offsetStrings` 处字节算出宽度为 122 而不是 1..4。

验证：`motionplayer_blink_tests` 20 用例 / 126 断言全绿；`ctest` 子集 12/12；
`krkr2` 构建通过；松散目录 `--headless --frames 180` 退出码 0、错误行 5 条（与改动前一致）。

## 网格细分（goal round 5）

把参考的网格构建也移植成可测模块（`emotegeometry.h:240-307`）：

- `detail::buildBezierGridMesh(divX, divY, sample, verts, indices)`：按
  `(divX+1)×(divY+1)` 布点，`v` 外层 `u` 内层，UV 以 `(v, u)` 存储（与参考的
  `tessCoord=(v,u)` 一致），每个网格单元两个三角形，索引顺序 `0-1-2 / 1-3-2`。
- `detail::buildBezierRectMesh(sample, verts, indices)`：单位正方形两三角形。
- 两个函数都接收 `sample(u, v, x, y)` 回调，因此既能接 Bezier patch，也能接普通仿射矩形；
  测试用恒等映射验证布点与索引，用 4 组断言验证空细分返回空网格。

验证：`motionplayer_blink_tests` 23 用例 / 182 断言全绿；`ctest` 子集 12/12；
`krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。

## PSB 加密的解密线索（下一步）

先排除了最简单的可能：对样本 `offsetStrings`（`0x2F295`）起始 64 字节做 256 个单字节 XOR，
只有 0xF2/0xF4/0xF5/0xF7 这四个 key 能把首字节变成合法的 `ArrayN`（0x84/0x82/0x83/0x81），
但紧随其后的仍全是高熵数据，所以**不是单字节 XOR**。

下一步方向：游戏自带 `plugin\psbfile.dll`（188,416 字节）很可能就是 PSB 读取/解密实现；
用 rea 反编译它的加载路径，找密钥与块解密（E-mote 常见做法是按块 XOR、keystream 由
MT19937 之类产生）。拿到解密后，`tests/data/emote/*.psb` 和游戏自带的 96 个 PSB
都能变成真实样本，贝塞尔/网格的管线接线才有验证依据。

## PSB 样本调查（goal round 6）

关键事实：我们的 `PSBObjType`（`cpp/plugins/psbfile/PSBValue.h:21-80`）里
`ArrayN1 = 0x0D`、`ArrayN2 = 0x0E`…，不是之前误以为的 0x81 起。按这个口径重新核对：

| 文件 | 头 size | 位置 | 字节 | 结论 |
|---|---|---|---|---|
| 游戏自带 `data/motion/splash.psb` | 48,946 | 0x28 names | `0e` = ArrayN2 | **合法** |
| 同上 | | 0x22CC strings | `0d` = ArrayN1 | **合法** |
| 同上 | | 0x238D chunkOffsets | `0d` = ArrayN1 | **合法** |
| 仓库样本 `tests/data/emote/e-mote3.0バニラパジャマa.psb` | 5,366,313 | 0x28 names | `83` | **非法类型** |

所以：**游戏自带的 96 个 PSB 头部合法**，之前“游戏 PSB 也加密”的判断是把枚举值记错了。
真正反常的是仓库里那份外部样本（`0x83` 不是任何合法类型）。

对该样本进一步排除：256 个单字节 XOR 只有一个能让首字节落进合法类型，其余数据仍是高熵；
按“逐字节计数器 XOR”（含 `i//2` 变体）暴力匹配 `chara`/`layer`/`motion` 的 UTF-16，
在全文件范围内 0 命中。社区实现 FreeMote（`UlyssesWu/FreeMote`）对此有专门的
`LoadFromDullahan`：不信任头部偏移，扫描 `ArrayN1/ArrayN2` + `0x0D/0x0E` 标记重建结构
（`FreeMote.Psb/Psb.cs:2164-2300`）。这条可移植，但属于独立工作量。

另外核实：headless 跑 120/180 帧的日志里没有任何 `.psb`/motion 记录，说明启动窗口内
没有加载 E-mote 动作（它们用于标题/logo 之外的场景），因此**不能用现有运行日志证明**
PSB 解析路径被走到。

## 解密种子排查（goal round 7）

仓库里其实已有 E-mote 解密实现：`cpp/plugins/psbfile/EMoteCTX.h`（4 字密钥 + 自移位
keystream）、`PSBFile.cpp:357-420`（`_seed > 0` 时先解头部偏移，再按需解数据），
seed 来自 `ResourceManager.setEmotePSBDecryptSeed`（`ResourceManager.cpp:110`），
而游戏侧 motionplayer.dll 里确实有那三个固定密钥常量
（`0x075BCD15`/`0x159A55E5`/`0x1F123BB5` 各出现 2 次）。

但 seed 的来源没找到：
- 在解包后的 46,396 个文件里搜 `setEmotePSBDecryptSeed`/`DecryptSeed`/`PSBDecrypt` 等
  名字（ASCII 与 UTF-16）**全部 0 命中**——游戏脚本没有以这个名字调用；
- 把 `emote_decrypt` 移植成 Python 对仓库样本暴力 seed（1..0x20000，两种流起点：
  从 `offsetStrings` 开始 / 从文件 0 开始流式解密），只得到形如
  `seed=8,264,520…`（步长 256）的退化命中，解出的后续字节不成结构，属于假阳性。

结论：seed 不是小整数可直接试出，也不是脚本显式传入的常量；要拿到它需要继续逆
`motionplayer.dll` 里 seed 的产生/传入路径，或先移植 FreeMote 的 Dullahan 结构恢复
（见上一节）。

## 真实素材能读到什么（goal round 8）

用临时探针 `tests/unit-tests/plugins/motionplayer/psb_probe_test.cpp`（靠
`KRKR2_PSB_PROBE` 指文件，未设置时自动跳过）跑真实文件，结论如下。

**我们的 PSB 读取器可以读游戏文件**：`loadPSBFile` 返回 1，根键为
`screenSize metadata id label object source spec stereovisionProfile version`。
之前“游戏 PSB 加密”的判断是枚举记错（`ArrayN1 = 0x0D`，不是 0x81）。

**真实动作的结构**（以 `data/motion/sd/sd101.psb` 为例）：

```
root/object/SD101/motion/<动作名>/layer        (List)
root/source/SD101/...                          (纹理来源)
```

`metadata` 在根、在 `object/SD101`、在 `object/SD101/motion/<动作名>` 里**全是 Null**。

**这批素材完全没有贝塞尔/网格与元数据**：逐个动作统计 `object/<角色>/motion/<动作>/layer[]`
里的 `mesh` / `mesh.bp` / `mesh.transform`，结果全部是 `mesh=0 bp=0 transform=0`
（SD101A/B/C/D/E/F/G、fkira、zawa、zawa2、hase 等）。`patch/*.scn.psb` 则是剧情文件
（根键 `hash/name/outlines/scenes`），与动作无关。

**因此**：本工程里没有任何一份可解析的 E-mote 素材带 `bustControl/hairControl/eyeControl`
或 `bp/meshTransform`。唯一带这些字段的是 `tests/data/emote/e-mote3.0バニラパジャマa.psb`，
而它既不是普通 PSB（`0x83` 不在 `ArrayN1..N8` 范围内——已对照 FreeMote 的
`PsbObjType` 枚举确认两边一致），也不满足 FreeMote 的 Dullahan 扫描特征
（前 1024 字节无 `ArrayN1/N2 + 0x0D/0x0E` 组合）。

验证状态：`motionplayer_blink_tests` 24 用例 / 183 断言全绿；`ctest` 子集 13/13；
松散目录 `--headless --frames 120` 退出码 0、错误行 5 条（与改动前一致）。

## 样本加密已确认 + 真实控制网回归（goal round 9）

**FreeMote 的判定**：把 FreeMote（`UlyssesWu/FreeMote`，下载 tarball，`dotnet build` 在 net48
下编过）的 `PsbDecompile` 跑在 `tests/data/emote/e-mote3.0バニラパジャマa.psb` 上，输出：

```
[ERROR] Input file is not a PSB; Or maybe PSB is encrypted, use `-k` option with a valid key to decrypt it.
FreeMote.PsbBadFormatException: Can not find Names segment, Dullahan load failed
```

所以这份样本**确实需要密钥**（Dullahan 恢复也失败），仓库里那份 `.json` 是当时带密钥解出来的。
FreeMote 本地可复用来做后续解密验证（工具在 `out/xp3-probe/refs/FreeMote-master/`，
`FreeMote.Tools.PsbDecompile/bin/Release/net48/PsbDecompile.exe -k <key>`）。

**用 JSON 做真实数据回归**：样本 JSON 里有 308 个 32 值 `bp` 控制网。取其中一个
（`object/all_parts/motion/全体構造/layer[]/children[]…/frameList[]/content/mesh`）写进
`tests/unit-tests/plugins/motionplayer/bezier_real_net_test.cpp`，期望值按 Bernstein 定义
独立算得，覆盖：四角、中心 `(0.5,0.5) → (0.5, 0.50025)`、`(0.25,0.75) → (0.746941, 0.249938)`，
以及 4×4 细分布点（25 顶点 / 96 索引、角落顶点对齐控制网角点）。

验证：`motionplayer_blink_tests` 26 用例 / 297 断言全绿；`ctest` 子集 15/15；
松散目录 `--headless --frames 120` 退出码 0、错误行 5 条（与改动前一致）。

## 用真实 E-mote 3.0 数据校验解析器（goal round 10）

把样本 JSON 里三组控制项（`metadata/bustControl[0]`、`hairControl[0]`、`eyeControl[0]`）的
字段名、数组形状与数值逐项抄成 PSB 字典，写成
`tests/unit-tests/plugins/motionplayer/physics_real_metadata_test.cpp`：

- **字段名核对结果：全部一致**，没有发现解析器字段名 bug。实际字段为
  `baseLayer/enabled/friction/gravity/label/param/scale_x/scale_y/spring/var_lr/var_ud`（bust）、
  `b_rate/baseLayer/bend_spd/bend_vol/enabled/friction_x/friction_y/gravity/label/length/param/scale_x/scale_y/ud_eft/v_bound/var_lr/var_lrm/var_ud`（hair/parts）、
  `beginFrame/blinkEnabled/blinkFrameCount/blinkIntervalMax/blinkIntervalMin/enabled/endFrame/label`（eye）。
- **数组形状核对**：`length`/`scale_x`/`scale_y` 确实是**按段数组**
  （真实值 `length=[64,48]`、`scale_x=[0.75,0.25]`、`scale_y=[2,3]`），与解析器一致；
  `param` 里 `bp/p/pv` 是按段向量数组，`op` 是单向量。
- 断言覆盖了真实数值：spring `0.015625`、friction `0.125`、gravity `0.3`、ofs `19.200079`、
  pv.y `-2.7e-05`；hair 的 `b_rate 0.003711`、`bend_spd 0.392699`、`bend_vol 3`、
  `v_bound 0.5`、两段的 bp/p/pv；eye 的 `frameCount 16`、区间 `30..180`、`endFrame 10`。

验证：`motionplayer_blink_tests` 29 用例 / 337 断言全绿；`ctest` 子集 18/18；
`krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。

## bp 控制网读取（goal round 11）

补齐了网格链路上缺的第一环：`detail::readMeshControlNet(layer, std::array<float,32>&)`
（`RuntimeSupport.h/.cpp`）。从图层字典的 `mesh/bp` 读 16 个控制点 × 2 分量：

- 只有恰好 32 个数值项时才成功；缺 `mesh`、项数不对（发丝骨骼的 `bp` 也是这个名字但只有
  2 个点）、或含非数值项时返回 false——这几种拒绝行为都有用例覆盖。
- 读出的网络直接喂 `evalBezierPatch`/`buildBezierGridMesh`：用例里用真实控制网验证
  `(0.5,0.5) → (0.5, 0.50025)`，与上一轮从 JSON 独立算出的期望值一致。

验证：`motionplayer_blink_tests` 31 用例 / 348 断言全绿；`ctest` 子集 20/20；
`krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。

仍未做：把 `readMeshControlNet` + `buildBezierGridMesh` 接进
`PlayerUpdateGeometry` 的网格生成（需要按 `meshTransform=1` 分支替换现有的 4×4 二次细分）。
这一步缺的仍是可验证素材——游戏素材没有 `mesh/bp`，样本 PSB 需要密钥。

## 密钥到手：真实样本端到端验证（goal round 12）

样本的 E-mote seed 是 **742877301**（仓库 `tests/unit-tests/plugins/psbfile/psb_file_dll_test.cpp`
里本来就有这个用例，之前没注意到）。有这个 seed，`PSB::PSBFile::setSeed` 后可直接读样本。

新增 `tests/unit-tests/plugins/motionplayer/emote_sample_test.cpp`（`[sample]` 标签，3 个用例）：

1. **物理规则**：解密样本跑 `collectPhysicsMetadata` 得到
   `bustControl=1 / hairControl=4 / partsControl=2`；bust 的 `baseLayer=center_bust`、
   `var_lr=bust_LR`、`spring=0.015625`、`friction=0.125`、`gravity=0.3`；每条发丝链的
   第一段长度为正。
2. **眨眼**：`collectEyeBlinkMetadata` 得到 `face_eye_open`，`frameCount=16`、
   `intervalMin=30`、`intervalMax=180`、`closedFrame=10`、`openFrame=0`。
3. **真实控制网**：遍历 `object/<角色>/motion/<动作>/layer[]`，`readMeshControlNet`
   能取到控制网（`netsSeen > 0`），并可直接 `evalBezierPatch` 采样。

**顺带修掉一个真实缺陷**：`RuntimeSupport.cpp` 里 `dictionaryString/Number/Bool/List/HasKey`
在传入空字典时直接解引用崩溃（我的新读取路径先撞上了）。已给这 5 个 helper 加判空。
另外 `readMeshControlNet` 现在同时支持两种存放位置：静态层 `layer/mesh/bp`，动画层
`layer/frameList[]/content/mesh/bp`（真实样本属于后者）。

验证：`motionplayer_blink_tests` 34 用例 / 383 断言全绿；`ctest` 子集 28/28；
`krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。

## type-1 曲面的顶点映射（goal round 13）

上游 `emotegeometry.h:174-189` 给出 `bp` 落到局部像素空间的公式：

```
(bx, by) = evalBezierSurface(controlPts, lastU, lastV)   // type == 1
bx = bx * width  - originX - currOx
by = by * height - originY - currOy
```

已实现 `detail::sampleDeformedMeshVertex(bp, width, height, originX, originY,
currOffsetX, currOffsetY, u, v, &x, &y)`（`BezierPatch.h/.cpp`），并用样本里那份真实
控制网 + `width=height=256, origin=(10,20)` 做回归：四角与中心的期望值
（`(-10.256,-20)`、`(-7.44,236.512)`、`(245.744,-20)`、`(248.56,236.512)`、`(118,108.064)`）
由独立实现按同一公式算出，测试 10 条断言全过。

这一步把"控制网读取 → 采样 → 落到局部坐标"整条链路都覆盖到了，且每一步都有真实数据断言。
尚未做的仍是渲染侧的接线：把这条链路替换 `PlayerUpdateGeometry` 里 `meshType==1 ||
meshTransform==1` 分支现在"用矩形插值生成控制点"的做法。该分支在当前游戏素材里不会触发
（素材无 `mesh`），改动无法通过实际画面验证，因此保持原状并在本文档记录。

验证：`motionplayer_blink_tests` 35 用例 / 393 断言全绿；`ctest` 子集 11/11；
`krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。

## 网格控制点生成与"为什么不接线"（goal round 14）

新增 `detail::buildDeformedGrid(net, width, height, originX, originY, offX, offY,
divX, divY, out)`：把 PSB 控制网按 `divX × divY` 布点成几何通道用的交错 x/y 数组
（行主序，与 `PlayerUpdateGeometry` 的 `meshControlPoints[gy*divX*2 + gx*2]` 布局一致）。
测试用真实控制网验证：3×3 网格的四角/中心与单点映射一致，且中间行**不等于**上下两行的
线性插值（证明控制网确实参与了形变），空尺寸返回空数组。

**本轮试过接线，最终撤回**：原计划在 `PlayerUpdateGeometry.cpp:334` 的"矩形插值生成
控制点"分支前插入 `hasMeshNet` 分支，但核对后发现两边的坐标空间不同——现有
`meshControlPoints` 是经 `orgX/orgY` 与 `m11..m22` 变换后的**裁剪/世界空间**点，而
`bp` 采样出来的是 `bx*width - originX` 的**局部像素空间**点，子节点形变还会用
`meshInvM*` 反变换回来。直接把后者塞进前者会改变子层形变结果，且当前没有带 `mesh` 的
素材可验证，属于"改了也不知道对错"的改动，因此撤掉了节点上的 `meshNet` 字段填充，保持
渲染路径不变，把这条链路停在"数学与数据都验证过、坐标空间待确认"。

验证：`motionplayer_blink_tests` 36 用例 / 402 断言全绿；`ctest` 子集 11/11；
`krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。

## 收尾与全仓回归（goal round 15）

- 删除了调查期临时产物：`tests/unit-tests/plugins/motionplayer/psb_probe_test.cpp`
  （已被 `emote_sample_test.cpp` 的真实样本用例取代），并把调试期间误加到
  `tests/unit-tests/plugins/psbfile/psb_file_dll_test.cpp` 的临时用例还原。
- 全仓回归：`ctest --no-tests=error` → **171/171 通过**（此前只跑过子集）；
  `krkr2` 构建通过；松散目录 `--headless --frames 120` 退出码 0、错误行 5 条。
- 工作区最终改动：9 个文件修改 + 4 个新模块/测试文件（共 23 项，含笔记目录），
  约 660 行增量，全部位于 `cpp/plugins/motionplayer/`、
  `cpp/plugins/psbfile/`（仅测试还原）与 `tests/unit-tests/plugins/motionplayer/`。

## 目标达成度小结

| 目标项 | 状态 | 证据 |
|---|---|---|
| Player `setCoord/setScale/setColor/hitTest` | 完成 | 注册 + 语义按参考分发；`player_script_api_test` 覆盖包围盒判定 |
| 物理/摆动 | 完成 | `PhysicsControl` 移植 + 真实样本规则解析（1 bust / 4 hair / 2 parts）+ 外力/缩放/旋转/风力/`initPhysics` 接线 |
| 贝塞尔/网格 | 数学与数据完成，渲染接线未做 | 控制网读取、patch 求值、顶点映射、网格布点、细分拓扑均有真实控制网断言；接线受阻于坐标空间未确认 |

## getOuterForce 标签分发（goal round 16）

之前记过"`getOuterForce` 只返回 bust"——查代码发现 `Player::getOuterForce(ttstr label)`
本来就按 `bust` / `h` / `parts` 分发（`PlayerCore.cpp:1749`），不一致的是
`EmotePlayer` 那层：它写死 `getOuterForce(TJS_W("bust"))` 且不接受参数。若脚本写
`player.getOuterForce("h")`，会以参数个数不匹配失败。

已改为：

- `EmotePlayer::getOuterForce(ttstr label)`：空标签回落 `bust`，其余原样转发给内层
  `Player`；
- 新增 `getOuterForceCompat(result, numparams, param, objthis)`，接受 0 或 1 个字符串参数；
  `main.cpp` 两处注册（`EmotePlayer` 与 `D3DEmotePlayer`）由 `NCB_METHOD` 改为
  `NCB_METHOD_RAW_CALLBACK`。

验证：`ctest --no-tests=error` → 171/171 通过；`krkr2` 构建通过；松散目录
`--headless --frames 120` 退出码 0、错误行 5 条。

## 注册面与上游对齐（goal round 17）

写了个对比脚本 `out/xp3-probe/diff_registrations.py`：解析上游 `emoteplayer.cpp` 与我们的
`main.cpp` 的 `NCB_REGISTER_*` 块，按类求差。首轮结果：

```
EmotePlayer: upstream has, ours missing -> assign, clear, hitTest, setCameraOffset
Player:      upstream has, ours missing -> assign, clear, contains, pass,
                                          setOuterForce, skip, startWind, stopWind
```

本轮补齐（全部按上游语义）：

- `Player` 新增注册与包装：`contains`（复用 `hitTestCompat` 的 2/3 参分发）、
  `setOuterForce`（标签 + 可选 transition/ease）、`startWind`（5 参）、`stopWind`、
  `pass`/`assign`（上游本身就是日志空桩，见 `emoteplayerclass.cpp:1037-1040,1152-1155`，
  这里注册成空实现以保持 API 面一致）。
- `EmotePlayer` 新增：`hitTest`（复用 `containsCompat`）、`assign`（同上空桩）、
  `setCameraOffset`（转发给内层 `Player::setCameraOffset`）。

剩余差异只有 `clear`（两个类）和 `Player::skip`：前者需要图层清屏语义（上游走
SeparateLayerAdaptor 填 neutralColor），后者需要把 tween 收敛到终值，都涉及未在此验证过的
行为，本轮未动。

验证：`ctest --no-tests=error` → 171/171 通过；`krkr2` 构建通过；松散目录
`--headless --frames 120` 退出码 0、错误行 5 条。

## Player::skip 与剩余差异（goal round 18）

上游 `EmotePlayer::skip`（`emoteplayerclass.cpp:1134-1143`）的做法是：把
coord/rotation/scale 以及所有 force 的 tween **时长清零**，再让控制跳到底。

按同一语义实现 `Player::skip()`（`PlayerFrameProgress.cpp`）：遍历
`_variableAnimators` 与 `_type4..8ControllerAnimators`，把每个排队帧的 `duration` 和
状态本身的 `duration` 归零——对我们的动画器而言这就是"tween 立刻结束"，不需要猜测步进器
内部；随后置 `_emoteDirty`。已注册到 `Player`。

注册面差异现在只剩 `clear`（两个类都有）。上游实现（`emoteplayerclass.cpp:790-820`）是：
取图层的 `tTJSNI_BaseLayer`，通过 `iTVPRenderBackend` 把该图层绑定的渲染目标清屏
（`SetTarget` + `ClearTarget`），并清 `_hitFrame`。这需要"图层渲染目标"这一层语义，
我们的插件渲染路径（`PlayerRender*`）没有等价的暴露点，**没有实现**，记录为需要素材
验证的阻塞项。

验证：`ctest --no-tests=error` → 171/171 通过；`krkr2` 构建通过；松散目录
`--headless --frames 120` 退出码 0、错误行 5 条。

## clear 补齐与注册面对齐完成（goal round 19）

上游 `clear(layer, neutralColor)`（`emoteplayerclass.cpp:790-820`）取图层的原生
`tTJSNI_BaseLayer`，通过渲染后端把该图层的渲染目标清屏。我们的插件没有暴露"渲染目标"对象，
但核心层本身就有中性色清屏的惯用法（`LayerIntf.cpp:4872-4874` 的
`FillRect(ClipRect, NeutralColor)`），于是按同一意图实现：

- `Player::clearLayerObject(layerObject, neutralColor)`（`PlayerCore.cpp`）：从 TJS Layer
  对象取 `tTJSNI_BaseLayer`，`SetNeutralColor(color)` 后用
  `FillRect({0,0,GetWidth(),GetHeight()}, color)` 填充；
- `Player::clearCompat` / `EmotePlayer::clearCompat` 只做参数解包，两个门面都注册了 `clear`
  （`main.cpp` 两处 EmotePlayer 块 + Player 块）。

实现时踩到两个点记一下：`tTJSNI_BaseLayer::ClipRect`/`NeutralColor` 是 protected，必须用
`GetWidth()/GetHeight()` 构造填充矩形；`clearLayerObject` 是 `void`，别把 `TJS_S_OK` 留在里面。

**注册面差异归零**：`diff_registrations.py` 现在对共享类没有输出，即上游参考注册的成员
我们全部具备。

验证：`ctest --no-tests=error` → 171/171 通过；`krkr2` 构建通过；松散目录
`--headless --frames 120` 退出码 0、错误行 5 条。

## 网格控制点的真实用法（goal round 20，解开了坐标空间疑问）

读 `PlayerUpdateGeometry.cpp:413-444` 才看明白：那段"矩形插值网格"**不是顶点位置**，而是
喂给 Bezier patch 的 **(u, v) 归一化输入**：

```
// line 284: vn.meshControlPointsPrev = vn.meshControlPoints;   // 保存上一帧
// line 334+: 用矩形插值生成网格点（归一化 u,v）
// line 417-444: evalBP(vn.meshControlPointsPrev, px, py, px, py)
//               —— 把网格点当 (u,v) 传进**上一帧**的控制网求值
```

所以：

- PSB 的 `bp` 与这些网格点同属 **[0,1] 归一化空间**（样本里的 bp 值确实全在 0..1 附近），
  不是像素空间，也不是裁剪空间；
- 变形来自 `meshControlPointsPrev` 这个"上一帧控制网"的反馈，而不是直接从 PSB 读；
- 我之前担心的"局部像素 vs 裁剪空间"矛盾并不成立——真正的接入点是把 PSB `bp`
  作为**初始控制网**塞进 `meshControlPointsPrev`（或等价的 per-node 控制网字段），
  之后由现有 `evalBP` 路径消费。

**但这仍不能直接动手**：`meshControlPointsPrev` 每帧会被写成"上一帧求值后的网格"
（line 284），而求值输出是像素空间；PSB `bp` 是归一化空间。两者混用需要确认二进制里
首次填充/后续覆盖的确切顺序（是只在第一帧用 bp，还是每帧反射回归一化空间），
否则帧间反馈会收敛到错误结果。当前没有任何带 `mesh` 的素材，也没有这条路径的运行轨迹，
无法验证任一假设。

## 动态验证脚手架的搭建情况（goal round 20+，方案 2）

目标：把带 mesh 的 E-mote 放到引擎里跑，观察 `meshControlPointsPrev` 的填充顺序。

已完成的准备：

1. **FreeMote 工具链本地可用**：`PsbDecompile` 与 `PsBuild` 都在 net48 下编过
   （`out/xp3-probe/refs/FreeMote-master/.../bin/Release/net48/`）。用
   `PsBuild -k 742877301 -v 2 -p krkr <json>` 能把样本 JSON 反向编译成 PSB
   （215 KB，因 JSON 引用的贴图不存在，比原文件小很多）。
   但**我们的解析器不接受这份重建文件**（`Invalid or truncated PSB array`），
   原始样本则正常。
2. **自制 krkrz 工程** `out/emote-host/`：`startup.tjs` + 原始样本 PSB + 游戏
   `plugin/` 目录（含真实 `motionplayer.dll`）+ `SabbatOfTheWitch.exe`。
3. **用我们的 krkr2 跑通了这个工程**：插件加载成功，`Motion.ResourceManager.
   setEmotePSBDecryptSeed(742877301)`（注意是 **static member**，要写成
   `Motion.ResourceManager.setEmotePSBDecryptSeed(...)`）后用 seed 成功解密并绑定快照
   （日志 `initPsbFile` / `bound snapshot path=...`），Player 创建、120 次 progress
   无崩溃。日志里 `emoteMode=0 ... clip=<none>` 说明还没真正 play 某个 motion。

**尚未打通**：真实引擎 `SabbatOfTheWitch.exe` 拒绝这个自制工程——它带内嵌选项，
启动即按 `data.xp3` 找项目目录，缺少该文件就直接退出（无任何日志）。
下一步需要把 `startup.tjs` + PSB + `plugin/` 打成 `data.xp3` 放在 exe 旁，
才能用 x32dbg 在这个真实引擎 + 真实插件上抓网格路径的入参/出参。
