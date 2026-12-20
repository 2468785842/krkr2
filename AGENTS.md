# 开发约定与项目导航

KrKr2 是 C++17 的跨平台吉里吉里运行环境。项目概览见[中文 README](README_CN.md)，
文档索引见[docs/README.md](docs/README.md)（核心概念与当前架构都在其中）。
本文适用于人工和 AI 协作；用户本次任务的明确指令优先。以本地代码、CMake 和实际验证为准，外部教程及旧规划不能替代实现事实。

## 代码地图

| 位置 | 职责 |
|---|---|
| `cpp/core/tjs2/` | TJS2 编译、字节码、值、对象、原生绑定与执行 |
| `cpp/core/script/` | 脚本管理器（`ScriptMgnIntf.*`）与 KAG 解析（`kag/KAGParserEx.*`） |
| `cpp/core/system/` · `message/` | 系统启动与 System 接口、消息目录/本地化与版本 |
| `cpp/core/storage/` · `io/` · `archive/` | 存储与文本编码/流、文件后端、XP3/ZIP/7z/TAR 归档 |
| `cpp/core/event/` · `input/` | 共享事件/帧推进/消息队列与虚拟输入状态 |
| `cpp/core/imageops/` | 独立 CPU 图像算法、变换求解与标准线程调度，无 OpenCV 生产依赖 |
| `cpp/core/visual/` | Layer/Bitmap、字体、渲染与混合、转场、纹理编解码、窗口接口与 SDL_GPU 后端（`backend/sdlgpu/`） |
| `cpp/core/host/` | SDL3 宿主、平台服务、启动/配置/资源、可写目录、headless/control 与窗口生命周期（组合根） |
| `cpp/core/sound/` · `movie/` | 音频、视频、FFmpeg 集成 |
| `cpp/core/plugin/` · `cpp/plugins/` | 插件协议、ncbind、内建插件与 motionplayer |
| `cpp/core/common/` · `utils/` · `log/` | 跨模块公共声明/PCH、通用工具、日志 |
| `platforms/` | Windows/Linux/macOS/Android 启动与打包 |
| `cpp/third_party/` | 随仓库编译的第三方源码（当前为 libbpg） |
| `vcpkg/` · `cmake/` · `vcpkg.json` | overlay ports、平台依赖与构建辅助；根 `vcpkg.json` 是产品版本唯一来源，`tools/generate_version.py --output-dir DIR` 生成 `version.json`/`Version.cmake`/`Version.hpp`，CMake 生成编译信息，见[产品版本与构建信息](docs/guides/building.md#产品版本与构建信息) |
| `launcher/` | 桌面 GPUI 与 Rust 游戏库、扫描和子进程管理，见[离线启动器](docs/subsystems/offline-launcher.md) |
| `tests/` · `tools/` | `tests/unit`（Catch2、语料与共享 helper）、`tests/smoke`（回归与探针）、`tests/python/smoke`（Python 单测）；`tools/` 为验证工具，入口见 [tests/README.md](tests/README.md)、[tools/README.md](tools/README.md) |

目录与模块依赖的细节见[当前架构](docs/architecture.md)。

## 工作流程

1. 开始先看 `git status --short`，保留已有改动。按任务读接口、调用方、实现和对应测试，不做全仓格式化。
2. 明确要保持的脚本可观察行为及最小复现。性能或后端替换先记录同机基线。
3. 小步实现、验证、更新相关专题。当前实现与操作指南放 `docs/` 并更新索引；AI 流程、问题、提案和历史验证放 `.agents/`。文档使用中文，事实引用仓库路径；明确区分现状、提案和历史记录。
4. 交付说明改动、验证命令/结果、未验证平台及剩余问题。编译通过不等于游戏兼容；零测试不等于测试通过。

### 与原版行为差异的定位顺序

krkr2 的表现与原版不一致时，按 [krkr-game-debug](.agents/skills/krkr-game-debug/SKILL.md) 的
[与原版对照](.agents/skills/krkr-game-debug/reference-compare.md) 做：先读游戏的调用点，再读 KiriKiri Z 源码，
然后用 `tools/reference-exe` 在原版 exe 上取数据，比较并找到第一处不一致。不要先铺静态分析，也不要凭日志猜语义；
结论必须落到"函数、入参、观察到的字段、原版值/我方值"四项。

## AI 工作记录与技能

组织方式与接续流程见 [AI 协作方案](.agents/README.md)。接续任务先按主题查找
[活动 notes](.agents/notes/README.md)，读取相关记录中的证据和下一步；无需加载全部笔记。
问题调查更新原 note，完成后同步专题文档和生命周期；未复现不能作为修复结论。

项目技能按任务读取，不要求每次运行全部流程：

- [krkr-verify](.agents/skills/krkr-verify/SKILL.md)：选择构建/测试范围，检查实际注册与结果证据。
- [krkr-game-debug](.agents/skills/krkr-game-debug/SKILL.md)：隔离游戏插装、无头推进与取证；与原版不一致时按它的对照流程定位。
- [krkr-review](.agents/skills/krkr-review/SKILL.md)：未推送改动的代码 review 与 clang-format 20 格式化。
- [krkr-docs](.agents/skills/krkr-docs/SKILL.md)：文档与 note 的核对、更新和生命周期迁移。
- [tjs-semantics](.agents/skills/tjs-semantics/SKILL.md)：编写或调试 TJS2 脚本、修改 `cpp/core/tjs2` 之前先加载；提供 TJS2 与 JS 的差异、最小复现方法。
- [kag-syntax](.agents/skills/kag-syntax/SKILL.md)：编写或调试 KAG3 脚本（`.ks`、宏、标签、`[iscript]`）之前先加载；提供标签索引、流程控制规则和 KAG3 系统结构。
- [engine-api](.agents/skills/engine-api/SKILL.md)：在脚本里调用引擎内置类（`Layer`、`Window`、`System` 等）或修改其原生绑定之前先加载；提供成员、签名、源码位置和实现状态。
- [plugin-api](.agents/skills/plugin-api/SKILL.md)：新增或移植内建插件（`cpp/plugins`）、用 ncbind 登记 C++ 类、排查 `Plugins.link` 失败之前先加载；说明插件是静态编译的，与原版的 DLL 插件约定不兼容。

编写 TJS2 脚本前先加载 [tjs-semantics](.agents/skills/tjs-semantics/SKILL.md)，不要按 JavaScript 的习惯推断行为。
修复了因误解 TJS2 语义导致的 bug 后，把结论和证据追加到该技能的 `pitfalls.md` 或 `krkr2-divergences.md`。
编写 KAG3 脚本前先加载 [kag-syntax](.agents/skills/kag-syntax/SKILL.md)；`.ks` 不是 TJS，标签的行为以 `krkrz/kag3` 的系统脚本为准。
确认了新的标签行为后，把结论和证据追加到该技能的对应子文件。
调用引擎内置类前先加载 [engine-api](.agents/skills/engine-api/SKILL.md)；`classes/` 下的类参考由
`python tools/gen-api-docs.py` 生成，不要手改，补充和状态写进该技能的 `overrides/<类名>.md`（须附证据）。
新增或移植插件前先加载 [plugin-api](.agents/skills/plugin-api/SKILL.md)；krkr2 的内建插件是静态编译的，
不能加载外部的 `.dll`、`.so`、`.tpm`，`Plugins.link` 失败也不抛异常，要以日志为准。
外部手册与参考源码用 `python tools/fetch-docs.py` 下载到不入库的 `.docs-cache/`，不要复制进仓库。

技能正文保存在仓库；是否自动发现由当前宿主决定，未发现时直接按上述路径读取。
review、格式化、文档与 note 收尾是交付的固定环节：动手前先加载
[krkr-review](.agents/skills/krkr-review/SKILL.md) 或 [krkr-docs](.agents/skills/krkr-docs/SKILL.md)，
范围取未推送改动（`@{u}`）；拉取或切换分支后重新确认基线。只读相关小节，不要求跑完整流程。
对照原版 exe 的任务才读 `tools/reference-exe/README.md`；该目录工具不参与 CI 与日常开发，
只用游戏副本、原目录只读。布局与签名从 `external/krkrz`（git submodule）读取，不手填、不靠逆向反推。
日志、截图、dump、临时脚本放在忽略的 `out/`，notes 保留必要摘要和定位信息。
真实游戏调试走无头协议：`python tests/smoke/core/run_game.py <game-id> --source <安装目录>`，
不要对原始安装目录启动，也不要截桌面点坐标。

## 隐私约束（提交前必检）

提交进仓库的任何文件——代码、测试、用例、文档、note、报告、配置——**不得包含**下列内容：

| 禁止 | 替代写法 |
|---|---|
| 用户名或用户主目录：`C:\Users\<名>`、`/Users/<名>`、`/home/<名>` | `<GAME_ROOT>`、`<TOOLS_ROOT>`、`<REF_ROOT>` |
| 含用户名的项目路径：`...\Users\<名>\VSCodeProjects\...`、`CLionProjects`、`source\repos` | 相对仓库根的路径 |
| 会话/worktree 标识：`.agents/worktrees/<id>`、`dsh-<hex>` | `out/` 已忽略，不要写进用例 |
| 游戏安装目录与可还原的游戏名、可执行文件名 | `<GAME>`、`<SCENE>`、`<GAME_ROOT>` |

规则：

- 用例与脚本的机器差异一律在**运行时传参**（例：`diff.py --game-root`、`run_game.py --source`），
  不写死本机绝对路径；JSON 用例里的 `{game_root}` 占位符由运行器展开。
- note 与报告记录事实时可直接写路径结构，但用户名段必须替换为 `<...>` 占位符。
- 提交前自查：`git grep -in -E '(users[\\/][^\\/]+|[a-z]:\\\\|/home/|/Users/)'`，
  逐条确认无真实用户名；`tests/python/smoke/test_trace_tools.py` 的用例断言会拦住已污染的 case。
- 已进入历史的泄露按"改写历史 + 强推"处理需单独评估影响面，不能只改工作树就当作已修复。

## 构建与验证

设置 `VCPKG_ROOT`，Windows 使用 MSVC x64 开发环境和 PATH 内的 win_bison。
完整准备及 Linux/macOS/Android 命令见 [构建与验证](docs/guides/building.md)。Windows 示例：

```sh
cmake --preset "windows-debug" -DENABLE_TESTS=ON
cmake --build --preset "windows-debug"
ctest --test-dir out/windows/debug -N
ctest --test-dir out/windows/debug --output-on-failure --no-tests=error
```

- C++ 使用仓库 `.clang-format`，仅格式化修改文件，CI 使用 clang-format 20。
- 测试源文件在各 `tests/unit/**/CMakeLists.txt` 用 `krkr2_add_catch2_tests` 登记，Catch2 经 `catch_discover_tests` 注册；放入目录不会自动成为测试。共享入口/配置头在 `tests/unit/support/`，静态语料在 `tests/unit/data/`；命名、目录与 scope 规则见 [tests/README.md](tests/README.md)。
- 环境阻塞应给出实际命令和错误，不自行修改全局工具链或下载无关依赖。只修改文档可做链接、路径与 diff 检查，无需触发完整依赖构建。

## 性能剖析（Tracy）

只在需要定位性能时开启的可选构建，默认构建与 CI 都不含 Tracy。命令与当前 zone 清单见
[构建与验证 §性能剖析](docs/guides/building.md#性能剖析tracy-可选构建)。

- **构建**：`cmake --preset "windows-tracy"` + `cmake --build --preset "windows-tracy"`，
  即 RelWithDebInfo + `KRKR2_ENABLE_TRACY=ON`（vcpkg manifest feature `profile`）。它是选开配置，
  不进默认 preset、CI 与发布；没有数据需求时不要把它当验证步骤。
- **插桩**：`#include "Krkr2Profile.h"` 后用 `KRKR2_ZONE("层.步骤")`，帧边界由
  `TVPUpdateEngineFrame` 的 `KRKR2_FRAME_END()` 发出。宏在非 profile 构建里展开为空语句，
  所以插桩可以长期留在树里，不需要 `#ifdef`。
- **命名**：`engine.*`（宿主帧）、`tvp.*`（引擎栅格化）、`motion.*` / `render.*`（插件）。
  粒度取"每帧几十到几百次"，不要探到逐顶点、逐像素循环里。
- **采集**：先起 `tracy-capture -f -o out/tracy/x.tracy -s 150`，再跑无头引擎（虚拟时钟不含
  窗口等待）；导出统计用 `tracy-csvexport out/tracy/x.tracy > out/tracy/x.csv`，加 `-e` 取 self time。
- **口径**：RelWithDebInfo + GPU 唯一渲染后端 + 固定 seed。不要用 Debug 采比例（无内联与检查开销会失真）。
- **约束**：插桩不得改变渲染结果，同一场景的帧哈希必须不变；trace、CSV、PDB 只放 `out/`，不入库。

## 修改前先读

| 改动 | 入口及约束 |
|---|---|
| TJS/字节码/绑定 | `tjs2/tjsInterface.h`、`tjsVariant.h`、`tjsNative.h`；保持 dispatch flags、objthis、错误码及 AddRef/Release 契约 |
| 脚本加载 | `script/ScriptMgnIntf.cpp`、`script/ScriptMgnIntf.h`、`script/kag/KAGParserEx.*`；检查源码/表达式/字节码、文件名行号、上下文与异常 |
| 文件/归档 | `io/IFileBackend.*`、`io/FileBackendRegistry.*`、`storage/impl/`；保持路径规范化、查找顺序、流所有权及移动端资源访问 |
| 窗口/输入 | `visual/window/WindowImpl.*`、`event/EventIntf.*`、`host/sdl3/SdlHost.*`；坐标、DPI、IME、事件顺序及销毁期回调 |
| 图像/渲染 | `visual/render/RenderManager.*`、`visual/backend/sdlgpu/SdlGpu*`、`visual/render/blend/`、`visual/image/texturecodec/`、`visual/layer/LayerBitmap*`；GPU 唯一后端、pitch、裁剪、alpha、混合/插值、纹理寿命及读回 |
| 视频/音频 | `movie/ffmpeg/`、`sound/`；时间基、线程、暂停恢复、设备及资源释放 |
| 插件 | `plugin/ncbind.*`、`plugins/tp_stub.h` 及插件注册；保持导出接口和原生实例身份 |
| 构建/依赖 | 根及模块 CMake、vcpkg 清单/配置/overlay；区分目标依赖与配置期依赖，不把 PRIVATE 当作静态库依赖隔离保证 |
| 版本/构建信息 | 唯一来源为根 `vcpkg.json` 的 `version-string`；`tools/generate_version.py --output-dir DIR` 生成 `version.json`、`Version.cmake`、`Version.hpp`，契约字段为 `version`/`version_code`/`channel`/`tag`，编译环境由 CMake 生成 `BuildInfo.hpp`。不得嵌入机器名、用户名、源码路径、完整编译参数或环境变量，生成物不提交 Git；见[产品版本与构建信息](docs/guides/building.md#产品版本与构建信息) |
| 性能剖析/插桩 | `common/Krkr2Profile.h` 的 zone 宏、命名与开销约束；`KRKR2_ENABLE_TRACY` 只在选开构建成立，见[性能剖析](#性能剖析tracy) |
| 工具/脚本用法 | 先看 [tools/README.md](tools/README.md)、[tests/smoke/README.md](tests/smoke/README.md) 与各目录 README 的 Role/Lifecycle/Platform/Needs 四行，再读对应命令表；真实游戏运行与 `steps.json` 见[游戏与交互测试](docs/guides/game-testing.md)，不要按记忆猜路径 |

路径表中的 `script/`、`host/` 等均相对 `cpp/core/`。现有子模块文档优先补充局部细节，不重复维护整份项目说明。

## 后端精简约束

不再引入 Cocos/OpenCV 等旧的宿主与图像后端依赖。Cocos port、宿主、管理 UI 与旧平台入口已于 2026-11-25 删除，
OpenCV 生产依赖已剔除；当前构建为 Windows/Linux/macOS/Android SDL3，现状见[桌面运行时](docs/subsystems/native-runtime.md)
与[管理界面](docs/subsystems/management-ui.md)。
其他平台恢复必须接入新宿主，历史实现可查 Git 基线 `c494ea0`；不要恢复旧依赖作为快捷回退。
平台替换与 Ciallang/TJS2 替换分开验收。保持现有 TJS、Layer、存储及插件行为；移除依赖须同时处理 CMake、vcpkg、资源/平台打包与消费者，不用空实现静默吞掉游戏功能。

外部实现的借鉴范围和已发现差异见 [参考资料](docs/reference/upstream.md)。引用代码时记录来源提交、具体文件及原许可/版权；外部 README 的能力声明不等于本仓库已验证能力。
