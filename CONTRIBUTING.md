# Contributing to KrKr2

## Quick start

```sh
cmake --preset "linux-debug" -DENABLE_TESTS=ON
cmake --build --preset "linux-debug"
ctest --test-dir out/linux/debug --output-on-failure --no-tests=error
```

Swap `linux` for `windows` or `macos` (see [Build and test](#build-and-test)).

## Prerequisites

| Requirement | Platforms |
|---|---|
| CMake 3.28+, Ninja, Python 3, Bison 3.8+, a C++17 compiler, [vcpkg](https://learn.microsoft.com/en-us/vcpkg/get_started/get-started) | all desktop |
| Visual Studio 2022 with the MSVC x64 developer shell, [winflexbison](https://github.com/lexxmark/winflexbison) `win_bison` | Windows |
| GCC or Clang, pkg-config, plus the window/dialog development packages installed in `.github/actions/setup-toolchain/action.yml` | Linux |
| Xcode or the command line tools | macOS |
| JDK 17, Android SDK, Android NDK, the Gradle wrapper | Android |

## Environment variables

| Variable | Value |
|---|---|
| `VCPKG_ROOT` | vcpkg checkout, for example `D:/vcpkg` |
| `PATH` | must contain `win_bison` on Windows |
| `ANDROID_HOME` | Android SDK root |
| `ANDROID_NDK` | Android NDK root |

Use `/` or `\\` instead of a single `\` in CMake paths on Windows.

## Build and test

| Platform | Configure and build | Tests | Application |
|---|---|---|---|
| Windows | `cmake --preset "windows-debug" -DENABLE_TESTS=ON` · `cmake --build --preset "windows-debug"` | `ctest --test-dir out/windows/debug --output-on-failure --no-tests=error` | `out/windows/debug/bin/krkr2/krkr2.exe` |
| Linux | `cmake --preset "linux-debug" -DENABLE_TESTS=ON` · `cmake --build --preset "linux-debug"` | `ctest --test-dir out/linux/debug ...` | `out/linux/debug/bin/krkr2/krkr2` |
| macOS | `cmake --preset "macos-debug" -DENABLE_TESTS=ON` · `cmake --build --preset "macos-debug"` | `ctest --test-dir out/macos/debug ...` | `out/macos/debug/bin/krkr2/krkr2.app` |

Release builds use the same presets and paths with `Release` instead of `Debug`, writing to `out/<platform>/release/`.
`ctest -N` first if you need the registered test list. Scope-limited builds, dependency features and troubleshooting are in the [build guide](docs/guides/building.md) (Chinese).

## Android

```sh
./platforms/android/gradlew -p ./platforms/android assembleDebug
```

The APK lands in `platforms/android/app/build/outputs/apk/debug/app-*.apk`. SDK/NDK setup and the launcher are described in [Android SDL3 host](docs/subsystems/android-sdl3.md) (Chinese).

## Script smoke tests

`KRKR2_ENABLE_SCRIPT_SMOKE` is `OFF` by default and can be turned on in an existing desktop build without the full test suite. The tests run the real engine against generated scripts; logs and JSON reports land in `script-smoke/` inside the build directory. No commercial game files are used.

```sh
cmake --preset "linux-release" -DENABLE_TESTS=OFF -DBUILD_TOOLS=OFF -DKRKR2_ENABLE_SCRIPT_SMOKE=ON
cmake --build --preset "linux-release" --target krkr2
LIBGL_ALWAYS_SOFTWARE=1 ALSOFT_DRIVERS=null xvfb-run -a ctest --test-dir out/linux/release \
  -R '^(textstream|parser-error|renderer-error)-runtime$' --output-on-failure --no-tests=error
```

## Performance profiling (Tracy)

The runtime can be built with the [Tracy](https://github.com/wolfpld/tracy) client to find out where frame time
goes. It is opt-in: the default presets, CI and releases never link it. Zone macros live in
`cpp/core/common/Krkr2Profile.h` and compile to nothing when the switch is off, so instrumentation can stay in
the tree without `#ifdef`s.

```sh
# profile build: RelWithDebInfo, executable + PDB in out/windows/tracy/bin/krkr2
# (macOS has the matching "macos-tracy" preset)
cmake --preset "windows-tracy"
cmake --build --preset "windows-tracy"

# capture first, then start the engine; headless mode uses a virtual clock, so frame
# time contains no window waits
tracy-capture -f -o out/tracy/mp.tracy -s 150
python tests/smoke/core/run_game.py <game-id> --source <install-dir> \
    --engine out/windows/tracy/bin/krkr2/krkr2.exe

# statistics: the default export includes child time, -e reports self time
tracy-csvexport out/tracy/mp.tracy > out/tracy/mp-total.csv
tracy-csvexport -e out/tracy/mp.tracy > out/tracy/mp-self.csv
```

`tracy-capture`, `tracy-csvexport` and the GUI must match the client version (currently 0.13.1) — the protocol is
not forward compatible. Install them with `vcpkg install "tracy[cli-tools]:x64-windows"` from a directory
**outside** this repository (the manifest here switches vcpkg to manifest mode), or open the trace file in
`tracy-profiler` instead of exporting CSV.

Windows and macOS presets are registered today; on Linux pass the same cache variables to the existing preset
(`-DKRKR2_ENABLE_TRACY=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo`). The vcpkg feature and the zone macros are
platform independent, but profiling on Linux has not been verified yet. CI does not build Tracy.

Reading the numbers: `engine.frame` covers one engine update, so compare every other zone against it and then
divide by its count to get the cost per call. `FrameMark` is emitted before `Present()`, and every zone is CPU
wall time on the calling thread — not GPU hardware time. A zone with a high share and a high count (for example
a GPU operator's encode/submit path or motion evaluation) points at the cost to investigate, not necessarily at
pixels being burned on the GPU.

Rules:

- profile a `RelWithDebInfo` build with a fixed seed; Debug builds distort the ratios
- keep the PDB next to the executable, otherwise sampled call stacks are just addresses (the profile preset
  already writes both to `bin/krkr2`)
- traces, CSVs and PDBs stay in the git-ignored `out/` and are never committed
- adding a zone must not change rendering: the same scene has to produce the same frame hash

Naming and the current zone list are in the [build guide](docs/guides/building.md#性能剖析tracy-可选构建) (Chinese);
[AGENTS.md](AGENTS.md) carries the same rules for AI-assisted work.

## Code style

C++ is formatted with **clang-format 20** against the repository `.clang-format`. Install a 20.x binary; the pip
package ships both `clang-format` and `git-clang-format` on `PATH`:

```sh
python -m pip install "clang-format==20.1.8"
clang-format --version   # must report 20.x
```

An LLVM release build works as well. CI pins `clangFormatVersion: 20`, and another major version reformats
differently, so match it.

Format only what you changed, relative to the branch you based your work on (`origin/dev` for this repository):

```sh
git clang-format origin/dev
```

`--diff` previews the result instead of editing. CI runs `format-check` with clang-format 20 over `cpp/` and `platforms/`.

## Validating changes

Passing tests is not game compatibility: compiling, unit tests, native interaction and commercial-game behaviour are
separate claims and are recorded separately. The [compatibility table](docs/reference/game-compatibility.md) (Chinese)
lists what has actually been verified per game and platform, and the [game testing guide](docs/guides/game-testing.md)
(Chinese) covers private copies, headless runs and native probes. Per-platform checklists are in the
[Windows](docs/subsystems/windows-sdl3.md), [macOS](docs/subsystems/macos-sdl3.md),
[Linux](docs/subsystems/native-runtime.md) and [Android](docs/subsystems/android-sdl3.md) host documents (Chinese).

## AI-assisted work

Agents and AI-assisted editors follow [AGENTS.md](AGENTS.md) (Chinese), which routes tasks to the relevant subsystem documents and records pending investigations under `.agents/`.

## Plugin resources

Plugin binaries and tools are published in the [wamsoft GitHub repositories](https://github.com/orgs/wamsoft/repositories?type=all).
