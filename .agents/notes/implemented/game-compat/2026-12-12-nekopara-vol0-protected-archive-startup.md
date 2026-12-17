# 无头启动真实游戏 nekopara-vol0 报 `corrupted execution file`：受保护归档的明文哨兵

Status: implemented

> 2026-12-17 结项：motionplayer / 游戏兼容专题移入 `implemented/game-compat/`，不再作为活动任务；
> 本文的诊断结论与副本限制仍然有效，未被本次结项改变。

> 历史命令：`--renderer` 与软件渲染后端已于 2026-12-15 删除，下文含 `--renderer=software` 的命令
> 仅作历史复现记录；当前实现见[纹理呈现 · 架构决定](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)。

## 结论

`startup failed: corrupted execution file` **不是本引擎的报错**，也不是缺文件或字节码被改写：
这句文本在 <GAME_ROOT> 的 `data.xp3` 内 `startup.tjs` 的常量池里，由该脚本自己用
`System.inform(...)` 打出。这份副本的 `data.xp3` 是**受保护归档**（1182/1183 条目带
`TVP_XP3_FILE_PROTECTED`），1181 个资产以 32 位十六进制内容名存放且载荷是密文；唯一带可读
内容的 `startup.tjs`（也置了该标志，但载荷是明文）是 316 字节的 TJS2100 字节码哨兵。原版执行
文件的保护层会解密真实脚本，krkr2 没有这层、按原样执行明文哨兵，于是启动即失败。

三个独立构建（本轮前基线 `0609a157`、`f3030206`、HEAD+未提交改动）结果一致 ⇒ **既有兼容缺口，
不是本轮 GPU 改动引入**。宿主与协议没问题：同一构建上 fixtures 16/16 通过、另一款真实游戏能跑。

## 复现（无头协议）

```sh
python tests/smoke/core/run_game.py nekopara-vol0 --source <GAME_ROOT> \
    --engine <krkr2> --fresh --unstrict-archives
# exit 1，报告里 step 1 失败：engine closed the channel（无头通道随启动脚本结束而关闭）
```

直接驱动宿主能看到那句原文（同一个副本、同一构建）：

```sh
<krkr2> --game <副本>/games/NEKOPARA-Vol.0 --headless --frames 120
# exit 0，stderr 末尾：[Information] startup failed: corrupted execution file
#                      [core] : Startup script ended.
```

不加 `--unstrict-archives` 时 `run_game.py` 会因归档哈希不符直接 `skipped`（exit 0），
所以脚本层失败必须先过哈希校验才能看到。

## 证据

1. **副本本身可用**：同一副本用原版执行文件启动，10 s 后窗口标题就是游戏名（进程存活，
   不是错误对话框）；归档索引完整（引擎日志 `Done: 1183 file(s), 1183 segment(s)`），
   `xp3` 工具能解出 1182 个条目。缺 `patch.xp3` 是副本与 `games/nekopara-vol0/manifest.json`
   的登记差异（本机 `data.xp3` sha256 `6384cd1a…` ≠ 登记 `382fd335…`），但原版不需要它。
2. **不是 XP3 解析**：该归档用链式索引（头 11 字节后第 1 个索引只有 `CONTINUE` 位，
   真正索引在 191 807 442 偏移处），两段都能读出 `File`/`info`/`segm`；
   1181 个条目名是 32 位十六进制、载荷无 PNG/TLG/OGG/TJS 等已知 magic（逐个检查前 8 字节），
   即密文；`startup.tjs` 是唯一非哈希名条目，`org=316 arc=180`、单段（zlib）。
   条目 info 标志：1182 个置位 `TVP_XP3_FILE_PROTECTED (1<<31)`，只有那条
   `$$$ This is a protected archive. $$$ …` 警告文本没有置位。
