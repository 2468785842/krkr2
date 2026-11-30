# 游戏与交互测试

工具位于 `tools/game-smoke/`，需要 Python 3.11 或更新版本。
真实游戏验证使用独立副本；公共 CI 使用可分发的自制场景，不提交商业素材、脚本或存档。

## 游戏副本与心跳

在已有完整游戏目录之外准备全新目录：

```powershell
python tools/game-smoke/game_smoke.py prepare D:/games/example out/game-smoke/run-01
python tools/game-smoke/game_smoke.py run out/windows/debug/bin/krkr2/krkr2.exe out/game-smoke/run-01 --seconds 25 --launch-style game --probe-engine-args
```

`prepare` 复制 XP3 和兼容 patch，不复制 savedata，记录 SHA256，安装自编 `AfterStartup.tjs`。
源目录若已有该钩子则拒绝，需要显式设计组合顺序。
钩子在真实 startup 返回后记录 KAG、脚本位置和 Timer 心跳，不修改原 startup 或归档查找顺序。
运行目录不可重复使用，控制器拒绝旧状态和请求。

`--launch-style game` 使用 `--game`；`xp3` 使用 `--xp3`，默认 `legacy` 保留位置参数路径。
`--target directory` 显式测试目录入口，否则有 `data.xp3` 时工具可自动选择该归档。
`--engine-arg=-name=value` 可重复；`--probe-engine-args` 通过真实 `System.getArgument`
检查中文、重复覆盖、等号、空值和默认 yes。
实际入口语法见 [Desktop 启动](../subsystems/desktop-cli.md)。

报告包括 exe/hash、命令、PID、状态序列、退出码、期限时存活状态和 `forced_stop`。
游戏 smoke 在期限后结束自己启动的进程，通过只表示该报告中的 KAG/心跳/参数条件满足。
标题画面、剧情输入、音视频、存读档和正常退出需要各自的实际证据。

当前引擎的 `System.exePath` 指向项目目录，默认 savedata 也在项目目录；
游戏自定义的绝对写入路径仍应单独核对。

## 当前桌面宿主验收

桌面探针用于 Windows/Linux/macOS SDL3；Android 的 APK 与设备验证见 [Android SDL3 宿主](../subsystems/android-sdl3.md)。
使用全新输出目录，记录实际 exe 和场景 SHA256、构建 scope、UI 驱动开关及退出状态。
游戏副本心跳只证明相应脚本阶段仍运行，不证明完整剧情或正常退出。

Windows 使用系统输入、菜单、文件对话框和真实窗口截图：

```powershell
python tools/game-smoke/sdl_windows_repro.py out/windows/debug/bin/krkr2/krkr2.exe out/game-smoke/native-windows-01
```

该工具使用自制场景和 Win32 SendInput，验证切焦、最小化恢复、菜单、消息框、文件选择、
关闭否决与接受。需要交互式桌面和 Pillow；不启用组件驱动。
报告须要求所有事件与路径正确、`forced_stop=false`、退出码 0，并实际查看截图。
命令和范围见[Windows SDL3](../subsystems/windows-sdl3.md)。

Linux 使用 X server/XTest 的真实系统输入：

```sh
xvfb-run -a python3 tools/game-smoke/sdl_host_repro.py out/linux/release/bin/krkr2/krkr2 out/game-smoke/native-host-01
xvfb-run -a -s '-screen 0 1280x800x24' python3 tools/game-smoke/sdl_dialog_repro.py out/linux/release/bin/krkr2/krkr2 out/game-smoke/native-dialogs-01
```

KAG 存读档、生成音视频与原生窗口验收命令见[桌面运行时](../subsystems/native-runtime.md)
及 `.github/workflows/native-desktop.yml`，不使用商业素材作为公共 CI 输入。

## 解包目录运行与热补丁

引擎运行期的存储就是普通文件或 XP3。把游戏的全部 XP3 解包到一个目录后可以直接用
`--game <目录>/` 运行，不需要重新打包；修改脚本后重启进程即可验证，适合反复插装定位。
`game_smoke.py prepare` 只复制 XP3，不适用于已经解包的目录。

