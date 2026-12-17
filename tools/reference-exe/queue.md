# 原版对照任务队列

标准循环的入口：从这里取任务，做完更新这里。一条任务只写**能被执行**的下一步，不写愿望。

字段：`case` 指 `cases/` 下的用例名；`阻塞` 写当前缺什么；`类别` 预填已知的差异判定。

## 进行中

当前没有活动任务。原 motionplayer / 游戏兼容条目于 2026-12-17 随专题结项关闭，
结论与能力边界见 [.agents/README.md](../../.agents/README.md)「motionplayer / 游戏兼容专题已结项」。

## 待办（来自已有 note 的未验证项）

当前没有从活动 note 派生的待办。上述专题中保留的未验证范围与后续线索仍记录在对应
`notes/implemented/game-compat/` note 正文，不再作为原版对照队列的任务。

## 已知观察边界（不要当 bug 修）

- 导出壳只看得见插件发起的存储打开；引擎内部加载（`TVPCreateStream`）看不到。
- `TVPIsExistentStorage` / `TVPGetPlacedPath` / `TVPCheckExistentLocalFile` /
  `TVPCheckExistentLocalFolder` 四个导出在全部运行中 `check_call=0`：KAG 走自己的实现。
- `savedata/*` 只出现在候选侧，是写路径差异，不是行为差异。

## 已完成

| 任务 | 结果 |
|---|---|
| 删虚拟机约束，改为"只用副本、原目录只读" | `README.md`、`tools/README.md`、`AGENTS.md` 已改，全文无残留 |
| `krkrz` 源码入库 | git submodule 于 `external/krkrz`，钉在 master `fd5c4ba`；初始化与版本差异见 [README.md](README.md#源码基准布局依据) |
| `queue.md` 建立 | 本文件 |
| `frida/cases/` → `cases/` | 3 个用例已迁移；`frida/README.md`、`frida/diff.py` 引用已同步 |
| 修 `doctor.py` Ghidra 回退误写 `results[-1]` | 现在正确报 `ok Ghidra` |
| motionplayer / 游戏兼容专题结项 | 2026-12-17：原进行中、待办条目统一关闭；8 篇主 note 与 6 篇过程记录移入 `notes/implemented/game-compat/` |