3. **不是字节码被改写 / 不是 loader 拒绝**：从归档解出的 `startup.tjs` 是 316 字节，
   与引擎日志 `(316 bytes)` 一致；把该文件单独放进空目录运行，输出**同一句**消息。
   TJS2 头是 `"TJS2" + "100\0"(VER_TAG_LE) + filesize`，`0x13C = 316` 是 **filesize 字段**、
   version 字段是 ASCII `100`（`cpp/core/tjs2/tjsByteCodeLoader.h:24-27`），因此 loader 接受并
   **执行**了它。对照实验：正常脚本打印 `[Information] control-ok-reached`；`var x = ;` 打印引擎
   自己的 `Syntax error (syntax error) at startup.tjs(1)` 与 `Startup script failed before
   Initialize fallback`——与本消息完全不同。
4. **消息来自游戏文件**：全仓 `cpp/` 与消息目录（`cpp/core/message/script/*`）都搜不到
   `corrupted execution file`；该字符串只出现在这份字节码的常量池（连同 `System`、`inform`）。
5. **与本轮 GPU 改动无关**：本轮前基线 `0609a157`（exe sha256 `5E6A7EF0…`）、`f3030206`
   （`83D6607C…`）、HEAD+未提交改动三个构建，无头直跑与 `run_game.py` 结果逐字一致；
   同一副本 `--renderer=software` 与 `--renderer=hardware` 输出相同，失败发生在任何渲染后端
   初始化之前（日志无 `[gpu]` 行，全程约 1 s）。

## 对 G9/G10 的影响

- 「真实游戏无头对拍」在这份副本上**拿不到**：需要不加密的同版本副本（`data.xp3` sha256
  `382fd335…`），或者实现 `TVP_XP3_FILE_PROTECTED` 的解密（密钥在原版执行文件里，超出本轮）。
- 不代表真实游戏通路坏了：同一构建上 `tools/trace/headless_probe.py` 的 16 项检查全过；
  另一款真实游戏用 `run_game.py` 能推进到场景脚本第 11 步（截图/文本/位置检查通过）。
- 建议 G9 的真实游戏证据改用已有多步黄金的那一款，并在文档写明本副本受限；判据口径不变。

## 附带发现（单独评估，本任务未改代码）

1. `cpp/core/archive/xp3/XP3Archive.cpp:25` 的 `TVPAllowExtractProtectedStorage` 默认 `true`，
   读到 `TVP_XP3_FILE_PROTECTED` 条目时**直通密文**而不报「不支持受保护归档」，于是这类副本
   会静默拿到垃圾字节（本副本靠明文哨兵才显形）。**方案与实现见
   [受保护 XP3 条目的静默放行](../../proposed/architecture/2026-12-12-protected-xp3-silent-extract.md)**：
   默认 `warn`（`KRKR2_XP3_PROTECTED=warn`）会把"无解码器时按存储字节返回"打成一行可诊断日志，
   `reject` 是显式严格开关；`tools/xp3` 的默认行为未改（只打 warning，不拒绝）；
   **引擎内解密不在本轮范围**，所以本副本"能不能跑"仍未变。
2. 旧记录「零售 vol0 `startup.tjs` 是 TJS2100 字节码（version `0x13C`），loader 抛
   `TJSByteCodeBroken`」是误读：`0x13C` 是 filesize，loader 并未拒绝；应更正，否则会误以为存在
   TJS 字节码版本兼容缺口。
3. 同一构建跑 `run_game.py tslm` 时 checkpoint 11 区域哈希不符（当时期望 `8608802e…`，实测
   `a14bba9b…`，其余 10 步通过）。现已查明是**字体面不同**：`8608802e…` 是 macOS（内置 Noto CJK）
   的值，现在是 `hash_mac`；Windows 当时的 `a14bba9b…` 是黑体时代的值，WIN32 字体候选补上
   `msyh.ttc` 之后 Windows 已重采为 `d66abe91…`（`tests/smoke/games/tslm/README.md` 里按
   平台/字体面分列）。与本次诊断无关。

## 复跑与证据位置

- 命令：见上文「复现」；三个构建的 exe 分别在 `out/windows/w-pre-round`、`out/windows/w-g0-clean`、
  `out/windows/w-verify`。
- 引擎原始 stderr、条目标志 dump、哨兵与对照实验日志都在 `out/t20/`（不入库）。
- 完成条件：拿到不加密副本后同一条 `run_game.py` 命令能推进到场景脚本；或明确记录该副本为
  「受保护分发，不用于门限」。
