---
name: krkr-docs
description: review 并更新 KrKr2 的中文文档与 .agents 记录：核对链接、路径与代码事实，把稳定实现写进 docs、调查过程与证据留在 notes，处理生命周期迁移和测量报告；改动收尾、文档与代码漂移或整理 note 时使用。
---

# KrKr2 文档与 agent 记录

**范围**：只看本地未推送改动涉及的实现与文档，基线 `@{u}`（当前 `origin/dev`），
`git status --short` 里的 `??` 新文件同样在范围内。先确认代码事实，再改文档。

## 0. 写在哪里

| 内容 | 位置 |
|---|---|
| 当前实现、操作指南、验收边界 | `docs/` 对应专页；新增或改名时更新 [docs/README.md](../../../docs/README.md) 索引 |
| 引擎内置类 API 参考 | `.agents/skills/engine-api/` 下的 `classes/`、`index.md`、`status.md`，由 `tools/gen-api-docs.py` 生成，勿手改 |
| 问题调查、方案取舍、证据与下一步 | [.agents/notes](../../notes/README.md) |
| 原始测量数据（跨机器、跨 CI、要留存产物身份） | [.agents/reports](../../reports/template.json)，骨架 `template.json` |
| 日志、截图、dump、临时脚本 | `out/`，已忽略，不入库 |
| 新工具或新目录 | [tools/README.md](../../../tools/README.md) 的 Role/Lifecycle/Platform/Needs 四行 + [AGENTS.md](../../../AGENTS.md) 导航 |

## 1. 文档 review

- 相对链接指向的文件存在，`#锚点` 与实际标题一致。
- 命令能在仓库根直接跑：预设名、脚本路径、`KRKR2_*` 开关与默认值和 `CMakePresets.json`、代码一致。
- 现状、提案、历史分区：已删除的宿主/后端/界面标成历史，不能当当前用法；
  提案里的目录与 API 示例不表示源码已经存在。
- 与代码对齐：文件路径、类名、函数名、开关名改过就同步；行为变了而文档没动是最常见的漂移。
- 原生绑定变化时必须更新 api-docs：`cpp/core` 中 `TJS_BEGIN_NATIVE_*` 注册增删成员或源码位置移动后，
  运行 `python tools/gen-api-docs.py` 重新生成 `.agents/skills/engine-api/`，再用
  `python tools/gen-api-docs.py --check` 确认（退出码 0）；生成结果随改动一起提交。
  人工补充和状态写在 `overrides/<类名>.md`，不直接改 `classes/`。
- 不重复维护整份项目说明：子模块专页只补局部细节，[AGENTS.md](../../../AGENTS.md) 留导航与约束。
- 与 note 分工：docs 不抄调查过程，note 不复述 docs 的事实；两处都写等于两处都会过期。

## 2. 更新 docs

- 行为或命令变化同步对应专页；构建预设变化另改 [构建与验证](../../../docs/guides/building.md)
  和英文 [CONTRIBUTING.md](../../../CONTRIBUTING.md)（该页保持英文）。
- 中文正文；引仓库相对路径，不写本机绝对路径、用户名、游戏名。
- 只改文档时做链接、路径与 diff 检查，不触发完整构建。

## 3. note 与生命周期

路径 `<生命周期>/<主题>/YYYY-MM-DD-主题.md`，日期是首次建档日期；主题用 `bug-fix`、`testing`、
`architecture`、`simplification`、`process`。第一行中文标题，随后单列 `Status:`，与所在目录一致。

正文至少写：问题、已知事实与证据、建议下一步、完成条件、风险或备选。

- 证据标来源提交或 `dirty working tree`、关键开关、命令与结果；假设标为假设。
- 单篇上限 150 行；过程过长时把按日期展开的小节移到同目录 `<同名>.log.md`，
  正文只留现状、决定与入口。
- 正文禁运行编号（`#28` 一类），把现象、根因、结论写成事实。
- `out/` 证据路径单篇不超过 3 处（命令里的构建/输出目录不算）；异常码、文件哈希、
  关键错误与未验证范围必须写进正文。
- 完成条件满足才移到 `implemented/`：同时改状态行、把提案换成实际决定、修复其他文件指向它的链接。
- 未复现、绕开失败、缩小测试范围都不足以关闭问题；`rejected/` 目录按需创建。
- 状态变化同步 [.agents/README.md](../../README.md) 的「进行中」清单，
  状态词用进行中、受阻、待调查、待验收、待验证、待决策。

## 4. 测量报告

- `.agents/reports/*.json` 按 `template.json`：`source_commit` 与 `state`（`clean` / `dirty working tree`）必填；
  换后端、改渲染或比性能另写 `reference_commit`。
- 环境、复现命令、结果数字与 `limits` 随数据一起入库；历史报告的旧字段名保持原样。
- 报告只放数据；结论与取舍写 note，note 链接报告、不复制数字。

## 5. 交付

报改了哪些文档与 note、链接与路径检查的结果、哪些事实没同步以及原因。
文档改动不声称构建通过或游戏兼容已验证。
