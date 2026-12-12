# tools/trace

Role: 观测引擎可观察状态——无头协议探针、确定性检查、双引擎对拍与执行轨迹比较。
Lifecycle: 长期；观测格式与引擎追踪开关绑定。
Platform: 桌面三平台；无头部分不需要显示服务与音频设备，窗口对拍需要能建窗口的桌面会话。
Needs: Python 3.11+、`krkr2`（对拍需要两个后端各一个）；轨迹比较只需两份日志。

## 内容

| 脚本 | 作用 |
|---|---|
| `headless_probe.py` | 协议与状态：图层树、命中、点击、截图、稳定等待、正常退出 |
| `headless_determinism.py` | 同种子逐帧一致、定时器计数、不同种子必须改变画面 |
| `headless_mcp_probe.py` | MCP 服务端到端（工具清单、启动、步进、截图、退出） |
| `headless_diff.py` | 双引擎逐帧哈希对拍，首处分叉给出双方哈希与图层几何 |
| `diff_exec_trace.py` | 执行轨迹对拍（`C/R/N/B`），归一化函数名后按事件序比较；只读日志，不启动引擎 |
| `headless_compare.py` | 双后端在剧情检查点比截图像素 + 图层树 + TJS 探针；全量比完 |
| `window_parity.py` | 有头窗口对拍：一条命令用截帧钩子跑两个后端，比较参考帧与窗口帧两组数据 |
| `scene_matrix.py` | 混合方法覆盖矩阵：渲染/校验 `scene_matrix.json`，核对派发表与夹具 |
| `headless_checkpoint.py` | 用游戏自身 `saveBookMark`/`loadBookMark` 存档与读档 |
| `headless_playthrough.py` | `play` 自动推进到底并录制，`replay` 复跑录制逐步对拍 |
| `text_parity.py` | 对话密集场景下只比文字区域的 C1 判据（max_delta≤1 且超阈 0）；证据分级：有 `[gpu] 接管` 行才是 gpu 级，否则降级为"只覆盖软件路径"并如实标注，`--require-takeover` 恢复硬门 |

退出码统一：`0` 全部匹配/通过，`1` 有分歧或失败，`2` 用法错误、前置条件不满足或一侧到不了检查点。
启动引擎的脚本都要求 `smoke-manifest.json` 标记的独立副本，`--allow-original-game` 才放行。
`window_parity.py` 的两条门限是：参考帧 `max_delta<=1` 且超阈像素 0；窗口帧 `max_delta<=32`
且超阈占比 ≤0.1%（`--repeat` 另要求同后端两次 `max_delta=0`）。`--game` 指向 `fixtures/<name>`
时每轮先把场景复制到 `<output-dir>/scene-<label>` 再跑（真实游戏目录与 XP3 不复制，
`--copy-scene=always|never` 可覆盖），跑完断言仓库树没有新增未跟踪文件——夹具把运行时产物
写到项目目录（`System.exePath` 即项目目录），原地跑会把 `rule.bmp`、`interaction-events.txt`
之类丢进仓库树。
`scene_matrix.py --check` 返回 1 表示矩阵与 `RenderManager.cpp` 的派发表、`LayerIntf.cpp`
的 `BltImage` 映射或夹具的 `CELLS` 表不一致，需要更新矩阵。

## 与其它目录的分工

- 协议客户端 `krkr2_headless/`、`steps.json` 执行器与观测格式定义都在
  [game-smoke/core](../game-smoke/core/README.md)，本目录只放"探测与比较"，不复制实现。
- 跨后端对照的场景与删除条件见 [migration](../migration/README.md)；
  对拍用的事件字段（`C/R/N/B`）与本仓库 `TJS_TRACE_EXEC` 一致。
- ctest 只注册了 `headless_probe`/`headless_determinism`/`headless_mcp_probe` 三个
  （`CMakeLists.txt` 的 integration 组），且需要 `KRKR2_ENABLE_HEADLESS_SMOKE=ON`；
  其余脚本的纯逻辑由 `tests/python/game-smoke/test_trace_tools.py` 与
  `test_window_parity.py` 覆盖，不做引擎级集成。

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
python tools/trace/headless_diff.py --left <a> --right <b> --game <副本>/tslm --frames 300
python tools/trace/window_parity.py --engine <krkr2> \
    --game tools/game-smoke/repros/fixtures/blend-matrix \
    --output-dir out/window-parity/blend-matrix --frames 30 --repeat 2
python tools/trace/scene_matrix.py --check
python tools/trace/text_parity.py --engine <krkr2> --game-root <副本>/tslm \
    --output-dir out/text-parity/tslm --env KRKR2_GPU_COPY=1 --gpu-stats
```

`text_parity.py` 与按整帧对拍的工具不是二选一：整帧对拍看"哪里都不一样"，
它只判文字区域的 C1 口径（max_delta≤1 且超阈 0），并把"GPU 其实没接管文字、
两边都在跑软件"这种假通过直接判成失败；`--allow-no-takeover` 只用于采基线。

窗口对拍的用法与边界（需要桌面会话、宿主截帧后不退出、Retina 下窗口像素翻倍）见
[游戏与交互测试 §窗口呈现对拍](../../docs/guides/game-testing.md#窗口呈现对拍有头)，
场景覆盖情况见 `scene_matrix.json` 与 `tools/game-smoke/repros/fixtures/blend-matrix`。
