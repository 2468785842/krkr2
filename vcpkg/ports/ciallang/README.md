# Ciallang vcpkg port

This port is **not** the default build path of the main repository.

- The main build compiles the git submodule at `external/Ciallang` directly
  whenever it is checked out (`KRKR2_ENABLE_CIALLLANG`, default ON for desktop),
  and the process picks the backend at runtime with `--script-backend=ciallang`
  (see `cpp/core/tjs2/CMakeLists.txt`). That path keeps the runtime editable,
  so compatibility fixes are submodule commits.
- This port exists for external consumers or standalone SDK validation. It pins
  a fixed upstream commit in `portfile.cmake` and installs the CMake SDK.
- The port is not referenced by the root `vcpkg.json` features, so a normal
  engine configure does not install it.
- The port commit and the submodule commit are not guaranteed to be identical.
  When updating one, check the other and record the tested commit in the
  relevant validation notes.

Current pin (2026-11-29):

- submodule `external/Ciallang`: `8ca442326d16481134b1a761f4cbf6961007697c`
- port `vcpkg/ports/ciallang/portfile.cmake`: `636edaa928656858689386b32da1275f2f597fe9`
