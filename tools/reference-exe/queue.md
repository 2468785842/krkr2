# 原版对照任务队列

标准循环的入口：从这里取任务，做完更新这里。一条任务只写**能被执行**的下一步，不写愿望。

字段：`case` 指 `cases/` 下的用例名；`阻塞` 写当前缺什么；`类别` 预填已知的差异判定。

## 进行中

| 优先级 | 任务 | case | 阻塞 | 来源 |
|---|---|---|---|---|
| 高 | `--gdi` 与 `--script` 同进程共存：一边抓帧一边执行 TJS | 待建 | `run.py` 两者分支互斥 | `notes/proposed/game-compat/2026-12-05` 第九节 |
| 高 | 打通原版到指定剧情行（`loadBookMark(0)` 返回 `system error`） | 待建 | 同上；CONTINUE 为禁用态 | 同上 |

## 待办（来自已有 note 的未验证项）

| 优先级 | 任务 | 依据 |
|---|---|---|
| 高 | 存读档往返：`.bmp` 后缀而非 `.ksd`，两侧往返一致性 | `2026-12-05` 第四节 |
| 高 | E-mote 时间线推进与眨眼：flags 重解 → 步进动画器 → 眨眼 | `2026-12-06-nekopara` 第五节 |
| 中 | `patch.xp3` 6 个同名 TLG 的查找顺序（字节差 0.038%–0.111%） | `2026-12-05` 第七节 |
| 中 | 文本编码判定回归锁定（已由确定性检测取代 uchardet） | `2026-12-06` 第十节 |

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
