# 移除随包 assets：系统字体、内嵌消息、MIT 许可与平台宏统一

Status: implemented

## 问题与调查

仓库根 `assets/` 曾跟踪 13 个文件（约 19 MB），需要确认每一项的消费者后决定是否能完全移除：

| 资产 | 原消费者 | 结论 |
|---|---|---|
| `NotoSansCJK-Regular.ttc` | `visual/font/FontImpl.cpp` 在非 Windows 平台通过 `TVPReadPackagedAsset` 枚举内置字体；缺失时 `exit(-1)` | 改为平台系统字体发现，删除随包字体 |
| `default.cur` | 全仓无引用；`WindowImpl.cpp` 的 `LoadCursorFromFile` 在 `#if 0` 内，SDL3 使用 `SDL_GetDefaultCursor` | 未使用，直接删除 |
| `locale/en_us.json`、`locale/zh_cn.json` | `host/locale/LocaleConfigManager` 被 Application/SystemIntf/ScriptMgnIntf 用来取 9 个旧 UI 键（`msgbox_*`、`retry`、`cancel`、`startup_patch_fail` 等） | 迁入 `message/` 内嵌 `ui.dialog.*` / `ui.error.out_of_memory` 后删除 |
| `krkr2.png` | 仅 `branding/export.py` 生成与 `branding/README.md` 说明，运行时不读取 | 删除导出，平台图标各自保留 |
| `licenses/**` 8 份 | 仅作为桌面/Android 资源复制，随包分发许可 | 迁至仓库根 `licenses/`，由打包脚本从源码树复制 |

该资源集合由 `cmake/RuntimeAssets.cmake` + `cmake/scripts/sync_runtime_assets.py` 复制到
程序旁 `Resources/` 或 APK，运行时仅由 `host/resources/LocalAssetReader`、
`host/services/PackagedAsset.h` 和 `LocaleConfigManager` 读取。`cmake/scripts/sync_folder.py`
也已无消费者，一并删除。

## 决定与实现

- **系统字体**：新增 `visual/font/SystemFonts.h` 与三个平台实现：
  macOS 经 CoreText 解析 `PingFang SC → Hiragino Sans GB → …` 字族文件；Linux 用 fontconfig
  以拉丁/日文/中文/韩文探针字符集对可缩放 `sans-serif` 排序并保留通用兜底；Android 尝试
  `/system/fonts` 的 Noto Sans CJK / Droid Sans Fallback / Roboto。`TVPInitFontNames()` 仍先
  尊重 `--default-font`、程序目录 `default.*`、Android 外部字体和 Windows 系统候选。
- **大小写严格文件系统**：平台 API 返回原生绝对路径后，枚举与之后的 FreeType 打开都走
  `TVPFontNamePathInfo::NativePath`（UTF-8 原生文件流 `tTVPLocalFileStream`），不经过 TVP
  存储层的小写归一化/大小写无关查找。用户字体与程序 `default.*` 仍沿用原存储路径规则。
- **无字体兜底**：不再有内置字体，找不到时记录 `No usable font found; pass --default-font or
  install a system font` 并弹提示，不再调用 `exit(-1)`。
- **内嵌界面文案**：`cpp/core/message/script/catalog.json` 与 `locales/en_us.json`、
  `locales/zh_cn.json` 新增 9 个 `ui.dialog.*` / `ui.error.out_of_memory` 键；
  Application、SystemIntf、ScriptMgnIntf 改用 `krkr::i18n::Get/GetTjs`。删除
  `cpp/core/host/locale/`、`LocaleConfigManager::Initialize` 调用及对应 JSON/资源读取器；
  命令行解析与 `krkr::i18n::SetLanguage` 保持原入口。
- **资源与打包**：删除 `assets/`、`cpp/core/host/resources/`、`host/services/PackagedAsset.h`、
  `cmake/RuntimeAssets.cmake`、`cmake/scripts/`；删除 Android `ApkAssets` 与 `assets.srcDir`。
  `LocalServices` 只保留可写目录作用域。`package_native_runtime.py` 不再读资源清单，只复制
  macOS 图标、根 `LICENSE`、`licenses/` 与 vcpkg `third-party-licenses/`，旧构建目录残留的
  `Resources/` 不会进入发布包。
