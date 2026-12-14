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

- **待验证** [字形图集](notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md)：页式图集与子矩形增量上传已落地、默认值开；oracle 已迁 golden；缺真实游戏采帧与“一次跳到目标档”的收敛估计。
- **历史（原位保留）** [IsSoftware() 三类查询拆分](notes/proposed/architecture/2026-12-09-issoftware-forwarding.md)：G7 查询拆分；`IsSoftware()` 保留为纯查询恒 true，`IsSoftwareBackend()`/转发已删（t19）；路径被源码/工具注释引用。
- **进行中** [Ciallang 后端](notes/proposed/architecture/2026-11-25-ciallang-tjs-runtime.md)：背景层 0x0 与转场源层残留；存读档、音视频、正常退出未验证。
- **受阻** [正版 Sabbat 宿主](notes/proposed/game-compat/2026-12-02-sabbat-retail-host-forensics.md)：两条路线待选，需先打出 `data.xp3`。
- **进行中** [Sabbat 归档格式](notes/proposed/game-compat/2026-12-01-sabbat-xmoe-xp3-format.md)：单字节 XOR 与 256 次 adler 试探尚未动态证实。
- **进行中** [motionplayer 接口面](notes/proposed/game-compat/2026-12-01-motionplayer-api-diff.md)：缺带 mesh 素材的运行轨迹，控制网填充顺序未定。
- **待调查** [文件交互后访问冲突](notes/proposed/bug-fix/2026-11-03-ui-contract-access-violation.md)：缺该构建的异常栈与 dump，根因未知。
- **待调查** [散装资源查找](notes/proposed/bug-fix/2026-11-03-loose-game-resource-lookup.md)：根因未知，需自制最小用例。
- **待验收** [PSBFile 与 Linux 启动](notes/proposed/bug-fix/2026-11-06-psbfile-linux-launch.md)：游戏正常退出与完整剧情未验收。
- **待验证** [environ 平台拆分](notes/proposed/testing/2026-11-26-environ-platform-validation.md)：Windows 前台焦点超时，Linux 交互未跑。
- **待验证** [Android 提交文本](notes/proposed/bug-fix/2026-11-04-android-text-encoding.md)：最小 TJS 场景与真机回调未记录。
- **待决策** [OpenMP 目标归属](notes/proposed/architecture/2026-11-25-openmp-target-scope.md)：契约测试后再选迁移方案。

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

本轮（2026-12-11 起）已完成并移出 `proposed/` 的两个专题，按历史查 `notes/implemented/`：
[UnivTransBlend 上 GPU（G2）](notes/implemented/architecture/2026-12-12-univtrans-gpu-analysis.md)、
[motionplayer 迁移到渲染管理器（G8）](notes/implemented/architecture/2026-12-12-motionplayer-render-manager-migration.md)。
两篇都带同名 `.log.md` 保留设计期清单与残差定位。

其余提案按需浏览 `notes/proposed/architecture/`，文件已存在不等于已实现。
