# AI 协作

先读根 [AGENTS.md](../AGENTS.md)，再按当前任务选择相关资料；当前实现与操作指南以
[docs](../docs/README.md)、源码和 CMake 为准。

## 组织边界

| 位置 | 内容 |
|---|---|
| [notes](notes/README.md) | 生命周期、写法与证据要求 |
| [krkr-verify](skills/krkr-verify/SKILL.md) · [krkr-game-debug](skills/krkr-game-debug/SKILL.md) | 构建与测试证据；隔离游戏与异常定位 |
| [krkr-review](skills/krkr-review/SKILL.md) · [krkr-docs](skills/krkr-docs/SKILL.md) | 未推送改动的 review 与格式化；文档与 note 维护 |
| `reports/` · `out/` | 入库的小型测量报告（约定见下文）；Git 忽略的原始日志、截图与 dump |

这里维护项目工作方法和任务记忆，执行仍使用现有终端、IDE、调试器和测试工具。

## 测量报告

`reports/` 收的是原始测量数据，骨架见 [template.json](reports/template.json)：`source_commit`
与 `state`（`clean` 或 `dirty working tree`）必填，换后端、改渲染或比性能还要写 `reference_commit`；
环境、复现命令与结果数字随数据一起入库，`limits` 说明未覆盖的平台与场景。

- 报告只放数据，结论和取舍写 note；note 用链接引用报告，不复制数字。
- 数据超出 note 篇幅、跨机器或跨 CI 环境、需要留存产物身份时才建报告；单次本地测量的几个
  数字写在 note 正文即可，不必建档。
- 历史报告的字段名（`base_commit`、`implementation_commit` 等）保持原样不改写，新报告统一用
  `source_commit` + `state`。

## 接续工作

1. 查看 git status/diff，保留未提交改动；按主题搜索活动 notes，只加载相关内容。
2. 核对 note 的版本、路径、构建开关与产物身份，选用匹配技能。
3. 定义要保持的可观察行为，执行最小修改与相关验证。
4. 将新证据、仍缺的证据和具体下一步更新到原 note；实现事实同步到 docs。

用户只说“继续”时延续当前主题，不把活动 notes 扩展为本轮任务。
验证结论注明范围，未复现不关闭问题；可重复的方法进技能，可执行逻辑放 tools/scripts。

## 进行中

- **待决策** [Android TJS 社区插件](notes/proposed/architecture/2027-01-02-startup-extensions.md) Git 拉取与本地导入、[加载顺序与游戏匹配](notes/proposed/architecture/2027-01-02-extension-matching.md)、[依赖、数据和资源 API](notes/proposed/architecture/2027-01-02-extension-contracts.md)及[预编译检查与错误分级](notes/proposed/architecture/2027-01-02-extension-diagnostics.md)。
- **待验证** [Android 启动器体验优化](notes/proposed/testing/2027-01-01-android-launcher-experience.md) 记录了双 ABI 构建和 API 30 的语言切换、模拟刘海、正反横屏、手势与三键导航回归。ColorOS 13 真机、Android 13–15+ 与自动更新仍待验收。
- **进行中** [跨平台模板对话框](notes/proposed/architecture/2027-01-02-dialog-host.md) 独立桌面默认 TGUI，GPUI 复用一条 stdio 连接接收启动器事件、Core 提示框和插件模板，Android Compose 通过 JNI 复用对话框协议。其他桌面平台、真机 IME 和跨屏 DPI 仍待验证。

