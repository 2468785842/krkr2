# tools/migration

Role: 新旧脚本后端（TJS2 ↔ Ciallang）对照执行与结果比较。
Lifecycle: 临时，随 `KRKR_LEGACY_TJS` 开关一起删除。
Platform: 桌面（Windows/Linux/macOS），不涉及移动端。
Needs: 带 `KRKR_LEGACY_TJS=ON` 构建出的两个引擎二进制 + 一份隔离游戏副本。

## 用途

同一命令序列分别打到两个后端，按事件序比较"外部可观察状态"：帧哈希、图层树、
脚本位置、错误输出。执行器与观测格式不在这里复刻，直接用 `tools/game-smoke/core/`：

| 工具 | 作用 |
|---|---|
| `core/headless_diff.py` | 双引擎逐帧哈希对拍，首处分叉给出双方哈希与图层几何 |
| `core/diff_exec_trace.py` | 执行轨迹对拍（函数入口/返回、原生调用、条件分支） |

```sh
python tools/game-smoke/core/headless_diff.py \
  --left  out/windows/debug/bin/krkr2/krkr2.exe \
  --right out/windows/legacy/bin/krkr2/krkr2.exe \
  --game  "$KRKR_GAMES_DIR/tslm" --frames 300
```

## 构建门

只在 `KRKR_LEGACY_TJS=ON` 时构建对照用引擎；默认配置不编译、不注册任何测试。
`tools/migration` 自身没有可执行文件，只有本说明——比较器留在 `core/`，避免复制两份。

## 删除条件

1. Ciallang 后端成为默认，且连续两个发布周期没有回退到 TJS2；
2. `cpp/core/tjs2/` 的旧执行器与 `KRKR_LEGACY_TJS` 开关一并删除；
3. `core/headless_diff.py`、`core/diff_exec_trace.py` 不再被任何 workflow 引用。

满足后删除本目录与两个比较器，并在 `docs/subsystems/headless-host.md` 记录删除理由。
