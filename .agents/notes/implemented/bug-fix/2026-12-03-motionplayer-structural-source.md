# motionplayer 把 blank/ 结构源当图片解析导致每帧抛异常

Status: implemented（2026-12-03）

## 问题与证据

『巧克力与兰香子』（NEKOPARA Vol.0，E-mote 3.0）在 GUI 运行的正篇里，每帧打印：

```text
An exception occurred at affinesourcemotion.tjs(1019)[(function) drawAffine]
_player.draw(target);
...
Not supported media type "blank/32"
```

无头 stdio 复现（`out/game-compat/emote-scene/`，链接 `emoteplayer.dll` + `psbfile.dll`，
用仓库自带样本 `tests/unit/data/emote/e-mote3.0バニラパジャマa.psb`，seed 742877301）：
修复前 `drawOk=0 / drawFail=60`，`firstError = Not supported media type "blank/32"`，
呈现帧哈希 60 帧不变、截图为纯色。

## 根因

PSB 的帧内容 `src` 除了图片名还有结构源：`layout`、`blank/w:h:ox:oy`、`motion/...`。
样本里 `blank/...` 有 479 处（`label: stencil`、`eye_pos`、`QLR` 等变形/蒙版驱动节点）。

插件的候选路径生成把 `src` 原样塞进候选（`cpp/plugins/motionplayer/PlayerInternal.h:319`），
只有 `motion/` 被排除（同文件 `isMotionCrossReference`）。随后
`TVPGetPlacedPath`（`PlayerRenderInternal.cpp:242`、`SourceCache.cpp:231`）解析时，
`blank/32:32:16:16` 里的冒号让存储层把 `blank/32` 当成介质名，
`tTVPStorageMediaManager::GetMediaRecord` 直接抛
（`cpp/core/storage/StorageIntf.cpp:167`）。异常从 `player.draw()` 冒到脚本，
游戏侧在 `AffineSourceMotion.drawAffine` 捕获后只写日志，表现为立绘静默丢失。

对照：`layout`、`src/body_parts/...` 不含冒号，只是“找不到文件”，不会抛。

参考实现把这三类当区域处理、从不加载：
`out/upstream/krkrsdl3/plugins/emoteplayer/emoterunner.cpp:234-262`（`blank` 解析 w:h:ox:oy、
`shape` 只记录区域），`emoteframeselect.h:31-32` 也把 `blank/` 与 `src/blank/` 排除在选帧外。

## 实现

- `PlayerInternal.h`：新增 `isStructuralSource()`（`motion/`、`blank/`、`layout`），
  `buildSourceCandidates()` 对结构源直接返回空候选，
  `findPSBResourceBySourceName()` 改用同一判定。
- `PlayerRenderInternal.cpp` / `SourceCache.cpp` / `RuntimeSupport.cpp`：存储探测
  （`TVPGetPlacedPath`、`TVPIsExistentStorage`）包 try/catch。
  探测只回答“有没有这个文件”，不应因为介质名不认识而打断整帧；
  `psb://` 也只有在 psbfile 链接后才存在。
- `tests/unit/plugins/motionplayer/source_classification_test.cpp`：两组用例固定判定。

## 验证

- `motionplayer_blink_tests`（含新增用例）18/18 通过。
- 复现场景：`drawFail 0 / drawOk 60`，无异常；存储探测 `blank/32:32:16:16` 仍按引擎规则抛错，
  但不再由 draw 路径触发。
- 游戏回归：同一命令序列（30 次点击）与修复前截图逐张一致，退出码 0，
  warn 级错误仍是 3 条插件加载失败 + 2 条目录列举失败。

## 未解决

1. 复现场景里 `draw()` 成功但像素没有落到 layer（截图为纯色）。同一现象在
   `MOTIONPLAYER_DRAW_VISIBILITY.md` 已列为独立问题；本修复不声称解决它，
   也无法用它证明立绘已可见。
2. 游戏里角色立绘仍不出画：`Layer.loadImages("*.psb")` 报
   `Image Load Error /Invalid image`（`cpp/core/visual/loader/GraphicsLoaderIntf.cpp:90`），
   全仓库没有为 `.psb` 注册图像解码器（`cpp/plugins/psbfile` 只提供 `PSBFile` 与 `psb://` 介质）。
3. 未按参考实现解析 `blank/w:h:ox:oy` 的尺寸与原点，结构节点在布局里的 lim 精度仍是后续项。
