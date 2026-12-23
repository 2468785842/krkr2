# 文字合成上 GPU：字形图集与算子接管设计

Status: proposed（实现本体与 A1 观测已完成；A2 真实游戏采帧与 A3 收敛估计待办）

> 2026-12-15 现状：GPU 唯一后端已落地，软件渲染管理器已删除；软件侧对照数字只作历史。
> 本 note 的设计推导、逐阶段实现记录、验收数字与陷阱已移入
> [同名过程记录](2026-12-08-glyph-atlas-gpu.log.md)，默认不加载。
> 当前架构以[GPU 唯一渲染后端决定](../../implemented/architecture/2026-12-14-gpu-only-renderer-decision.md)为准。

## 已落地结论

- **B0/B1/B2 全部落地**：`tTVPGlyphAtlas`（Gray R8 与多色 RGBA 独立页）在
  `cpp/core/visual/font/GlyphAtlas.{h,cpp}`；每字形以 `Identity` 为键，LRU 淘汰 → 页重打包 →
  按需整合/页降级，预算默认 4MB（`KRKR2_GLYPH_ATLAS_MB`），`KRKR2_GLYPH_ATLAS=0` 是逃生口。
- **增量上传**：`HybridTexture::UpdateMirror`/`UploadRect` 只传子矩形并归因 `TransferSource::GlyphAtlas`；
  小页起步 + `Consolidate` 将盈亏点从约 1400 字形降到约 30–50 字形，A 场景（4 字形）代价约 +1KB。
- **默认开启**已由 `55cc9800` 执行；设备 `Reset()`/字体重映射整清图集；多色字形走独立 RGBA 图集。
- 单测覆盖装箱/gutter、LRU、多页/降级、重打包、增量上传、整清与像素一致性；
  实现细节与逐项证据见过程记录，不在主 note 重复。

## 仍缺的证据

- 约 1300 个不同字形 × 3 字号只在单测夹具覆盖，**没有真实游戏采帧**统计命中率、峰值页数与上传字节；
  4 字形的 +1KB 与“一次跳到目标档”的收敛收益仍是估计。
- 退出统计目前只打印 Gray 图集且漏掉 `consolidations`；RGBA 图集与真实多字号稳定性不可观测。

## 实施计划（2026-12-17）

实现本体（页式 Gray/RGBA 图集、LRU→重打包→整合/降级、子矩形增量上传、默认开）已完成；
剩余是**真实游戏证据**与**是否需要一次性选页优化**，不重做图集。按以下顺序推进：

### A1 补齐可观测口径

- `PrintGlyphAtlasStatsAtExit()` 目前只打印 Gray 图集，且 `tTVPGlyphAtlasStats` 的 `consolidations`、
  `misses`/`rejected` 等字段需核对完整输出；改为进程退出分别输出 Gray 与 RGBA 两份（标 `kind=gray|rgba`），
  包含 pages/entries/bytes/hits/misses/inserts/evictions/repacks/consolidations/downgrades/rejected/uploadKB。
- 同步 `[gpu-stats]` 的本地上传分项与 `TransferSource::GlyphAtlas` 归因；确认图集页首传也计入，
  不再用“增量部分比例”替代总字节。统计只读，不在成功热路径加分支；默认仍由 `KRKR2_GPU_STATS=1` 开启。
- 给统计输出加一个最小单测/夹具（或导出只读快照接口），避免字段名与日志解析再次漂移。

### A2 真实游戏采样与逐帧验收

- 在隔离副本上选 2–3 个文本密度不同的真实场景：标题/短对话（小字形集）、长对话与多字号/粗体/阴影
  （目标覆盖约 1300 不同字形 × 3 字号）、字体切换/读档/低内存清缓存。固定构建、seed、分辨率与脚本步骤，
  同时跑 `KRKR2_GLYPH_ATLAS=1`（默认）与 `=0`，保存 `[glyph-atlas]`、`[gpu-stats]`、帧哈希/截图与命令于 `out/`。
- 判据：开/关两轮可观察像素一致（文字区域 C1 零超阈，或全帧哈希与既有 golden 相同）；
  多字号场景不发生每帧淘汰/重打包抖动（evictions/repacks 不随稳定输出持续增长），
  无非预期 rejected，上传总字节与内存随字形数增长符合预期；记录真实 `uploadKB/bytes`、命中率、峰值页数。
- 若出现抖动，先按 `GlyphAtlas.cpp` 的分配顺序与统计定位，再决定调预算/装箱；不先扩大默认预算掩盖问题。

### A3 “一次跳到目标档”的收敛估计

- 在 A2 的真实字形访问序列上做离线回放：记录每次首次出现的字形尺寸/身份与复用次数，计算已知全序列时的
  最小页档/总上传字节作为 oracle，与当前“最小起页 + 按需 Consolidate”比较；
  同时重放 4 字形夹具，量化现有 +1KB 的绝对差距。
- 只有真实序列的 oracle 节省超过噪声（且不引入首帧依赖、滞后或帧哈希变化）才实现预测器；
  候选仅限宿主/图集内部纯函数（例如基于明确预热调用或已知字体高度的初始档位），默认行为保持自适应，
  `KRKR2_GLYPH_ATLAS=0` 与现有单测继续作为逃生口/回归。
- 将收敛估计、是否实施及数据写回本 note；若收益不足，记录“不实施”结论并申请移出 proposed。

### 完成条件

- A1 统计真实可用且两种图集都可见；A2 在至少一个真实游戏的文本场景完成开/关对照与稳定性判断；
  A3 给出数值化 oracle 差距与去留结论。单测通过不等于真实游戏采帧完成，未覆盖平台/字体面明确记录。

## 2026-12-23 A1 实施记录

- `FormatGlyphAtlasStatsLine(kind, stats)` 导出为只读格式化函数，`PrintGlyphAtlasStatsAtExit()`
  在 `KRKR2_GPU_STATS=1` 时分别输出 `kind=gray` / `kind=rgba` 两行，字段包含
  pages/entries/bytes/hits/misses/inserts/evictions/repacks/consolidations/downgrades/rejected/uploadKB。
- 图集所有 `Update`（页首传子矩形、重打包、整合）均处在 `TransferSourceScope(GlyphAtlas)` 内，
  `[gpu-stats]` 的 `uploadSources` 已按 `GlyphAtlas` 归因；`dirty_region_test.cpp` 覆盖了该归因。
- 单测 `glyph_atlas_tests` 新增统计行用例（9 用例 5071 断言通过）。A2 真实游戏采帧（开/关对照、
  命中率/峰值页数/上传字节）与 A3 oracle 收敛估计仍未执行。
