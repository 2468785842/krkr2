# Core 模块解耦与 xp3 工具重构（历史分析）

Status: archived

> 归档说明：2026-06-09 的分析与阶段计划。Phase 1–2 已落地，Phase 3 部分完成，Phase 4 的 CMake 去环
> 与"environ 组合根"仍未做；Cocos 已删除、平台已收敛，下文路径与阶段状态只作历史背景。
> 当前结构以[架构导航](../../../../docs/architecture.md)、模块 CMake 与
> [依赖审计记录](../../implemented/simplification/2026-11-25-dependency-audit.md)为准。

## 问题

`core_base_module` 同时充当"基础层"和"聚合层"：CMake 与源码双向依赖所有 domain 模块，
于是只需虚拟文件系统的 XP3 解包工具被迫链接整个引擎（Cocos、FFmpeg、OpenCV、UI），
编译范围、依赖安装与链接闭包都被放大。

## 当时的诊断（五类）

1. **模块间循环依赖**：domain 之间经 base 互指，`krkr2core` 聚合掩盖了环。
2. **God Module**：`core_base_module` 承担 io、storage、event、msg、sysinit、TJS 胶水等多种职责。
3. **源码级反向依赖**：domain 直接包含 base 的实现头（`impl/`、`tjsCommHead.h` 一类）。
4. **平台与引擎耦合在 base 层**：平台服务、窗口与存档路径散在 base。
5. **xp3 工具痛点**：只要 VFS + 归档读取，却拉入图形、媒体与插件。

## 决定（保留的方向）

- **纵向分层**：Foundation → I/O/Storage → Runtime → Domain → Application。
- **横向拆分**：base 按职责拆成 `io`、`storage`、`event`、`msg`、`sysinit` 等目标。
- **依赖注入**：文件后端、归档 creator、平台服务在 `environ` 组装，不在基础层直接 new。
- **XP3 短期**：只链 `tjs2 + core_io + archive_xp3`；长期可选独立 `libxp3`，与引擎并行维护。
- **CI 强制依赖规则**：`scripts/check_core_module_deps.py` 只守护显式声明的基础层边界，
  不把 domain 环或传递包含判为已解决（该限制至今有效）。

## 当时的阶段表（2026-06-09）

| 阶段 | 当时状态 | 内容 |
|---|---|---|
| Phase 1 | 完成 | `core_io`、`archive_xp3`、`core_storage_tool`、xp3 轻量链接 |
| Phase 2 | 基本完成 | `IFileBackend`、归档拆分、`core_storage` |
| Phase 3 | 进行中 | `TArchiveStream` 下沉、CI 依赖检查、拆 `base` 子模块 |
| Phase 4 | 待做 | CMake 去环、`environ` 组合根 |
| Phase 5 | 可选 | `krkr2core` 接口库细化 |

## 现在的对应事实

- 模块分层与布局见[当前架构](../../../../docs/architecture.md)；`cpp/core/base/` 仍保留部分存储实现。
- XP3 工具的独立构建与依赖闭包见[仅构建 XP3 解包工具](../../../../docs/guides/building.md#仅构建-xp3-解包工具)。
- 依赖审计、SDK 清单与精简结果见[依赖审计](../../../../docs/subsystems/dependency-audit.md)。
- 后端与平台层的后续路线见[后端精简路线](../../proposed/architecture/2026-11-03-backend-modernization.md)。

## 完成条件（当时定义）

XP3 工具在不安装图形/媒体依赖的独立目录中配置、构建并通过 smoke，
基础层目标之间无新增反向依赖，且 `check_core_module_deps.py` 的声明范围随拆分更新。
