# motionplayer 每帧 PSB 重解压与循环日志整理

Status: implemented（性能与日志已修；头发/阴影贴片偏移未定位，见 §4）

NEKOPARA Vol.0 正篇在 macOS Debug + 软件渲染下只有 3~6 fps，且
`KRKR2_MOTION_DEBUG_RECT=1` 时会刷出数万行彼此交错的日志。两件事同源：逐节点、逐渲染项
的循环里既有昂贵的重复解码，也有每次迭代都写一行的日志。

## 1. 卡顿根因：每帧、每节点重新解压整张 PSB 纹理

`sample` 抓主线程 8 秒（`out/mp/sample1.txt`，单次 `EmotePlayer::progress` 内）：

| 位置 | 采样 | 占比 |
|---|---|---|
| `updateLayersPhase3_VertexComputation` → `refreshSourceGeometryFromSourceName` | 2760 | 72% |
| └ `findPSBResourceBySourceName` → `decodePsbPixelResource` → `decompressPsbRL` | 1700 | 44% |
| └ 解压缓冲 `std::vector<unsigned char>` 的析构/释放 | 1058 | 27% |

`refreshSourceGeometryFromSourceName` 只需要 `width/height/originX/originY`，却调用了
`findPSBResourceBySourceName` 的全量路径：该函数会把整张 texture 的 RGBA 解 RLE 展开、
再按 icon 的 left/top 裁剪成 `decompressedOut`。结果这个缓冲在调用方返回前就被丢弃，下一帧
对同一节点、同一 `src` 再做一遍。开销随「节点数 × 纹理字节数 × 帧率」增长。

修复（`PlayerInternal.h`、`PlayerUpdateLayersInternal.h`）：

- `findPSBResourceBySourceName` 新增 `needPixels`（默认 `true`）。为 `false` 时不展开像素、
  不裁剪，直接返回资源指针；`width/height/origin` 的读取路径不变。
- `refreshSourceGeometryFromSourceName` 传 `needPixels=false`。三个调用点
  （`PlayerUpdateGeometry.cpp:166`、`PlayerUpdateLayerEval.cpp:670/832`）都只取几何。

验证（同机、同 Debug 构建、同场景、同帧）：

- 帧率：`step 240` 6 fps → 35 fps；`step 300` 3 fps → 17~19 fps。
- 输出未变：修复前后同帧截图逐像素相同（diff bbox = `None`）。
- `motionplayer_blink_tests` 37 用例 / 413 断言、`motionplayer_snapshot_tests` 4/4 全通过。

## 2. 循环日志：改成聚合，结束时打印

新增 `detail::MotionDebugAggregate`（`RuntimeSupport.h`）：
`note(key, detail)` 累加计数并保存 first/last，`flush(reason, motionPath)` 每个 key 打一行。
`motionDebugAggregate()` 在 `KRKR2_MOTION_DEBUG_RECT` 未设置时返回 `nullptr`，因此关闭时
不构造任何字符串。

flush 时机：动作切换（`activateMotion` 且 path 真的变了）、`Player` 析构、以及累计 4096 条
note 后的 `volume-cap` 兜底。

改造掉的循环内日志：

| 位置 | 原行为 | 现行为 |
|---|---|---|
| `PlayerRenderTargets` dam / scaleState / prepare / prepared | 每次 draw 数行 | 聚合，first/last |
| `PlayerRenderTargets` `rendered key=`（上限 40） | 逐 item | 聚合 per source |
| `PlayerRenderTargets` `reject`、`source miss`（上限 4000）、`skipCopy`（上限 20） | 逐 item | 聚合 per source |
| `PlayerRenderTargets` `accurate items=…` | 每次 draw | 聚合（含 min/max 渲染数） |
| `PlayerRenderTargets` `clip reject paintBox=` | 逐 item | 聚合 per source |
| `PlayerRenderTargets` `sla enter` / `sla targetObj` / debug rect | 每次 draw | 聚合 |
| `PlayerDrawDispatch` `route=sla` / `route=ordinary` | 每次 draw | 聚合 |
| `PrivateMotionGLL` `gll created=` | 每次创建 | 聚合 |
| `PlayerRenderItems` child merge 明细（上限 40） | 逐次合并 | 聚合 per parent src |
| `PlayerUpdateLayers` 节点 dump | **每 20 帧** 打印 10 个节点 | 每个 player 每条 motion 打印**一次**全树 |

一次性 dump 保留并补字段：渲染项 dump 增加 `node`/`label`；节点 dump 增加
`clip/origin/slot(ox,oy,w,h)`。

实测（同一 360 帧场景）：`motion debug` 相关行 47220 → 798。

注意：`KRKR2_MOTION_DEBUG_RECT=1` 仍会往目标图层写 240×240 红块（既有行为，未改）。

## 3. 如何跑正篇（macOS 无头）

`games-local/NEKOPARA-Vol.0` 的剧本是编译过的 `scn/*.ks.scn`，走 `KAGEnvPlayer`，只有
`inXP3archivePacked=1`（从 XP3 归档启动）时 `main/Config.tjs` 才会把
`envPlayerConvertEnabled` 打开。解包成目录运行会退回 `[next storage=00_01.ks]` 的开发路径并
报 `Cannot open storage 00_01.ks`。

无头复现已按 `tools/game-smoke` 规范落库：

