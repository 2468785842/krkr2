# GPU-only 架构决定：文档审计与处置过程记录

Status: 过程记录（2026-12-14 决定前审计 + 2026-12-15 落地后收口；服务于
[GPU 唯一渲染后端：决定与落地结果](2026-12-14-gpu-only-renderer-decision.md)）

本页记录两轮文档工作的过程：2026-12-14 决定统一（把软件渲染标为删除中、审计冲突文档）；
2026-12-15 落地后收口（用 t4/t22 实测把 docs 与活动 notes 从"迁移期"落为现状）。仓库事实以源码与
`docs/` 为准；本页只写处置与证据入口。

## 1. 决定落点与写法

- **唯一权威表述**在 [纹理呈现 · 架构决定](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)：
  GPU 是唯一渲染后端，CPU 只做命令提交与资源供给并按需读像素；软件渲染管理器已删除
  （2026-12-14 写"删除中"，2026-12-15 落为现状）。
- **决定与落地结果**（决定、迁移批逐项结果、验证证据、遗留）在本目录的
  [GPU 唯一渲染后端：决定与落地结果](2026-12-14-gpu-only-renderer-decision.md)；本页不重复这些
  结论，只记录审计过程。
- 状态口径：删除项一律写"删除中/进行中/目标"，只有已落地并有本轮实测的事实写"当前"；
  历史测量保留原数字并标"历史"或移入 `archived/`。

基线：HEAD `c697b72` + dirty 工作树；引擎 `krkr2` sha256 `071a2873…`（44954232 字节、Release、
macOS 26.5.1 / Apple M3）。门限与传输数字来自本轮 t1 基线（`out/team/gpu-resume/t1/report.md`）；
本轮只做文档与 notes，未改源码、未改 `out/`。

## 2. 冲突文档审计与处置（2026-12-14）

> 表中 `notes/proposed/...` 是 2026-12-14 的路径。2026-12-15 收口后：决定 note 移入
> `notes/implemented/architecture/`；契约、盘点、`gpu-authority-refactor`、macos 稳定化移入
> `notes/archived/architecture/`；其余迁移期标注改写为现状或被删除说明（见 §7）。

判定标准：把软件渲染写成**可选后端/回退/像素参考**、写 `--renderer=software` 作为操作入口、
写 CPU 权威开关语义、或把双后端对比写成当前验收口径的段落。

### 2.1 docs/（当前实现与操作口径）