先构建解包工具，命令见[仅构建 XP3 解包工具](building.md#仅构建-xp3-解包工具)。
macOS Debug 产物为 `tools/bin/mac/dbg/xp3`，`xp3 -o <输出根> a.xp3` 会写到
`<输出根>/a/`，需要按下面的布局搬运。

目录布局要还原 `data.xp3` 中 `system/Initialize.tjs` 的 auto path 注册
（`Storages.addAutoPath`，后加入者优先）：

- `data.xp3` 内容放游戏根：宿主把 data 归档根当作存储根，`system/`、`sysscn/`、
  `image/`、`startup.tjs`、`AppConfig.tjs` 都在这一层；
- `video.xp3`→`video/`、`sound/`→`sound/`、`bgm/`→`bgm/`、`fgimage/`→`fgimage/`、
  `bgimage/`→`bgimage/`、`scenario/`→`scenario/`、`voice/`→`voice/`、`main/`→`main/`、
  `evimage/`→`evimage/`，对应 `useArchiveIfExists` 的归档前缀；
- 游戏自己的 `Storages.tjs` 会继续给 `fgimage/角色名/`、`voice/缩写/` 等子目录加
  auto path，立绘定义 `*_info.txt` 就在这些子目录里；
- `patch.xp3` 内容放游戏根（它覆盖同名脚本和场景），原目录的 `patch.tjs` 也保留；
- 不在 `Initialize.tjs` 的 `useArchiveIfExists` 列表里的 XP3 不会被挂载，是否解包以
  实际启动日志的挂载列表为准。

脚本通常是 UTF-16LE（带 BOM）或 CP932，热补丁要按原编码保存。游戏根路径优先级最低，
`system/` 等子目录路径在其后加入；目录模式没有 `patch.xp3` 的自动前缀，覆盖文件放
游戏根或对应子目录。已有 `startup.tjs` 的解包目录可用 `--target directory` 显式指定。

插装只改 `out/` 下的一次性副本；先用 `dm()`/`Debug.message` 小范围打点，定位后移除，
不要把商业素材或临时插装提交。

## 双后端差分定位 Ciallang/TJS2 语义差异

真实游戏出现“TJS2 正常、Ciallang 报错/显示异常”时，不要先改游戏脚本；用**同一份解包
目录 + 同一套插装 + 两个后端各跑一次**，对比同一剧情位置的运行数据，能最快锁定是语言/
标准库/宿主桥接的哪一处语义不同。用于 Ciallang 后端排查；TJS2 参考宿主可执行文件在
`out/macos/tjs2-current/bin/krkr2`，Ciallang 在 `out/macos/ciallang/bin/krkr2`。

1. 按上一节解包游戏目录（只改 `out/` 下的副本，不写原始游戏）。
2. 在副本的 `AfterStartup.tjs` 里加 Timer 自动化，避免人工点击误差：
   标题阶段调 `kag.process("custom.ks", "*tsel_game")` 进入 START 流程；剧情中
   `kag.conductor.status == kag.conductor.mWait` 时 `trigger("click")` 自动推进，
   并用 `global.dm("POS " + curStorage + ":" + curLine)` 记录进度。
3. 在两个后端都会执行的脚本位置加同样的 `global.dm(...)` 打点，打印函数名、入参和
   关键成员的类型+值（例如 `typeof _disp + ":" + _disp`）。注意 `KAGEnvImage` 自带
   同名 `dm()` 方法，类内裸 `dm(...)` 会被它拦截且默认静默，插装必须写 `global.dm(...)`。
4. Ciallang 侧可叠加诊断环境变量（见 `external/Ciallang/doc/faq.md`）：
   `CIAL_TRACE_MEMBER=名字列表`、`CIAL_TRACE_CALL=函数名`、
   `CIAL_DUMP_FUNC_SOURCE=xxx.tjs`；开启后原生异常会打印调用栈各帧局部变量，
   可直接看出“哪个变量是 void / 哪个成员读空”。
5. 让两个后端跑到同一剧情位置（用 `POS` 行对齐，不要按时间对齐），对同一段日志做
   `diff <(grep '关键字' a.log) <(grep '关键字' b.log)`；第一处数值/类型分叉就是候选差异。
6. 把分叉收敛成 `tests/tjs/` 下的最小自检用例（先确认 TJS2 语义），修 Ciallang 语言/
   标准库/桥接实现并补回归；不要用“游戏特例”或改游戏资源绕过。
   若两侧数据一致但 Ciallang 仍异常，再转向宿主事件、对象生命周期或图层时序。

本轮实例：同一 `[佐奈 ...]` 标签在 TJS2 日志为 `_disp=Integer:1`、setter 收到
`v=Integer:4/5`，Ciallang 为 `_disp=void`、setter 收到 `v=void`，由此收敛出
“类静态成员未沿基类链解析”；另一处 `getPropInfo` 缺名返回 void 被读成 Integer 1，
收敛出“隐式 void 返回漏补”。两处都先写成 `tests/tjs/` 用例再修实现。


### 不指定脚本/函数的最小差分抓取

不想逐函数插装时，只在 `AfterStartup.tjs` 里写一个通用 Timer 即可得到“按剧情行对齐”的
运行数据：每次 `kag.conductor.status == kag.conductor.mWait` 时先把
`kag.conductor.curStorage + ":" + curLine`、`kag.fore`/`kag.back` 的
`base/layers/messages` 参数，以及 `global.world_object.env` 的 `layers`/`characters`
（`disp/pose/dress/face/xpos/ypos/level`、`targetLayer.visible/opacity/left/top`）逐行
`global.dm("DUMP " + ...)` 到日志，然后才 `trigger("click")`；每隔若干行再用
`kag.lockSnapshot(); kag.snapshotLayer.saveLayerImage(path, "bmp"); kag.unlockSnapshot();`
保存一帧。两个后端跑同一份目录后，按 `DUMPLINE` 分组 diff 文本、按 `snap-l<行>.bmp`
做像素 diff，第一处不同就是候选差异，不需要知道任何函数名。

注意：`kag.snapshotLayer` 是转场用的快照层，可能保存的是转场开始时的画面而不是最终
合成画面（本轮曾在 Ciallang 侧长期看到标题层残留、TJS2 正常，而脚本可见的
`layers/messages/characters` 参数逐行完全一致）。出现这种“文本状态一致、快照图片差异大”
时，必须再用真实窗口截图（CUA / 宿主截图接口）或把当前 `fore.base` 复制到可保存图层后
复核，不能直接把 snapshotLayer 的差异当成最终画面差异。当前 macOS 桌面处于锁屏时
无法做真实窗口截图，这类复核要等解锁后再做。

## 执行轨迹差分（函数入口/返回、内置调用、条件分支）

状态/截图差分只能看到“结果不同”；要定位到“哪个函数第几次调用、参数值/返回值的类型和值、
哪个条件分支走向不同”，打开执行轨迹对拍：

- Ciallang：`CIAL_TRACE_EXEC=1`（`CIAL_TRACE_EXEC_LIMIT=N` 默认 20000 条事件，
  `CIAL_TRACE_EXEC_SOURCE=<源码名子串>` 只记录调用方在该源码里的事件）；
- TJS2：`TJS_TRACE_EXEC=1`（`TJS_TRACE_EXEC_LIMIT`、`TJS_TRACE_EXEC_SOURCE` 同名含义）。

两个后端都会把事件写到 stderr，单行格式：

```
[cial-exec] C <seq> <文件:行> n=<函数名> argc=<n> this=<接收者> args=[<类型(值)>, ...]
[cial-exec] R <seq> n=<函数名> v=<类型(值)>
[cial-exec] N <seq> <文件:行> argc=<n> args=[...]        # 内置/宿主函数调用前
[cial-exec] N <seq> r=<类型(值)>                         # 内置/宿主函数返回
[cial-exec] B <seq> <文件:行> taken=<0|1> cond=<判定值>
[tjs-exec] C/R/B ...                                      # 字段同上，TJS2 不区分 N（原生调用也记 C）
```

用统一工具对拍（会忽略函数名/接收者等引擎特有字段，把 Ciallang 的 N 事件归并成
C/R 以与 TJS2 对齐）：

```sh
python3 tools/game-smoke/diff_exec_trace.py cial.log tjs2.log          # 默认比较
python3 tools/game-smoke/diff_exec_trace.py --keep-names cial.log tjs2.log
```

输出前若干处分叉（事件序号、双方事件、上下文），退出码 0 表示归一化后一致、1 表示分叉、
2 表示输入没有轨迹事件。轨迹的“第几次调用”按事件序对齐，不需要人工指定脚本或函数。

为了可重复，建议用 `*_TRACE_EXEC_SOURCE` 把轨迹限制在一段确定性的脚本窗口内，例如
`out/game-smoke` 副本里 `AfterStartup.tjs` 末尾放一组纯函数/类调用，两个后端各跑一次：

```sh
CIAL_TRACE_EXEC=1 CIAL_TRACE_EXEC_SOURCE=afterstartup ./krkr2 ... --game <dir> 2> cial.log
TJS_TRACE_EXEC=1 TJS_TRACE_EXEC_SOURCE=afterstartup ./krkr2 ... --game <dir> 2> tjs.log
python3 tools/game-smoke/diff_exec_trace.py cial.log tjs.log
```

窗口开关：两个引擎都把 `global.__traceExecActive` 当作总开关——脚本在前后的剧情位置
`global.__traceExecActive = true/false`（或 `[eval exp="..."]`，注意 KAG 的 eval 标签返回值
在 TJS2 下可能报类型错），只在窗口内记录，避免启动/定时器噪声。Ciallang 另有
`CIAL_TRACE_EXEC_ALWAYS=1` 跳过脚本开关；TJS2 默认不读脚本开关（实验性
`TJS_TRACE_EXEC_GATE=1` 会读，但当前经 global PropGet 读取会破坏执行状态，勿用于正式对拍）。

当前覆盖范围与已知缺口：Ciallang 记录脚本函数（含方法/构造器）的 C/R、核心 VM 路径的
内置调用 N、`Test`/`CompareTest`/比较指令 + 条件跳转的 B；TJS2 记录经 `CallFunction*`
的调用与 `VM_JF/VM_JNF` 分支，原生函数在 TJS2 侧与脚本调用同样记为 C。尚未记录：
Ciallang 通过“类对象/`new` 回落路径”与宿主桥接（`CiallangRuntime.cpp` 的 HostObject）
的调用，因此首次对拍通常在构造器或宿主内置函数处出现“Ciallang 少一条事件”的分叉——
这是覆盖缺口而不是脚本语义差异，补上对应路径后再看第一条参数/参数类型分叉。

## 截图与像素

宿主截图应来自实际窗口或 SDL3 宿主截图接口；KAG `snapshotLayer` 只覆盖游戏合成层，
不能证明窗口边框、原生菜单/对话框或独立视频视口正常。
采集失败要保留失败记录，不能用旧图或模拟回调代替。

软件 ImageOps 自制场景使用正式 Layer 与插件：

```sh
python tools/game-smoke/imageops_repro.py /path/to/krkr2 out/game-smoke/imageops-01 --renderer software
```

检查缩放、模糊、仿射和透视结果、导出的图层及正常退出。
当前应用不注册旧 OpenGL 工厂。旧 Cocos 的 `--capture` / `--profiles` 组件探针和
`pointer_repro.py`、`text_repro.py`、`interaction_repro.py` 等旧宿主工具不用于当前验收；
历史代码和证据只用于追溯，不表示当前宿主仍支持旧测试协议。

## 结果与调试

通用测试先核对实际注册，再使用 `--output-on-failure --no-tests=error` 执行。
编译通过、单元测试通过、原生交互通过和商业游戏兼容是不同结论，分别记录。
崩溃调查保留匹配的 exe/PDB、异常码、栈、dump 和失败前操作顺序；旧 RVA 不直接用于新构建。
原始日志、图像及 dump 放在忽略的 `out/`，notes 保留必要摘要与定位信息。
物理高 DPI、IME 候选窗、手柄、Wayland、移动端生命周期和完整剧情需各自专项验收。
