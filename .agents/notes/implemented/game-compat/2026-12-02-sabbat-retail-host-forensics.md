# 让正版 SabbatOfTheWitch.exe 跑自制工程：取证记录

Status: implemented

> 2026-12-17 结项：motionplayer / 游戏兼容专题移入 `implemented/game-compat/`，不再作为活动任务；
> 正文保留的未验证范围、未解决现象与后续线索仍有效，作为能力边界。

## 问题

自制工程（`startup.tjs` + 素材 + 插件）在本仓库引擎上能跑，但真实游戏用正版
`SabbatOfTheWitch.exe`（Wamsoft 定制 krkrz，TJS2/2.4.28）。要让正版 exe 也能跑自制工程，
并用它对照我们引擎的真实行为。

## 已验证的障碍与决定

| 障碍 | 事实 | 处理 |
|---|---|---|
| 启动即静默退出 | 内嵌选项 `forcedataxp3=1` 时 `SysInitImpl` 直接 `throw EAbort`，连日志都不写 | 改 exe 内 `-- TVPSystemSecurityOptions` 字符串：file offset `0x3E4C2A` 的 `1`→`0`。文件偏移 `0x3E4BF0` 是整串选项 |
| 直接运行 exe 报 narrow→wide 转换错误 | 成因是进程区域设置，不是路径字符：手工用 Locale Emulator 把 locale/location 与 timezone 都设为日本后，直接双击游戏可执行文件（`<GAME_EXE>`）即可正常启动（2026-12-03 实测） | 需要直接启动（而非经启动器）时用 Locale Emulator。`LEProc.exe <exe>` 会先弹“程序将在后台运行，点 yes”的确认框，确认后游戏进程在后台跑（无主窗口标题）；调试用 x64dbg 附加，结束用任务管理器。本机 `LEProc.exe` 在 `D:\Program Files\Locale.Emulator.2.5.0.1`，全局 profile GUID `326c2379-9980-4ebf-964b-ef6a0b4f4d48`（Location ja-JP、Timezone Tokyo） |
| 调试器里启动引擎失败 | `LoadBinary` 启动后同样抛 narrow→wide，进程存活但无窗口 | 改为"启动器拉起 → 推到标题 → `AttachProcess`"，可行 |
| 自动化点不到菜单 | `SetForegroundWindow` 被系统拒绝；restore 会破坏最大化坐标；菜单需先 mouse-move 再点击 | `reach_scene.py` 用 `PostMessage` 投递、client rect 比例坐标、标题参照图做视觉门控 |

Ghidra/rea 已定位正版 `motionplayer.dll`（运行时基址 `0x42D0000`）：
`drawBezierPatchMeshFrame` RVA `0x36b40`、`meshTransform` 读取点 RVA `0x1b7d0`、`originX` 读取 RVA `0x4a2c0`。
`originX/originY` 是整数像素，但 `bp` 与 `meshControlPointsPrev` 的单位与填充顺序仍需动态取值。

### Locale Emulator 改的到底是什么（读源码）

`xupefei/Locale-Emulator` 只做配置与拉起，真正的 hook 在 `xupefei/Locale-Emulator-Core`：

- `LocaleEmulator/Hooks/Kernel32Hook.cpp` 把**进程级 ANSI/OEM 代码页直接写进 TEB**
  （`pTeb + 0x228` / `0x22a`），再改内核 NLS 代码页哈希节点
  （`HackAnsiOemCodeHashNodes`）和用户默认 LCID（`HackUserDefaultLCID2`）；
- `LocaleEmulator/LocaleEmulator.cpp` 用 `GetNlsFile`/`GetLangFile` 从私有注册表键取
  NLS/LANG 文件名，配合 `LEProc/LERegistryRedirector.cs` 的区域重定向；
- `LEConfig.xml` 的 profile 只描述 `Location`（ja-JP）与 `Timezone`（Tokyo Standard Time），
  由 `LEProc/Program.cs` 传给装载器。

所以窄→宽报错的实质是：游戏用 `CP_ACP` 换算路径/命令行，而系统代码页不是 932。
我们自己引擎内部统一走 UTF-8，不需要这套；只有“直接跑正版 exe”时才需要。

## 结论（本作）

**本作根本不用 mesh/bp 路径**：标题画面就是 `motion/title_bg.psb` 的 E-mote 场景，
其图层 `meshTransform != 1`，断点在标题 30 秒内从未命中。所以 mesh 协议要另找素材
（`motion/sd/sd*.psb` 这类 SD 小人更可能），不阻塞本作。

黑屏的根因链（全部实证）：

1. `taglist` 缺失：KAG 的环境对象创建被原生 `taglist` 闸门挡住 → 已按 KAGParserEx 语义补上，
   并把插件改名 Ex；
2. `CanLoadPlugin` 的文件检查：目前靠拷零售 `plugin/` 目录绕过，**引擎侧未修**；
3. `varibleKeys` 拼写：正版 `Motion.Player` 暴露的是拼错的 `varibleKeys`（游戏脚本里自己标了
   `// XXX プラグイン側で typo`），emote 分支才用 `variableKeys` → 已给 `Player`/`EmotePlayer`/`D3DEmotePlayer` 补别名。

