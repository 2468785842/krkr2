# motionplayer 与正版 plugin/motionplayer.dll 的接口面差异

Status: implemented

> 2026-12-17 结项：motionplayer / 游戏兼容专题移入 `implemented/game-compat/`，不再作为活动任务；
> 正文保留的未验证范围、接口缺口与后续线索仍有效，作为能力边界。

## 问题

真实游戏用的是正版 plugin/motionplayer.dll，本仓库是重写实现。需要知道差在哪、哪些已补、
哪些差异真正影响画面。本页只记与正版 DLL 的差异；实现与契约以
[motionplayer 文档索引](../../../../cpp/plugins/motionplayer/docs/README.md)为准。

对照对象：正版 `motionplayer.dll` 1,154,560 字节，只导出 `V2Link`/`V2Unlink`；
本仓库 `cpp/plugins/motionplayer`（ncbind，15 个类 / 约 210 个方法）。

## 方法

正版把 TJS 类名/方法名以 UTF-16 字面量存在二进制里，本仓库用 ncbind 宏声明，两侧归约成名字集合后求差集：
正版 439 个标识符、本仓库 285 个、共有 169 个、本仓库缺 270 个（含 CRT/资源噪声）、多 116 个。
剔除上游源码里出现过的 131 个 PSB 元数据字段名（如 `blinkEnabled`、`beginFrame`、`cmesh`）后，
**189 项才可能是真的 API 缺口**——后文所有数量都按这个口径理解。

类级差异：正版独有 `BezierPatch`、`LayerMeshSupport`、`LayerSetter`、`PSBValueClass`；
本仓库独有 `D3DAdaptor`/`D3DEmoteModule`/`D3DEmotePlayer`/`__Private_Motion_GLLayer`。

## 已补（按功能）

| 功能 | 落点 | 状态 |
|---|---|---|
| 自动眨眼 | `BlinkControl.h/.cpp` 的 `advanceEyeBlink`，`RuntimeSupport.cpp` 收集 `eyeControl` 元数据 | 完成 |
| Player 几何/命中 | `setCoord`/`setScale`/`setColor`/`hitTest` 注册与语义按参考分发 | 完成 |
| 物理 / 摆动 | `PhysicsControl` 移植，真实样本解析出 1 bust / 4 hair / 2 parts，接外力、缩放、旋转、风力与 `initPhysics` | 完成 |
| 贝塞尔 / 网格 | 控制网读取、`bp` 求值、type-1 顶点映射、网格布点、细分拓扑，均有真实控制网断言 | 数学与数据完成，渲染接线未做 |
| 标签分发 | `getOuterForce` 等按标签分发 | 完成 |
| 其余注册面 | `Player::skip`、`clear`、注册表与上游对齐 | 完成 |

真实样本的 PSB 加密已确认（seed `742877301`）：正版用 `setEmotePSBDecryptSeed` 解密后再绑定快照，
解析器本身没有 bug。

## 阻塞点

网格渲染没有接线：PSB 的 `bp` 是归一化空间，而 `meshControlPointsPrev` 每帧写入的是像素空间，
两者混用必须先确认"首次用 bp、之后每帧覆盖"的确切顺序；当前没有任何带 `mesh` 的素材，
也没有这条路径的运行轨迹，任一假设都无法验证。

另一处工具缺口：FreeMote `PsBuild` 重建的 PSB 我们的解析器拒收（`Invalid or truncated PSB array`），
原始样本正常，因此不能靠重建文件做端到端对照。

## 下一步

1. 把 `startup.tjs` + 原始样本 PSB + 游戏 `plugin/` 打成 `data.xp3` 放在正版 exe 旁——
   该 exe 带内嵌选项，启动就按 `data.xp3` 找项目目录，缺文件直接静默退出。
2. 用 x32dbg 在正版引擎 + 真实插件上抓 `meshControlPointsPrev` 的首次填充与后续覆盖顺序，
   再决定接线方式。
3. 补齐后重跑真实素材的控制网断言与全仓回归。

## 证据入口

- 差异脚本与明细：`out/xp3-probe/motion-api-diff.json`（口径修正后的 `motion-api-missing-refined.json` 同目录）。
- 全仓回归：`ctest --no-tests=error` 171/171；松散目录 `--headless --frames 120` 退出 0。
- 与既有对齐记录的未修清单一致，见[对齐记录](../../implemented/bug-fix/2026-12-01-motionplayer-krkrsdl3-alignment.md)。

## 完成条件

189 项候选缺口逐项注明"已补/不影响/仍缺"，网格路径有真实素材的入参轨迹与像素对照，
且真实游戏画面与正版一致；接口名集合相等不等于行为一致。

逐轮过程、每步统计与命令在[同目录日志](2026-12-01-motionplayer-api-diff.log.md)，默认不加载。
