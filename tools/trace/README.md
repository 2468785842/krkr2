# tools/trace

Role: 观测引擎可观察状态——无头协议探针、确定性检查、双引擎对拍与执行轨迹比较。
Lifecycle: 长期；观测格式与引擎追踪开关绑定。
Platform: 桌面三平台；无头部分不需要显示服务与音频设备。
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
| `headless_checkpoint.py` | 用游戏自身 `saveBookMark`/`loadBookMark` 存档与读档 |
| `headless_playthrough.py` | `play` 自动推进到底并录制，`replay` 复跑录制逐步对拍 |

退出码统一：`0` 全部匹配/通过，`1` 有分歧或失败，`2` 用法错误、前置条件不满足或一侧到不了检查点。
启动引擎的脚本都要求 `smoke-manifest.json` 标记的独立副本，`--allow-original-game` 才放行。

## 与其它目录的分工

- 协议客户端 `krkr2_headless/`、`steps.json` 执行器与观测格式定义都在
  [game-smoke/core](../game-smoke/core/README.md)，本目录只放"探测与比较"，不复制实现。
- 跨后端对照的场景与删除条件见 [migration](../migration/README.md)；
  对拍用的事件字段（`C/R/N/B`）与本仓库 `TJS_TRACE_EXEC` 一致。
- ctest 只注册了 `headless_probe`/`headless_determinism`/`headless_mcp_probe` 三个
  （`CMakeLists.txt` 的 integration 组），且需要 `KRKR2_ENABLE_HEADLESS_SMOKE=ON`；
  其余五个由 `tests/python/game-smoke/test_trace_tools.py` 覆盖纯逻辑部分。

```sh
python tools/trace/headless_probe.py --engine <krkr2> --output-dir out/headless
python tools/trace/headless_diff.py --left <a> --right <b> --game <副本>/tslm --frames 300
```