- **已完成（本机验证；跨平台构建与真实发布待验）** [KRKR2 2.0.0 版本、构建信息与诊断/发布链路](notes/implemented/architecture/2026-12-20-release-2.0.0-preview.md)：统一 `vcpkg.json` 版本源、CMake 构建信息与 `--version`/`--build-info`；文件日志构建头与诊断包 schema 2；桌面/Android 启动器「关于与反馈」、本地诊断导出与英文 Issue 表单；手动 2.0.0 发布工作流与 `release_assets.py`。Windows 受影响 86 项 CTest、Rust 12 项与 Android 5 项诊断单测通过；Linux/macOS/Android 设备与真实发布未跑。
- **待评审（路线已写）** [渲染后端架构与演进路线](notes/proposed/architecture/2026-12-19-render-backend-roadmap.md)：以 2026-12-19 评审为基线，先做 P0 平台/基线/工具真值，再推进 P1 插装与性能数据、P2 算子登记与覆盖收口、P3 CPU 边界与死代码/依赖清理、P4 后端结构/统一帧编码/资源生命周期；保持 GPU-only、GPU 像素权威与严格拒绝，不恢复 CPU 合成。现状与 CPU/GPU 算子清单见 [渲染后端架构与演进路线](../docs/subsystems/render-backend-architecture.md)。
- **待验收** [MotionPlayer 扁平化求值与变化跳过](notes/proposed/architecture/2026-12-19-motionplayer-flat-evaluation.md) 已有计划消费、静态叶跳过与预遍拆分，仍需核对 Vulkan 窗口 900 帧与无头 1740 帧验收。
- **待验证（跨平台）** [MotionPlayer 性能优化实施计划](notes/proposed/architecture/2026-12-21-motionplayer-performance-roadmap.md) 与[全模块审计](notes/proposed/architecture/2026-12-28-motionplayer-audit.md) 的四项已复现问题已修复。已补充同尺寸改图、子对象寿命、参数切换、几何与设备重置回归。整图直绘、跨角色合成和动画批处理已在 macOS arm64 Metal 补齐 MSL/批合成；2026-12-30 七人场景无头 35.6→8.5 ms、有头 37.2→16.6 ms/60 fps（命令驱动），公开 SLA 12 张 BMP 与截图一致。Vulkan/其他平台与真实自由运行窗口仍待复测，部分脚本接口仍缺原版输入输出。
- **待实施（计划已写）** [字形图集](notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md)：图集与增量上传已落地、默认开；计划补 Gray/RGBA 可观测统计、真实游戏采帧验收与收敛估计。
- **待实施（计划已写）** [文本编码边界加固](notes/proposed/architecture/2026-12-06-text-boundary-hardening.md)：阶段 1/2/3/4a 已落地；计划收口跨平台写盘/剪贴板/TextRender 验证，新增组串状态模型并接入需自绘平台的叠加显示。
- **待实施（计划已写）** [输入/主循环/生命周期契约](notes/proposed/architecture/2026-11-03-platform-contracts.md)：按 SDL3 当前架构固定行为矩阵，抽取无后端生命周期状态机，收口输入取消、帧暂停恢复与关闭顺序。
- **进行中** [Ciallang 后端](notes/proposed/architecture/2026-11-25-ciallang-tjs-runtime.md)：背景层 0x0 与转场源层残留；存读档、音视频、正常退出未验证。
- **待验证** [environ 平台拆分](notes/proposed/testing/2026-11-26-environ-platform-validation.md)：Windows 前台焦点超时，Linux 交互未跑。
- **待验证** [Android 提交文本](notes/proposed/bug-fix/2026-11-04-android-text-encoding.md)：最小 TJS 场景与真机回调未记录。
- **待实施（计划已写）** [OpenMP 目标归属](notes/proposed/architecture/2026-11-25-openmp-target-scope.md)：先把 OpenMP 依赖移到真正编译 `ThreadImpl.cpp` 的 target，补任务/异常契约测试后再决定保留或替换实现。
- **已完成（实现与 A/B 已归档）** [nekopara-vol0 运行期性能调查与优化](notes/implemented/performance/2026-12-17-nekopara-vol0-profiling-optimization.md)：Motion 求值器缓存/临时缓冲复用、GPU 快照与 blend2 同命令缓冲合批、TVPTimer 逻辑时钟纪元；同机正常推进墙钟降约 21.9%，4440 帧 RSS 峰值降约 7.1 MiB、首次回落低点降约 53.8 MiB。
- **已完成（第二轮与复采已归档）** [nekopara-vol0 第二轮优化](notes/implemented/performance/2026-12-17-nekopara-vol0-optimization-round2.md)（基线栈见[优化后复采](notes/implemented/performance/2026-12-17-nekopara-vol0-optimized-runtime-profile.md)）：Motion 求值器原始缓冲与完整输入签名几何缓存、整目标 ping-pong、参数绑定去分配。再次降低正常推进墙钟约 4.1%，Motion progress 约再降 22%，快照减少 4481 次/约298 MiB；后续跨调用合批见下条。
- **已完成** [Area 权重缓存与帧内 GPU 命令合批](notes/implemented/performance/2026-12-17-gpu-draw-batch.md)：含两组无头场景的 CPU、RSS 与提交次数对照。
- **已完成** [渲染通道合并与管线缓存](notes/implemented/performance/2026-12-17-gpu-render-pass.md)：同目标连续绘制与设备级管线复用，含两款游戏有头、无头对照。
- **已完成** [GPU 资源生命周期与网格顶点缓存](notes/implemented/performance/2026-12-17-gpu-resource-lifecycle.md)：算子管线与权重表复用、空闲临时纹理回收、Motion 网格按重复几何升级专用缓冲；含两轮对照与未决内存/回退说明。
- **已完成** [图层像素逐行上传与读回](notes/implemented/performance/2026-12-17-gpu-direct-transfer.md)：整层与脏区直接写传输缓冲，包含有头、无头性能与常驻内存对照。

