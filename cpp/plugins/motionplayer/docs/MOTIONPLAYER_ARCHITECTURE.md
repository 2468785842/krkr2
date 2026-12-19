# MotionPlayer 架构概览

> **文档索引：** [`README.md`](README.md)  
> **文档版本：** 2026-06-08  
> **代码路径：** `cpp/plugins/motionplayer/`  
> **样本数据：** [`tests/unit/data/emote/e-mote3.0バニラパジャマa.json`](../../../../tests/unit/data/emote/e-mote3.0バニラパジャマa.json)（由同名 `.psb` 经 `psbfile` 导出，**非运行时格式**）
> **API 与脚本用法：** [`MOTIONPLAYER_API_GUIDE.md`](MOTIONPLAYER_API_GUIDE.md)  
> **PSB 字段字典：** [`MOTIONPLAYER_PSB_STRUCT.md`](MOTIONPLAYER_PSB_STRUCT.md)  
> **渲染调试：** [`MOTIONPLAYER_RENDER_TEST.md`](MOTIONPLAYER_RENDER_TEST.md)

---

## 1. 概述

MotionPlayer 是 M2 Inc. 为 KiriKiri / TVP 提供的 **Motion / E-mote** 插件在 KrKr2 中的实现。原版 Windows 上分为 `motionplayer.dll`（MTN 场景动画）与 `emoteplayer.dll`（PSB 立绘）；本仓库将二者 **合并为静态库** `motionplayer`，经 `krkr2plugin` 链入引擎。

| 产品线 | 文件扩展名 | 脚本播放器 | 典型用途 |
|--------|------------|------------|----------|
| **E-mote** | `.PSB` | `Motion.EmotePlayer` | 立绘、口型/眨眼、差分 Timeline、物理 |
| **Motion** | `.MTN` | `Motion.Player` | KAG `[motion]`、场景特效、按钮 Hit |

脚本按 **扩展名** 选择播放器，与 PSB 根字段 `object.*.type` 无严格一一对应（e-mote 3.0 常见 `type: 0` 仍走 `EmotePlayer`）。

---

## 2. 分层架构

```mermaid
flowchart TB
    subgraph tjs [TJS2 脚本层]
        INIT[motion.tjs 加载插件]
        MRM[MotionResourceManager]
        ASM[AffineSourceMotion.tjs]
        GFX[GFX_Motion.tjs / KAG]
    end

    subgraph ncb [ncbind 绑定层]
        MAIN[main.cpp]
        EP[EmotePlayer]
        PL[Player 同名类]
        RM[ResourceManager]
        SLA[SeparateLayerAdaptor]
    end

    subgraph core [C++ 核心]
        EF[PlayerMotionLoad + PSBFile]
        META[PlayerTimeline / metadata]
        OBJ[NodeTree / MotionNode]
        NODE[MotionNode / PlayerInternal]
        TL[PlayerTimeline / PhysicsControl]
        REN[PlayerRenderItems + PlayerRenderExecute]
    end

    subgraph engine [KrKr2 引擎]
        LAYER[tTJSNI_BaseLayer]
        BLIT[AffineBlt / 网格变形]
    end

    INIT --> MRM
    ASM --> EP
    GFX --> PL
    MRM --> RM
    EP --> RM
    PL --> RM
    MAIN --> EP
    MAIN --> PL
    RM --> EF
    EP --> EF
    EF --> META
    EF --> OBJ
    OBJ --> NODE
    EP --> REN
    REN --> LAYER
    LAYER --> BLIT
```

### 2.1 职责划分

| 层级 | 职责 |
|------|------|
| **脚本** | 插件加载、资源引用计数、仿射合成、KAG 标签到 `setVariable` / `playTimeline` 的映射 |
| **EmotePlayer** | TJS 属性/方法壳；持有运行时状态、当前 motion、时钟 `clockPassed` |
| **PlayerRuntime** | PSB 解析、节点树构建、变量/Timeline/物理/眨眼更新（`PlayerCore.cpp`、`NodeTree.cpp`） |
| **PlayerRenderItems** | 节点树遍历、`progress` 求值、渲染项收集、子 motion 合并 |
| **PlayerRenderExecute** | Bezier 网格细分、`AffineBlt` 三角形贴片 |
| **psbfile** | `PSBFile` 二进制读表、`readAllObjs` 导出 JSON（调试用） |

