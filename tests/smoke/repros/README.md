# repros

Role: 按 bug 或能力的最小复现；每项只验证一个可观察行为，失败要能指出具体断言。
Lifecycle: 修复并稳定后保留为回归；一旦被 ctest/CI 覆盖，只在此登记、不再单独执行。
Platform: 多数需要显示服务；GPU-only 后端下 Linux 用 Xvfb + Mesa lavapipe 跑（见 `tests.yml`），Windows 探针要交互式桌面。
Needs: 对应平台的 `krkr2`；Windows 探针需要 Pillow 与可交互桌面；Linux 无头/窗口探针需要 Xvfb（GPU 呈现需要 Mesa lavapipe 等可用 Vulkan 设备）。

## 分类

| 类别 | 脚本 |
|---|---|
| Android 启动器语言 | [android_launcher_locale.py](android_launcher_locale.py)（英文系统、竖屏、独立测试安装，需 adb；验证切换语言时各区域刷新且 Activity 保持不变） |
| 字体文件替换 | [font_replace_repro.py](font_replace_repro.py)（Windows CTest `font-replace-runtime`；仅修改临时副本，验证同大小原地改写及同时间戳原子替换） |
| GPU 窗口呈现 | [gpu_present.py](gpu_present.py)（单帧与双帧截图对比，可选 `--stress` 测量交换链等待） |
| 窗口重复更新 | [window_update_coalescing.py](window_update_coalescing.py) 用 `--engine <ENGINE>` 对比空更新与 `onPaint` 再次请求更新的合成次数、回调次数和逐帧哈希。 |
| KAG 图片预测 | [kag_prefetch.py](kag_prefetch.py)（CTest 登记为 `kag-prefetch-runtime`，可选 `--benchmark` 计时） |
| 资源加载 | [resource_perf.py](resource_perf.py)（Pillow，六阶段自制场景、预加载回归及日志摘要）、[resource_async.py](resource_async.py)（Pillow，无头批量加载与普通窗口异步交付） |
| 脚本/引擎行为 | `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` |
| 插件与像素 | `imageops_repro`、`layer_alpha`、`windowex_lifetime_repro`、`glyph_clip_repro`、`colored_glyph_repro`、`text_clip_alpha_repro`、`fillcolor_opa_repro` |
| MotionPlayer | [motion_lifetime.py](motion_lifetime.py) 用公开 PSB 复测跨管理器清理、旧模块、共享捕获和 SLA 目标切换。运行 `python tests/smoke/repros/motion_lifetime.py --engine <ENGINE>`，可用 `--output-dir` 指定日志目录。 |
| 混合方法覆盖 | `fixtures/blend-matrix`（配合 `tools/trace/window_parity.py` 做窗口对拍，含颜色填充带） |
| 缩放重采样覆盖 | `fixtures/stretch-matrix`（配合 `tools/trace/window_parity.py`；5 种几何 × 4 种 StretchType，裁剪边缘单列） |
| 转场 SD 覆盖 | `sd_transition_probe.py` + `fixtures/sd-transition`（RPC 逐帧驱动；两次都跑同一 GPU 后端，证据分级见 `core/backend_evidence.py`：有 `[gpu] 接管`/`[text] fast-path` 记 gpu 级、只有 `[text] route=` 路径记录记 software 级（工具标签，仅文字路径诊断），`--require-gpu` 才硬要求接管；已注册 ctest `sd-transition-runtime`） |
| 视频叠加层 | `video_overlay_repro.py` + `fixtures/video-overlay`（`KRKR2_CAPTURE_OVERLAY=1` 截帧含 overlay；素材由 `core/raw_yv12_avi.py` 生成，不需 ffmpeg；窗口门限单列：delta≤80、超阈≤1%、差异限 8px 边界带） |
| SDL3 平台验收 | `sdl_windows_repro` |
| 旧宿主遗留（不用于当前验收） | `focus_repro`、`interaction_repro`、`pointer_repro`、`pointer_windows_repro`、`text_repro`、`video_repro` |

