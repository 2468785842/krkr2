# 魔女的夜宴（X'moe 汉化）归档格式逆推与解包

Status: implemented

> 2026-12-17 结项：motionplayer / 游戏兼容专题移入 `implemented/game-compat/`，不再作为活动任务；
> 正文保留的未验证范围与后续线索仍有效，作为能力边界。

> 历史命令：`--renderer` 与软件渲染后端已于 2026-12-15 删除，下文含 `--renderer=software` 的命令
> 仅作历史复现记录；当前实现见[纹理呈现 · 架构决定](../../../../docs/subsystems/render-presentation.md#架构决定gpu-唯一渲染后端)。

本文记录 2026-12-01 会话的实测结论与下一步，供接续任务直接使用。所有脚本、清单和
大体积产物都在忽略目录 `out/` 下，可用命令见文末。

## 目标

1. 用 REA 逆出该游戏归档的加密方式/密钥；
2. 解包全部游戏文件，供与 krkr2 运行结果对照；
3. 对比 `cpp/plugins/motionplayer` 与正版 `plugin/motionplayer.dll`。

## 工具链状态（已就绪）

- REA 6.7.0：`npm install -g rea-agents`，`rea` 在 PATH。
- Ghidra：`D:\Program Files\ghidra` 是 11.4.2，REA 只接受 12.1.x，因此另下
  `ghidra_12.1.4_PUBLIC` 解压到 `D:\cpp_tool\ghidra-12.1.4\ghidra_12.1.4_PUBLIC`，
  并写入用户环境变量 `GHIDRA_INSTALL_DIR`。
- 端到端冒烟通过：
  `rea analyze "<GAME_ROOT>\魔女的夜宴.exe" --provider ghidra --format json`
  → Ghidra 12.1.4，312 个函数、252 个字符串；证据留在
  同目录的 `rea-analyze-launcher.json`。
- `rea providers` 中 ghidra 为 available；hopper/ida/kuna 在本机不可用。
- x64dbg/x32dbg（2026.05.27 快照）解包在 `D:\cpp_tool\x64dbg`。
- x64dbg MCP 插件 `duty1g/x64dbg-mcp-server` v1.9（原生 `.dp32`/`.dp64`）已放进
  `release\x32\plugins`、`release\x64\plugins`；首次启动生成
  `release\x64\mcp_config.json`（`127.0.0.1:9094`，Bearer token 在该文件里，
  轮换后需同步下面 bundle 的 header）。
- 已用配置型 bundle `D:\cpp_tool\x64dbg-mcp-bundle`（名字 `@local/x64dbg-mcp`，
  插入 `@deepseek-ai/dsh-mcp-client`，`serverName: x64dbg`，
  `failOnStartupError: false` 以免 x64dbg 未开时影响启动）登记进 web profile；
  模型侧 `mcp__x64dbg__*` 工具已实测可调用（`GetDebugState` 返回 NO_TARGET）。
  工具只有在 x64dbg 运行时才连得上。
- 同一 bundle 又登记了 `x32dbg`（9095，token 见
  `release\x32\mcp_config.json`），因为游戏是 32 位；本会话内新工具已可动态出现。
- 动态实测（x32dbg，LoadBinary `SabbatOfTheWitch.exe`）：启动时抛一次
  `0xE06D7363` 首轮异常（正常控制流），放过后游戏完成初始化。运行时日志
  `savedata\krkr.console.log` 这次记录
  `Done. (contains 1940 file(s), 1940 segment(s))`，与我们解析 data.xp3 得到的
  1940 条目完全一致，说明变体头部/索引的解析结论和真实加载器一致。
  该时刻模块列表里没有 `xmoe_sabbat_*.dll`，所以这套变体格式是 exe 自身实现的，
  不是插件。
- 反调试调查（同目录 `antidebug_xref.py`）：`SabbatOfTheWitch.exe` 里
  `IsDebuggerPresent` 只有 3 处代码引用，逐个看字节都能归到 krkr 自己的日志/调试输出路径
  （`0x345F67` 是 `if (IsDebuggerPresent() && ptr) OutputDebugStringW(ptr)`；
  `0x329570` 把结果存进全局 `0x8E27EC` 再调辅助函数；`0x337347` 存进 edi 后传缓冲区）。
  启动时的 `0xE06D7363` 是 MSVC 正常 C++ 异常（krkr 用异常做控制流），2024 年没有调试器
  的日志里也有同样的脚本异常记录。结论：**目前没有证据表明有反调试**；游戏在调试器下
  能正常读到 1940 个文件。
- 保险起见装了 ScyllaHide v1.4（`HookLibraryx86/x64.dll` +
  `ScyllaHideX64DBGPlugin.dp32/dp64`），已放进 `release\x32\plugins`、
  `release\x64\plugins`；它是启动时加载的插件，需要重启对应调试器才会出现，
  并且默认不启用——真遇到反调试时在 Plugins > ScyllaHide 里选 profile 打开即可。
- 本机 Python 3.13，已 `pip install numpy`（仅分析脚本用）。

## 归档格式（实测结论）

游戏目录：`<GAME_ROOT>`，共 12 个 `.xp3`。头部有两种布局：

| 形态 | 布局 | 归档 |
|---|---|---|
| 标准 XP3 | `magic(11) + u64 index_ofs` | patch2/3/4.xp3 |
| X'moe 变体 | `magic(11) + u64 0x17(假) + u32 1 + u32 0x80 + u32 0 + u8 0 + u32 index_ofs`，index_ofs 在文件偏移 32 | bgimage、bgm、data、evimage、fgimage、patch、scn、video、voice |

变体归档在 `0x28` 处放了一个 48 字节的 1×1 PNG 诱饵（未登记在索引里），真实文件数据从
`0x58` 开始；用标准头部解析会读到 `flag=0x80` 而失败，这大概是刻意让常规解包器失手。

索引块在 `index_ofs` 处：`flag(1) + [u64 comp + u64 raw](zlib)`，与
`cpp/core/archive/xp3/XP3Archive.cpp:190-249` 的读取方式一致，内容为 zlib 压缩的纯明文。

条目结构仍是标准 XP3 的 `File` 块，内含 `info`/`time`/`adlr`/`segm` 子块；差异：

- 每个条目前面多一个 `Yuzu` 块：`'Yuzu' + u64 size + u32 ? + u16 namelen + UTF-16LE 真实文件名`；
- `info` 里的名字被换成 32 位十六进制哈希，`flags` 置 `0x80000000`（protected）；
- `adlr` = **明文内容的 Adler-32，小端存放**，可当作解密校验器；
- 内容加密是**整文件单字节 XOR**：
  - 主归档每个文件一个不同字节（data.xp3 里 256 个值全出现过），
  - patch2/3/4 固定 `0x62`，
  - `startup.tjs` 与每个归档里的 `$$$ This is a protected archive.` 提示条目为明文（key 0）。

独立校验（`validate.py`）：抽样 PNG 的块 CRC 全部正确、Ogg 的页 CRC 全部
正确、mp4 的 `ftyp` 正常，说明解出的字节就是原文件字节。

## 解包结果

- 位置：解包根下 `<归档名>/<真实文件名>`，共 46,265 个文件、约 3.9 GiB；
- 清单：解包根下 `manifest.json`（每个条目的归档、哈希名、真实名、大小、key、状态）；
- 未解出：12 个归档各 1 条 `$$$ This is a protected archive.` 提示条目（其 `adlr` 不是
  Adler-32），属正常告示文本；另有 patch2 里 1 个条目无可靠扩展名判定。
- 复现脚本（同一证据目录）：
  - `xp3x.py`：两种头部 + 条目解析；
  - `extract_all.py`：主归档，按 `adlr` 校验恢复每文件 XOR 字节；
  - `patch_extract.py`：patch2/3/4，固定 `0x62`；
  - `validate.py`：PNG/Ogg/MP4 格式级校验。

## 松散目录对照（krkr2 实跑）

`make_loose_tree.py` 按引擎的补丁叠加顺序（data → patch → patch2 →
patch3 → patch4 → 其余归档）把解包结果合并成松散目录（约 4.0 GiB），
然后：

```powershell
out\windows\debug\bin\krkr2\krkr2.exe --game out\sabbat-loose --headless --frames 120 --renderer=software
```

结果：`startup.tjs` 启动完成（`Startup script ended.`）、`AfterInit.tjs` 与图形资源加载
正常、120 帧后退出码 0。剩下的报错只有四类 Win32 插件加载失败
（`kztouch.dll`、`layerExImage.dll`、`extNagano.dll`、`extrans.dll`），以及
松散目录的 `plugin/` 不存在——都是预期缺口，不影响启动。

踩过的坑：解包脚本原先会给“已经带扩展名”的文件再追加一层嗅探扩展名
（`base.stage` → `base.stage.tjs`、`font1_12.tft` → `font1_12.tft.bin`），
导致游戏按原名查找失败（`Cannot find storage base.stage`）。已用
`fix_names.py` 按 manifest 还原真实名，并修正了解包脚本的命名逻辑
（只有原名不含扩展名时才补）。

## 尚未完成与下一步

1. **密钥来源未逆出**（不阻塞解包）：每文件 XOR 字节既不是 `adlr`、大小、哈希名的简单
   函数（`key_relation_scan.py` 对 46,265 条做逐字段 XOR/加减检查，无全命中；
   `key_from_name.py` 对真实名做 md5/sha1/crc32/adler/sum/xor 等派生也全部是随机命中率），
   归档里也没有任何字段存放它。目前最自然的解释是：**加载器对每个文件尝试 256 个 key，
   用索引里的 Adler-32 校验出正确的那一个**——这正是解包脚本在做的事，也解释了为什么
   patch2/3/4 用固定 `0x62`（工具生成时就不需要搜索）。
   该解释尚未被动态证实；下一步：在 x32dbg 里对 `SabbatOfTheWitch.exe` 的 adler32 实现
   （`.text` 中 `0x635D65` 附近，文件偏移 0x235165 一带有 65521/5552 常量）下断，
   观察单个受保护文件是否被反复校验 256 次。静态侧可再试
   `rea function`/`rea decompile` 追 adler32 的调用者（`rea xrefs 0x635D65` 返回空，
   说明该地址不是函数入口，需要先定位函数起始）。
2. **krkr2 兼容性**：本仓库 XP3 读取器只认标准头部（`TVPGetXP3ArchiveOffset` +
   `ReadIndex`），遇到该变体会按 `flag=0x80` 走 unknown encode method 抛 `TVPReadError`。
   跑通该游戏需要实现“变体头部 + Yuzu 名 + 单字节 XOR + adlr 校验”，或先用
   解包目录作为松散数据目录做行为对照。
3. **motionplayer 对照**：已完成接口面差异统计，见
   `implemented/game-compat/2026-12-01-motionplayer-api-diff.md`（正版 439 个标识符 /
   我们 285 个 / 共有 169 个；正版独有类 `BezierPatch`、`LayerMeshSupport`、
   `LayerSetter`、`PSBValueClass`）。下一步是把 `rea function` 指向正版 dll 的对应
   过程，确认同名成员的签名与语义，而不是只比名字。

## 复现命令

```powershell
$env:GHIDRA_INSTALL_DIR='D:\cpp_tool\ghidra-12.1.4\ghidra_12.1.4_PUBLIC'
rea analyze "<GAME_ROOT>\魔女的夜宴.exe" --provider ghidra --format json
python out\xp3-probe\xp3x.py "<GAME_ROOT>\data.xp3" --list
python out\xp3-probe\extract_all.py
python out\xp3-probe\patch_extract.py
python out\xp3-probe\validate.py
```