- **许可证**：仓库根 `LICENSE` 改为 KrKr2 自身代码的 MIT 文本（2024-2026 contributors）；
  原根 `LICENSE`（krkrz 上游 BSD 风格许可及其附带的第三方许可）完整保留为
  `licenses/krkrz.txt`。中英文 README 说明 MIT、上游/移植代码与依赖许可的边界；打包同时附上
  根 `LICENSE`、`licenses/` 与 `third-party-licenses/`。
- **平台检测宏**：`cpp/core/common/TVPPlatform.h` 补齐 `TVP_PLATFORM_MACOS`、`TVP_PLATFORM_LINUX`、
  `TVP_PLATFORM_POSIX`、`TVP_PLATFORM_BSD`；全仓 C/C++ 平台判断统一改用 `TVP_PLATFORM_*`，
  不再直接判断 `_WIN32`/`WIN32`/`__WIN32__`/`__ANDROID__`/`__APPLE__`/`__MACH__`/`__FreeBSD__`
  （仅 `TVPPlatform.h` 自身保留编译器预定义宏）。CMake 内置 `WIN32/APPLE/ANDROID` 变量不变。
- **移除 WASM/Emscripten**：删除 `motionplayer` 的 `__EMSCRIPTEN__`/`EMSCRIPTEN` 分支、
  `KRKR2_WASMTIME_HEADLESS` 诊断插桩与 `MotionTraceWeb.*`；删除 `RuntimeSupport.cpp` 的
  `EM_ASM_*` 查询（保留始终 false 的非 Web 行为）和 `cpp/third_party/libbpg/libbpg.c` 的
  `EMSCRIPTEN` 条件分支（保留非 Emscripten 实际编译路径）。项目当前不提供 WASM 目标。

## 验证

- macOS arm64，`out/config-tests`（`KRKR2_BUILD_APP=OFF`、`config` scope）重配后
  `ctest --output-on-failure --no-tests=error`：5/5 通过。
- macOS arm64，`out/macos/debug` 重建 `krkr2` 及 `msg_i18n_tests`、`font_candidates_tests`、
  `font_system_bootstrap_tests`；对应 8 项过滤测试通过。移走构建产物里的旧 `Resources/`
  后 `glyph-clip-runtime`、`colored-glyph-runtime`、`text-clip-alpha-runtime` 3/3 通过，
  证明文字渲染不再读取随包字体/语言资源。
- macOS arm64，`out/macos/debug` 全量构建后
  `ctest --test-dir out/macos/debug --output-on-failure --no-tests=error`：507/507 通过
  （含平台宏重构、motionplayer 移除 WASM 追踪后的全部单元/脚本用例）。
- macOS arm64 Release，同一构建运行 tslm 两次（`--purge-savedata --hash-set hash_mac`）：
  `opening` `eca6239c8fe510762b6a8de2150ec7f7f7a6d0912eca417c040d43370d0cffda`、
  `dialog` `d81f12a1397e343bbddb37b4a65d13d69bff3b9d286fef3b3948f428eda498f6`（整帧
  `2804717715244668692`），两次检查点 BMP `max_delta=0`；回填 `steps.json` 后 13/13 通过。
  日志显示私有 `PingFangUI.ttc` 被 FreeType 拒绝（error 2），随后落到系统可用的
  `Hiragino Sans GB`。Windows 系统字体路径与 `hash` 未变。
- macOS arm64 Release 打包 `python3 scripts/package_native_runtime.py out/macos/release
  out/asset-removal/packages` 成功（17,880,625 B ZIP，SHA256 `bdd9d0dd…`）：124 个条目中包含 `krkr2.icns`、
  根 `LICENSE`（MIT）、`licenses/` 9 份（含保留的 `krkrz.txt`）与 `third-party-licenses/`；
  不含 Noto、旧 locale JSON、`default.cur` 或残留 `Resources` 旧资源。
- 未验证：Windows/Linux/Android 本机未构建（仅修改并保持一致代码路径）；Linux fontconfig
  实现只在本机用 Homebrew fontconfig 做过 API 原型验证，未在 Linux 运行完整应用；Android
  真机系统字体路径与 APK 打包未实跑。真实游戏只在 macOS 上复跑了 tslm 短流程。
