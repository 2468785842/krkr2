# CLI-only 组合式 Settings 与 argparse 解析

Status: implemented; merged with feat-msg-i18n

## 问题与实现

用户要求删除引擎偏好配置文件，把所有仍然有效的设置改成一级命令行参数，并用
argparse 解析后构造一个由多个类型化设置类组合而成的唯一 `Settings` 对象。
同时删除已无消费者的参数与 OGL 设置。

实现：

- 新增 `cpp/core/host/settings/`：`Settings` 聚合 `LaunchSettings`、`RunSettings`、
  `RenderSettings`、`FontSettings`、`LocaleSettings`、`PerformanceSettings` 和
  Android 专属 `AndroidSettings`。默认值在字段初始化器中，活动对象由
  `ScopedSettings` / `RequireSettings()` 提供。
- 新增 `cpp/core/host/launch/cli/`：`ArgumentSplit` 拆出 `--` 后和单横线引擎参数；
  `SettingsArguments` 用一张 descriptor 表同时注册 argparse、构造 Settings 和生成
  `--list-settings`；`LaunchParser` 对外只暴露 `Parse()`。
- 删除 `ConfigManager/` 下的 Global/Individual 配置管理器、JSON 偏好格式、默认值表和
  `PreferenceStorage`；语言 JSON 移到 `locale/`，可写目录与宿主服务移到 `host/`。
- `WritableStorage` 只提供存档/运行期可写目录，不再创建 `.preference/` 或读写偏好 JSON。
- 设置参数：`--renderer`、`--default-font`、`--force-default-font`、
  `--memory-usage`、`--user-language`、`--software-draw-thread`、`--software-texture`；
  Android 额外注册 `--show-fps`、`--fps-limit`、`--keep-screen-alive`、
  `--virtual-mouse`、`--vcursor-scale`。
- 删除 `--set`、`outputlog`、`menu_handler_opa`、`remember_last_path`、
  `hide_android_sys_btn`、全部 `ogl_*` / `GL_*` 设置，以及未编译的
  `visual/ogl/RenderManager_ogl.cpp`。
- Android 设置页改为读取 JNI schema、保存到启动器私有 SharedPreferences，启动时
  拼成一级 CLI 参数；不再调用引擎 JSON 读写。
- 合并 `feat-msg-i18n` 的嵌入消息表；保留 `--language` 作为 `--user-language` 的
  校验别名，宿主用 `Settings.locale.userLanguage` 初始化 `krkr::i18n::SetLanguage`。
- 文档、CLI smoke、Python 工具、CTest scope 与历史 launch 提案同步更新。

## 验证证据

- `launch` scope：15/15 通过。
- `config` scope：17/17 通过。
- `platform` scope：56/56 通过。
- 完整应用 + full tests（macOS arm64 Debug，app ON，scope full）：297/297 通过。
- `python3 tests/smoke/core/cli_smoke.py <krkr2>`：16 项通过。
- `/opt/homebrew/bin/python3.13 -m unittest discover -s tests/python/smoke -p 'test_*.py'`：
  214 项通过。
- `clang-format 20.1.0` 已格式化修改的 C/C++ 文件；`git diff --check` 通过。
- `--help`、`--list-settings` 与未知 `--set` 的退出码/输出已由真实二进制 smoke 覆盖。

## 边界

未在本机验证 Windows/Linux/Android 编译与 Android 设置页真机交互；Android JNI schema、
Java SharedPreferences 拼参和 argparse vcpkg 端口需要在对应平台 CI 复核。
历史 `.agents` 报告与旧提案中的 `--set`/JSON 配置记录保留为历史证据，不代表当前实现。
`feat-msg-i18n` 已合并后删除。

2026-12-17 后续：`--show-fps` 已从 Android 专属参数移为全平台共享的 presence-only
布尔开关（`settings.render.showFps` 默认关闭），SDL_Renderer 与 SDL_GPU 呈现路径均支持；
`--log-file` 默认开启文件日志；其余 Android 参数仍仅在 Android 注册。详见
[全平台 FPS 叠加层与遗留编码表清理](2026-12-17-fps-overlay-and-encoding-cleanup.md)。