> **说明：** 注释中「EmotePlayer 和 Player 是一个玩意」指 KrKr2 当前实现里 **立绘逻辑集中在 `EmotePlayer` + `emotefile`**；原版 Windows 的 `Motion.Player` 是更重的 MTN/子 Player 树实现，本仓库 `Player` 类与 `EmotePlayer` 并列注册，MTN 路径仍在演进中。

---

## 3. 源码模块图

> **2026-12-04 校正：** 本节旧版列出的 `emoteplayerclass.*`、`emotefile.h`、
> `EmoteFileCore.cpp`、`EmoteMetadata.cpp`、`EmoteMotion.cpp`、`EmoteNode.cpp`、
> `EmoteTimeline.cpp`、`EmotePhysics.cpp`、`EmoteFrame.cpp`、`EmoteInternal.cpp`、
> `EmoteTVPRenderer.cpp` **在本仓库中均不存在**——那是上游 sdl3 参考实现
> （工作区 `out/upstream/krkrsdl3/plugins/emoteplayer/`）的文件名。下述模块图已按
> `cpp/plugins/motionplayer/` 实际 51 个源文件重写。

```
cpp/plugins/motionplayer/            (51 个 .cpp/.h，约 2.4 万行)
├── main.cpp                 722    # ncbind：motionplayer.dll / emoteplayer.dll 双模块名注册
├── Player.h                 796    # Player 类声明
├── PlayerInternal.h        1766    # 内部数据结构：MotionNode 树、结构源判定、缓存布局
├── MotionNode.h             464    # 节点/帧数据模型（nodeType、paintBox、parameterize）
├── NodeTree.h/.cpp       25/391    # 节点树构建与遍历
│
├── 加载与资源
│   ├── PlayerMotionLoad.cpp      302   # PSB/MTN 装载、motion/clip 列表
│   ├── PlayerResource.cpp         92   # 资源注册
│   ├── ResourceManager.h/.cpp  58/289  # NCB loadSource 入口；含未防护的 TVPGetPlacedPath
│   ├── SourceCache.h/.cpp    231/685   # 贴图源缓存与候选生成调用
│   └── RuntimeSupport.h/.cpp 540/2081  # 通用运行时支撑：路径、日志、仿射、边界
│
├── 更新与求值
│   ├── PlayerCore.cpp           1757   # 主循环、参数表加载（§2.4 的优先级在此）
│   ├── PlayerFrameProgress.cpp  1063   # frameProgress 全量路径
│   ├── PlayerUpdateLayers.cpp    200   # updateLayers + 可见性（bitmask）
│   ├── PlayerUpdateLayersInternal.h 486
│   ├── PlayerUpdateLayerEval.cpp 1004  # 逐层 eval
│   ├── PlayerUpdateGeometry.cpp  943   # 变形/网格顶点
│   ├── PlayerUpdateParticles.cpp 922   # 粒子（nodeType 4）
│   ├── PlayerUpdateChildMotion.cpp 637 # 子 motion 递进
│   ├── PlayerUpdateAnchor.cpp    159   # 锚点
│   └── PlayerVariable.cpp        628   # setVariable/getVariable 与 clamp/eval 后处理
│
├── 绘制
│   ├── PlayerDrawDispatch.cpp    322   # 绘制入口；drawAffineMatrix 取逆（§4.2）
│   ├── PlayerRenderItems.cpp    1264   # prepareRenderItems、子 motion 合并、逐顶点应用仿射
│   ├── PlayerRenderTargets.cpp  1688   # 画布尺寸、SLA 子层创建、调试红块
│   ├── PlayerRenderExecute.cpp  1109   # 实际提交绘制
│   ├── PlayerRenderInternal.h/.cpp 88/977 # 渲染内部：源解析、探测
│   ├── PlayerRender.cpp           67   # 渲染薄封装
│   └── PrivateMotionGLL.h/.cpp  40/908 # SLA 私有 Layer、SetSize、GLL 适配
│
├── 适配与周边
│   ├── EmotePlayer.h/.cpp    269/868   # E-mote 对外播放接口
│   ├── SeparateLayerAdaptor.h/.cpp 129/407 # SeparateLayerAdaptor
│   ├── D3DAdaptor.h/.cpp      84/191   # D3D 适配
│   ├── D3DEmoteModule.h           39
│   ├── PlayerLayerQuery.cpp      348   # Layer 尺寸/变体查询
│   ├── PlayerTimeline.cpp        600   # metadata 时间轴
│   ├── HitTestInternal.h          86
│   ├── BezierPatch.h/.cpp     58/134   # Bezier 网格求点
│   ├── BlinkControl.h/.cpp    34/56    # 眨眼控制
│   ├── PhysicsControl.h/.cpp 349/105   # 物理控制（无仿真）
│   ├── MotionNodeBridge.cpp       96
│   └── docs/                           # 本文档、API 指南、progress 对照
```

