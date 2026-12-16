# motion-sla 夹具

Role: G8（motionplayer 私有 GL 合成 → 渲染管理器）迁移前后的两后端像素基线。
Lifecycle: 探针 `../motion_sla_baseline.py` 的输入；t13 迁移后用它做前后对比，稳定后保留为回归。
Platform: 无头宿主（`krkr2 --headless` 由 `core/krkr2_headless` 驱动），软件与硬件后端都要跑。
Needs: 仓库样本 `tests/unit/data/emote/e-mote3.0バニラパジャマa.psb`（解密 seed `742877301`，夹具里写死的是公开样本的 seed）；可用引擎构建。

## 它是什么

`startup.tjs` 是一个最小 headless 场景：背景层 + 捕获目标层 + 1×1 时钟层，
用 `Motion.D3DAdaptor` 把 `Motion.EmotePlayer` 画进捕获目标层。这条链正是带遮罩项
的那条渲染路径（`renderItemsToD3DTextureLike_0x6ADFBC` → `assignStencilRefsLike_0x6ADFBC`
→ 模板三函数），也是 G8 要换掉的那批裸 GL 调用所在。

探针在运行时把 `@PSB_PATH@` 替换成 `--psb` 传入的绝对路径，所以夹具本身不含任何
机器路径或游戏安装目录。

## 两个设计点（都是实测结论，不是猜测）

1. **1×1 时钟层**：插件的捕获路径把像素直写进 Layer 主图像，不通知窗口，窗口合成
   缓存不会刷新。没有时钟层时，30 帧只有 1 个哈希，换姿态也看不出来；加上它窗口
   才会逐帧重新合成，motion 层的新内容才进到帧里。
2. **姿态序列而不是 progress 动画**：这份 PSB 的 motion/timeline（`挨拶`、
   `sample_全自動_test`、`口パク`）单帧内 progress 看不到可见变化，帧里那点差异只有
   时钟层的两色交替。能稳定改变画面的是切 chara/motion，也就是姿态。

## 五个姿态（探针的默认序列）

| # | chara | motion | 观察到的 `[motion-stencil] refs` |
|---|---|---|---|
| 1 | `face_parts` | `口_笑` | 1 |
| 2 | `face_parts` | `口_怒` | 1 |
| 3 | `face_parts` | `涙L` | 1 |
| 4 | `face_parts` | `口パク` | 1 |
| 5 | `all_parts` | `全体構造` | 3 |

`refs=` 是这一帧被分配到的**模板项个数**（每项自己的 ref 从 1 开始，模板测试用
`LEQUAL` 对 8 位 ref），所以 `refs=1` 与 `refs=3` 是两种不同形态；`refs=3` 意味着
同一帧里存在 ref=1/2/3 三个遮罩项。