| 文件 | 位置/段落 | 冲突要点 | 处置 |
|---|---|---|---|
| `docs/README.md` | 已实现子系统索引 | 只把渲染页当普通子系统介绍 | 新增"架构决定"表（锁定+进行中），更新纹理呈现行摘要 |
| `docs/architecture.md` | 运行链路图、模块与依赖 | "visual 软件图层"；"RenderManager.cpp 只注册软件渲染器" | 链路改为"visual 图层与 GPU 渲染"；注册段改写为两工厂现状+GPU-only 目标 |
| `docs/engine-concepts.md` | 宿主边界 | "桌面渲染固定软件"（现状错误） | 改写为 software 默认 / hardware 可选，并指明删除中 |
| `docs/subsystems/render-presentation.md` | 顶部、内建注册、呈现转正表、默认值、合成开关、DROP_CPU、选开结论、开关表、回退契约、stencil、传输交付、平台表、共享设备、覆盖率、文字快速路径、验证、Visual 依赖 | 双后端/回退/CPU 权威/翻转门限遍布全页 | 顶部新增权威"架构决定"节；其余段落标"迁移期"或"历史"；内建注册段修正为两工厂；传输章新增 t1 当前树基线并修正 window_parity 漂移；Visual 依赖补 GL 链接残留 |
| `docs/subsystems/desktop-cli.md` | 用法示例、headless 说明、`--list-settings` 输出、参数表 | `--renderer=software` 示例；"无头仍需 software"（错误） | 示例改 `--renderer=hardware`；无头改为"按设置选择、可用 hardware"；标注 `--renderer` 为迁移期参数 |
| `docs/subsystems/native-runtime.md` | 宿主实现、验证 | "Layer 默认软件渲染"、两工厂与软件回退、hardware 退回软件 | 标迁移期并补 GPU-only 目标；验证段标注软件探针是迁移期口径 |
| `docs/subsystems/macos-sdl3.md` | 顶部、平台接线 | 默认 software；"不改变 Layer 软件渲染算法" | 标迁移期 + GPU-only 目标；改为 CPU 镜像权威→GPU 权威 |
| `docs/subsystems/headless-host.md` | 时间线一致、已知边界 | 把"软件渲染"当作跨机哈希前提 | 改为"同一构建与同一后端配置"，补 GPU 后端无头可复现 |
| `docs/subsystems/windows-sdl3.md` | 顶部、构建和运行 | "呈现软件合成画面"；"只支持 renderer=software"（与 Windows GPU 证据冲突） | 改为 software 默认 / hardware（Vulkan）可选，GPU 呈现需 `KRKR2_GPU_PRESENT=1` |
| `docs/subsystems/android-sdl3.md` | 设置页 | 示例写死 `--renderer=software` | 保留示例并标迁移期；注明 Android GPU 后端未验收 |
| `docs/guides/game-testing.md` | 跨后端对拍、窗口呈现对拍、`--hash-set`、证据分级、"双后端逐帧对拍"、Linux CI、imageops 探针 | 双后端基线/软件 golden 写成常规操作；"双后端"与脚本后端歧义 | 加迁移期总说明；`hash` 注明来源；steps.json 示例去掉 renderer；两处"双后端"改"双脚本后端"；软件探针标迁移期 |
| `docs/guides/building.md` | CI 说明、Tracy 采集命令 | 软件渲染探针、`--renderer=hardware` 作为固定命令 | 标迁移期口径 |
| `docs/reference/plugin-parity.md` | 移植表、layerExBase_GL | "仅软件渲染后端可用"未提迁移目标 | 加迁移期限制说明：GPU-only 要求按需物化或显式失败（未完成） |
| `docs/reference/plugins.md` | 三个图层/媒体插件 | 同上 | 加迁移期限制与目标 |
| `docs/subsystems/dependency-audit.md` | GLEW/OpenGL 行、Cocos 行 | "引擎已移除直接依赖"掩盖 CMake 仍链接；macOS/Android 状态过时 | 按盘点修正为"源码无 GL 调用、链接与编译单元仍在清理"；Cocos 行标历史 |
| `docs/reference/upstream.md` | MiniFB 条目 | "适合软件渲染验证" | 不是后端声明，无冲突，未改 |

### 2.2 .agents/（活动记录与索引）

| 文件 | 处置 |
|---|---|
| `notes/proposed/architecture/2026-12-11-full-gpu-backend-plan.md`（+`.log.md`） | **归档**到 `notes/archived/architecture/`：状态改 archived，标注"保留软件后端/翻转默认值"前提作废，修内部链接；正文历史数字不改 |
| `notes/proposed/architecture/2026-12-09-gpu-composite-flip-decision.md`（+`.log.md`） | **归档**：状态改 archived，标注"不劣于软件"门限随软件基线下线，保留测量方法 |
| `notes/proposed/architecture/2026-12-13-gpu-authority-contract.md` | 顶部加决定横幅；S4 行、非目标、下一轮范围第 4 条、完成条件与性能门限改为"删除批取代"；S1–S3 事实保留 |
| `notes/proposed/architecture/2026-12-14-sdlgpu-primary-backend-inventory.md` | 状态改为"决定已锁定、实施中"；§1 表与 P1 从"软件仅显式回退"改为删除 renderer 设置与软件后端 |
| `notes/proposed/architecture/2026-12-09-issoftware-forwarding.md` | 顶部标注被取代：`IsSoftware()` 随软件后端删除，S4/S6 并入删除批 |
| `notes/proposed/architecture/2026-12-08-gpu-authority-refactor.md` | 顶部标注为历史实施记录："先物化再回退软件"不再是目标 |
| `notes/proposed/architecture/2026-12-07-sdl-gpu-backend.md` | 顶部标注实施期历史：开头"现状事实"是 2026-12-07 快照 |
| `notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md` | "两个后端都开"补注：GPU-only 后只剩 hardware，软件侧数字是历史对比 |
| `notes/proposed/architecture/2026-12-09-macos-gpu-stability.md` | 顶部标迁移期：转正/软件基线口径被取代，C1/C3/C5/C6 判据保留 |
| `notes/proposed/testing/2026-12-01-headless-test-host.md` | 术语澄清：本文"双后端"指脚本后端 TJS2/Ciallang |
| `notes/proposed/game-compat/2026-12-{12-tslm-checkpoint11-windows-vs-macos,12-nekopara-vol0-protected-archive-startup,01-sabbat-xmoe-xp3-format,05-sabbat-character-frame-diff}.md` | 顶部加迁移期提示：`--renderer=software` 对照命令随删除批失效，不作为当前操作口径 |
| `notes/implemented/simplification/2026-12-01-layerexdraw-blend2d-unification.md`、`notes/proposed/game-compat/2026-12-02-sabbat-retail-host-forensics.md`、`notes/proposed/game-compat/2026-12-05-sabbat-character-frame-diff.md` | 隐私占位符替换：真实游戏安装路径与可执行名改为 `<GAME_ROOT>`/`<GAME_EXE>` |
| `notes/README.md` | 生命周期补充：锁定决定的 `proposed/` 写法、被取代计划的归档规则 |
| `.agents/README.md` | 进行中清单加入 GPU-only 决定；旧计划移入归档入口；契约条目标注 S4 被取代 |
| `skills/krkr-verify/SKILL.md` | 修正"仅注册软件渲染器"为两工厂现状（迁移中） |
| `notes/implemented/architecture/2026-12-12-{motionplayer-render-manager-migration,univtrans-gpu-analysis}.md` | 仅修归档后的相对链接，正文不改 |