依赖：`psbfile`（`PSB::PSBFile`）、`krkr2plugin`、OpenCV（贴图解码）、glm（矩阵）。
`cpp/third_party/` 不参与本插件。

---

## 4. 运行时数据流

### 4.1 加载

```
ResourceManager::load(path)
  → emotefile::load(path)
      → PSBFile::loadPSBFile
      → emotefile::GenerateAniTree()
           ├─ spec → isKrkr / colorType
           ├─ metadata → emotemetadata
           ├─ object   → map<chara, emoteobject>
           ├─ screenSize → _limitArea 基准
           ├─ source   → 贴图/icon 字典
           └─ 扫描 motion 树计算 syncTime
  → 返回 file->root() 给 TJS（Dictionary，含 metadata 等）
```

脚本侧（`AffineSourceMotion`）：

1. `motion_manager.load("xxx.psb")` 得到 `metadata`
2. `new Motion.EmotePlayer(rm)`，`motionKey` = 放置路径
3. `chara` / `play(metadata.base.motion)` / `initPhysics(metadata)`

### 4.2 每帧更新（E-mote）

```
AffineSourceMotion.drawAffine
  → setCoord / setScale / setRotate / setVariable…
  → _player.progress(interval_ms)
  → _player.draw(SeparateLayerAdaptor | Layer)
```

`EmotePlayer::progress` 核心分支（`PlayerFrameProgress.cpp`）：

| 条件 | 行为 |
|------|------|
| 变量表非空（E-mote 立绘） | 更新眼/眉/时间轴控制；motion `progress(0, …)`（时间轴驱动变量，节点 tick 传 0） |
| 否则（偏 MTN / 无变量表） | `clockPassed` 推进；`progress(clockPassed, …)`；到 `lastTime` 或 `syncTime` 停止 |

### 4.3 绘制

```
EmotePlayer::draw(layer)
  → PlayerDrawDispatch::draw
      ├─ queryLayerCanvasSize（失败回退 activeMotion 尺寸）
      ├─ PlayerRenderItems::prepareRenderItems（含子 motion 合并）
      ├─ PlayerRenderExecute：Bezier 网格 + AffineBlt 三角形贴片
      └─ 逐顶点应用 drawAffineMatrix 后提交到目标 Layer
```

`SeparateLayerAdaptor` 在 `AffineLayer` 上提供独立子 Layer，避免污染父层像素（`entryOwner` 时引用计数创建）。

### 4.4 MultiCache

路径形如 `a.psb:b.psb` 时，`play` 会对 `cacheData` 中多个 `emotefile` 调用 `addEmoteFile` 交叉挂载，便于双角色共享资源解析。

---

## 5. 内存对象模型（C++）

与 JSON / PSB 字段的对应关系：

