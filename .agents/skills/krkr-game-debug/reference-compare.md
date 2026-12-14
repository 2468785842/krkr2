# 与原版对照

当 krkr2 的表现和原版（KiriKiri Z / 吉里吉里 2）不一致时，按本文的顺序做。每一步都有现成的工具，
不需要先铺开静态分析，也不要凭日志猜语义。

完整的流程约定、隔离要求和已知限制在 [tools/reference-exe/README.md](../../../tools/reference-exe/README.md)，
本文只写"在调试里怎么用"，不重复它的内容。

## 顺序

### 1. 先读脚本的实际调用点

打开游戏自己的 TJS（通常是 `system/*.tjs`），找到出问题的函数被怎样调用：函数名、参数、单位、调用时序。
很多"引擎行为不对"其实是调用方式与预期不同。例：`_player.setRotate(-src._imagerotate * Math.PI * 2 / 360)`
说明这个接口收的是弧度。

这一步的产出是一句话：**哪个函数、传了什么、期望什么**。

需要 C++ 层面的入参、返回值或内存字段时，用 `tools/reference-exe` 在原版副本上 hook 对应函数，
记录调用前后关键字段的变化，例如 `root.delta.angle`、`playingTimelineLabels`、`blendRatio`、
control track 的 `cursor`/`target`、`parameterEntry->value`。

### 2. 读 KiriKiri Z 的源码，确认原版语义

用 [source-map.md](source-map.md) 找到对应位置。结构体布局、字段偏移、枚举顺序、函数签名都以
`external/krkrz/` 为准。不要手填这些值，也不要用逆向反推代替。

如果源码已经能说明原版的行为，可以直接跳到第 4 步写测试。源码说不清、或源码与 exe 版本可能不同时，
继续第 3 步。

### 3. 在原版 exe 上取真实数据

只在 Windows 上可用，需要 Frida 和一份**游戏副本**（原目录只读）。先确认环境：

```sh
python tools/reference-exe/doctor.py
```

然后按要比较的内容选工具。所有工具的退出码一致：`0` 相同，`1` 有差异，`2` 输入不可用。

| 要比较什么 | 用什么 |
|---|---|
| 一批 TJS 表达式的求值结果（类型和值） | `run.py --script probe_eval.js --eval …` 在原版上跑 → `rpc.py --eval-file` 在 krkr2 上跑同一批 → `frida/tjsdiff.py` 对比 |
| 引擎打开了哪些存储 | `frida/run.py --script m1_storage.js` 两侧各跑一次 → `frida/diff.py --case <用例> --original … --candidate …` |
| 插件导出的函数 | `--script m3_plugin.js` → `frida/plugindiff.py` |
| 窗口画面 | `frida/run.py --gdi --shot-dir …` → `frida/imgdiff.py` |
| 函数调用序列 | `--script` 配合 `frida/dispatchdiff.py` |

比较 TJS 表达式是最直接的办法，先做这个。表达式列表取自 `tools/reference-exe/cases/tjs_expr_core.json`
的 `expressions` 字段，只收录不抛错的表达式：

```sh
# 原版：在游戏副本上用 probe_eval.js 一次性跑完整批表达式（可重复 --eval 传入多条）
python tools/reference-exe/frida/run.py --game-dir <GAME_ROOT> \
    --script probe_eval.js --eval "1+1" --eval "typeof void" --out out/orig.jsonl
# krkr2：同一批表达式，走无头 JSON-RPC 通道
python tools/reference-exe/frida/rpc.py --game <GAME_ROOT> \
    --eval-file <表达式文件> --eval-out out/cand.jsonl --frames 60
# 对比
python tools/reference-exe/frida/tjsdiff.py --original out/orig.jsonl --candidate out/cand.jsonl --out out/tjs_diff.json
```

`--game-dir` 和 `--game` 一律指向副本。`out/golden/<case>/` 里已有原版数据时直接复用，不必再启动原版。

### 4. 找到第一处不一致

同一份输入下比较原版与 krkr2 的输出。**第一处不一致就是根因所在**，先改这一处，不要同时改多处。

结论必须落到四项：**函数、入参、观察到的字段、原版值与我方值**。缺任何一项都不算定位完成。

### 5. 把结论固化

- **写测试**：把触发条件做成最小用例。TJS 语义问题写成 `AfterStartup.tjs` 探针（做法见
  `tjs-semantics` 技能）；KAG 问题写成 `.ks` 用例；像素问题用 `checkpoint` 的区域哈希。
- **写回知识**：行为差异写进 `tjs-semantics/krkr2-divergences.md`；排查中踩的坑写进
  `tjs-semantics/pitfalls.md`；标签或插件的差异写进对应技能的子文件。每条都要带证据。
- **更新 note**：把现象、根因、结论和下一步写进对应的 `.agents/notes/` 记录。

## 两个后端之间的对照

Ciallang 是可选后端，默认后端是 TJS2。它**尚未与原版对齐**，不能用它推断原版行为，
只能在排查"换后端后表现不同"时用作对照。两个后端编在同一个二进制里，用 `--script-backend` 切换：

```sh
out/windows/debug/bin/krkr2.exe --headless --frames 300 --game <副本> --script-backend=tjs2 2> out/tjs2.log
out/windows/debug/bin/krkr2.exe --headless --frames 300 --game <副本> --script-backend=ciallang 2> out/cial.log
```

需要定位到"哪个函数第几次调用、参数是什么"时，打开执行轨迹再对比：

```sh
# 两侧分别加上 TJS_TRACE_EXEC=1 / CIAL_TRACE_EXEC=1，并用 *_TRACE_EXEC_SOURCE 限定到一段确定性的脚本
python tools/trace/diff_exec_trace.py out/cial.log out/tjs2.log
```

双引擎逐帧对拍、检查点存读档和窗口对拍的命令见 [游戏与交互测试](../../../docs/guides/game-testing.md)，
本文不复写。Ciallang 已知的语义差异见 `tjs-semantics/krkr2-divergences.md`。

## 不要做的事

- 不要对原始安装目录启动原版或 krkr2，只用副本。
- 不要在没有脚本调用点和原版数据的情况下，仅凭两份日志的差异就改引擎。
- 不要用 Ghidra 或调试器去推 Z 源码里已经写明的布局和签名；源码给不了的才用它们。
- 不要把"对照后一致"写成"游戏兼容"，它只说明被比较的那一项一致。
