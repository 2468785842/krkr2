# 启动层：launch.json、适配器与移动端 Intent 提案

Status: archived（仅桌面 CLI-only 部分已实现；launch.json、适配器与移动端 Intent 未实施且不再跟踪）

> 2026-12-17 归档：本提案移入 `archived/architecture/`，不再作为活动任务或实现依据。
> 现行启动语法、设置与错误码以[桌面命令行](../../../../docs/subsystems/desktop-cli.md)为准；
> `launch.json` / `--config` 不再计划，`LaunchOptionsAdapter`、移动端 Intent 与 `--version` 等仅保留为历史提案。

桌面 CLI（L1）已实现：`LaunchOptions`、`Parse`/`ResolveTarget`、`PrepareDesktopLaunch`
与 `--game`/`--xp3`/位置参数/一级设置参数/`--list-settings`/`--headless`/`--frames`/`--seed`/`--rpc=stdio`。`--set` 与偏好 JSON 已删除。
实际语法、错误码与验证边界以[桌面命令行](../../../../docs/subsystems/desktop-cli.md)为准，本文不重复。
本页只保留尚未实现的部分：`launch.json`、`LaunchOptionsAdapter` 与移动端 Intent 通道。

## 现状边界

| 项 | 状态 |
|---|---|
| 参数解析 | 已实现，argparse + 组合式 `Settings`（`cpp/core/host/launch/cli/`、`cpp/core/host/settings/`） |
| 平台入口 | 已实现，`platforms/{windows,linux,macos,android}/main.cpp` 调 `PrepareDesktopLaunch` |
| 目标解析 | 已实现，散装 `startup.tjs` 优先，否则 `data.xp3` |
| `LaunchOptionsAdapter::apply()` | 未实现，源码无该符号 |
| `launch.json` 与 `--config` | 不再计划；设置只来自一级 CLI 参数 |
| `--version` / `--print-data-path` | 未实现 |
| 移动端 Intent → `apply()` | 未实现，Android 现由 Material 3 启动器传命令行 |
| `argparse` 依赖 | 仅在 `vcpkg.json` 声明，`cpp/` 无引用；现解析器为手写 |

## launch.json 草案

| 字段 | 类型 | 说明 |
|---|---|---|
| `xp3Path` | string | 启动目标，等价 `--xp3`/`--game` |
| `engineArgs` | string[] | 逐条灌入 `TVPSetCommandLine` |
| `globalOverrides` | object | 内存 overlay，不要求持久化 |
| `individualOverrides` | object | 启动后对该游戏生效 |

优先级：命令行 > 内建默认值。`launch.json`、Global/Individual 偏好 JSON 已删除。
当前只有进程级 CLI 设置，不再有落盘偏好。

## 适配器草案

```cpp
namespace krkr::launch {
class LaunchOptionsAdapter {
public:
    static void apply(const LaunchOptions &opts);
    static void applyEngineArg(const std::string &arg);
    static void applyConfigFile(const std::filesystem::path &path);
};
} // namespace krkr::launch
```

约束：单向、薄层。适配器只写 `TVPSetCommandLine` 与 `LaunchContext`，不包装或重写
`TVPGetCommandLine`，不让引擎模块依赖 argparse，也不做 CliParser 与引擎的双向同步。
`LaunchContext` 记录 `xp3Path` 与"是否已指定启动目标"，供启动流程判重。

## 移动端通道

Settings（原生或 RN）→ Intent extras / JSON → 同一 `LaunchOptions` → `apply()`；移动端不经过 CliParser。
2026-11-25 起 Android 实际由 Material 3 启动器拼装命令行，Intent 通道仍未实现。

## 实施步骤

1. `LaunchOptions` 增加 `configPath` 与 `overrides`，解析器接受 `--config`、`--version`、`--print-data-path`。
2. 实现 `applyConfigFile`：读 JSON、校验字段、失败返回 2 且不创建窗口；与 XML 配置的优先级用真机脚本验证。
3. 实现 `apply()` 并让四个平台入口改用同一路径，保留现有 `PrepareDesktopLaunch` 的错误码语义。
4. 补 `launch.json` 的 schema 校验与拒绝未知字段的用例；`ctest -R '^launch'` 与 CLI smoke 覆盖。

## 完成条件

- `--config` 与 `launch.json` 在四个平台入口生效，优先级与错误码有测试；
- 移动端 Intent 通道能把同一份 `LaunchOptions` 送进 `apply()`，且不复制解析逻辑；
- 现有 CLI 行为与 `docs/subsystems/desktop-cli.md` 描述保持一致，回归用例不减少。

## 明确不做

替换 `TVPGetCommandLine` 全库实现；一次性把 GlobalConfig XML 改为 JSON；Desktop 内置图形 UI
（Launcher/Electron 方案已归档，见[桌面外壳提案归档](../../archived/architecture/2026-11-03-desktop-shell-proposals.md)）。
