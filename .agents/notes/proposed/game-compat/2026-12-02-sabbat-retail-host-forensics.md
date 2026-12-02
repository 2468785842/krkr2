# 让正版 SabbatOfTheWitch.exe 跑自制工程：取证记录

状态：**受阻**。结论有实证，下一步有两条可选路线。

## 构建身份

- `SabbatOfTheWitch.exe` 5,640,192 字节，PE32，ImageBase 0x400000（实际加载 0x9B0000）。
- 日志自报：`Kirikiri Z Executable core /1.2.0.3 (Compiled on Mar 19 2015 00:37:20) TJS2/2.4.28`。
- PDB 路径 `C:\Users\mia\projects\wamsoft_work\krkrz_wamcustom\bin\win32\tvpwin32.pdb`，
  即 Wamsoft 定制分支的 Win32 构建；上游参考 `https://github.com/wamsoft/krkrz`（另克隆
  `out/wamsoft-krkrz`）与官方 `https://github.com/krkrz/krkrz`（`out/krkrz-official`）。
- 嵌入选项来自资源读取（日志 `Loading executable embedded options succeeded.`），
  实际生效项：`-datapath=$(exepath)/savedata -readencoding=Shift_JIS -debugwin=no -hkupdaterect= -wsfreq=48000 -wsrecreate=yes`。

## 安全选项补丁（有效，已验证）

exe 内唯一一处（file offset 0x3E4BF0）：

```
-- TVPSystemSecurityOptions disablemsgmap(1):forcedataxp3(1):acceptfilenameargument(0) --
```

`GetSystemSecurityOption()` 就是在该字符串里找 `名字(数字)` 并取 `数字 - '0'`
（`generic/base/SysInitImpl.cpp:74`、`win32/base/SysInitImpl.cpp:74`），因此把
**file offset 0x3E4C2A 的 `1` 改成 `0`** 即关闭 `forcedataxp3`。这与 wamsoft 自己的
发行说明一致：`doc/ReleaseEmbedding.md` 明确写"セキュリティ設定は `-- TVPSystemSecurityOptions`
の文字列をその場で書き換え"。

补丁前行为：`forcedataxp3=1` 时 `-nosel`/`content-data`/`data` 目录等分支全部被跳过，
最后 `if(forcedataxp3) throw EAbort(TJS_W("Aborted"))`（`win32/base/SysInitImpl.cpp:1223`），
**静默退出、连日志都不写**。这解释了早前"exe 无声退出"。

## 项目目录选择：补丁后可用

`out/emote-host/SabbatOfTheWitch.exe.orig` 是原始副本；脚本
`out/xp3-probe/make_xp3.py` 可按 2015 版读取器格式打包 XP3。

实测（日志 `out/emote-host/savedata/krkr.console.log`，`SabbatOfTheWitch.cf` 的
`datapath=$(expath)/savedata` 让它落到本地）：

| 布局 | 日志中的工程目录 |
|---|---|
| `data\` 文件夹 | `Selected project directory : file://./d/.../emote-host/data/` |
| `data.xp3` | `Selected project directory : file://./d/.../emote-host/data.xp3>` |

两者都正常选中，说明"选 xp3 或文件夹"这条正路是通的；`-nosel` 会跳过全部探测，兜底到
exe 目录（且命令行参数不会跨 `LoadBinary` 残留，已核对 PEB CommandLine）。

## 真正的阻塞点：脚本找不到

两种布局都停在同一点：

```
(info) Loading startup script : startup.tjs
(info) Rebuilding Auto Path Table ...
(info) Total 0 file(s) found, 0 file(s) activated. (0ms)
Script exception raised
Cannot find storage startup.tjs
```

x32dbg 取证（模块基址 0x9B0000，异常抛出点 0x9BF17F，`edi`=ttstr 参数）：

- 抛出前 `mov edx,edi; call 0x9FECC0`（`TVPThrowExceptionMessage`），
  对应 `TVPGetPlacedPath()` 空结果后的抛出（官方 `base/StorageIntf.cpp:1209`）。
- `GetFileAttributesW` 条件断点（小写盘符过滤）显示：文件夹布局下只查了
  `d:\...\data.xp3`，**从未查过 `data\startup.tjs`** —— 说明存在性判断没走到本地文件介质。
- XP3 布局下 `CreateFileW` 断点确认 `d:\...\out\emote-host\data.xp3` **确实被打开**，
  随后才去写日志；即归档被接受，但项查找失败。

  打包格式已按官方读取器逐字段核对（`base/XP3Archive.cpp:340-537`）：
  header = 11 字节 magic + QWORD index_ofs；index = 1 字节 flag(0=RAW) + QWORD size + 数据；
  `File`→`info`(u32 flags,u64 orgSize,u64 arcSize,u16 nameLen,utf16 name)/`segm`(每段 28 字节)/
  `adlr`(u32 adler32)。`out/xp3-probe/make_xp3.py` 生成的文件用本仓库解析器可正确读出
  两条目与内容。

## 可疑线索（未定论）

