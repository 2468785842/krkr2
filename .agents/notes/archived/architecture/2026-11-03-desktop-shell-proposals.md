# 已归档的桌面外壳与渲染方案（2026-11-03）

Status: archived

> 归档说明：这一族方案未实施。桌面外壳现为 CLI + 原生服务，移动端设置由 Material 3 启动器承担，
> 渲染仍是 SDL3 软件呈现；原文档已合并到本页，仅作背景与"为何不做"的记录。

## 当时的构想

原方案把外壳（窗口/菜单/设置）与引擎分开，桌面用一个可选图形启动器，移动端用 RN 设置页，
引擎侧再抽一个独立渲染库 `krkr2-render`，四者通过 `launch.json` 与 `packages/shared` 共享 schema。

| 方案 | 当时的定位 | 结果 |
|---|---|---|
| Desktop Launcher | Electron + React，独立进程 `spawn` 引擎，不嵌 GL | 未实施；桌面改为 CLI + 原生菜单/对话框 |
| Mobile Settings | React Native 设置页，写 Intent/JSON | 未实施；改用 Material 3 原生启动器 |
| `apps/*` + `packages/shared` | pnpm workspaces + Turborepo | 未实施；仓库无 `apps/`、`packages/` |
| `krkr2-render` | 独立库：Compositor/YUVRenderer，Desktop 进程内 SDL3 窗口、Mobile `GLSurfaceView` | 未实施；渲染由 `visual/RenderManager` + SDL3 软件呈现承担 |
| 迁移阶段表 | 先 Launch、再去 Cocos UI、最后迁视口 | 实际按"删 Cocos → SDL3 单一宿主"一次收敛完成 |

## 仍然成立的判断

- **不用 Electron 嵌 GL**：BrowserWindow 嵌入差、体积大；Mobile 也不应把 GL 视口塞进 RN Canvas。
- **设置与游戏分进程/分 Activity**：移动端启动器与游戏进程不共享 TJS 状态，这一点已由现行实现验证。
- **渲染只替换"如何把位图送到屏幕"**：KAG 层输出的位图语义不变，Layer 运算留在 CPU；
  软件呈现与 GPU 呈现必须能分开评估（GL 最终呈现与 CPU Layer 运算分开）。
- **`krkr2core` 不能靠 PUBLIC 链接保证无 Cocos**：它仍聚合 environ；要先建立窄接口与目标依赖。
- **双 Activity 不隔离进程崩溃**：进程边界与恢复行为需要单独定义。

## 当时的开放问题（已不再跟踪）

冻结选项停留在 1、2（Launcher 是否官方维护、游戏内菜单形态）时，方案依赖 `launch.json` 与
"至少一个图形外壳"；这两点都被现行 CLI/原生服务路线绕开。`GlobalConfig` 持久化、iOS 设置页等
条目已随平台收敛失效。

## 相关现状

桌面 CLI 与设置见[桌面命令行](../../../../docs/subsystems/desktop-cli.md)，
宿主与平台布局见[桌面运行时](../../../../docs/subsystems/native-runtime.md)，
Cocos 删除过程见[桌面收敛记录](../../implemented/architecture/2026-11-25-desktop-only-cocos-removal.md)，
未实现的 `launch.json`/适配器提案见[启动层提案](../../archived/architecture/2026-11-03-launch-layer.md)（已归档）。
