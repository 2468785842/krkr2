# 测试目录约定

本目录承载 Catch2 单元测试、测试语料和仅供验证用的工具。命名、目录和构建登记规则如下；
判断依据始终以本地 CMake、`ctest -N` 的实际注册和运行结果为准。

## 目录

```
tests/
├── CMakeLists.txt                # 全量/应用构建入口，只做 scope 分派
├── test_scopes.cmake             # 唯一的 scope→测试目录表
├── cmake/Krkr2TestHelpers.cmake  # krkr2_add_catch2_tests()
├── python/                       # Python 单元测试（tests/smoke 与 tools/trace），unittest discover 注册
├── smoke/                        # 自身黄金输出回归、真实游戏副本与原生窗口探针，见 smoke/README.md
├── unit/                         # Catch2 单元测试；目录镜像 cpp/core 模块
│   ├── core/                     # archive/event/host/imageops/input/log/message/movie/semantics/storage/tjs2/utils/visual
│   ├── plugins/                  # extrans/json/layer_ports/motionplayer/psbfile/util_generic
│   ├── support/                  # 公共入口、配置头与 CPU/golden helper（catch_main.cpp、test_config.h.in、cpu_texture.*、golden.h）
│   ├── data/                     # 静态语料（emote）
│   └── golden/                   # sdlgpu 测试 golden 字节
└── android-input/                # 独立 Gradle 工程，见 docs/subsystems/android-input.md
```

`unit/` 下的目录与 `cpp/core` 的模块一一对应：源码在 `cpp/core/<模块>`，测试就在
`tests/unit/core/<模块>`；例如 `cpp/core/storage/text` → `core/storage/text`、
`cpp/core/host/services` → `core/host/services`。共享入口、配置头与 CPU/golden helper 在
`tests/unit/support/`，静态语料在 `tests/unit/data/`。新增模块时同时更新 `test_scopes.cmake`，
否则该目录不会被配置，也不会注册任何用例。

`smoke/` 的 Role/Lifecycle 与入口见 [smoke/README.md](smoke/README.md)；其 Python 单测在
[python/smoke/](python/smoke/README.md)，`tools/trace/` 的 Python 单测也在这里。

## 命名

| 对象 | 规则 | 示例 |
|---|---|---|
| 测试源文件 | `<被测主语>_test.cpp`，全小写 snake_case | `writable_storage_test.cpp` |
| 辅助源文件 | 带角色后缀，与测试区分 | `touch_button_peer.cpp`、`post_update_registration.cpp`、`headless_runtime.*` |
| 测试目标 | `<主语>_tests`；聚合多文件时用主题名 | `launch_tests`、`input_state_tests` |
| 语料 | 保留原始资产名，目录按用途 | `unit/data/emote/e-mote3.0バニラパジャマa.psb` |

一个源文件一个可执行目标最易定位失败；只有同一主题、同一范围的用例才聚合到一个目标
（例如 `input_state_tests` 聚合 7 个输入相关源文件），聚合后目标名必须能说明范围。

## 登记

```cmake
krkr2_add_catch2_tests(locale_format_tests
    SOURCES locale_format_test.cpp
    LIBRARIES core_locale)
```

- 需要引擎日志或 locale 回退的套件加 `ENGINE_MAIN`，使用 `unit/support/catch_main.cpp`；
  其余套件链接 `Catch2::Catch2WithMain`，不额外维护 `main.cpp`。
- 需要额外宏、包含目录时用 `DEFINITIONS` / `INCLUDES`；只有逐字节对照这类套件才设 `TEST_PREFIX`。
- 语料路径经 `unit/support/test_config.h.in` 生成的宏 `KRKR2_TEST_DATA_DIR` 取得，不要写相对路径。
- 放入目录不会自动成为测试：必须先登记，再用 `ctest -N` 确认实际注册。
- 新目录除了在自身 `CMakeLists.txt` 里登记目标，还必须把目录加进 `test_scopes.cmake`
  的某个 scope，否则配置期根本不会进入该目录、不会注册任何用例。最近的例子是
  `core/semantics`（目标 `pixel_authority_tests`，G7 语义拆分前置的 getPixel /
  `Layer.mainImageBuffer*` / `copy9Patch` 像素夹具），只进 `full` scope。