进程堆里存在 `archive://`、`archive://data.xp3`、`hive://data.xp3`、`file://.`、
`ta.xp3/`、`up.tjs` 等字符串（0x13F7E00 附近）。这些是 `media + "://"` 拼出来的
（`StorageIntf.cpp:462`），但 **exe 与所有已加载 DLL 里都没有 `hive`/`archive` 作为媒体名的字面量**，
RTTI 里也只有 `tTVPFileMedia`/`tTVPXP3Archive`/`tTVPSusieArchive`/`tTVPStorageProvider`，
没有自定义媒体类。因此该线索尚未定位到注册者；但结合"松散文件从不查盘"，
可以确定这个构建的存储解析不会回退到本地文件。

## 下一步可选

1. **绕开引擎（推荐）**：用 rea/Ghidra 反编译正版 `plugin/motionplayer.dll`，
   直接确认 mesh 反馈协议（`meshControlPointsPrev` 与 `bp` 的单位/填充顺序），
   补上 `PlayerUpdateGeometry.cpp` 的 `meshTransform==1` 分支。
2. **换宿主**：把 krkr2 编成 Win32，用它加载正版 32 位 `motionplayer.dll` 做动态对照
   （我们的引擎支持松散目录与明文 XP3，工程已验证可跑）。代价是 x86 依赖链。

