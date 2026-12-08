# repros

Role: 按 bug 或能力的最小复现；每项只验证一个可观察行为，失败要能指出具体断言。
Lifecycle: 修复并稳定后保留为回归；一旦被 ctest/CI 覆盖，只在此登记、不再单独执行。
Platform: 多数需要显示服务；`--renderer software` 可在 Xvfb 下跑，Windows 探针要交互式桌面。
Needs: 对应平台的 `krkr2`；Windows 探针需要 Pillow 与可交互桌面；软件渲染探针需要 Xvfb。

## 分类

| 类别 | 脚本 |
|---|---|
| 脚本/引擎行为 | `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` |
| 插件与像素 | `imageops_repro`、`layer_alpha`、`windowex_lifetime_repro`、`glyph_clip_repro`、`text_clip_alpha_repro`、`fillcolor_opa_repro` |
| 混合方法覆盖 | `fixtures/blend-matrix`（配合 `tools/trace/window_parity.py` 做窗口对拍，含颜色填充带） |
| 转场 SD 覆盖 | `sd_transition_probe.py` + `fixtures/sd-transition`（RPC 逐帧驱动，核对像素与 `[gpu] 接管`） |
| 视频叠加层 | `video_overlay_repro.py` + `fixtures/video-overlay`（`KRKR2_CAPTURE_OVERLAY=1` 截帧含 overlay；素材由 `core/raw_yv12_avi.py` 生成，不需 ffmpeg；窗口门限单列：delta≤80、超阈≤1%、差异限 8px 边界带） |
| SDL3 平台验收 | `sdl_windows_repro` |
| 旧宿主遗留（不用于当前验收） | `focus_repro`、`interaction_repro`、`pointer_repro`、`pointer_windows_repro`、`text_repro`、`video_repro` |

`interaction_smoke.py` 是共享脚手架（准备场景、读事件日志），不是独立用例。

## 已被 ctest 或 CI 覆盖

只登记，不删除；不要在本目录重复实现判定。

| 脚本 | 覆盖位置 |
|---|---|
| `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` | ctest（`KRKR2_ENABLE_SCRIPT_SMOKE`），CI 三平台实跑 |
| `imageops_repro`（Linux）、`sdl_windows_repro`（Windows） | CI `tests.yml` 直接调用 |
| `windowex_lifetime_repro`、`layer_alpha` | 默认 ctest / `KRKR2_ENABLE_PSBFILE_SMOKE` |
| `glyph_clip_repro` | 默认 ctest `glyph-clip-runtime`（同一字形裁剪/不裁剪两行逐列比对） |
| `fillcolor_opa_repro` | 默认 ctest `fillcolor-opa-runtime`（不透明图层 colorRect 的 opa 取值与可复现性） |
| `text_clip_alpha_repro` | 默认 ctest `text-clip-alpha-runtime`（alpha 图层文字路径：合成帧里裁剪行/参考行逐列比对） |

未覆盖且仍需要人工执行的：`focus_repro`、`interaction_repro`、`pointer_*`、`text_repro`、`video_repro`。