`interaction_smoke.py` 是共享脚手架（准备场景、读事件日志），不是独立用例。
`fixtures/blend-matrix`、`fixtures/sd-transition` 带 `.gitignore`（兜底 `savedata/`）；工具应先复制到
临时目录再启动引擎（`window_parity.py`/`cli_smoke.py` 已如此），避免引擎在夹具目录写入
`savedata/krkr.console.log` 污染仓库。

## 后端不可用时的判据降级

有些用例要证明"这条 GPU 分支真的跑了"，判据是引擎日志里的 `[gpu] 接管 <方法名>`。
Linux CI 的构建往往没有可用 GPU 路径，这类行永远不会出现——如果不分级，用例会
**因为环境**失败而不是因为缺陷失败（t44 的问题）。

统一规则（实现见 [backend_evidence.py](../core/backend_evidence.py)）：

| 证据级别 | 判据 | 能声称什么 |
|---|---|---|
| `gpu` | 日志出现 `[gpu] 接管 <方法名>`，或文字快速路径命中计数 `[text] fast-path` | 该算子确实由 GPU 接管；像素比对覆盖了 GPU 分支 |
| `software` | 日志出现引擎的 `[text] route=… reason=…`（t30 起）的路径记录 | 只能说明引擎自己记录了文字路径选择；当前没有 software 渲染后端，**不能**声称 GPU 分支自证 |
| 无 | 两类都没有 | 判失败——这才是要防的"两侧都没画" |

降级不等于关掉检查：像素判据（`max_delta<=1` 且超阈 0，或夹具自带的逐列/逐带判据）
在任何级别下都照跑；降级只影响"能声称覆盖了哪条分支"。有证据的每一侧都必须通过像素
判据，不允许被另一侧的通过掩盖；`--require-gpu` / `--require-takeover` 留给确定有 GPU
的 CI，把 `gpu` 级恢复成硬门。

## 已被 ctest 或 CI 覆盖

只登记，不删除；不要在本目录重复实现判定。

| 脚本 | 覆盖位置 |
|---|---|
| `textstream_repro`、`parser_error_repro`、`renderer_error_repro`、`startup_fallback_repro`、`audio_startup_repro` | ctest（`KRKR2_ENABLE_SCRIPT_SMOKE`），CI 三平台实跑 |
| `imageops_repro`（Linux，单一 `hardware` 配置，Mesa lavapipe 步骤）、`sdl_windows_repro`（Windows） | CI `tests.yml` 直接调用 |
| `windowex_lifetime_repro`、`layer_alpha` | 默认 ctest / `KRKR2_ENABLE_PSBFILE_SMOKE` |
| `glyph_clip_repro` | 默认 ctest `glyph-clip-runtime`（同一字形裁剪/不裁剪两行逐列比对） |
| `colored_glyph_repro` | 默认 ctest `colored-glyph-runtime`（彩色字形在 ltAlpha/ltAddAlpha/ltOpaque 三种 DrawFace 上的 GPU 合成与接管日志） |
| `fillcolor_opa_repro` | 默认 ctest `fillcolor-opa-runtime`（不透明图层 colorRect 的 opa 取值与可复现性） |
| `text_clip_alpha_repro` | 默认 ctest `text-clip-alpha-runtime`（alpha 图层文字路径：合成帧里裁剪行/参考行逐列比对） |
| `render_postprocess_repro.py` | 默认 ctest `render-postprocess-runtime`（等尺寸、放大、插帧、硬切与统计） |
| `menu_item_repro.py` + `fixtures/menu-item` | 默认 ctest `menu-item-runtime`（菜单树、窗口切换与启动器点击） |

未覆盖且仍需要人工执行的：`focus_repro`、`interaction_repro`、`pointer_*`、`text_repro`、`video_repro`。