未验证：以上任何结论都未证明"正版引擎完全无法加载松散文件"，只证明在本
`data\` / 明文 `data.xp3` 两种布局下都会走到 `Cannot find storage startup.tjs`。

## 改为在真实游戏里取值（2026-12-02 晚）

宿主方案全部放弃，改成"正版游戏 + windows-mcp 操作 + x32dbg 取值"。

### 桌面操作能力

- 装了 windows-mcp（`uvx windows-mcp serve --transport stdio`），通过配置型 bundle
  `out/windows-mcp-bundle/`（`install_bundle`，serverName `windows`）接入；工具名为
  `mcp__windows__*`（Snapshot/Click/Type/App/...）。
- 游戏要用 `魔女的夜宴.exe`（汉化启动器）拉起，直接跑 `SabbatOfTheWitch.exe` 会
  在读完 data.xp3 后抛 `Cannot convert given narrow string to wide string` 并退出。
  启动器只做 `CreateProcess("SabbatOfTheWitch.exe")`，**没有额外参数**，工作目录是游戏目录。
- 为了排查路径问题做过 ASCII 硬链接镜像 `D:\sabbat`（103 个硬链接，同盘不占空间）；
  实测该错误与中文路径无关。

### 可复现脚本

`out/scripts/reach_scene.py`（配套 `out/scripts/ref_title.png` 标题参照图）。踩过的坑都写在脚本注释里：

| 现象 | 原因 | 处理 |
|---|---|---|
| 点击落到浏览器 | `SetForegroundWindow` 被系统拒绝 | 改用 `PostMessage(WM_MOUSEMOVE/WM_LBUTTONDOWN/UP)` 直接投递给游戏窗口，**完全不依赖前台** |
| 窗口被缩小、坐标全偏 | `ShowWindow(SW_RESTORE)` 会把最大化窗口还原 | 只在 `IsIconic` 时 restore，之后 `SW_MAXIMIZE` 规范化尺寸 |
| 标题菜单点不动 | 该菜单先由 mouse-move 选中，再按点击生效 | 先 move 停顿 0.35s 再按下 |
| 门控一直判定"不是标题" | `pyautogui.screenshot(region=)` 参数是 (left,top,**width,height**)，曾误传 right/bottom | 统一按比例换算成 (l,t,w,h) |
| 说明页/标题之间的等待不稳定 | 加载时间波动 | 用标题参照图做视觉门控，而不是数点击次数 |

坐标全部是 client rect 的比例（`960/1920`、`185/1920` 等），窗口尺寸变化不失配。
用法：`python out/scripts/reach_scene.py`（全新启动）、`--no-launch`（接管已在跑的游戏）、
`--clicks N`、`--shot 输出.png`。

### E-mote 素材分布

`out/sabbat-loose/motion/` 下有 34 个 PSB：`m2logo`、`splash`、`title_bg`、`yuzulogo`、
`sd/sd*.psb`（SD 小人）。**标题画面就是 `title_bg.psb` 的 E-mote 场景**，所以脚本一跑到标题，
`motionplayer.dll` 就已经在实际驱动一个 E-mote 模型，不必推进剧情去找立绘。

### 正版 motionplayer.dll 的静态落点

Ghidra 12.1.4（`D:\cpp_tool\ghidra-12.1.4\ghidra_12.1.4_PUBLIC`）+ rea 6.7.0，snapshot
`out/rea-mp.snapshot.json`（image base 0x10000000）。运行时基址实测 `0x42D0000`。

| 符号/字符串 | Ghidra 地址 | RVA | 运行时 |
|---|---|---|---|
| `meshTransform` 字面量 | 0x100d8140 | 0xd8140 | — |
| 读 `meshTransform` 的图层属性解析 | `FUN_1001b7d0` | 0x1b7d0 | 0x42EB7D0 |
| `drawBezierPatchMeshFrame` 实现 | `FUN_10036b40` | 0x36b40 | **0x4306B40** |
| `originX` 读取（PSB 字典，返回 int） | `FUN_1004a2c0` | 0x4a2c0 | 0x431A2C0 |
| `calcBezierPatch` 调用点 | 0x1009962b | 0x9962b | — |

结论：`originX/originY` 是**整数像素**，即 `bx*width - originX` 的换算里原点是像素。
`bp` 与 `meshControlPointsPrev` 的单位/填充顺序仍需动态取值确认（下一步）。

### 下一步

在标题画面把 x32dbg attach 到游戏，断在 `0x4306B40`（+ `calcBezierPatch`），
dump 控制网数组浮点值，判定是 `0..1` 归一化还是像素、首帧注入还是每帧反馈。
注意游戏带反调试，attach 后若异常再考虑 ScyllaHide。

### 动态结果（2026-12-02 20:00 前后）

- **调试器里直接启动引擎不行**：`LoadBinary(SabbatOfTheWitch.exe)` 跑到
  `Loading startup script` 之后同样抛 `Cannot convert given narrow string to wide string`，
  进程不退但没有窗口（PID 存在、`MainWindowTitle` 为空）。同一份 exe 由启动器拉起则完全正常，
  说明该失败是"被调试启动"触发的，与路径/参数无关。
- **改为先启动后 attach，可行**：启动器拉起 → `reach_scene.py --no-launch --title-only`
  推到标题 → `AttachProcess(pid)` 成功，工具能正常读写。
- `motionplayer.dll` 运行时基址 `0x42D0000`（`EvalExpression("motionplayer.dll")` 直接可得）。
- 地址换算已用数据验证：`0x4306B40` 处的反汇编是标准 MSVC 函数头，其 SEH handler
  `push 0x43A2F41` 与 Ghidra 的 `LAB_100d2f41`（RVA 0xd2f41）精确对应，
  即 `FUN_10036b40` = `drawBezierPatchMeshFrame` 实现无误。
- **但该断点在标题画面 30s 内从未命中**：`title_bg.psb` 的图层没有走 mesh 分支
  （`meshTransform != 1`），所以标题不是观察 mesh 协议的场景。
- `bp` 在 DLL 里没有独立的短字符串（Ghidra 字符串表中不存在 `^bp$`）；`mesh` 在
  `0x100d84dc`。`originX` 的几个消费者都落在巨大的 TJS 胶水函数里（栈帧 0x400+ 字节），
  整体反编译阅读性价比很低。

结论：确认了"能 attach + 地址换算正确"，但还没拿到 `bp` 单位/时序的观测。
下一步应找真正使用 mesh 图层的模型（`motion/sd/sd*.psb` 这类 SD 小人更可能），
或改为在 ncbind 方法注册表上钩每帧更新入口（`Player.progress`）再单步进几何计算。

## 结论：本作根本不用 mesh/bp 路径（2026-12-02 21:10）

用 FreeMote 的 `PsbDecompile.exe`
（`D:\Users\LiDon\source\repos\FreeMote\FreeMote.Tools.PsbDecompile\bin\Debug\net48\`）
解开真实模型（游戏 PSB 未加密，直接 `PsbDecompile <file>` 即可，输出 `<name>.json`）：

| 键 | 游戏 `motion/title_bg.psb` | 游戏 `motion/sd/sd101.psb` | 测试样本 `tests/data/emote/e-mote3.0バニラパジャマa.psb` |
|---|---|---|---|
| `meshTransform` 出现 | 55 | 95 | 272 |
| `meshTransform == 1` | **0** | **0** | **158** |
| `mesh` | 0 | 0 | 549 |
| `bp` | 0 | 0 | 555 |
| `originX` | 14 | 24 | 115 |
| `bustControl`/`hairControl`/`partsControl` | 0 | 0 | 各 1 |
| `meshDivision` | 10（55 层全部）| — | — |
| `meshCombine` | 0 | — | — |

也就是说：

1. **《魔女的夜宴》的 E-mote 模型一律是"细分四边形"路径**（`meshDivision=10`、
   `meshCombine=0`、`transformOrder`、`originX/originY`），**没有** `bp` 控制网、
   没有 `mesh`、没有物理元数据。
2. 之前用 `tests/data/emote/e-mote3.0バニラパジャマa.psb` 做回归的样本来自**另一套更丰富的
   E-mote 内容**（158 层 mesh、555 个 `bp`、带 bust/hair/parts 控制），并不代表本作。
3. 因此"补 `meshTransform==1` 分支"对《魔女的夜宴》的渲染**没有影响**；
   真正需要对齐的是细分四边形路径（尤其 `meshDivision` 的细分数量）。

同时修正一个中途的错误判断：早前用"原始字节是否包含 `mesh`/`bp`"来筛模型是不可靠的
（PSB 的键经过打包，原始字节里搜不到），必须用解析器。按原始字节扫描得出的
"所有 PSB 都没有 mesh 键"是假阴性，但"`meshTransform` 取值全为 0"这个结论
来自解析后的 JSON，是可靠的。

### 修正后的下一步

对齐"细分四边形"路径：确认零售插件在 `meshDivision=10` 时如何把四边形细分成网格、
`transformOrder` 的合成顺序、以及 `originX/originY` 参与的位置；用我们的引擎渲染同一模型，
与游戏里 SD/背景画面做像素对比。

## 用我们的引擎渲染真实模型（2026-12-02 21:52）

### 宿主脚本的正确用法

来自游戏自己的脚本（`out/sabbat-extract/data/system/`，Shift-JIS 编码）：

- `motion.tjs`：先试 `emoteplayer.dll`，否则 `motionplayer.dll`；`new Motion.ResourceManager(kag, cacheSize)`。
- `MotionAffineSourceLayer.tjs:351`：`_storageType = (_metadata !== void && _metadata.format == "emote") ? "emote" : "motion"`。
  - `emote` → `new Motion.EmotePlayer(rm)` + `maskMode` + `chara` + `play(metadata.base.motion, PlayFlagForce)` + `initPhysics(metadata)`
  - 否则（模型无 `metadata`，如 `title_bg.psb`）→ `new Motion.Player(rm)`，靠 clip 播放。
- 模型的 clip 在 `object.<label>.motion.<clipLabel>` 下：`title_bg` 有 `char_move`/`title`/`normal`/`hide` 等，
  `sd101` 有 `SD101A..`。

我们引擎侧两个必须的用法坑：

1. 静态链接进 `krkr2.exe` 的 motionplayer **仍要 `Plugins.link("motionplayer.dll")`** 才会注册 `Motion` 类。
2. 图层构造是 **`new Layer(win, parentLayer|null)`**（两参数），`new Layer(win, null)` 建主层；
   5 参数写法与 `win.primaryLayer` 在 show 之前都不可用。

按上面写好后，插件从"完全画不出来"变成正常建树：

```
buildNodeTree: clipLabel='char_move', rootLayers=5, 12 nodes built
buildNodeTree: clipLabel='title', rootLayers=1, 2 nodes built
appendPreparedRenderItems: merged 1 child render items
```

即 `prepareRenderItems returned empty ... nodes=1` 的根因不是解析错误，而是
**没有活动 clip**：`buildNodeTree` 在 `snapshot.layerList` 为空时直接 return（`NodeTree.cpp:380`），
只剩合成根节点；而这类模型的图层挂在 clip 下，必须先 `play(<clip>)`。

### 仍未解决：窗口尺寸

`win.width/height = 1920x1080`（before/after `visible` 都试过）之后，
引擎状态里窗口与主层仍是 **32x32**，而模型自身画布是 **1352x955**，所以取到的帧只有 32x32。
`--rpc=stdio` / `--headless` 没有尺寸参数，`LaunchOptions` 也不提供。
下一步二选一：给无头模式加画面尺寸，或改为渲染到离屏 Bitmap 再存图。

### 离屏渲染取图（已跑通，2026-12-02 22:02）

窗口尺寸不再是问题——绕开窗口，直接给 Layer 设尺寸再存图：

```tjs
var root = new Layer(win, null);
root.setSize(1280, 720);                 // = 模型 screenSize
player.draw(root);
root.saveLayerImage("out_render.png", "png");   // 也支持 "bmp"
```

`Layer.setSize`（`LayerIntf.cpp:8574`）与 `Layer.saveLayerImage`（`LayerIntf.cpp:8408`）
都是 TJS 可用接口。实测 `title_bg.psb` 用 `screenSize = 1280x720`
（`sd101` 是 `750x450`）输出 `out_render.png`（616 KB）**有真实内容**：
标题背景的蓝色魔法阵层已经由我们的插件画出来了。

遗留观察：内容只覆盖到 x≈912，右侧 368px 是空白，说明绘制区/模型根的宽度
与 `setSize` 的 1280 不一致，需要进一步核对 `_limitArea` 与模型根尺寸。

## 用我们的引擎跑整个游戏（2026-12-02 22:15）

`out/sabbat-loose`（松散全量树，48391 文件 / 4.5 GB）用我们的 krkr2 能起来：

- `--game out/sabbat-loose --set renderer=software --rpc=stdio`
- 窗口/帧是 **1280×720**（游戏 Config 自己设的，不是我宿主里那种 32×32）
- 脚本正常推进：`text()` 显示 `custom.ks` 行号 63→67→69→71
- **但合成出来的整帧是纯黑**（1280×720 采样全部非白且为黑，PNG 只有 2.7 KB）

同时有 4 个插件加载失败（都是正版附带的 32 位 DLL，x64 引擎无法加载）：

```
layerExImage.dll, kztouch.dll, extrans.dll, extNagano.dll
```

这基本解释了黑屏：汉化说明页/界面依赖这些插件（`extrans`/`layerExImage`/`extNagano`）
画字与图层合成，缺了它们画面就是空的。

结论：**"用 krkr2 跑全量游戏再和正版逐像素对比"目前走不通**——不是脚本层的问题，
而是渲染/插件层缺件。要做像素对比，得先补齐这些插件在 x64 下的等价实现，
或改用 32 位构建（见下）。

### 若要继续（两条路）

1. **补插件**：为 `layerExImage`/`extrans`/`extNagano`/`kztouch` 提供 x64 内建等价物，
   让全量游戏在 x64 上先能出画面，再做像素比对。
2. **32 位构建**：把 krkr2 编成 Win32，直接加载正版 32 位插件（它们本来就有），
   这样"我们的引擎 vs 正版引擎"才是同条件对比。代价是 x86 依赖链。

### 黑屏定位（2026-12-02 22:20）

图层树是完整的：`プライマリレイヤ → トップレイヤ → 表-背景 → 表メッセージレイヤ0/1`
都存在、`visible/seen/hasImage` 都为真，但没有脚本异常。逐层存图验证：

```
Window.mainWindow.primaryLayer.saveLayerImage("primary.png","png")  → 1280x960 全黑
kag.fore.base.saveLayerImage("fore.png","png")                      → 1280x960 全黑（非黑采样 0/19200）
```

即**内容从来没画进去**，不是合成/读回的问题。结合 4 个插件加载失败
（`layerExImage` / `extrans` / `extNagano` / `kztouch`），最可能是：
说明页依赖 `extrans` 的转场处理器与 `layerExImage`/`extNagano` 的图层扩展，
缺件后图层保持黑底。

参考仓库里没有这四个插件的实现：

- `out/wamsoft-krkrz`、`out/krkrz-official` 中按文件名搜索 `layerExImage|extrans|extNagano|kztouch` 均为 0 命中。
- 我们自己的 `cpp/plugins/` 只有 `layerExDraw`（不是 `layerExImage`）、`KAGParser`、`psbfile`、`psdfile`、`fstat`、`json`、`steam`、`DrawDeviceForSteam`。

因此要走"实现插件"这条路，只能先从正版 DLL 反编译出各自的 TJS 类/方法面，
再在 `cpp/plugins/` 下补实现。已知入口线索：游戏 `data/system/LayerEx.tjs` 只对
`layerExImage.dll` 调 `Plugins.link`，随后用 `Layer.doBoxBlur/operateRect/fillRect/assignImages`
等核心 API 组装 `doDropShadow`/`doBlurLight`/`tileRect`。

### 黑屏根因：binder 图层没有合成子层（2026-12-02 22:35）

先逐个排除了底层能力（都正常）：

| 验证 | 结果 |
|---|---|
| `Layer.loadImages("attention.png")` 到 `kag.fore.base` | 成功，存图非黑 14056/14400 |
| 自建 `Layer` + `fillRect(白)` 存图 | 200x100 角像素 (255,255,255) |
| 填满主层后走 RPC `screenshot` 取帧 | 帧角像素 (255,255,255) —— 合成与呈现都通 |
| 脚本执行 | `custom.ks` 行号 63→71 正常推进，无异常 |

游戏侧状态也"看起来正常"：

```
kag.fore.base: opacity=255 visible=1 hasImage=1 1280x960 at (0,0) face=0 isPrimary=1
kag.exWidth/exHeight = 1280/960     kag.currentDialogAbsolute = 9000000
kag.tagHandlers.syscover 存在，kag._sysCoverLayer 已被创建过
```

但 `kag.uibase` 是 **binder 层**：

```
kag.uibase.absolute = 2, visible = 1
kag.uibase.saveLayerImage(...) -> "Not drawable layer type"
```

KAG 的 UI 根（`uibase`）是 `ltBinder`，本身没有位图，靠**绘制时合成子层**；
`fore.base` 等子层有图但都挂在它下面。我们的引擎在 binder 层上没有做子层合成，
所以子层内容永远不出现在帧里——这解释了"每层都 visible/hasImage 却整帧纯黑"。



### 更正与后续定位（2026-12-02 23:25）

上面"binder 未合成子层"的结论**不成立**，两条证据都推翻了它：

1. binder 子层合成是已实现的：`cpp/core/visual/LayerIntf.cpp:7025-7067`
   （`Draw` 里遍历子层）与 `7386-7432`（`GetDrawTargetBitmap` / `DrawCompleted`
   在 `DisplayType == ltBinder` 时转发给 `CurrentDrawTarget`）。
   `kag.uibase.saveLayerImage` 抛 "Not drawable layer type" 在正版同样是正常行为
   （binder 无 MainImage）。
2. 用 `saveLayerImage` 判断"内容有没有画进去"是**无效测量**：它只存该层自己的
   位图，不含子层。此前"`kag.fore.base` 全透明"因此什么都不能说明。
   改为用 alpha 统计后确认：整帧确实全黑，`primaryLayer` 存图全透明。

带真实窗口（非 headless）跑 `out/sabbat-loose` 同样黑屏，排除"只是取帧问题"。

#### 当前定位到的一环（已核实）

- `kagPlugins.count = 9`，World 插件已注册（`kagPlugins[0].onUnknown` 存在）。
- `envinfo` 加载成功（日志 `* loadEnvinfo:envinit.tjs`），
  `objectList.count = 34`、`filenameList.count = 6`。
- `env.filenameMatch.getInfo("ev")` 命中，`.object == "ev"`。
- `env.getCommandTarget("ev", %[tagname:"ev", file:"attention"])` 返回非 void 目标，
  手动调用后 `env.objects.ev` 立即出现、`layerList.count = 1` —— 创建/注册机制本身正常。
- 但真实跑 `[ev file=attention notrans]` 时：`env.execCommand("ev")` 返回 handled，
  而 `env.objects.ev` 始终为 void、`layerList.count` 始终为 0，且日志里没有
  `load graphic: .../attention.png`。该标签也**从不**进入普通标签分发
  （`forEachFunctionHook("onBefore", "ev", ...)` 一次都没触发），所以失败是静默的
  （`MainWindow.error()` 仅在 `kag.debugLevel >= tkdlSimple` 时 `dm()`，游戏里是 0）。
- 把该行改成 `[ev file=attention]`（去掉 `notrans`）后 `attention.png` 确实被加载，
  但呈现帧仍然全黑 —— 说明"env 图层出像素"还有第二个问题。

#### 仍未确定

- 为什么真实路径里 `execCommand` 认领了 `ev` 却没有任何 env 对象被登记
  （怀疑命中 `getCommandTarget` 的兜底分支，或命令由另一个 env 实例执行）。
- 为什么 env 图层（`表-背景` 下的 `ev` 子层）拿到了图像源却不出像素。

#### 复现手段

`out/scripts/` 下新增：`probe_frames.py`（逐帧采样呈现帧，区分黑/空）、
`probe_envscan.py` / `probe_frames2.py`（逐帧查 env 对象生命周期）、
`probe_gct.py` / `probe_fm.py` / `probe_create.py`（直接问 `getCommandTarget` /
`filenameMatch` / 对象创建）、`probe_ab_notrans.py`（`notrans` A/B）。
插装结论：临时改游戏脚本埋点有效，但**改完必须还原**
（`*.tjs.orig` / `*.ks.orig` 已全部恢复，仓库内含 `ENVDBG` 的文件为 0）。
**修复点**：在渲染路径里实现 `ltBinder` 的子层合成（把 binder 的子层按
`absolute`/`z` 顺序绘制到目标），而不是把它当成"不可绘制图层"直接跳过。
`SystemBaseLayer`、`uibase` 都是这个类型，KAG 全界面都依赖它。


### 黑屏根因确认：env 对象创建被 `taglist` 闸门挡住（2026-12-02 23:40）

链路（全部实测）：

1. `[ev file=attention notrans]` 不在 `kag.tagHandlers` 里，但要经过
   `MainConductor.checkNextTag` → `owner.onCheckTagExtract` →
   `KAGEnvironment.onTagExtract` → `execCommand`。
2. `execCommand` 里 `command = getCommandTarget("ev", elm)`；
   `getCommandTarget`（`system/KAGEnvironment.tjs:2717`）因为
   `isExistEnvObject("ev") == true`（`MatchInfo.isExist` 走 `map["ev"]`，见
   `world.tjs:112`）走 `getEnvObject("ev", elm, **true**)`。
3. `getEnvObject(..., check=true)` → `entryEnvObject(..., check=true)`，
   `system/KAGEnvironment.tjs:2211`：
   ```js
   if (check) {
       if (!((elm.taglist !== void && elm.taglist.count > 1) || objectInfo.create || getClassInfo(className).create)) {
           return null;
       }
   }
   ```
   `event` 类和 `ev` 的 objectList 项都**没有** `create`；`elm.taglist` 在我们的
   解析器里**根本不存在** → 返回 `null`。
4. `execCommand` 里 `if (command != null)` 跳过执行，但
   `return command !== void` 对 `null` 仍为真 → 报"已处理" → **静默丢弃**。
   （`createEnvObject` 埋点确认从未以 `ev` 被调用；`errorCmd` 因
   `kag.debugLevel == 0` 不输出，所以完全无声。）

实测证明这就是全部黑屏原因：把 `if (check)` 临时改成 `if (false && check)` 后
（脚本补丁，仅用于验证，已还原）：

- `[ev file=attention]` 真的画出来了（1280x720 帧 `distinct=512`，白底黑字）；
- 标题画面 `title_bg` 的 env 图层也进了图层树（`表-背景` 下 1280x960、ord=2、op=255）。

`[title_bg ...]`、`[stage]`、`[ev]`、`[bg*]`、`[sd*]` 全部走同一闸门，所以整个
画面（注意页、标题）都是黑的，而 `syscover`/`sysvoice`/`wait`/`stoptrans` 这些
真正的 KAG 处理标签仍然正常——这正好解释了"脚本能推进但画面全黑"。

#### 缺的引擎特性：KAGParserEx 的 `taglist`

- 正版自带 `plugin/KAGParserEx.dll`（`D:\Downloads\魔女夜宴PC~\plugin\KAGParserEx.dll`，208896 字节）。
- `cpp/plugins/KAGParser/readme.txt:45-48` 明确写了 KAGParserEx 给 `getNextTag()`
  的返回值加了 `taglist` 成员（"記載順に格納されたタグ名の配列"）。
- 我们的 `cpp/core/kag/KAGParser.cpp` 里 **`taglist` 零实现**（全文无该标识符），
  `out/krkrz-official`、`out/wamsoft-krkrz` 也没有——所以这是 KAGParserEx 独有的扩展。
- `kagparserex.cpp` 只是 8 行占位（"已内置到 core"），但 `taglist` 并没有真的内置。

闸门要过，`[ev]` 那个元素必须有 `taglist.count > 1`；单标签元素（如本场景每行一个
标签）在内核里只有 1 个，所以修复要点是：**在 core 解析器里按 KAGParserEx 语义
把"连续出现、中间没有文本的标签"归到同一个元素，并把标签名按顺序放进 `taglist`**，
而不只是给单个元素塞一个只含自己的数组。

#### 下一步

实现 `cpp/core/kag/KAGParser.cpp` 的 `taglist`（含跨行标签分组），然后用
`out/scripts/probe_long.py`（跑 2200 帧看 `custom.ks`→`title.ks` 的帧是否非纯色）
+ `probe_title.py`（查 `env.objects.title_bg` / `layerList` / 图层树）验证，
**不要**保留脚本层绕过闸门的补丁。


### 已实施：`taglist`（KAGParserEx 语义）+ 改名 Ex（2026-12-03 00:00）

上游 `https://github.com/wamsoft/KAGParserEx`（`KAGParser.cpp` `ArgValue::add` /
`getReturn`）说明 `taglist` **不是**标签分组，而是"按写入顺序记录元素内所有键名"
（标签名 + 每个属性名）。`[ev file=attention notrans]` →
`["tagname","file","notrans"]`，`count=3 > 1`，`entryEnvObject` 的 `check` 闸门才通过。

