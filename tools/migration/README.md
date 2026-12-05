# tools/migration

Role: 新旧脚本后端（TJS2 ↔ Ciallang）对照执行与结果比较。
Lifecycle: 临时，随 `cpp/core/tjs2/` 的旧执行器一起删除。
Platform: 桌面（Windows/Linux/macOS），不涉及移动端。
Needs: 编入了 Ciallang 后端的构建（桌面默认 ON，`KRKR2_ENABLE_CIALLLANG=OFF` 时没有对照对象）+ 一份隔离游戏副本。

## 用途

同一命令序列分别打到两个后端，按事件序比较"外部可观察状态"：帧哈希、图层树、
脚本位置、错误输出。执行器与观测格式不在这里复刻，比较器在 [trace](../trace/README.md)：

| 工具 | 作用 |
|---|---|
| `trace/headless_diff.py` | 双引擎逐帧哈希对拍，首处分叉给出双方哈希与图层几何 |
| `trace/diff_exec_trace.py` | 执行轨迹对拍（函数入口/返回、原生调用、条件分支） |

两个后端编入同一二进制，默认 `tjs2`，用 `--script-backend=ciallang` 切到对照侧；
不传这个参数，两侧跑的是同一个后端。副本各自一份：

```sh
python tools/trace/headless_diff.py \
  --left  out/macos/tjs2-current/bin/krkr2 \
  --right out/macos/tjs2-current/bin/krkr2 \
  --right-arg=--script-backend=ciallang \
  --game  "$KRKR_GAMES_DIR/tslm" --right-game "$KRKR_GAMES_DIR/tslm-ciallang" --frames 300
```

两侧都要独立的已准备副本（带 `smoke-manifest.json`，`run_game.py` 的输出目录可复用），
缺标记时比较器打印 `refused` 并退 2。

## 构建门

`KRKR2_ENABLE_CIALLLANG` 只决定构建里有没有 Ciallang（桌面默认 ON、Android 默认 OFF），
运行时用 `--script-backend` 选后端，换后端不需要重新配置或重建。
`tools/migration` 自身没有可执行文件，只有本说明——比较器留在 `trace/`，避免复制两份。

## 删除条件

1. Ciallang 后端成为运行时默认，且连续两个发布周期没有回退到 TJS2；
2. `cpp/core/tjs2/` 的旧执行器删除；
3. `tools/trace/headless_diff.py`、`tools/trace/diff_exec_trace.py` 不再被任何 workflow 或 note 引用。

满足后删除本目录与两个比较器，并在 `docs/subsystems/headless-host.md` 记录删除理由。