**GPU-only 迁移已完成**（2026-12-15；最终树 t29 最终字节验收 PASS 7/7、t31 review pass，引擎
`5b5b8e11…`；t27/t30 修复 tslm crossfade 的 SD 跨尺寸混合与拒绝分类）：
[GPU 唯一渲染后端：决定与落地结果](notes/implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)
已从 `proposed/` 移入 `implemented/`（含同名过程记录 log）。被取代或完成历史使命的计划、契约与
盘点在 `notes/archived/architecture/`：
[完全 GPU 后端计划](notes/archived/architecture/2026-12-11-full-gpu-backend-plan.md)、
[GPU 合成转正判定](notes/archived/architecture/2026-12-09-gpu-composite-flip-decision.md)、
[GPU 权威契约](notes/archived/architecture/2026-12-13-gpu-authority-contract.md)、
[SDL_GPU 唯一主后端盘点](notes/archived/architecture/2026-12-14-sdlgpu-primary-backend-inventory.md)、
[GPU 权威重构](notes/archived/architecture/2026-12-08-gpu-authority-refactor.md)、
[macOS GPU 稳定化](notes/archived/architecture/2026-12-09-macos-gpu-stability.md)；以及选型期的
[Vulkan 路线评估](notes/archived/architecture/2026-12-07-vulkan-backend-audit.md) 与
[B3 影响面评估](notes/archived/architecture/2026-12-08-b3-impact.md)。
实施期历史记录 [SDL_GPU 渲染后端计划](notes/archived/architecture/2026-12-07-sdl-gpu-backend.md)
与 [IsSoftware() 转发影响面](notes/archived/architecture/2026-12-09-issoftware-forwarding.md)
也已移入 `archived/architecture/`，源码、测试与文档中的注释路径已同步。
[启动层 launch.json / 适配器提案](notes/archived/architecture/2026-11-03-launch-layer.md)
同样已归档；现行启动方式只有桌面 CLI，见[桌面命令行](../docs/subsystems/desktop-cli.md)。
2026-12-17 另将四篇历史 bug-fix 调查移入 `archived/bug-fix/`，不再作为活动任务：
[PSBFile 与 Linux 启动崩溃](notes/archived/bug-fix/2026-11-06-psbfile-linux-launch.md)（修复保留为历史证据，完整验收不跟踪）、
[完整散装游戏标题资源查找失败](notes/archived/bug-fix/2026-11-03-loose-game-resource-lookup.md)（根因未定位）、
[文件交互后的访问冲突](notes/archived/bug-fix/2026-11-03-ui-contract-access-violation.md)（根因未定位）、
[Android glib 安装路径](notes/archived/bug-fix/2026-11-03-android-glib-install-path.md)（未复现、方案未验证）。

本轮（2026-12-11 起）已完成并移出 `proposed/` 的两个专题，按历史查 `notes/implemented/`：
[UnivTransBlend 上 GPU（G2）](notes/implemented/architecture/2026-12-12-univtrans-gpu-analysis.md)、
[motionplayer 迁移到渲染管理器（G8）](notes/implemented/architecture/2026-12-12-motionplayer-render-manager-migration.md)。
两篇都带同名 `.log.md` 保留设计期清单与残差定位。

**motionplayer / 游戏兼容专题已结项**（2026-12-17，全部移入 `notes/implemented/game-compat/`）：
[motionplayer 接口面差异](notes/implemented/game-compat/2026-12-01-motionplayer-api-diff.md)、
[Sabbat X'moe 归档格式](notes/implemented/game-compat/2026-12-01-sabbat-xmoe-xp3-format.md)、
[正版 Sabbat 宿主取证](notes/implemented/game-compat/2026-12-02-sabbat-retail-host-forensics.md)、
[Sabbat 人物帧差](notes/implemented/game-compat/2026-12-05-sabbat-character-frame-diff.md)、
[NEKOPARA motion 运行时](notes/implemented/game-compat/2026-12-06-nekopara-motion-runtime.md)、
[motionplayer E-mote 动画复现](notes/implemented/game-compat/2026-12-11-motionplayer-emote-animation-repro.md)、
[NEKOPARA 受保护归档启动诊断](notes/implemented/game-compat/2026-12-12-nekopara-vol0-protected-archive-startup.md)、
[tslm checkpoint 11 字体哈希](notes/implemented/game-compat/2026-12-12-tslm-checkpoint11-windows-vs-macos.md)。
正文中的未验证范围、已知差距与后续线索保留为能力边界，不再作为活动任务。

其余提案按需浏览 `notes/proposed/architecture/`，文件已存在不等于已实现。