改动（来源：wamsoft/KAGParserEx `KAGParser.cpp`/`KAGParser.h`，许可证随吉里吉里本体）：

- `cpp/core/kag/KAGParser.{cpp,h}` → `KAGParserEx.{cpp,h}`（`git mv`），
  `cpp/core/kag/CMakeLists.txt`、`cpp/core/script/ScriptMgnIntf.cpp` 的 include 同步更新。
- 新增 `TagList`（Array 对象）、`TagListPush`（`Array.push`）、
  `SetDicMember()`（写字典 + 同步 push 名字）、`AttachTagList()`（把 `taglist` 挂到返回字典）。
  所有原来直接 `DicObj->PropSetByVS(...)` 的位置改走 `SetDicMember`，5 个 `return DicObj`
  前调用 `AttachTagList()`；每个元素开始时重建 `TagList`。
- TJS 类名：仍注册 `KAGParser`（脚本必须），另注册 `KAGParserEx`，二者同一对象。

验证（无任何游戏脚本补丁）：`out/scripts/probe_verify.py`
→ `KAGParserEx === KAGParser` 为 `same`；跑 100 帧到 `custom.ks:67`，
呈现帧 `distinct=512`（白底黑字，注意页真的画出来了）。
此前该帧恒为 `distinct=1` 纯黑。

