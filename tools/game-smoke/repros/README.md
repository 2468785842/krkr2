# repros

Role: 按 bug 或能力的最小复现；每项只验证一个可观察行为，失败要能指出具体断言。
Lifecycle: 修复并稳定后保留为回归；一旦被 ctest/CI 覆盖，只在此登记、不再单独执行。
Platform: 多数需要显示服务；`--renderer software` 可在 Xvfb 下跑，Windows 探针要交互式桌面。
Needs: 对应平台的 `krkr2`；Windows 探针需要 Pillow 与可交互桌面；X11 探针需要 Xvfb 与 xdotool。

## 分类

| 类别 | 脚本 |
|---|---|
| 脚本/引擎行为 | `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` |
| 插件与像素 | `imageops_repro`、`layer_alpha`、`windowex_lifetime_repro` |
| SDL3 平台验收 | `sdl_host_repro`、`sdl_dialog_repro`、`sdl_desktop_repro`、`sdl_media_repro`、`sdl_windows_repro`、`sdl_game_input_repro`、`sdl_gamepad_repro` |
| 旧宿主遗留（不用于当前验收） | `focus_repro`、`interaction_repro`、`pointer_repro`、`pointer_windows_repro`、`text_repro`、`video_repro` |

`interaction_smoke.py` 是共享脚手架（准备场景、读事件日志），不是独立用例。

## 已被 ctest 或 CI 覆盖

只登记，不删除；不要在本目录重复实现判定。

| 脚本 | 覆盖位置 |
|---|---|
| `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` | ctest（`KRKR2_ENABLE_SCRIPT_SMOKE`），CI 三平台实跑 |
| `imageops_repro`、`sdl_host_repro`、`sdl_dialog_repro`、`sdl_desktop_repro`、`sdl_media_repro`、`sdl_windows_repro` | CI `tests.yml` 直接调用 |
| `windowex_lifetime_repro`、`layer_alpha` | 默认 ctest / `KRKR2_ENABLE_PSBFILE_SMOKE` |

未覆盖且仍需要人工执行的：`focus_repro`、`interaction_repro`、`pointer_*`、`text_repro`、`video_repro`、
`sdl_game_input_repro`、`sdl_gamepad_repro`。