```
emotefile
├── _metadata: emotemetadata
│   ├── base: chara, motion          ← metadata.base
│   ├── _varList: map<label, float>  ← metadata.variableList（仅 label，初值 0）
│   ├── _timelineControl[]           ← metadata.timelineControl
│   ├── _eyeControl / _eyebrowControl
│   ├── _hairControl / _partsControl / _bustControl
│   └── _selectorControl / _attrcomp
├── _objects: map<string, emoteobject*>
│   └── motion: map<string, emotemotion*>
│       ├── layer[]: emotenode* 树
│       ├── nodeList: 扁平列表（遍历用）
│       ├── parameter[]: emoteVar*（参数化节点）
│       └── lastTime, syncTime, loopTime
├── _source: map<string, emotesource*>
│   └── icon: map<string, emoteicon*>
└── _screenSize, _stereovisionProfile
```

**emotenode** 关键字段：

| 字段 | 含义 |
|------|------|
| `type` | 节点类型（布局/空白/贴片/模板遮罩等，见 §6.4） |
| `frameList` | 关键帧序列 |
| `children` | 子节点 |
| `label` | 图层名、Hit 名、motion 引用路径 |
| `meshDivision` | 网格细分密度 → 渲染性能 |
| `parameterize` | 绑定到 `emoteVar`，由变量驱动帧索引 |

**emoteframe.content** 常见键：`coordX/Y/Z`、`angle`、`sx/sy`、`zx/zy`、`opa`、`src`（`layout` / `blank/…` / `motion/…`）、`bp`（32 个 Bezier 控制点）、`mask`。

---

## 6. e-mote 3.0 数据格式（索引）

完整字段表与 `✅/⚠️` 标注见 **[`MOTIONPLAYER_PSB_STRUCT.md`](MOTIONPLAYER_PSB_STRUCT.md)**。贴图在世界坐标中的叠乘规则见 **[`MOTIONPLAYER_TEXTURE_WORLD_COORDS.md`](MOTIONPLAYER_TEXTURE_WORLD_COORDS.md)**。

| 文件 | 说明 |
|------|------|
| `e-mote3.0バニラパジャマa.psb` | **运行时**二进制 |
| `e-mote3.0バニラパジャマa.json` | `psbfile` 导出视图（单测 / diff / 文档） |

| 根键 | C++ 消费处 | 一句话 |
|------|------------|--------|
| `metadata` | `emotemetadata` | 变量、Timeline、物理、catalog |
| `object` | `_objects` | 角色 → motion clip → `layer` 树 |
| `screenSize` | `_screenSize` | 逻辑画布（样本 800×1080） |
| `source` | `_source` | 贴图资源与 `pixel` 索引 |
| `spec` | `GenerateAniTree` | `krkr` / `win` / `common` |

**与 §5 对象模型的对应：** `emotefile` → `emoteobject` → `emotemotion` → `emotenode` 树 + `emoteicon`；`frameList.content` 驱动 `progress` 中的 `renderMethod` 栈。

---

## 7. 脚本集成要点

### 7.1 插件入口

`data/system/motion.tjs`：优先 `emoteplayer.dll`，失败则 `motionplayer.dll`（KrKr2 静态插件同名注册）。

### 7.2 AffineSourceMotion

| 阶段 | 行为 |
|------|------|
| `_loadImages` | 根据扩展名设 `_storageType`：`psb` → `"emote"` |
| `createPlayer` | `Motion.EmotePlayer` + `play` + `initPhysics` |
| `drawAffine` | 仿射 → `progress` → `setDrawAffineTranslateMatrix` → `draw(adaptor)` |
| Timeline | `_playTimeline` / KAG `elm.timeline` |

### 7.3 与 PSB 解密

部分商业 PSB 需：

```tjs
Motion.ResourceManager.setEmotePSBDecryptSeed(seed);
Motion.ResourceManager.setEmotePSBDecryptFunc(func);
```

---

## 8. 测试与调试