#### 下一个断点（已定位，未修）

标题仍黑：`system/MotionAffineSourceLayer.tjs:68`
`new global.MotionResourceManager(window)` 抛 `Member "MotionResourceManager" does not exist`。
该类定义在 `system/motion.tjs`，而它只在
`system/Initialize.tjs:444` 被加载：

```js
KAGLoadScript("motion.tjs") if (KAGConfigEnabled("motionEnabled", true) && (CanLoadPlugin("emoteplayer.dll") || CanLoadPlugin("motionplayer.dll")));
```

`CanLoadPlugin`（`system/Initialize.tjs:280-285`）是纯**文件存在性**检查
（`System.exePath+name` / `plugin/name` / `System/name` / `Storages.getPlacedPath`）。
我们的 motionplayer 是静态链接进核心的，磁盘上没有 `motionplayer.dll`，于是
`motion.tjs` 不加载 → `MotionResourceManager` 未定义 → 所有 motion 系 env 图层为空。

修法方向：让内建插件在存储层"可见"（例如为内建插件名提供虚拟 storage，
使 `isExistentStorage("<exepath>/motionplayer.dll")` 成立），不要往游戏目录塞假 DLL。


### 后续进展：plugin 目录与 logo 阶段（2026-12-03 00:10）

把零售 `D:\Downloads\魔女夜宴PC~\plugin\`（56 个文件）拷进 `out/sabbat-loose/plugin`
后，`CanLoadPlugin` 的文件检查通过，`system/motion.tjs` 被加载，
`MotionResourceManager` 可用，motion 系 env 图层开始工作：

- `out/scripts/probe_long.py`：帧 300 出现 `custom.ks:82` 的 logo 内容
  （`distinct=111`，含橙色 `(240,148,81)`），此前恒为纯色。
- 本仓库 `TVPLoadPlugin` 只走 `TVPLoadInternalPlugin`（ncbind 内建注册），
  没有 LoadLibrary 路径，所以这些 32 位 DLL 放进去不会被加载，只是让文件检查通过。

**这是数据布局的绕过，不是引擎修复**：正式做法应让内建插件在存储层可见
（`Storages.isExistentStorage("<exepath>/motionplayer.dll")` 对内建模块名成立），
否则只有 XP3 解包数据、没有 `plugin/` 的用户仍会踩到。

#### 新的卡点（已定位，未修）

帧 600 之后一直停在 `custom.ks:82` 的白画面，无 TJS 异常。`probe_logo.py` 显示：

```
env.objects.ev.imageSource.filename = 'yuzulogo.psb'   // PSB 已加载
env.layerList.count = 2                                 // ev + stage
env.isUpdate() = 'idle'                                 // 没有任何东西在动
kag.conductor.curLine = 82                              // 不再推进
```

即 `[ev storage=yuzulogo.psb ... notrans]` / `[ev waitmovie]`（custom.ks 83-84）
的"等待 movie 结束"永远不返回。下一步查 motionplayer 的
`canWaitMovie`/`stopMovie`/`onMovieStop` 与 `MotionAffineSourceLayer` 的
`waitmovie` 通路，以及 `[delaystart nowarn]` 的延迟是否被触发。


### 打通：标题画面正常渲染（2026-12-03 00:20）

`custom.ks:83` 的报错 `Member "varibleKeys" does not exist` 来自
`system/MotionAffineSourceLayer.tjs:808`（脚本里自己标了
`// XXX プラグイン側で typo`）：正版 motionplayer 的 `Motion.Player` 暴露的是
**拼错的 `varibleKeys`**，emote 分支才用 `variableKeys`。我们只实现了后者。

