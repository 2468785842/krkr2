# 项目结构与测试布局重构（2026-12-16）

Status: implemented

## 决定

按审查后的计划完成目录/命名/命名空间整理，保持 TJS/KAG 可观察行为、插件注册名与
脚本可见类名不变：

- 测试与工具：`tools/game-smoke` → `tests/smoke`；`tests/unit-tests` → `tests/unit`；
  `tests/python/game-smoke` → `tests/python/smoke`；`tests/data`、`tests/support` 归入
  `tests/unit/data`、`tests/unit/support`。不保留兼容目录/软链。
- `cpp/core` 顶层从 21 个收敛为 18 个：`archive/ common/ event/ host/ imageops/ input/ io/
  log/ message/ movie/ plugin/ script/ sound/ storage/ system/ tjs2/ utils/ visual/`。
- `base/` 拆散：存储/流/文本流归 `storage/` 与 `storage/text/`，文件后端归 `io/`，
  归档基类与 `EngineArchiveInit` 归 `archive/base/`，事件队列归 `event/`，
  `ScriptMgnIntf.h` 归 `script/`，`SystemIntf/SystemImpl` 与 `DetectCPU` 归 `system/`，
  `FileSelector` 归 `host/platform/`；`core_base_module` 取消。`FileSelector` 随
  `StorageImpl` 编入 `core_storage`，`SystemImpl` 编入 `core_sysinit`，避免新增反向链接边。
- `environ` → `host`（内部 `host/` → `services/`，根文件分入 `app/ platform/ services/`）；
  `sysinit` → `system`；`msg` → `message`；`kag` → `script/kag`；`extension` → `plugin/extension`。
- 子域拆分：`visual/{font,image,loader,layer,render,window,transition,video,backend/sdlgpu,legacy}`；
  `sound/{codec,dsp,backend}`；`movie/{ffmpeg,player}`；`host/{app,platform,services,launch,control,settings,locale,resources,headless,sdl3}`。
  `XP3ArchiveRepack.*` 按用户要求保留并移 `archive/xp3/`，仍由 `core_environ_module` 编译。
- 命名空间收敛：`tvp::i18n` → `krkr::i18n`；`TVPImageOps` → `krkr::imageops`；
  `krkr::renderhost` → `krkr::render`；`movie/ffmpeg/RenderFlags.*` 的 `namespace RenderManager`
  → `KRMovie::RenderFlags`。旧全局 `TVP*`、`TJS`、`KRMovie` 与第三方命名空间保持兼容边界，
  不做全仓 `TVP*` 迁移。TJS/插件注册字符串未改。
- 文件重命名：`visual/render/RenderSettings.h` → `TextureStorageSettings.h`；
  `visual/video/krmovie.h` → `VideoOverlayProtocol.h`；`visual/window/tvpinputdefs.h` →
  `input/InputDefinitions.h`；`sound/dsp/RealFFT_Default.cpp` → `RealFFT.cpp`；
  `host/sdl3/EnvSwitch.h` → `common/EnvSwitch.h`；对应测试文件改名。
- 死代码清理：删除 0 字节/空壳 `ScriptMgnImpl.*`、`TVPMediaDemux.cpp`，无引用头
  （`Debugger.h`、`OptionInfo.h`、`IAudioCallback.h`、`ClipboardImpl.h`、`tvphal.h`、
  `tvpgl_asm_init.h`、`utils/iconv/*` 等），已注释/无引用的 `WaveFormatConverter_SSE.cpp`、
  `xmmlib.cpp`、`tvpsnd.*`、`oldwaveunpacker.h`、`kmp_pi.h` 及绑定的 TSS/旧解包死分支；
  `DInputMgn.*` 与 `Application` 中已死的 DirectInput 引用一并移除。`visual/legacy/` 与
  `sound/xmmlib.h` 保留（后者仍被 `MathAlgorithms.h` 引用）。

## 验证

基线：`dev@917ca25d`；改动未提交。Windows Debug（MSVC 14.44、`vcvars64`、Ninja）：

- `cmake --preset windows-debug -DENABLE_TESTS=ON` 配置通过。
- `cmake --build --preset windows-debug` 全量构建通过（含 `krkr2`、全部测试与 `tools/xp3`）。
- `ctest --test-dir out/windows/debug -N`：**512** 个用例；full 目录映射与 `tests/README.md` 已更新。
- `ctest --test-dir out/windows/debug --output-on-failure --no-tests=error`（最终重建后复跑两次）：
  **504 通过，固定 8 失败**。失败项为既有问题，已在重构前旧二进制
  （`out/windows/debug/tests/unit-tests/...`）复现：
  - `GPU light contrast and gaussian blur match the CPU formula`（旧 `sdlgpu_tests.exe` 同用例失败，exit 42）；
  - `sdlgpu_single_process*` 六个种子（旧二进制 `--order rand --rng-seed 20261209` exit 42）；
  - `unknown transition names still fall back to crossfade`：断言全部通过后进程退出段错误
    （旧 `trans_provider_registry_tests.exe` 同 exit `-1073741819`）。
  这些不是本次目录/命名空间重构引入，未在本轮修。
- Python：`python -B -m unittest discover -s tests/python/smoke -p "test_*.py"` **228 OK**；
  `python -B tools/trace/scene_matrix.py --check` 通过。
- `krkr2.exe --help`、`tools/bin/win/dbg/xp3.exe --help` 可运行。
- `git diff --cached --check` 通过（含新增/重命名文件）；最终注释/文档路径同步后增量重建通过。

## 未验证 / 后续

- 未在其他平台（Linux/macOS/Android）及 CI scope（strings/archives/imageops/launch/platform/config）
  上逐 scope 复测；`tests/README.md` 中隔离 scope 条数仍为重构前记录。
- `tools/gen-api-docs.py --check` 未运行成功：本机无 `.docs-cache/`（退出 3）；CI 需按 api-docs job
  先 `fetch-docs.py`。生成的 `engine-api/classes` 已同步当前路径，但行号/注册扫描需 CI 复核。
- 死代码二批未做：`GraphicsLoaderImpl.cpp` 的旧 Susie 分支、其余 `#if 0` 存量、`combase/typedefine`
  兼容头改名、`ImageOps_native.cpp` 改名评估；`tools/xp3` 之外的 tools-only 目标清单与
  `KRKR2_FOUNDATION_LIBS` 的进一步收敛单列。
- CMake target 名（`core_environ_module`、`core_sysinit` 等）按计划保持稳定，未做依赖去环/目标改名。
