# 让正版 SabbatOfTheWitch.exe 跑自制工程：取证记录

Status: proposed

## 问题

自制工程（`startup.tjs` + 素材 + 插件）在本仓库引擎上能跑，但真实游戏用正版
`SabbatOfTheWitch.exe`（Wamsoft 定制 krkrz，TJS2/2.4.28）。要让正版 exe 也能跑自制工程，
并用它对照我们引擎的真实行为。

## 已验证的障碍与决定

| 障碍 | 事实 | 处理 |
|---|---|---|
| 启动即静默退出 | 内嵌选项 `forcedataxp3=1` 时 `SysInitImpl` 直接 `throw EAbort`，连日志都不写 | 改 exe 内 `-- TVPSystemSecurityOptions` 字符串：file offset `0x3E4C2A` 的 `1`→`0`。文件偏移 `0x3E4BF0` 是整串选项 |
| 直接运行 exe 报 narrow→wide 转换错误 | 必须经汉化启动器 `魔女的夜宴.exe`（它只做 `CreateProcess`，无额外参数，工作目录为游戏目录） | 用启动器拉起；已排除中文路径因素（ASCII 硬链接镜像同样失败） |
| 调试器里启动引擎失败 | `LoadBinary` 启动后同样抛 narrow→wide，进程存活但无窗口 | 改为"启动器拉起 → 推到标题 → `AttachProcess`"，可行 |
| 自动化点不到菜单 | `SetForegroundWindow` 被系统拒绝；restore 会破坏最大化坐标；菜单需先 mouse-move 再点击 | `reach_scene.py` 用 `PostMessage` 投递、client rect 比例坐标、标题参照图做视觉门控 |

Ghidra/rea 已定位正版 `motionplayer.dll`（运行时基址 `0x42D0000`）：
`drawBezierPatchMeshFrame` RVA `0x36b40`、`meshTransform` 读取点 RVA `0x1b7d0`、`originX` 读取 RVA `0x4a2c0`。
`originX/originY` 是整数像素，但 `bp` 与 `meshControlPointsPrev` 的单位与填充顺序仍需动态取值。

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
（`cpp/core/kag/KAGParserEx.*`）；只有编译与整机回归，**未做功能级自测**——
RPC 的 `eval` 拿不到语句上下文，需要仓内的 Catch2 用例（`tests/unit-tests` 下暂无 kag 目录）。

## 仍未解决

- 内建插件在存储层的可见性：去掉对零售 `plugin/` 目录的依赖。
- 与正版逐场景像素比对（标题之外）。
- `multiLineTagEnabled`/`paramMacros` 的功能级测试。

## 下一步

1. 在引擎侧实现 `CanLoadPlugin` 的文件可见性，让自制工程不依赖零售 `plugin/`。
2. 为 `KAGParserEx` 新增 `tests/unit-tests/core/kag/` 用例，逐 tag 断言多行标签与参数宏。
3. 用同一副本与正版逐场景抓帧做像素比对。

## 证据入口

- 帧记录与标题截图：`out/scripts/probe_long.py`、`out/scripts/shots/title_engine.png`。
- E-mote 素材分布：`out/sabbat-loose/motion/`（34 个 PSB，含 `title_bg`、`sdl`、`yuzulogo`）。
- 正版 exe 5,640,192 字节 PE32，镜像基址 `0x400000`、实际加载 `0x9B0000`。

逐轮取证过程、地址换算与失败记录在[同目录日志](2026-12-02-sabbat-retail-host-forensics.log.md)，默认不加载。