打通后帧记录：`custom.ks:67`（注意页）→ `custom.ks:82`（logo）→ `custom.ks:85`（过 `[ev waitmovie]`）
→ `title.ks:35 distinct=8958`（标题），START/LOAD/CONTINUE/SYSTEM/EXIT 菜单、五人立绘与 logo 全部正确。

KAGEx 特性已移植 `multiLineTagEnabled` 与 `paramMacros`/`pmacro`/`erasepmacro`
（`cpp/core/script/kag/KAGParserEx.*`）；只有编译与整机回归，**未做功能级自测**——
RPC 的 `eval` 拿不到语句上下文，需要仓内的 Catch2 用例（`tests/unit` 下暂无 kag 目录）。

## 2026-12-03：进入正片前的四处引擎修复

用 `out/sabbat-extract-1`（保留归档目录结构的松散树，47,829 文件）验证：

1. **`PackinOne.dll`**：零售把这批插件打包（`addFont`/`csvParser`/`fstat`/`layerExBTOA`/
   `layerExImage`/`layerExRaster`/`savestruct`/`scriptsEx`/`shrinkCopy`/`systemEx`，取自该 DLL
   字符串表）。`UILoader.tjs:6` 的 `global.CSVParser` 闸门依赖它 → 新增
   `cpp/plugins/packinone.cpp`，PreRegist 按名单 `LoadModule`，日志转为
   `Loading Plugin: PackinOne.dll Success`，`CSVParser` 报错消失（不再需要 `patch.tjs` 绕过）。
2. **非 ASCII 目录枚举**：`cpp/core/storage/impl/FileMedia.cpp` 原来走 ANSI `dirent` 兼容层，
   C locale 下日文目录名直接打不开 → Windows 改走 `std::filesystem`。
3. **读编码**：脚本/数据是 Shift_JIS，自动探测把 `秀明.stand` 里的 `filename:'秀明a'` 读成
   `'Ga'` → 支持 krkrz 的 `-readencoding=`（`TVPForceReadEncoding`；BOM 优先）。
4. **根目录自动路径**：`auto path` 表原本只收直接子文件、且工程根不在表里，
   `Storages.isExistentStorage("秀明a_info.txt")`（实际在 `８－秀明/`）为 0 →
   `SysInitImpl.cpp` 把工程目录加入自动路径，并把表改成递归（`TVPAddNestedAutoPathEntries`）。

**PSB 场景数据本身没有问题**：用 FreeMote `PsbDecompile` 反编译 `scn/001.共通－オナニーマスター.ks.scn`
做真值，`*chapter11` 的 2163 行、484 条 texts 与我们的 `PSBFile` 逐项一致（行可以是 Integer/字符串，
那是格式本身）。此前“ScnType 未实现导致卡住”的判断已作废。

当前卡点：标题→START→`start.ks:43`（`[sceneplay]`）后画面全黑，`player.cur` 停在 7、
`conductor.status=2`（processing），`envlayerList.count=1`。

已排除的猜测（都实测过，别再重复）：

- 不是转场卡住：`kag.inTransition=0`、`kag.transShowing=0`；
- 不是 back 页被隐藏：`kag.back.base.visible=0`，强制设 1 也不会出现舞台内容——back/fore 各只有 9 个系统子层；
- 不是场景数据/文本缺失：`curTextId=1`、`scenario.texts.count=484`、`envobjects.bgm` 是 `EnvMusicObject`（`["new","bgm","bgm"]` 建的是音频对象，不是舞台）；
- 不是 `Dictionary.count` 缺失：正版 TJS2 的 `Dictionary` 也没有 `count` property，`(%[a:1]).count === void` 在两边都成立。

## 仍未解决

- 正片首场景黑屏且 conductor 卡在 processing（见上，位置已收窄到场景首帧的 env/前景合成）。
- 内建插件在存储层的可见性：`CanLoadPlugin("KAGParserEx.dll")` 等仍靠零售 `plugin/` 目录存在文件才通过。
- 与正版逐场景像素比对（标题之外）。
- `multiLineTagEnabled`/`paramMacros` 的功能级测试。

## 下一步

1. 用正版做 oracle：把同一场景的 `kag.fore` 图层树/消息层/`conductor` 状态导出来，和上面卡点逐项比。
2. 在引擎侧实现 `CanLoadPlugin` 的文件可见性，让自制工程不依赖零售 `plugin/`。
3. 为 `KAGParserEx` 新增 `tests/unit/core/script/kag/` 用例，逐 tag 断言多行标签与参数宏。

## 证据入口

- 帧记录与标题截图：`out/scripts/probe_long.py`、`out/scripts/shots/title_engine.png`。
- 正片推进脚本（extract-1）：`out/scripts/play_start1.py`，日志 `out/scripts/play1.err.log`。
- FreeMote 反编译真值：`out/psb-dump/scn001/001.共通－オナニーマスター.ks.json`。
- E-mote 素材分布：`out/sabbat-extract-1/motion/`（34 个 PSB，含 `title_bg`、`sdl`、`yuzulogo`）。
- 正版 exe 5,640,192 字节 PE32，镜像基址 `0x400000`、实际加载 `0x9B0000`。

逐轮取证过程、地址换算与失败记录在[同目录日志](2026-12-02-sabbat-retail-host-forensics.log.md)，默认不加载。