## 范围

`KRKR2_TEST_SCOPE` 与目录的映射只在 `test_scopes.cmake` 维护，根 CMakeLists 和
`tests/CMakeLists.txt` 都通过 `krkr2_add_test_directories()` 使用同一张表。
下表目录按 `test_scopes.cmake`。`full` 为 2026-12-16 重构后本机 Windows Debug 复测值；其余隔离
scope 沿用重构前记录，改动登记后需用对应 scope 的 `ctest -N` 重新核对：

| scope | 测试目录 | 用例数 |
|---|---|---|
| `full`（默认） | 全部目录 + `core/archive/libarchive`（仅应用构建） | 512 |
| `platform` | `core/event`、`core/input`、`core/visual`（应用构建另加 `core/host/launch`、`core/host/settings`） | 56 ※ |
| `config` | `core/host/services`、`core/host/locale`、`core/host/resources` | 17 ※ |
| `launch` | `core/host/launch`、`core/host/settings` | 15 ※ |
| `imageops` | `core/imageops` | 7 ※（加 `KRKR2_IMAGEOPS_OPENCV_REFERENCE` 后另 16 项） |
| `archives` | `core/archive` | 9 ※（构建 `xp3` 时含 `xp3_tool_smoke`） |
| `strings` | `core/tjs2` | 2 ※ |

※ 带 ※ 的 6 个隔离 scope 的条数是 2026-12-11 的记录，**2026-12-16 重构后未复测**：每个 scope
都要自己的构建目录，全新目录首配约 13 分钟，多个目录同时配还会撞全局 vcpkg 锁，本轮
没有为此跑六次配置。引用这些数字之前先在本机用对应 scope 的 `ctest -N` 核一遍。

`full` 的用例数随工作区改动变化，以 `ctest -N` 为准。隔离 scope 由
`.github/workflows/headless-tests.yml` 按 scope 分别配置并执行，每一步只有
`ctest -N`（列出）与 `ctest --output-on-failure --no-tests=error`（执行），
**没有任何数字比较断言**——CI 不会拦住条数漂移，数字一律以本机 `ctest -N` 为准。

`full` = 512 的取法（2026-12-16 记录，Windows Debug，构建目录用文档约定的 `out/windows/debug`；
条数只与下面这些开关有关，与目录名无关）：

```sh
cmake --preset windows-debug -B out/windows/debug -DENABLE_TESTS=ON
ctest --test-dir out/windows/debug -N | Select-String 'Total Tests'   # → 512
```

该数字成立的前置条件：`ENABLE_TESTS=ON`、`KRKR2_BUILD_APP=ON`、`BUILD_TOOLS=ON`、
`KRKR2_TEST_SCOPE=full`（默认）、`KRKR2_ENABLE_*_SMOKE` 系列（script / psbfile /
headless / x11）全部保持默认 `OFF`。`KRKR2_ENABLE_UI_TEST_DRIVER` 不参与用例登记，
不影响条数。任何一项变化都会改数字：关掉 `KRKR2_BUILD_APP` 会同时去掉
`core/archive/libarchive` 与 `if(TARGET krkr2)` 那批 `*-runtime` 集成用例，关掉
`BUILD_TOOLS` 会去掉 `xp3_tool_smoke`，打开任一 smoke 开关会各加若干条。

## 语料与工具

- `tests/unit/data/` 只放静态资产；归档语料由 `core/archive/make_fixtures.py` 在构建期生成，不提交。
  `KRKR2_IMAGEOPS_OPENCV_REFERENCE` / `KRKR2_BUILD_IMAGEOPS_BENCHMARK` 打开；
  OpenCV 不得进入运行时或默认测试闭包。
- 临时日志、截图和构建产物放忽略的 `out/`，不要提交。
