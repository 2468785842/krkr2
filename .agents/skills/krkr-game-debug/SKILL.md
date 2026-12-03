---
name: krkr-game-debug
description: 在 KrKr2 中用隔离游戏副本、TJS 插装、实际截图和 CLion/CDB 调试定位窗口、菜单、文件对话框或游戏兼容问题，并验证真实交互与正常退出。
---

# KrKr2 游戏截图与交互调试

从 [游戏与交互测试](../../../docs/guides/game-testing.md) 和
[Windows SDL3](../../../docs/subsystems/windows-sdl3.md) 选择最小复现。
当前支持 Windows/Linux/macOS/Android SDL3。下列桌面探针不适用于 Android Activity。
脚本菜单或窗口契约优先用自制场景；真实 KAG 兼容使用 `tools/game-smoke/core/game_smoke.py`
准备的独立副本。保留已有游戏钩子，使用新输出目录，不写原始 `D:/krkr/tslm`。

Windows SDL3 独立宿主可运行 `tools/game-smoke/repros/sdl_windows_repro.py`，
通过 SendInput、原生窗口/菜单/对话框及实际截图验证交互，不启用组件驱动。
用法和限制见 [Windows SDL3](../../../docs/subsystems/windows-sdl3.md)。

## 解包目录与热补丁

反复插装脚本时优先把游戏解包成目录再运行，不必重打包 XP3：引擎运行期存储就是普通文件，
用 `--game <目录>/` 直接启动，改完脚本重启即可验证。解包工具是 `tools/xp3`，
构建命令见 [构建与验证](../../../docs/guides/building.md#仅构建-xp3-解包工具)；
macOS Debug 产物为 `tools/bin/mac/dbg/xp3`，`xp3 -o <输出根> a.xp3` 写到
`<输出根>/a/`，需要按 auto path 搬运：

- `data.xp3` 内容放游戏根（`startup.tjs`、`AppConfig.tjs`、`system/`、`sysscn/` 等）；
- 其余 XP3 放与归档同名的子目录（`video/`、`sound/`、`bgm/`、`fgimage/`、`bgimage/`、
  `scenario/`、`voice/`、`main/`、`evimage/`），`patch.xp3` 内容放游戏根；
- 游戏自己的 `system/Storages.tjs` 会再注册 `fgimage/角色名/`、`voice/缩写/` 等子目录，
  立绘 `*_info.txt` 在这些目录里；
- 脚本是 UTF-16LE 或 CP932，按原编码保存；已有 `startup.tjs` 的目录可用
  `--target directory`。/ 详见 [游戏与交互测试](../../../docs/guides/game-testing.md#解包目录运行与热补丁)。

## 执行轨迹差分

需要看函数调用参数/返回值、内置函数前后参数、条件分支判定值时，用
`CIAL_TRACE_EXEC=1`（Ciallang）与 `TJS_TRACE_EXEC=1`（TJS2）各跑一次同一份副本，
再用 `python3 tools/game-smoke/core/diff_exec_trace.py cial.log tjs2.log` 按事件序对拍；
`*_TRACE_EXEC_SOURCE=<源码名>` 可把轨迹限制到确定性窗口。格式、覆盖范围与已知缺口见
[游戏与交互测试](../../../docs/guides/game-testing.md#执行轨迹差分函数入口返回内置调用条件分支)。

## 双后端差分

出现“TJS2 正常、Ciallang 异常”时，用同一份解包目录、同一套 `global.dm` 插装，
分别跑 `out/macos/ciallang/bin/krkr2` 和 `out/macos/tjs2-current/bin/krkr2`，
按 `POS` 行对齐日志后 diff；Ciallang 侧可开 `CIAL_TRACE_MEMBER` /
`CIAL_TRACE_CALL` / `CIAL_DUMP_FUNC_SOURCE` 打印成员读写、调用参数和异常帧局部变量。
流程和限制见 [游戏与交互测试](../../../docs/guides/game-testing.md#双后端差分定位-ciallangtjs2-语义差异)。

## 插件实现定位

脚本里 `Plugins.link("xxx.dll")` 的字符串是模块名。内建插件在 `cpp/plugins/` 用
`NCB_MODULE_NAME TJS_W("xxx.dll")` 注册（启动时 `ncbAutoRegister::AllRegist()`），
按该 DLL 名搜 `cpp/plugins/` 就能找到原生实现；模块名与文件名可能不同
（`perspective.dll`→`layerExPerspective.cpp`、`ScriptsEx.dll`→`scriptsEx.cpp`），
部分在子目录（`motionplayer/`、`psbfile/`、`psdfile/`、`layerex_draw/` 等）。
未内建插件 `Plugins.link` 失败只记日志并继续，不能把日志的 "Success/Failed" 当作脚本行为已生效。

## 匹配操作与证据

确认实际 exe/hash、场景/hash、UI/驱动开关及报告对应关系。
控制文件可请求打开对话框或 close；确认/取消与菜单回调必须来自实际输入路径。
使用组件驱动时按 README 的唯一序号写请求，等待驱动完成及对应脚本事件，再提交下一操作。
不可用旧文件、旧事件或重复命令假装新操作成功；查找不唯一或窗口外的目标应保持失败。

截图优先选择当前可用的窗口采集；若已证实本机采集失败，
应记录采集失败，并使用 SDL3 宿主截图接口另取图像、明确证据范围。
游戏 KAG snapshotLayer 只覆盖游戏图层，不能证明宿主 UI 正常。
区分像素观察、脚本回调、组件分发和系统设备输入各自能证明的范围。
原生消息框仍使用可用的系统 UI 工具或人工确认，不能由组件驱动伪造结果。

连续文件/菜单复现使用 `sdl_windows_repro.py` 或 Linux `sdl_dialog_repro.py` 的全新目录。
调试器启动另保留匹配 exe/PDB、异常栈和 dump；原进程退出码由控制器判断。
旧 `interaction_repro.py`、Cocos 组件输入和帧缓冲探针只属于删除前历史工具，不用于当前验收。

## 崩溃调查与验收

使用用户已授权的 CLion debugger 或本机已有 CDB；保存匹配构建的 PDB、
异常码、异常栈、dump 与失败前操作序列。标出调试器附加方式。
旧构建的 RVA 不能直接套用新构建的符号；后续没有复现时保留未解决状态。
根据栈和所有权证据检查模态、输入、异步截图或销毁路径，再做修正。

最终使用 `interaction_smoke.py` 的实际报告判断完整场景，要求所有事件、选中文件路径、
无错误、未强停且正常退出。`game_smoke.py` 的定时观测允许到期终止，
只证明报告中标题/心跳等范围；不能据此声称正常退出、音视频、存读档或完整剧情通过。
本地驱动默认关闭，临时调试器脚本放 `out/`；可重复的通用工具经验证后再提升到 `tools/`。
