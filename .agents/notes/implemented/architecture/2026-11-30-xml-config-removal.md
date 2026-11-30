# 配置只保留 JSON，删除旧 XML 读取与 pugixml

Status: implemented

## 问题与实现

JSON 配置迁移（见 [JSON 配置迁移](2026-11-25-json-configuration.md)）保留了「JSON 缺失时只读
迁移旧 XML」的兼容路径，为此长期保留 pugixml，而旧 XML 语言读取器在生产代码中已无调用方。
本次按用户要求完全删除 XML，运行时只认 JSON。

删除的生产路径：

- `ConfigManager/ConfigFormat.*`：`ReadLegacyPreferences`、`ReadLegacyLocale`、
  模拟 tinyxml2 属性空白/CRLF 规则的 `NormalizeLegacyAttributes` 及其 `Attribute`/`Integer`
  辅助函数，以及 `<pugixml.hpp>`；文件只保留 nlohmann-json 读写。
- `GlobalConfigManager::Initialize`：去掉同名 `.xml` 回退与「迁移后立即写 JSON」分支，
  改为「JSON 存在→读取，否则使用内建默认值」。
- `IndividualConfigManager`：删除 `LEGACY_FILENAME`，游戏目录存在性检查只认
  `Kirikiroid2Preference.json`。
- `platforms/android/cpp/Settings.cpp`：启动器设置页的 `readPreferences` 去掉 `legacyPath`，
  只读 JSON。

行为变化：只有旧 XML、没有 JSON 的安装不再迁移，读取到内建默认值；旧文件原样留在磁盘，
运行时既不读取也不回写 XML。JSON 为空、损坏或不可读时仍不回退，语义与迁移前一致。

依赖：`vcpkg.json` 的 `engine` 与 `config` 特性同时删除 `pugixml`，`config` 特性描述改为
JSON 配置与宿主资源。`core_config_format` 只链接 nlohmann-json。

测试与语料：删除 4 个纯 XML 用例（偏好读取、忽略嵌套、拒绝畸形文档、语言规则）；
语言对照用例改为纯 JSON 断言（英文与中文键集一致、抽查已知键），语料
`tests/data/locales/legacy/*.xml` 删除；迁移用例改写为
「config reads JSON only and keeps damaged files inert」，新增三处断言：JSON 旁边的旧 XML
不被读取也不生成 JSON、只有 XML 的游戏目录不被识别、损坏/空 JSON 保留原字节且不载入设置。

## 验证证据

- 工作区 dirty 状态（基线提交 `6438288`，含本机未提交的 Ciallang 改动，与本次无关）。
- 独立 `config` 范围，macOS arm64 Debug、app/tools OFF、scope=config：
  `cmake -S . -B out/config-tests -G Ninja -DMACOS=ON -DVCPKG_TARGET_TRIPLET=arm64-osx
  -DCMAKE_BUILD_TYPE=Debug -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON
  -DKRKR2_TEST_SCOPE=config`，构建通过，CTest **22/22** 通过（迁移前 26 项）；
  `grep -c pugixml out/config-tests/vcpkg_installed/vcpkg/status` 为 0。
- 完整应用 `out/macos/debug`（full、ciallang 后端、应用 ON）重新构建通过，
  CTest **139/139** 通过（迁移前 143 项，差值即删除的 4 个 XML 用例）。
- `python scripts/check_core_module_deps.py`：12 个 foundation 目标约束检查通过。

未验证：Android 侧 `platforms/android/cpp/Settings.cpp` 的改动未在本机构建（无 Android
工具链，Android/Apple 构建暂停），只做了代码级修改，需在 Android 构建恢复时编译核对；
未在真实应用上用只含 `GlobalPreference.xml` 的隔离 XDG 目录做启动验证，该行为由单元测试
的「旧 XML 不被读取」断言覆盖。

## 下一步

Android 构建恢复后编译 `krkr2_settings` 并确认设置页在仅有 JSON 时正常读写；
如需兼容旧安装，另行提供仓库外的离线转换脚本，不重新引入运行时 XML 解析。