| 手段 | 路径 |
|------|------|
| **立绘不可见 / 离屏无像素** | [`MOTIONPLAYER_DRAW_VISIBILITY.md`](MOTIONPLAYER_DRAW_VISIBILITY.md)（环境变量调试开关说明） |
| **矩阵 / TVP 坐标 / 位置偏差** | [`MOTIONPLAYER_TVP_COORDINATES.md`](MOTIONPLAYER_TVP_COORDINATES.md)、[`MOTIONPLAYER_MATRIX_PIPELINE.md`](MOTIONPLAYER_MATRIX_PIPELINE.md) |
| JSON 结构对照 | `tests/unit/data/emote/e-mote3.0バニラパジャマa.json` |
| 渲染脚本 | `tests/unit/data/emote/motionplayer_render.tjs` |
| 单元测试 | `tests/unit/plugins/motionplayer-dll.cpp` |
| PSB → JSON | `psbfile` 插件 / `tools/psb-export` |

**绘制调试开关（运行时环境变量，默认全关）：** 本仓库没有 `EMOTE_DRAW_DEBUG` 这类编译宏，
也没有 `EmoteDrawDebug.h`。可用开关为 `KRKR2_MOTION_DEBUG_RECT`、
`KRKR2_MOTION_DISABLE_CHILD_MERGE`、`KRKR2_MOTION_DUMP_PARAMS`，说明与副作用见
[`MOTIONPLAYER_DRAW_VISIBILITY.md`](MOTIONPLAYER_DRAW_VISIBILITY.md) §3。

---

## 9. 实现状态（KrKr2）

| 模块 | 状态 |
|------|------|
| PSB 加载 / 动画树 / 变量表 / Timeline 解析 | 较完整 |
| `progress` + `draw`（TVP 网格） | 可用，性能受 `meshDivision` 影响 |
| `initPhysics` / 风 / 完整 MTN Player | 部分 TODO |
| 与原版 Windows D3D 路径 | 未移植；使用 Layer + AffineBlt |

---

## 10. 相关文档

完整索引见 **[`README.md`](README.md)**。

---

## 11. 维护说明

- **结构真源：** `PlayerMotionLoad.cpp` + `MotionNode.h` / `PlayerInternal.h` > 导出 JSON > [`MOTIONPLAYER_PSB_STRUCT.md`](MOTIONPLAYER_PSB_STRUCT.md) > 本文档 §5–§6。上游 sdl3 的 `emotefile.h` 只作对照。
- API 行为以 [`MOTIONPLAYER_API_GUIDE.md`](MOTIONPLAYER_API_GUIDE.md) 为准；架构变更请同步更新本文档 §2–§5。

## 12. 求值调度与诊断（2026-12-19）

- `Player::updateLayers` / `evaluateEmoteLayers` 用调用栈上的局部显式任务栈调度
  MotionSubNode（type=3）与 ParticleSystem（type=4）子 Player；子帧的
  `updateLayers` 在主调度器内压栈/恢复，父帧通过 `MotionSubNodeStepState` /
  `ParticleSystemStepState` 保存游标、粒子下标、pending child 与 `_physicsAnchorPass`。
- `prepareRenderItems` / `appendPreparedRenderItems` 用可挂起帧
  （`PlayerRuntime::renderPrepareState`）处理子 Player，保持 render item 插入位置、
  child affine 恢复、stable_sort、parentItem/childItems 链接与 native field lifetime。
- 查询/写回路径（锚点采样、`hasPhysicsAnchor`、`bindParameterValue`、
  `getAllplaying`、`calcBounds`、`hitTestLayer`）均为显式栈/遍历，不再依赖 C++ 递归。
- 逐帧调用/深度计数见 `FrameDiagnostics.h` 的 `MotionCallGuard` 与 `[motion-stats]`；
  建树归因、随机抽取与全子 Player 状态分别由 `KRKR2_MOTION_TRACE`、
  `KRKR2_MOTION_CHILD_STATE` 导出，`KRKR2_MOTION_STATE_DUMP` 保持不变。
- 不改变稳定段既有计数：每帧仍有 10 次 MotionSubNode 触发的 `onFindMotion`
  force reload（20 reset/10 build/48 节点）；P0-B 计划缓存尚未实施。
