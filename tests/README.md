# 测试目录约定

本目录承载 Catch2 单元测试、测试语料和仅供验证用的工具。命名、目录和构建登记规则如下；
判断依据始终以本地 CMake、`ctest -N` 的实际注册和运行结果为准。

## 目录

```
tests/
├── CMakeLists.txt                # 全量/应用构建入口，只做 scope 分派
├── test_scopes.cmake             # 唯一的 scope→测试目录表
├── cmake/Krkr2TestHelpers.cmake  # krkr2_add_catch2_tests()
├── support/                      # 所有测试共用的入口与配置头
├── data/                         # 静态语料（emote 等）
├── tools/                        # 非测试程序（golden 生成、微基准）
├── python/                       # Python 单元测试（tools 的测试），unittest discover 注册
├── unit-tests/                   # 单元测试；目录镜像 cpp/ 源码模块
└── android-input/                # 独立 Gradle 工程，见 docs/subsystems/android-input.md
```

`unit-tests/` 下的目录与 `cpp/` 的模块一一对应：源码在 `cpp/core/<模块>`，测试就在
`tests/unit-tests/core/<模块>`；源码子目录为 PascalCase 时测试侧改小写 snake_case
（`cpp/core/environ/ConfigManager` → `core/environ/config_manager`）。新增模块时同时更新
`test_scopes.cmake`，否则该目录不会被配置，也不会注册任何用例。

## 命名

| 对象 | 规则 | 示例 |
|---|---|---|
| 测试源文件 | `<被测主语>_test.cpp`，全小写 snake_case | `config_manager_test.cpp` |
| 辅助源文件 | 带角色后缀，与测试区分 | `touch_button_peer.cpp`、`post_update_registration.cpp`、`headless_runtime.*` |
| 测试目标 | `<主语>_tests`；聚合多文件时用主题名 | `launch_tests`、`input_state_tests` |
| 非测试程序 | 不带 `test`，放在 `tests/tools/` | `image_ops_generate_golden`、`image_ops_benchmark` |
| 语料 | 保留原始资产名，目录按用途 | `data/emote/e-mote3.0バニラパジャマa.psb` |

一个源文件一个可执行目标最易定位失败；只有同一主题、同一范围的用例才聚合到一个目标
（例如 `input_state_tests` 聚合 7 个输入相关源文件），聚合后目标名必须能说明范围。

## 登记

```cmake
krkr2_add_catch2_tests(config_manager_tests
    SOURCES config_manager_test.cpp
    LIBRARIES core_config)
```

- 需要引擎日志或 locale 回退的套件加 `ENGINE_MAIN`，使用 `support/catch_main.cpp`；
  其余套件链接 `Catch2::Catch2WithMain`，不额外维护 `main.cpp`。
- 需要额外宏、包含目录时用 `DEFINITIONS` / `INCLUDES`；只有逐字节对照这类套件才设 `TEST_PREFIX`。
- 语料路径经 `support/test_config.h.in` 生成的宏 `KRKR2_TEST_DATA_DIR` 取得，不要写相对路径。
- 放入目录不会自动成为测试：必须先登记，再用 `ctest -N` 确认实际注册。

## 范围

`KRKR2_TEST_SCOPE` 与目录的映射只在 `test_scopes.cmake` 维护，根 CMakeLists 和
`tests/CMakeLists.txt` 都通过 `krkr2_add_test_directories()` 使用同一张表。
下表数字为本机实际注册结果，改动登记后需要重新核对：

| scope | 测试目录 | 用例数 |
|---|---|---|
| `full`（默认） | 全部目录 + `archive/libarchive`（仅应用构建） | 143 |
| `platform` | `core/event`、`core/input`、`core/visual`（应用构建另加 `core/environ/launch`） | 52 |
| `config` | `core/environ/config_manager`、`core/environ/resources` | 22 |
| `launch` | `core/environ/launch` | 11 |
| `imageops` | `core/imageops` | 7（加 `KRKR2_IMAGEOPS_OPENCV_REFERENCE` 后另 16 项） |
| `archives` | `core/archive` | 9（构建 `xp3` 时含 `xp3_tool_smoke`） |
| `strings` | `core/tjs2` | 2 |

`full` 的用例数随工作区改动变化，以 `ctest -N` 为准；隔离范围的数字同时被
`.github/workflows/headless-tests.yml` 的闭包断言引用，改名或增删用例要同步那边。

## 语料与工具

- `tests/data/` 只放静态资产；归档语料由 `core/archive/make_fixtures.py` 在构建期生成，不提交。
- `tests/tools/imageops/` 存放 OpenCV 参考实现生成器和微基准，默认不构建，只通过
  `KRKR2_IMAGEOPS_OPENCV_REFERENCE` / `KRKR2_BUILD_IMAGEOPS_BENCHMARK` 打开；
  OpenCV 不得进入运行时或默认测试闭包，由 `scripts/check_no_opencv.py` 检查。
- 临时日志、截图和构建产物放忽略的 `out/`，不要提交。