**未改正文的历史记录**：`notes/implemented/**`、`notes/archived/**` 与各 `.log.md` 里出现软件
后端/双后端对比的段落保留原样——它们的生命周期已经表明是历史证据，不属于当前操作口径。对这些
文件只做了三类最小修改：修复 5 处失效相对链接（见 §4）、隐私占位符替换、给 4 篇仍活动的
game-compat 测量记录加迁移期提示。

## 3. 统计口径与漂移修正

- 传输/门限数字切换到本轮 t1 当前树基线（默认档 `uploads=18576`、整层上传 627、`uploadMB=901`、
  `readbacks=46937`、整层回读 14756、`readbackKB=549300`；耗时 28.765/28.815/28.835 s）。
- 旧 t19 数字（46988/549917、copy1 225699 等）保留为历史，并注明"不能再做改前基线"：copy1/resize
  两档与 t19 差异大，归因于 2026-12-14 14:50–14:57 的整批改动，**归因未做**。
- 修正 `window_parity` 的既有事实①：t19 的 window 组失败（blend-matrix 85、nekopara 186）在当前树
  三场景 0/0 不复现，不再写成"既有失败"。
- 修正 NSAlert 事实②：当前树测试内已抑制，无需 `-E`。
- 保留事实③：默认档 14756 次整层回读仍是软件回退/`Independ()` 遗留，软件回退删除或 GPU 接管前
  必须解决。

## 4. 链接、索引与隐私核对

- 审计方法：遍历 `docs/**/*.md` 与 `.agents/**/*.md` 的相对链接，检查目标文件存在；带 `#锚点` 的
  按标题 slug 复核。结果：移动/改写引入的链接全部可达；顺带修复 5 处既有失效链接
  （`notes/implemented/**` 中两处指向已删除 `tools/sdl3-prototype` 的链接、两处 `proposed`↔`implemented`
  相对深度错误、一处失效锚点）。剩余命中是既有 note 代码块里把 `zlib` 当链接目标的伪链接，
  不是真实链接（诊断脚本按 `](` 模式会误报）。
- 索引更新：`docs/README.md`（新增架构决定表）、`.agents/README.md`（进行中/归档入口）、
  `notes/README.md`（生命周期规则）。
- 隐私检查：按 AGENTS 的自查规则用 `git grep` 复核用户目录、盘符绝对路径、游戏安装目录与游戏
  可执行名，改动内容无命中；顺带把 3 处历史遗留的真实游戏路径/可执行名改成 `<GAME_ROOT>`/
  `<GAME_EXE>`。场景名沿用仓库既有的 `nekopara-vol0` 代号与 `<krkr2>`/`<副本>` 占位；历史记录里的
  工具安装路径不含用户名或游戏名，保留原样。