补齐（`cpp/plugins/motionplayer/`）：

- `EmotePlayer::getVariableKeys()` 转发给内层 `Player`；
- `main.cpp` 三处注册加别名：`Player` 加 `NCB_PROPERTY_RO(varibleKeys, getVariableKeys)`，
  `EmotePlayer` 与 `D3DEmotePlayer` 各加 `variableKeys` + `varibleKeys`。

验证（`out/scripts/probe_long.py`）：

```
frame  100  custom.ks:67  distinct=512   注意页
frame  300  custom.ks:82  distinct=111   logo 出现
frame  600  custom.ks:85  distinct=33    过了 [ev waitmovie]
frame 1000  title.ks:35   distinct=8958  ← 标题画面
```

标题帧存为 `out/scripts/shots/title_engine.png`：START/LOAD/CONTINUE/SYSTEM/EXIT
菜单、五人立绘、`サノバウィッチ SABBAT OF THE WITCH` logo 全部正确。

黑屏问题到此结束。整条根因链：`taglist` 缺失（已补）→ `CanLoadPlugin` 文件检查
（目前靠拷零售 `plugin/` 绕过，引擎侧未修）→ `varibleKeys` 拼写（已补）。

#### 仍待办

- 移植 KAGParserEx 的 `multiLineTagEnabled` 与 `paramMacros`/`@pmacro`/`@erasepmacro`
  （`emb` 的 `escape` 我们已有，见 `KAGParserEx.cpp:1825-1860`）。
