# 游戏验证范围

本页是游戏兼容性的**唯一表格**：只改单元格，不新增日期章节。证据细节在对应 note，
测试方法见[游戏与交互测试](../guides/game-testing.md)。商业游戏的文件、截图与对白不入库。

能力标记：`✓` 已验证，`—` 未验证，`✗` 验证失败。某格通过只代表该能力在该平台的那次运行，
不代表整部游戏兼容。

| 游戏 | 能力（标题 / 剧情推进 / 存读档 / 退出 / 音视频） | 最后验证的版本与归档哈希 | 结果 | 限制 |
|---|---|---|---|---|
| 天神乱漫 LUCKY or UNLUCKY!?（Yuzusoft 2009，KAG3 1280×720，13 个 XP3 + `patch.tjs`，约 662 MB）· Windows SDL3 普通应用 | ✓ / ✓ / ✓ / ✓ / — | 删除 Cocos 后的 Debug 完整应用 exe SHA256 `fc3a45e69f57f6bdcbb9640462ead40ecbe248a87e61639c76d9b44239e21058`；`data.xp3` SHA256 `6791e688118c95924281a51e9e182f6e4bc512c6ef29447f994a803364f93282` | 标题 → 新游戏短剧情 → 新建 File01 → 同进程读档 → 两个新进程读档并从 `１.ks:24` 推进到 `１.ks:38`；三轮均经游戏确认框退出 0、未强停；13 个资源文件哈希未变 | 只覆盖短流程；完整剧情、音视频同步、物理 DPI/IME/手柄未验证。见[桌面收敛记录](../../.agents/notes/implemented/architecture/2026-11-25-desktop-only-cocos-removal.md) |
| 天神乱漫 · macOS Apple Silicon（SDL3 + Cocoa/Metal） | ✓ / ✓ / — / ✓ / — | Debug 二进制 SHA256 `5435baef0fe7985de171b697a8829c1d86b465a42844d23cd2b332ec37dccaba`；同一归档 | 标题 → CUA 点击 START 进剧情 → Return 推进文本；系统关闭先选 NO 仍存活、再选 YES 退出 0、未强停 | 未验证存读档、音视频、IME 组合输入、Intel Mac 与签名分发。见[macOS 运行时记录](../../.agents/notes/implemented/simplification/2026-11-27-macos-sdl3-runtime.md) |
| 天神乱漫 · Windows 无头（`--headless`，无窗口） | ✓ / ✓ / — / ✓ / — | 无头宿主（基线 `76ea288` 加确定性改动）；600 帧运行 | 声明页 → 标题 → 点击 START → `storage:line` 从 `custom.ks:53` 到 `１.ks:28`；录制 24 步后两进程重放帧哈希一致；600 帧退出 0 | 不覆盖窗口、原生菜单/对话框、IME、视频画面与声音结束事件。见[无头确定性与工具](../../.agents/notes/implemented/testing/2026-12-01-headless-determinism-and-tools.md) |
| 魔女的夜宴（X'moe 汉化，XP3 变体） | — / — / — / — / — | 正版 `SabbatOfTheWitch.exe` 5,640,192 字节（Wamsoft 定制 krkrz，TJS2/2.4.28）+ 自制工程；我们的引擎侧为 `title_bg.psb` 的 E-mote 场景 | 我们的引擎能正常渲染标题（菜单、五人立绘、logo）；正版 exe 打上 `forcedataxp3=0` 后加载自制 `data.xp3` 并推进到 `title.ks:35` | 只有取证：我们的引擎能渲染标题、正版 exe 能加载自制 `data.xp3` 到 `title.ks:35`，但都不是该游戏的能力验收；归档是变体格式，本仓库 XP3 读取器不支持，需先解包；剧情、存读档、退出、音视频均未验证。见[正版 exe 取证](../../.agents/notes/implemented/game-compat/2026-12-02-sabbat-retail-host-forensics.md) |
| サノバウィッチ 日文原版解包树（`../../games-local/sabbat`）· Windows 无头 | ✓ / ✓ / ✓ / — / — | Debug exe 81,898,496 字节 / 2026-12-05 19:15:09；`repro_char_frame.py both` 的 clean 与 save-continue 两条路径各 241 帧、退出码 0 | 标题 → `[start]` → `001.共通－オナニーマスター.ks *chapter11` 推进到第 522 行，**立绘正常**：`秀明` 层 `0,0 1280x960` `visible` `hasImage`，隐藏它使人物区域变化 20.61%（189,926 px）；`kag.loadBookMark(0)` 恢复后同样正常（17.1%） | **只覆盖一个场景、三个角色**（秀明/和奏/寧々）。002–008 号 `.scn`、めぐる/紬/憧子/七緒/太一/越路/佳苗、E-mote（`motion/*.psb`）均未验；跨侧像素对拍尚不具备条件（原版侧驱动不到指定剧情行、采集口径不一致）。见[对拍方案与已证伪的前提](../../.agents/notes/implemented/game-compat/2026-12-05-sabbat-character-frame-diff.md) |
| 同上 · Windows 窗口模式（SDL3） | ✓ / — / — / — / — | 同一 exe；`--game games-local/sabbat-loose -readencoding=Shift_JIS`（不加 `--rpc=stdio`） | ATTENTION → 标题（五角色 E-mote）→ START → 正片；推进后 `load graphic` 出现 `秀明a_1017/1876/1785` 与 `_0_` 差分图，立绘渲染正常 | 只验到 `001` 开头一段；**普通窗口模式日志走 stdout，headless 与 `--rpc=stdio` 控制模式走 stderr**。窗口模式曾因自动路径表在失焦时清空 + 全树重扫（单次 3.6 s）卡死在启动阶段，缓存扫描结果后恢复，见[引擎核心概念](../engine-concepts.md)与同一 note 第八节。 |

## 未覆盖的部分

- Linux 与 Android 目前只有自制 TJS/KAG 场景与原生交互探针，没有真实商业游戏运行。
- 完整剧情、音视频同步、存读档跨平台迁移、物理高 DPI、IME 候选窗、手柄、移动端生命周期
  都需各自专项验收；某一格 `✓` 不能外推到其他游戏或平台。
- 完整散装资源（解包后的目录）曾报告标题合成资源查找失败，根因未定位；相关调查已归档，
  不再作为活动任务，见[散装资源查找](../../.agents/notes/archived/bug-fix/2026-11-03-loose-game-resource-lookup.md)。
- 编译通过、单元测试通过、原生交互通过与本表的能力通过是不同结论，分别记录。