- 只改文档与 notes：`git status` 中本任务新增/修改均在 `docs/` 与 `.agents/`。

## 5. 与团队迁移批的对应

任务编号只在本团队有效，仓库文档以功能名与决定 note 为准。

| 团队任务 | 契约要点 | 文档锚点 |
|---|---|---|
| t3 | 回读/上传合并提交与 fence 等待，计时回到基线 | [决定 · 迁移批](2026-12-14-gpu-only-renderer-decision.md) |
| t5 | 删 `--renderer`/`Renderer::Software`/软件后端注册；GPU 不可用报错；`GPU_COPY`/`GPU_AUTHORITY` 去 CPU 权威语义 | [决定 · 决定](2026-12-14-gpu-only-renderer-decision.md#决定)、[盘点 P1](../../archived/architecture/2026-12-14-sdlgpu-primary-backend-inventory.md#p1-默认渲染路径改为硬件并删除软件后端已锁定实施进行中) |
| t8 | 关闭逐笔 CPU 合成回退；`KRKR2_GPU_STRICT=1` | [决定 · 不变量](2026-12-14-gpu-only-renderer-decision.md#决定) |
| t10 | 纹理/图层 GPU 常驻；CPU 位图仅按需读缓存；删 `soft->CreateTexture2D` | [决定 · 迁移批](2026-12-14-gpu-only-renderer-decision.md) |
| t11 | GPU 自持方法与参数；删 `soft->GetRenderMethod` 等委托；motionplayer 去软件方法对象 | 同上 |
| t12 | 删除软件渲染管理器本体与 `IsSoftware*` 分支 | 同上 |
| t9 | 测试/工具迁移到 GPU-only，golden 与 software 基线命令下线 | [决定 · 迁移批](2026-12-14-gpu-only-renderer-decision.md) |
| t4 | 默认配置（无 `--renderer`、无 `KRKR2_GPU_*`）门限复验 | [决定 · 验收门](2026-12-14-gpu-only-renderer-decision.md) |
| t6 | 用 t4/t5/t8–t12 实测把 docs 从"进行中"落为"现状" | 本页与决定 note |

## 6. 未同步项与风险（2026-12-14 当时）

- t4/t5/t8–t12 尚未产出实测，docs 中所有删除项都保持"进行中/目标"；**不得**在 t6 之前改成现状。
- copy1/resize 探针计数与 t19 差异的归因未做；当前只记录数字，不归因到单项改动。
- `cpp/core/visual/CMakeLists.txt` 的 GL 链接、`visual/gl/` 与 `visual/ogl/` 编译单元仍未清理；
  文档按盘点标"清理中"，不写成已完成。
- Windows/Linux/Android 在 GPU-only 默认配置下未复跑；现有平台证据是迁移期双后端口径。
- 无头整幅物化（`GetSoftwarePresentationFrame`）保留为按需读像素；它不是性能口径，删除批不得
  为省传输改掉。
- 根 `AGENTS.md`/`README_CN.md`/`tools/README.md` 不在本任务 inScope，未改；其中 Tracy 采集的
  "软件渲染口径"等说明与 GPU-only 的关系留给文档收口批（t6）跟进。

## 7. 2026-12-15 落地后收口（t6）

依据 t4/t21/t22（树/引擎与 t22 相同：HEAD `7a0775e4` + 159 dirty、`krkr2` sha256 `1fbe29ad…`、
44537800 字节；macOS arm64）把文档与活动 notes 从"迁移期/进行中"落为现状：

- **docs 现状化**：`render-presentation.md` 重写为 GPU 唯一后端现状（决定/CPU 保留职责/拒绝五要素/
  方法 schema/显式物化与 1MB 镜像阈值/新 `[gpu-stats]` 字段/当前基线与 t21 护栏口径/历史测量/
  未验证平台/GL 清理完成/已知限制）；`README.md`、`architecture.md`、`engine-concepts.md`、
  `desktop-cli.md`、`native-runtime.md`、`macos-sdl3.md`、`windows-sdl3.md`、`android-sdl3.md`、
  `headless-host.md`、`dependency-audit.md`、`plugin-parity.md`、`plugins.md`、`building.md`、
  `game-testing.md` 同步删除 `--renderer`/双后端/软件后端指引，改为同 GPU 后端重复确定性 +
  golden（steps 的 `hash_mac`/`hash`/`hash_gpu`、`tests/unit-tests/golden/` 与
  `support/golden.h`/`cpu_texture.*`）；插件章节改为 CPU 镜像缓冲语义（不再是"仅软件后端可用"）。
- **工具/说明文档**：`tools/trace/README.md`、`tools/game-smoke/games/{tslm,nekopara-vol0,
  nekopara-vol1}/README.md`、`README_CN.md`、`AGENTS.md` 的过时 renderer/软件渲染/双后端表述同步；
  `tests/` 与 `tools/` 中 `--renderer=software` 已归零（t9）。
- **notes 生命周期**：决定 note + 本 log → `implemented/architecture/`（Status: implemented，重写为
  决定 + 落地结果 + 验证与遗留）；`2026-12-13-gpu-authority-contract(.log)`、`2026-12-14-...inventory`、
  `2026-12-08-gpu-authority-refactor`、`2026-12-09-macos-gpu-stability(.log)` → `archived/architecture/`
  （状态改 archived、保留历史数字）；`2026-12-07-sdl-gpu-backend`、`2026-12-09-issoftware-forwarding`、
  `2026-12-08-glyph-atlas-gpu` 留在 `proposed/`（源码/工具注释引用其路径；头注更新为最终语义，
  `IsSoftware()` 保留为纯查询、恒 true，不再写"随软件后端删除"）。
- **索引**：`.agents/README.md` 从"进行中"移出 GPU-only 决定/契约，加入已完成与归档入口；
  `.agents/skills/krkr-verify/SKILL.md` 去掉迁移期措辞；game-compat 笔记 banner 从"迁移期"改为
  "`--renderer` 已删除，命令仅历史"。
- **链接与隐私**：全量相对链接/锚点检查（含 `#架构决定gpu-唯一渲染后端` 等改名后的 15+ 处引用），
  无死链；隐私检查按 AGENTS 自查规则无命中。
- **诚实边界**：本轮只完成文档/notes；代码以 t22 前的最终树为准。未验证平台（Windows/Linux/
  Android）、彩色字形拒绝、8bpp 拒绝、文字位图供给上传、1MB 阈值适用面、插件在 GPU 后端的场景
  验收均按"遗留/未验证"写入 docs 与本页，不写成已完成。
- **源码/测试注释残留（未改）**：`SdlGpuRenderManager.{h,cpp}`、`SdlGpu.h`、`f1_coverage_test.cpp`
  等处仍有"像素权威仍在 CPU 镜像/回退软件/KRKR2_GPU_COPY 关时静默走软件"的旧注释（行为已变，
  仅注释/提示文本未同步）。
- **发现但未修（非文档范围）**：`.github/workflows/tests.yml:73` 仍传 `--renderer software` 给
  `imageops_repro.py`（该工具已不接收此参数，Linux job 需同步）；`window_parity.py`/`text_parity.py`/
  `window_perf.py` 的帮助或配置里仍有被忽略的 `KRKR2_GPU_COPY` 占位；`window_perf.py` 的配置标签
  `hardware_gpu_copy_0/1` 现在行为相同（旧开关被忽略）。留给工具/CI 清理任务。

## 8. 2026-12-15 t23 修复与 t25 文档同步

- t23 修复 review F1–F9 并复跑门限（引擎 `53c53d60…`；ctest 489/489、sdlgpu 6/6、steps/motion/
  `[gpu-stats]` 与基线一致）；t24 review verdict=pass。上述 §7 里"发现但未修"的 CI/workflow 行、
  `imageops_repro` 单配置与 `window_perf`/`text_parity` 标签已随 t23 清理。
- t25 同步 t23 后的文档与 notes：`render-presentation.md` 的呈现语义改为 macOS 固定 SDL_GPU、
  `KRKR2_GPU_PRESENT` 忽略+提示、呈现初始化失败 stderr+exit 1、非 macOS 默认 SDL_Renderer 贴帧
  阻断项；删除回读批 API/`readbackBatches*` 与 `--profiles` 八配置描述，改为 `SyncRects` 回读与
  供给上传批（含失败重传）；macos-sdl3/native-runtime/windows-sdl3/android-sdl3/engine-concepts/
  building/game-testing/desktop-cli/README 同步 t23 行为与工具说明；tools/README、tools/trace/README、
  game-smoke/repros README 与 imageops 夹具 README 同步；本 note 补 t23/t24 验证证据与限制
  （彩色字形、Gray FillMask/ConstColorAlphaBlend 已知边界；非 macOS 呈现阻断项；GPU 文字路径独立
  任务；`--capture` 与 `window_perf`/`text_parity` 未复跑范围）。

## 9. 2026-12-15 t27–t31 修复与 t32 文档最终同步

- t27 修复 tslm crossfade：`Device::BlendWithOverRect` 支持 over/src2 与 dst 尺寸不同、各 rect 取源、
  over 先快照；`FallbackKind::Device` + `ReportDeviceFallback`；`TryGpuSdBlend` 重写并补齐分类；`text_parity`
  默认 `--lead` 60→180；+2 用例。t28 review 发现 F1–F6；t30 修复：`FallbackKind::Alias`、SD RGBA 校验、
  `dst==src2`/`src1==src2` 别名支持、`dst==src1` 记 alias 拒绝、零尺寸/倒置/错误纹理数/NoColor/NoOpacity/
  自拷贝分类补齐；+7 用例。t29 最终字节验收 PASS 7/7（引擎 `5b5b8e11…`、ctest 498/498、sdlgpu 6/6
  170 cases/9004 assertions、tslm `text_parity` 默认 exit 0 + `run_steps --hash-set hash_mac` 13/13、0
  refusing、`families sd:0`）；t31 review pass。
- t32 同步 t27–t31 最终结果到 `render-presentation.md`（基线 `5b5b8e11…`/498/170 cases、SD 跨尺寸与
  17 类拒绝分类、tslm 门限、imageops/window_perf、--lead=180、低优遗留 L1/L2/kKinds）与本 note（落地
  表、验证证据、限制）；docs/README 与 .agents/README 索引状态更新为 t29 PASS/t31 pass。

## 10. 2026-12-15 Phase 0/2–6（GPU 常驻与 CPU 供给收敛，本地）

- Phase 0：`TransferSource`/`TransferSourceScope` 归因，`TransferStats` 增加来源数组与供给矩形计数，
  `FormatGpuStats` 追加 `uploadSources=`/`readbackSources=`；呈现、字形图集、文字合成、CPU 像素访问
  与帧捕获均按来源记账。
- Phase 2：`Texture` CPU 镜像惰性化（`EnsurePixels`/`HasCpuMirror`），`HybridTexture` 删除 1MB
  阈值、全尺寸释放镜像；`Update` 整层覆盖不再回读；`GetPoint`/`SetPoint` 1x1 物化；
  `SnapshotScratch` 分 RGBA/Gray。
- Phase 3：`Copy9Patch`→`Device::Patch9` + `gpu_patch9.frag`（CPU 九区分支删除，golden 逐字节对拍）；
  `UDFlip`/`LRFlip` 走 GPU 基础实现 + 自拷贝快照，修正倒置源矩形最近邻缩放误判；`Layer.light`
  查表 GPU 化（`FilterOp::LightContrast` op 11）；`Layer.gaussianBlur`→`gpu_gauss.frag` 两趟。
- Phase 4：新增 `iTVPTexture2D` staging 基址接口与 `tTJSNI_BaseLayer` 的
  `BeginMainImagePixelBufferWrite`/`EndMainImagePixelBufferWrite`/`GetMainImagePixelBufferRect`、
  `tTVPMainImageWriteScope`；迁移 `LayerExImage`、`LayerExAreaAverage`、`shrinkCopy`、`AlphaMovie`、
  `layerExBTOA`、`layerExBase_GL`/`layerExMovie`/`LayerExRaster` 与 motionplayer
  `loadPSBResourceToLayer`/debug rect/`captureCanvas`（GPU→GPU Copy）；`layerExDraw` blend2d 保留为
  显式 CPU 边界。
- Phase 5：`tTVPGlyphAtlas` 支持 RGBA `FullColored` 页（独立 RGBA 图集，按 Identity 缓存）；
  `InternalBlendText` 彩色字形优先命中图集；`RepackPage` 改 staging 缓冲 + 分块 `Update` 并归因
  `GlyphAtlas`；`Consolidate` 字节记账按 1/4 B/px。
- Phase 6：更新 `docs/subsystems/render-presentation.md` 与决定 note/log（删除 1MB 阈值、CPU 9-patch
  分支、旧上传归因等过时表述）；新增单测 Copy9Patch golden、GPU 翻转、Layer.light/gaussianBlur 公式、
  staging 基址/读矩形、RGBA 字形图集。本地 macOS arm64 Release：`ctest` 508/508、0 failed、SKIP 0；
  Python `game-smoke` 228/228（Python 3.13）。未推送 CI；未重跑真实游戏 steps/tslm 与 Windows/Linux。

## 11. 2026-12-15 tslm 基准排查与 golden 重采

- 交付 `217bffd` 后按要求跑 nekopara-vol0 基准发现 `opening-room` 哈希不符；用户明确 nekopara
  使用 motionplayer、动画本身有已知问题，画面 hash 非权威，只以 tslm 为准。
- 在 tslm 上同样复现：`opening` 期望 `600f7ffe…` 实际 `eca6239c…`，与 t29 基线截图整屏
  `max_delta=1`（约 26% 像素）；临时回退 `217bffd` 到父提交 `4951486` 仍同样失败，排除了本次
  Phase 0/2–6 提交。继续定位：只把 `gpu_blend2.frag` 的 `AlphaBlend_d` 分支恢复成 `8ee644f`
  的旧公式（无 `opa==255` 早退）后，tslm 13/13 通过且 `opening`/`dialog` 精确命中旧 golden；
  即差异来自 `4951486` 将 GPU `AlphaBlend_d` 对齐 tvpgl 的三个早退（旧 GPU 管线在源不透明时按
  `alphaBlend` 舍入，整屏最多差 1）。该修正与 tvpgl 及 65536 对表单测一致，属于有意的正确性
  修正，旧 tslm golden 是修正前的陈旧值。
- 按 `tools/game-smoke/games/tslm/README.md` 的流程把 `hash_mac` 临时置空，连续两次运行
  `run_steps.py tslm --hash-set hash_mac`（`out/gpu-next/tslm-regen1/2`）：两次 13/13、hash 相同
  （opening `eca6239c8fe510762b6a8de2150ec7f7f7a6d0912eca417c040d43370d0cffda`、dialog
  `03e7058d2649023f7411c2ef70251bd77a480851f0e3e4e8c8047194ec93cdec`）、三张 BMP
  `pixel_diff --threshold 0` 全部 `max_delta=0`；回填 `steps.json` 的 `hash_mac`（`hash` Windows
  字段未重采）后 13/13 通过。
- tslm 基准（`gpu_authority_probe.py --config hardware --hash-set hash_mac`，`out/gpu-next/phase6-tslm-bench2`）：
  13/13 通过、exit 0；`uploads=253`、`uploadBytes=285212672`（272MB）、`readbacks=437`、
  `readbackKB=1129875`、`rectUploads=9`、`rectReadbacks=4`、`snapshots=2758`、
  `localUploads=0`、`fenceWaits=437`、`presentUploads=0`、`fallback total=0`、`compose=0`、
  `takeover=9`、`families unknown substitutionReadbacks=437`、`cpuMutationReuploads=9`。
  历史 t29 tslm stats 为 `uploads=253`/272MB、`readbacks=431`/1144373KB、`rectReadbacks=107`，
  uploads/整层首传不变，矩形回读 107→4；`cpuMutationReuploads=9` 是 t29 已有的 unknown 桶
  基线，因此 `--strict` 仍会因该历史计数失败（非本次回归），基准命令不带 `--strict` 验收。
- nekopara 的 `opening-room` hash 差异同样由该 `AlphaBlend_d` 修正引起，但该游戏使用
  motionplayer，按用户要求不作为权威 hash 基准。