- 内建插件在存储层的可见性（去掉对零售 `plugin/` 目录的依赖）。
- 与正版逐场景像素比对。


### KAGEx 特性移植：multiLineTagEnabled 与 paramMacros（2026-12-03 00:40）

来源：wamsoft/KAGParserEx `KAGParser.cpp`（`multiLineTagEnabled` 在 2368-2396、
`TVP_KAG_STEP_NEXT` 在 1883-1903；`pmacro`/`erasepmacro` 在 2326-2359）。

`cpp/core/kag/KAGParserEx.{cpp,h}` 新增：

- `MultiLineTagEnabled`（默认关）+ TJS 属性 `multiLineTagEnabled`。属性循环里若行末是
  单独的反斜杠且下一行以 `;` 开头，就把两行拼成新的 `LineBuffer` 继续解析；
  `TVP_KAG_STEP_NEXT` 增加 `multiLine > CurLine` 分支，标签结束后跳到续行的下一行。
- `ParamMacros` 字典 + 特殊标签 `pmacro` / `erasepmacro`。`pmacro` 期间由
  `SetDicMember` 顺带收集 name/value 对（跳过 `name`/`tagname`），存入字典；
  之后属性名命中也注册项时，把整组参数展开写入。

验证程度（如实）：两处均**编译通过**，且整机回归通过
（`out/scripts/probe_long.py` 帧 1000/1500/2200 仍是 `title.ks:35 distinct=8958`，
与移植前一致）。**未做功能级自测**：RPC 的 `eval` 只执行表达式，
`Scripts.eval` / `Scripts.evalStorage` 都拿不到语句上下文，写不出构造 parser 并
逐 tag 断言的探针；要真正验证需要仓内的 Catch2 用例（目前 `tests/unit-tests` 下
没有 kag 目录）。
