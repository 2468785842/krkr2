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

其余提案按需浏览 `notes/proposed/architecture/`，文件已存在不等于已实现。