- 数据：`tools/game-smoke/games/nekopara-vol0/{manifest.json,steps.json,README.md}`
  （`game_dir` 为 `NEKOPARA-Vol.0`，登记 `data.xp3`、`patch.xp3` 的 SHA256）。
- 跑法：`python tools/game-smoke/core/run_game.py nekopara-vol0 --source <安装目录>`；
  工具参数一律命令行（`--game-root`/`--games-dir`），`KRKR_GAMES_DIR` 只是兜底。
- 执行器补了 `eval`、`text` 动作（本作需要两次 `eval` 才能进入正篇），并把 `quit` 分支改成
  先取 `frame_hash` 再 `quit`（引擎收到 quit 后可能立刻关通道，原顺序会拿 BrokenPipe 报假失败）。
- 一条命令入口 `tools/game-smoke/core/run_game.py`：准备副本 → 跑 steps → BMP 转 PNG
  （`core/bmp_image.py`，纯标准库，3.9 可用）→ 打印剧情位置/帧哈希/产物。
- 规则变成工具行为：`core/private_copy.py` 是唯一的副本判定，`run_steps.py`、
  `run_game.py`、`headless_game_smoke.py run`、`krkr2_mcp.py`、`headless_checkpoint.py`、
  `headless_playthrough.py` 都调用它；缺 `smoke-manifest.json` 时 `refused` 退出 2。
- 参数口径：工具参数一律走命令行（`--game-root`/`--games-dir`/`--source`/`--allow-original-game`），
  环境变量只留给引擎跨进程的诊断开关；`KRKR_GAMES_DIR` 降为兜底。用法或路径错误退 2，
  只有归档哈希不符才按 `skipped` 退 0（旧行为把「路径不存在」也当 skipped 退 0，误用看不出来）。
- 第一跳检查点 `chocola-vanilla-stands` 在 macOS Debug + 软件渲染下为
  `2fd990fd19bf459afd29099d0f00941b1b272edd21a3357c0a66f89c4e2e1a42`，两次运行一致。

## 4. 未解决：头部头发/阴影贴片的向下偏移

现象（正篇首场景，`out/mp/withk-a.png`）：眼部上方多出一条深色头发带，盖住眼睛上缘；
把 `src/#custom/1` 从渲染项列表剔除后消失（`out/mp/cmp-overlay.png` 左右对照，
差异 15522 px）。

已确认的事实：

- 该 item 的 `src` 是 `src/#custom/1`，对应节点 label 为 `■髪揺れ_前髪`；
  `paintBox=[125,429,259,569]`，而 `src/head_parts/前髪00` 是 `[125,421,259,562]`——
  宽度相同、上边低 8 px、下边低 7 px。
- 两个节点的 `pos`、2×2 矩阵、`clipW/H`、`originX/Y` 完全相同
  （`pos=(4.24,-202.98) m=[0.500,-0.003,0.003,0.500] clip=476x501 origin=(238.00,250.50)`），
  活动槽 `slot=(0,0,0,0)`。因此偏移不来自节点变换，而来自 item/帧数据侧。
- 全部 `*_kage` 部件（`face_eyebrow_*_kage`、`face_eye_kage_*`）在本构建里**不产生任何像素**：
  整体剔除后同帧截图逐像素相同、`rendered` 计数也不变。所以用户看到的不是这些部件。

未定位到根因，也没有改动相关代码。下一步需要的证据：拿到参考实现
（`krkrsdl3` / `libkrkr2.so`）同机同帧的这两项 `paintBox` 与帧 `ox/oy/width/height`，
确认是「帧数据被错配」还是「`#custom` 组的 icon 解析走到了 fallback」。本轮没有参考环境，
按「不乱试」的要求停在这里。

## 附：游戏验证规范收敛（同日，四条）

1. **入口唯一**：`docs/guides/game-testing.md` 成为流程与命令的唯一权威（三条入口、退出码、
   `steps.json` 动作表、`eval` 起步模板、macOS 无原生驱动的边界）；`headless-host.md` 只写协议
   事实；skill 只留判定清单与指针，不再复写命令。`tools/trace/README.md` 补齐 8 个脚本与统一
   退出码，`core/README.md` 不再把 trace 的脚本列成自己的。
2. **差分进主链路**：`run_game.py --diff <另一引擎>` 用同一 `steps.json` 在第二份副本上重跑，
   逐步比帧哈希/剧情位置/检查点，第一处不同即停并退 1（同引擎自比对为 `identical`；
   debug 与 ciallang 在第一步即分叉，属构建差异）。`headless_diff`/`headless_compare` 加副本门禁，
   `headless_compare` 的"到不了检查点"改为文档承诺的退 2。
3. **死参数清理**：`-ui-contract-driver`、`-imageops-renderer`、`-render-storage-probe` 在
   `cpp/`、`platforms/` 已无解析（`UIContractDriver.cpp` 于 34ec292 删除），从
   `imageops_repro.py`、`video_repro.py` 移除；`interaction_smoke.py` 的组件输入改为在报告里写
   `warnings` 说明驱动已不存在。
4. **trace 测试**：新增 `tests/python/game-smoke/test_trace_tools.py`（12 例），覆盖
   `diff_exec_trace` 的解析/归一化、`headless_diff.describe_difference`、
   `headless_compare.layer_diff`、`headless_checkpoint` 与 `headless_playthrough` 的纯函数；
   `headless_probe`/`headless_mcp_probe`/`headless_determinism` 需起引擎，仍只由 ctest integration 覆盖。
