Role: baseline=original-exe
Lifecycle: permanent
Platform: windows
Needs: Python、frida、Locale Emulator、游戏副本

# 原版 exe 的 Frida 探针

用 Frida 在原版商业 exe 上记录存储访问、并为后续里程碑提供按名覆盖能力。
基准永远是原版 exe（`SabbatOfTheWitch.exe`，KiriKiri Z core 1.2.0.3，32 位），
不是本仓库的 krkr2；krkr2 的行为只在对照时使用。

`Needs` 里的 Locale Emulator 只作为原始调查背景保留：本机实测（见「实测结论」）
这套整合版不需要转区即可运行，探针也不依赖 LE。

## 前置条件

| 项目 | 要求 | 说明 |
|---|---|---|
| Python | 3.10+，带 `frida`、`frida-tools` | `pip install frida frida-tools`（实测 17.30.2） |
| Node.js | 20+ | 只用于把 `src/*.ts` 编译成 `out/*.js` |
| 游戏副本 | `out/game-copy/`，含 `savedata/` | 原版目录只读；副本由 `robocopy /E` 复制 |
| 启动入口 | `サノバウィッチ.exe`（原版入口） | 见下方「入口」一节，不能直接 spawn 引擎 |
| 平台 | Windows，32 位目标 | Frida 会自动注入 ia32 agent |

## 目录

```
tools/reference-exe/frida/
  README.md           本文（日志格式只在这里定义一次）
  run.py              启动器：spawn 启动器 + 子进程门控 + JSONL 落盘 + 哈希比对
  shot.py             窗口截图（PrintWindow，无第三方依赖）
  package.json        TS 工具链（@types/frida-gum、esbuild、typescript）
  build.mjs           esbuild 打包 src/*.ts -> out/*.js
  src/lib.ts          导出解析、hook 注册、日志辅助
  src/krkr.ts         导出器捕获、ttstr 读写、存储名解析
  src/m0_locale.ts    M0a/M0L：区域、时区、字符转换
  src/m0_open.ts      M0b：CreateFileW/A/2 日志
  src/m1_storage.ts   M1：存储层日志
  src/m2_overlay.ts   M2：按名覆盖 + zz_ 通道
  src/eval_bridge.ts  E1–E5 的 eval 桥（RPC 路径，当前不稳定）
  src/probe_eval.ts   可用的求值入口：按 __CFG__.evalList 一次性跑完
  out/                构建产物 m0_locale.js / m0_open.js / ...（整个 out/ 不入库）
  overlay/            覆盖文件目录（内容不入库，目前只有 .gitignore）
```

`run.py --script` 的名字会先按 `frida/`、再按 `frida/out/` 解析，所以直接写
`--script probe_eval.js` 即可。

改 `src/*.ts` 后必须重新构建，否则 `run.py` 加载的还是 `out/` 里的旧产物：

```sh
cd tools/reference-exe/frida
npm install          # 首次
npx tsc --noEmit     # 类型检查，@types/frida-gum 会挡住 API 变更
node build.mjs       # 产出 m0_locale.js / m0_open.js
```

## 入口

`run.py` 不写死任何作品名，游戏由两个正交参数定位：

| 参数 | 含义 |
|---|---|
| `--game-dir DIR` | 存放 exe 的目录（省略时：`--cwd`，再省略则当前工作目录） |
| `--exe NAME\|PATH` | 入口 exe：相对 `--game-dir` 的名字（可省略 `.exe`），或绝对路径 |

省略 `--exe` 时自动选 `--game-dir` 下唯一的 `*.exe`；有多个候选时**报错并列出**
（不会猜）。副本规则不变：`--game-dir` 指向副本，原目录只读。

入口 exe 的选取是**逐作品不同**的，必须按实测决定，不能套用别的作品：

- 有的作品入口是启动器（如本仓库旧的 サノバウィッチ 记录：154 KB .NET 启动器带起引擎
  `SabbatOfTheWitch.exe`，直接 spawn 引擎会因 `startup.tjs` 字节非 CP932 而
  `Cannot convert given narrow string to wide string`）。这种要用
  `--exe <启动器> --child-gating --gate <引擎名>`。
- 有的作品（含 NEKOPARA vol.1）没有独立启动器，`--game-dir` 里唯一 exe 就是引擎本体，
  直接给 `--game-dir` 即可，不需要 `--child-gating`。

## 步骤

```sh
# 通用：只给游戏目录，自动认出唯一 exe，记录文件打开（不改行为）
python tools/reference-exe/frida/run.py \
  --game-dir <GAME_ROOT> \
  --script m0_locale.js --script m0_open.js \
  --cfg '{"fake":false}' \
  --out out/m0_open.jsonl --duration 24

# 入口是启动器、需要门控子进程时（示例：引擎名由 --gate 给出）
python tools/reference-exe/frida/run.py \
  --game-dir <GAME_ROOT> --exe <LAUNCHER>.exe \
  --child-gating --gate <ENGINE_NAME> \
  --script m0_locale.js --script m0_open.js \
  --out out/m0_open.jsonl --duration 24

# 运行中截图（游戏窗口建出来后）
python tools/reference-exe/frida/shot.py --pid <engine-pid> --class TVPMainWindow --out out/title.png
```

`run.py` 会：hash 副本 → spawn 入口 exe → （启用门控时）门控住引擎子进程并在
resume 前装载脚本 → 轮询窗口 → 结束后再 hash 并比对（`savedata/` 下的变化是引擎
正常写入，其他路径的变化会报警）。

常用参数：`--no-hash`（跳过整棵树哈希，迭代时用）、`--no-kill`（结束后保留进程）、`--wait-for <文本>`（事件流出现该文本即停，配合 `--duration` 当上限）、
`--cfg '{"fake":true}'`（打开区域伪造）、`--attach <pid|name>`（B 方案：附加已运行进程）。

## 同时抓帧与执行 TJS

`--gdi`（走窗口 BitBlt/PrintWindow 抓帧）与 `--script` 曾经互斥，不能在同一进程里边抓帧
边执行 TJS。现在**可以同时用**：

```sh
python tools/reference-exe/frida/run.py \
  --game-dir <GAME_ROOT> \
  --script m1_storage.js --gdi \
  --duration 40 --shot-after 18 --shot-every 4 --shot-count 3 \
  --shot-dir out/shots --out out/gdi_script.jsonl
```

实现方式：带 `--script` 时 `--gdi` 不再用 `subprocess.Popen` 起游戏，而是
`device.spawn()` 起**挂起**进程 → 注入 agents → `device.resume()`。这个顺序是必需的：
档案打开的 hook 必须在引擎碰第一个 storage 之前就位，attach-after-launch 已经太晚。
不带 `--script` 时 `--gdi` 仍走原来的零注入路径。

`--eval` 在 `--gdi` 下同样可用（它依赖 `--script` 携带 `eval_bridge`）：表达式由 agent 按
`__CFG__.evalDelayMs` 自行排队执行，结果落成 `t: "eval_result"` 事件，与 `--gdi` 的
`shot` 事件在同一个 JSONL 里。

## 日志格式（JSONL）

UTF-8，一行一个事件，首字段是自增序号：

```json
{"n": 1, "t": "file_open", "name": "data.xp3", "raw_hex": "6400610074006100..."}
```

| 字段 | 含义 |
|---|---|
| `n` | 序号，由 `run.py` 统一分配，跨脚本连续 |
| `t` | 事件类型 |
| `name` | 存储名/路径（能解出文本时） |
| `raw_hex` | 原始字节的十六进制；UTF-16 路径是逐字符小端拼接，便于还原乱码 |
| 其他 | 各类型自己的字段，见下 |

事件类型：

| `t` | 来源 | 附加字段 |
|---|---|---|
| `file_open` | `m0_open.js` | `api`、`ok`、`access`、`share`、`display`、`handle`、`from` |
| `storage_open` | M1 | `api`、`from` |
| `overlay_hit` / `overlay_miss` | M2 | `local`、`orig` |
| `locale` | `m0_locale.js` | `api`、`call`、`ret`、`forced`、`from` |
| `window` | `run.py` | `pid`、`hwnd`、`class`、`title`、`visible` |
| `message_box` / `debug_string` / `exit_process` | `m0_locale.js` | `text`、`caption`、`code` |

## 运行卫生（R0）

每次运行前把 `out/snapshot/savedata/` 镜像回游戏副本的 `savedata/`，退出时先给
`TVPMainWindow` 发 `WM_CLOSE` 并等待，超时才 `device.kill`；`Kirikiri*.dmp`、
`hwexcept.log` 不参与哈希比对。干净状态下连跑 5 次，
`first.ks → version.ks → macro.ks → custom.ks` **5/5 全部稳定出现** ——
此前"有时不请求自定义脚本"的随机性来自 `savedata/` 里的 `datasc.ksd`/`datasu.ksd`/
`savecheck` 状态，不是注入本身。

```sh
python tools/reference-exe/frida/run.py --exe out/game-copy/サノバウィッチ.exe \
  --child-gating --gate SabbatOfTheWitch --script m2_overlay.js \
  --overlay out/overlay-empty --snapshot out/snapshot/savedata \
  --close-graceful 8 --out out/run.jsonl --duration 25
```

## eval 桥（E0–E1）

E0：导出表里与执行相关的键（`base/win32/FuncStubs.cpp` 解压后共 653 条）：

| 键 | tp_stub 依据 |
|---|---|
| `void ::TVPExecuteExpression(const ttstr &,tTJSVariant *)` | `tp_stub.h` 同名同签名的内联函数，实参 `(const ttstr &content, tTJSVariant *result = NULL)` |
| `void ::TVPExecuteExpression(const ttstr &,iTJSDispatch2 *,tTJSVariant *)` | 同上带 context 的重载 |
| `void ::TVPExecuteExpression(const ttstr &,const ttstr &,tjs_int,tTJSVariant *)` | 带名字/行号的重载 |
| `void ::TVPExecuteScript(...)`（4 个重载）、`void ::TVPExecuteStorage(...)`、`void ::TVPExecuteBytecode(...)` | 同上；`TVPExecuteStorage` 用于执行整个存储 |

`tTJSVariant_S` 布局（`tjs2/tjsVariant.h`）：
`union { tTJSVariantClosure_S Object; tTVInteger Integer; tTVReal Real; tTJSVariantString *String; tTJSVariantOctet *Octet; }`（8 字节）
+ `tTJSVariantType vt` → x86 上 `vt` 位于 offset 8。枚举顺序
`tvtVoid, tvtObject, tvtString, tvtOctet, tvtInteger, tvtReal`（0–5）。
`ttstr` = `tTJSString_S { tTJSVariantString *Ptr; }`，一个指针；
`tTJSVariantString` = `{ tjs_int RefCount; tjs_char *LongString; tjs_char ShortString[22]; }`。

E1 现状（**已解阻**）：根因是此前手工构造的 `tTJSVariantString` 少填了字段。

`tjs2/tjsVariantString.h` 的完整布局（`#pragma pack(push, 4)`，x86）：

| 偏移 | 大小 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | `tjs_int RefCount` | 注释为 "reference count - 1" |
| 4 | 4 | `tjs_char *LongString` | 长度 > 21 时指向堆缓冲，否则为 NULL |
| 8 | 44 | `tjs_char ShortString[22]` | `TJS_VS_SHORT_LEN = 21`，+1 为终止符 |
| 52 | 4 | `tjs_int Length` | **字符串长度** |
| 56 | 4 | `tjs_uint32 HeapFlag` | 堆/缓冲标志 |
| 60 | 4 | `tjs_uint32 Hint` | 哈希提示 |
| — | 64 | 总大小 | |

与 E0 里写的三字段版本（`RefCount` / `LongString` / `ShortString[22]`）相比，
**少了 `Length`(52)、`HeapFlag`(56)、`Hint`(60)**，总大小也从“32 字节手填”变成 64 字节。
缺 `Length` 时引擎把字符串当作空串 —— 这就是之前 `TVPIsExistentStorage` 恒为 0、
`TVPExecuteExpression` 抛 `system error` 的原因。

导出表里有字符串分配器，不必手填布局：

| 键 | 用途 |
|---|---|
| `tTJSVariantString * ::TJSAllocVariantString(const tjs_char *)` | 由 UTF-16 缓冲构造（E1 采用） |
| `tTJSVariantString * ::TJSAllocVariantStringBuffer(tjs_uint)` | 预留缓冲 |
| `void ::TJSDeallocVariantOctet(...)` / `::TJSVS_malloc` / `::TJSVS_realloc` | 分配相关 |
| `tjs_char * tTJSString::AllocBuffer(tjs_uint)`、`::AppendBuffer` | tTJSString 层缓冲 |

E1 验收结果（`out/e1.jsonl`，主线程 pump 内调用，字符串全部由
`TJSAllocVariantString` 构造）：

| 验收 | 输入 | 结果 |
|---|---|---|
| A1 | `TVPIsExistentStorage("first.ks")` | **1** |
| A1b | `TVPIsExistentStorage("custom.ks")` | **1** |
| A1c | `TVPIsExistentStorage("sabbat.xmoe")` | 0（它不在存储命名空间里，符合预期） |
| A2 | `TVPIsExistentStorage("no_such_zzz_file")` | **0** |
| B1 | `TVPNormalizeStorageName("first.ks")` | `archive://data.xp3/first.ks` |
| B2 | `TVPNormalizeStorageName("archive://data.xp3/first.ks")` | `archive://data.xp3/first.ks`（幂等） |
| C1 | `TVPExecuteExpression("1")` | `vt=integer value=1` |
| C2 | `TVPExecuteExpression("'abc'")` | `vt=string value=abc` |
| C3 | `TVPExecuteExpression("1+1")` | `vt=integer value=2` |
| C4 | try/catch 包住的抛错表达式 | **仍抛 `system error`**（留给 E2） |

E2 现状（**两种包装方案都失败，已按规则停下**）：

- 写法 1：`(function(){ try { return (EXPR); } catch(e) { return 'ERR:' + e.message; } })()`
  → 连 `1+1` 都返回 `vt=0`（void），说明这套 TJS 里"函数表达式立即调用"不产生返回值；
  一旦出现真正抛错的表达式，后续所有调用都变成 `system error`。
- 写法 2：语句模式 `try { global.__zz_eval_result = (EXPR); } catch(e) { global.__zz_eval_result = 'ERR:' + e.message; }`
  经 `TVPExecuteScript` 执行、再用 `TVPExecuteExpression("global.__zz_eval_result")` 读回
  → 第一个表达式就 `system error`，随后出现 `access violation accessing 0x1 / 0xffffffff`，
  引擎状态被破坏。
- 第三次对照（纯 `expr` 模式、不触发错误）：RPC 直接卡死 —— python 阻塞、游戏进程仍存活，
  说明 **eval 调用没有超时保护**，一旦引擎卡住会把主线程和桥一起挂住。

推断：异常穿过 Frida 的 native 调用边界会破坏引擎状态（或至少破坏后续调用），
IIFE 在这套 TJS 中不能用来取值。继续之前需要"一个表达式一个干净进程"或带看门狗的设计。

调试器调查（x32dbg，本轮未得出结论）：

- x32dbg 可执行文件在 `D:\cpp_tool\x64dbg\release\x32\x32dbg.exe`，MCP 插件
  （`x64dbg-MCP-Server.dp32`，127.0.0.1:9095）随 GUI 启动；未启动时 MCP 报 `fetch failed`。
- 附加到原版引擎后确认 `TVPExecuteExpression` 位于 `模块基址 + 0x1DE60`
  （该次基址 0xA50000 → 0xA6DE60，字节 `55 8B EC FF 75 0C 8B 4D 08 33 D2 E8 20 A3 FE FF`
  与 Frida 侧 `bytes_execexpr` 完全一致）。
- 用 `AllocateMemory` + 手工填 `tTJSVariantString`（按上面 6 字段布局）构造 ttstr 后手工调用：
  第一次因指针字节写错（把 `0x08F90080` 写成 `0x8F900080`）在 `0xC1578C` 触发
  `mov eax,[ecx]` 访问违例；修正指针后，调试器反复停在
  `uiautomationcore/igc32/inputhost/windowmanagementapi` 的 TLS 回调断点上，
  手工调用的结果未能观察到，会话状态也乱了，已 `StopDebug` 结束。
- 结论：**"抛异常后 TJS 上下文能否恢复"这个问题尚未回答**。要继续需要在新的会话里
  先禁用这些 TLS 回调断点、并只在主线程（线程 #0，`user32` 消息泵）上做手工调用。

调试器手工调用（第二轮，x32dbg 直接调用 `TVPExecuteExpression`）：

- 做法：`AllocateMemory` 256 字节，按六字段布局手写两个 `tTJSVariantString`
  （`"1"`、`"null.foo"`）、两个 ttstr、一个 64 字节 variant 缓冲；把
  `[返回地址][arg1=ttstr][arg2=variant]` 压到当前线程栈上，改 ESP/EIP 调用。
- **成功的一次**：`"1"` → variant 为 `01 00 00 00 00 00 00 00`，`vt=4`（tvtInteger），
  且 `RefCount` 由 `0x10000000` 变成 `0x10000001` —— 引擎确实 AddRef 了我们的字符串，
  说明手工布局被接受。
- 失败模式：返回地址指向自己分配的 scratch 页时，会一直执行到页尾触发
  `0xC0000005 @ 0x1991000`；改成"返回到线程原 EIP"后栈是平衡的，但同一会话里
  再调一次会在 TJS 内部 `0xC15F18 mov [ecx+20],eax` 访问违例。
- 另一个障碍：x32dbg 每次 `run` 都会被其它线程的 DLL/TLS 回调**系统断点**抢先停下
  （`ListBreakpoints` 里看不到这些），注入到非当前线程（如主线程 #0）的 EIP
  迟迟得不到调度；`SwitchThread` 也不影响 `StepInto` 的目标。
- 因此实践结论（推断）：**一次会话一次 eval 是可靠的，连续多次不安全**；
  这支持"每个表达式一个干净进程"的做法，而不是在同一个进程里跑完整套用例。



使用约束（写进契约）：

- **不要 eval 可能不返回的表达式**（死循环、阻塞等待）；`run.py` 的 `--eval*` 没有超时，
  卡住只能杀进程。
- `run.py --eval-max-len`（默认 2000）限制单条表达式长度，超长直接判错、不送进引擎。
- 求值只在主线程 pump 内进行（`GetMessageW`/`PeekMessageW` 钩子），RPC 只负责入队。



## E3：真实数据读取

**可用的执行方式**：`probe_eval.js` 那种"agent 内一次性跑完整个列表、不经 RPC"的模式是
唯一稳定的；`eval_bridge.js` 的入队/RPC 路径会在第二条表达式上挂死或抛 `system error`
（同样表达式在 probe 里完全正常，两边代码路径几乎一致，尚未定位差异）。
表达式列表通过 `run.py --eval ...` 写进 `__CFG__.evalList`，从 7 秒后首次消息泵入口执行。

### 晚执行批次（`--eval-late`）：检查点锚点要用它

`evalList` 是**一次性、早执行**批次——armed 后第一次消息泵入口就全部跑完，之后不再触发。
把"要推进 90~200 秒才成立"的表达式放进去，读到的必然是场景之前的状态。

`--eval-late` 走**独立批次 + 独立定时器**，仍在消息泵线程执行（不能从 timer 线程直接调
`TVPExecuteExpression`）：

```sh
--eval 'kag.process("start.ks","*start")' \
--eval-late 'world_object.player.cur' --eval-late 'world_object.player.curLine' \
--eval-late-delay 101
```

- `--eval` → `__CFG__.evalList` / `evalDelayMs`（`--eval-delay` 现在真的生效了，早前被硬编码 7000ms 盖掉）；
- `--eval-late` → `__CFG__.evalLateList` / `evalLateDelayMs`（0 = 不启用）；
- 事件里用 `phase` 区分：`early` / `late`；另发 `probe_late_armed`（带 `delayMs`）。

**硬前置：挂 `r1_surface.js` 时必须同时给 `--cfg '{"quietProps":true}'`。**
属性访问的 `prop_get`/`prop_set` 单轮可达 49.9 万条，逐条 emit 会把 JS 线程饿死，
`setTimeout` 根本跑不动，`probe_late_armed` 直接不出现（实测 `full1` 即此失败）。
`quietProps` 只影响这两类事件是否落盘，不影响调用面/PSB 采集。

**推进行进速度随钩子而变**：同样到 `player.cur=362`，只挂 `probe_eval.js` 需 223 次点击，
挂 `m1_storage.js` 后需 **226** 次（`223→312`、`226→362`、`230→379`、`255→402`、`270→416`）。
换配置必须重新标定，不要套用前一组点数。


读到的值（干净存档、标题画面，`out/e3_sf.jsonl` / `out/e3_layers.jsonl`）：

| 表达式 | 结果 |
|---|---|
| `typeof sf` | string `Object` |
| `sf.showdate` | integer 1 |
| `sf.escapeMode` | integer 0 |
| `sf.first_initialized` | integer 1 |
| `sf.frameanimation` | void |
| `kag.current.visible` | integer 0 |
| `kag.current.left` / `top` | integer 256 / 520 |
| `kag.current.width` / `height` | integer 768 / 168 |
| `kag.fore.layers.count` | **失败**（`system error`） |
| `kag.current.storage` | **失败**（`system error`） |

等价 JSON（把失败项标注为 null）：

```json
{"sf":{"showdate":1,"escapeMode":0,"first_initialized":1,"frameanimation":null},
 "current":{"visible":0,"left":256,"top":520,"width":768,"height":168},
 "unavailable":["kag.fore.layers.count","kag.current.storage"]}
```

`kag.fore.layers` 与 `kag.current.storage` 在标题画面不可用（前者是消息层内部的图层数组，
后者是当前层的存储名），两者都会让求值抛异常——由于异常会破坏后续调用，读它们必须放在
列表最后，或者单独起一次进程。

### 插件方法级 I/O（注册面 + 调用面）

特征码扫描没有做：导出表里有更可靠的锚点，插件注册原生类必须经过引擎的三个导出：

| 导出 | 提供的信息 |
|---|---|
| `TJSCreateNativeClassForPlugin(const ttstr&, tTJSCreateNativeInstance)` | 类名、实例工厂 |
| `TJSCreateNativeClassMethod(tTJSNativeClassMethodCallback)` | 方法回调地址（即插件侧 C++ 函数） |
| `TJSNativeClassRegisterNCM(cls, member, method, class, type, flags)` | 方法名、所属类名、成员类型 |

回调签名（`TJS_INTF_METHOD` = `__cdecl`）：
`tjs_error (tTJSVariant *result, tjs_int numparams, tTJSVariant **param, iTJSDispatch2 *objthis)`——
参数个数与每个参数的变体类型（`vt`）都能直接读到，不需要猜 C++ ABI。

`m3_plugin.js` 的实测（原版，25 秒启动到标题）：

```
plugin_class   40 个类
plugin_method 691 个方法
plugin_call   495 次调用（另有 495 条返回码）
```

注册面（方法数前 12 的类）：

| 类 | 方法数 |
|---|---|
| Player | 94 |
| WIN32Dialog | 81 |
| EmotePlayer | 71 |
| TextRenderBase | 51 |
| MenuItem | 46 |
| LayerGetter | 31 |
| KAGParser | 28 |
| LayerSetter | 21 |
| AlphaMovie | 21 |
| RectF / Path / Matrix | 20 / 19 / 17 |

调用面（参数个数分布）：1 参 364 次、0 参 78、2 参 35、3 参 11、4 参 6、5 参 1。
参数类型组合以 `object`(vt=1) 为主（319 次），其次 `object,int`（9）、`string,int`（8）。

**方法名已接上**：`iTJSDispatch2` 的 vtable 是 `[0]AddRef [1]Release [2]FuncCall`，
在类对象与方法对象的 `FuncCall`（vtable[2]）下钩即可拿到
`FuncCall(flag, membername, hint, result, numparams, param, objthis)` 里的成员名与参数。
注意 `this` 占 args[0]，所以成员名是 `args[2]`、`numparams` 是 `args[5]`、
参数数组是 `args[6]`、`objthis` 是 `args[7]`（踩过两次：先挂成 vtable[0]，
再按少算一位读参数，都会得到乱码）。

实测（原版启动到标题）：`dispatch_call` 3985 次，其中 1201 次带成员名：

| 成员 | 次数 |
|---|---|
| Dictionary | 434 |
| Array | 428 |
| getTickCount | 180 |
| execStorage | 111 |
| isExistentStorage | 18 |
| link | 15 |
| getPlacedPath | 5 |

样例：`link(params=1, vts=[2])`、`isExistentStorage(params=1, vts=[2])`、
`getTickCount(params=0)`、`execStorage(params=1, vts=[2])`。

**剩余缺口**：候选侧还没有同名探针。krkr2 的 `iTJSDispatch2` 实现、ncbind 分派都在
仓库内（`cpp/core/plugin`、`cpp/core/tjs2`），加一个同样的 `KRKR2_TRACE_DISPATCH`
即可产出可比 JSONL，然后用与 `tjsdiff.py` 相同的思路比对
（成员名 + 参数个数 + 参数 vt 序列）。
### 分派调用对比（当前口径）

候选侧探针：`KRKR2_TRACE_DISPATCH=<文件>` 时，在 `tTJSCustomObject::FuncCall`
（`cpp/core/tjs2/tjsObject.cpp`，成员名非空的路径）写出
`{"t":"dispatch_call","member":...,"numparams":N,"vts":[...]}`。

同一份游戏（sabbat-extract-1，headless 120 帧）两侧实测：

| | 不同成员数 | 带名调用数 |
|---|---|---|
| 原版（钩已知类/方法对象的 FuncCall） | 14 | 1201 |
| krkr2（钩核心 custom-object 分派） | 905 | 46214 |

- **原版的 14 个成员全部出现在候选侧**（交集 14，只缺 0）：
  `Dictionary`、`Array`、`getTickCount`、`execStorage`、`isExistentStorage`、
  `link`、`getPlacedPath`、`getArgument`、`AsyncTrigger`、`createAppLock`、
  `evalStorage`、`RegExp`、`setDefaultAheads`、`Timer`。
- 候选侧多出 891 个成员，是因为探针埋点位置不同：krkr2 挂在核心对象分派上，
  能看到全部成员调用；原版只挂了我们已知的类对象/方法对象，覆盖面窄得多。

**已按"注册面方法名"收窄（`dispatchdiff.py`）**：

- 顺手修了两个问题：方法对象里回调指针在 **+12**（`vtable(0) + ?(4) + 计数(8) + Proc(12)`，
  用 `CSVParser.finalize=0x745be100`、`init=0x745b6ce0` 两个样本核对）；
  `plugin_call` 与 `dispatch_call` 原来共用一个计数器，3985 次分派把配额吃光，
  导致插件调用只剩 15 条——拆成两个计数器后恢复。
- 实测：注册面 486 个方法；原版 304 次带名调用（11 个方法）；候选命中插件方法名
  4722 次（32 个方法）。
- **缺口只有一个**：`callLabel`——原版调用过 1 次，候选侧从未调用。

`callLabel` 的追查（暂未定性为缺陷）：它是 KAG conductor 的方法
（`data/system/MainWindow.tjs:5874` 的 `conductor.callLabel(label)`，原版出现在
`loadScenario` 之后）。候选侧用 RPC 推进到更远处再抓：

| 候选推进方式 | 帧数 | loadScenario | goToLabel | callLabel |
|---|---|---|---|---|
| 只 step | 120 | 有 | 无 | 0 |
| 3 次点击 | 540 | 有 | 无 | 0 |
| 4 次回车/空格 | 660 | 20 | 2 | 0 |

候选确实在推进（画面从 ATTENTION 变成 YuzuSoft logo），也能调到 `loadScenario`、
`goToLabel`，但始终没有 `callLabel`。

**两侧驱动到同一画面后重比**（`run.py --keys "12:13,16:13,20:13,24:13,28:13"`
与 `rpc.py` 的 `key`/`step` 用同一节奏按回车）：

| | 带名插件调用 | 覆盖方法数 | callLabel |
|---|---|---|---|
| 原版（40s，按 5 次回车） | 1506 | 13 | 1 |
| krkr2（780 帧，按 5 次回车） | 26811 | 44 | **0** |

两侧都已推进到标题附近，候选甚至覆盖了更多方法（`storeAutoLabel`、`onConductorLabel`、
`checkSkipToLabel` 等），**仍然没有 `callLabel`**。方法本身在候选里是存在的
（`cpp/core/kag/KAGParserEx.cpp`），所以这不是"没实现"，而是这条流程没有被走到。

定位线索：原版的调用点是 `data/system/MainWindow.tjs:5874` 的
`conductor.callLabel(label); // 実行開始`，即"开始执行场景"。下一步应查该函数在
两侧的触发条件差异（按钮/快捷键路径）。

```sh
python tools/reference-exe/frida/dispatchdiff.py \
  --original out/plugin_io_orig.jsonl --candidate out/dispatch_cand.jsonl \
  --out out/dispatch_diff.json
```
## 插件 I/O 差分

插件 DLL 只导出 `V2Link` / `V2Unlink`（别名 `_V2Link@4` / `_V2Unlink@0`），方法级调用
走插件内部的 ncbind 分派，没有可按名钩的导出。第一版因此先比**加载面**：

- 原版：`m1_storage.js` 的 `v2link_hook` 事件（每个插件加载时 `V2Link` 被调用）
- 候选：krkr2 日志里的 `Loading Plugin: <name> Success|Failed`

```sh
python tools/reference-exe/frida/plugindiff.py \
  --original out/l1_original.jsonl --candidate-log out/rpc-engine.err \
  --out out/plugin_diff.json
```

结果（当前口径）：

```
loaded_both=14  only_original=2  only_candidate=8
only original : k2compat.dll, menu.dll
only candidate: addfont.dll, csvparser.dll, fstat.dll, kztouch.dll,
                layerexbtoa.dll, layereximage.dll, layerexraster.dll, scriptsex.dll
REGRESSION（候选加载失败、原版正常）:
  alphamovie.dll, extnagano.dll, extrans.dll, packinone.dll, wuopus.dll, wuvorbis.dll
```

`only_candidate` 里多数是 krkr2 的内建插件（编译进 exe），不算差异；真正的缺口是
6 个 REGRESSION：视频（AlphaMovie）、文字渲染扩展（extrans/extNagano）、
音频解码（wuopus/wuvorbis）、归档打包（PackinOne）——其中 PackinOne 与音频解码
直接影响游戏内容能否读出来/播出来。

方法级参数对比的前提：两侧都能在 ncbind 分派处取到 `tTJSVariant` 参数。候选侧在
仓库内（`cpp/core/plugin`）可直接加钩子；原版侧需要按特征码在插件 DLL 内定位
ncbind 的 `FuncCall`，或改从 TJS 侧驱动同一方法并比较返回值（无需 C++ ABI）。
## TJS 函数 I/O 差分

同一个表达式语料在两侧求值：原版用 `probe_eval.js`（主线程 `TVPExecuteExpression`，
结果按 `tTJSVariant` 的 `vt` 解码），候选用 krkr2 headless RPC 的 `eval` 方法。

```sh
# 候选：一次会话跑完整份语料
python tools/reference-exe/frida/rpc.py --game out/sabbat-extract-1 \
  --eval-file tools/reference-exe/cases/tjs_expr_core.json \
  --eval-out out/tjs_candidate.jsonl --frames 120

# 原版：probe_eval 一次性跑完（--eval 逐条传）
python tools/reference-exe/frida/run.py --exe out/game-copy/サノバウィッチ.exe \
  --child-gating --gate SabbatOfTheWitch --script probe_eval.js \
  --overlay out/overlay-empty --snapshot out/snapshot/savedata \
  --out out/tjs_original.jsonl --duration 20 --no-hash \
  --eval "1+1" --eval "'abc'" ...

# 比对
python tools/reference-exe/frida/tjsdiff.py --original out/tjs_original.jsonl \
  --candidate out/tjs_candidate.jsonl --out out/tjs_diff.json
```

语料见 [tjs_expr_core.json](../cases/tjs_expr_core.json)：30 条，覆盖类型转换、
void 运算与比较、数组/字符串越界、比较运算符的类型提升。

结果：**compared=30, differences=0, transport_only=2**。
两条 transport-only 是 `1/0` 和 `0/0`——JSON 传不了 `Inf`/`NaN`（原版侧 Frida 的
`send` 把它变成 null，krkr2 侧 JSON 也一样）。用字符串形式复核过，两边语义一致：

| 表达式 | 原版 | krkr2 |
|---|---|---|
| `'' + (1/0)` | `+Infinity` | `+Infinity` |
| `'' + (0/0)` | `NaN` | `NaN` |
| `(1/0) > 0` | 1 | 1 |
| `(0/0) == (0/0)` | 0 | 0 |

结论：TJS 层语义在这 30 条上完全一致；要覆盖非有限数需要把通道改成字符串或原始位模式。
## 画面差分（原版 D3D9 后备缓冲 vs krkr2 headless 帧）

原版不能用屏幕截图：窗口被 Windows 按 120% DPI 放大到 1536×864，且 DWM 会重采样。
改为在进程内直接读引擎的后备缓冲：

1. `LoadLibrary` 返回时立刻钩 `d3d9!Direct3DCreate9/9Ex`（设备创建早于轮询）；
2. `IDirect3D9::CreateDevice`（vtable 16）拿设备；`CreateDeviceEx`（20）也挂上；
3. `IDirect3DDevice9::Present`（17）计数；静态画面下引擎不再 Present，所以**改用定时器**
   直接在 `grabAfterMs` 之后读一次后备缓冲；
4. 默认后备缓冲不可锁 → `CreateOffscreenPlainSurface`(SYSTEMMEM, 用后备缓冲的实际 Format)
   → `GetRenderTargetData` → `LockRect(D3DLOCK_READONLY)`，把 BGRA 交给宿主写成 BMP。

krkr2 侧用 headless RPC（`--rpc=stdio`）：`step N` → `screenshot path=...` 得到 1280×720 帧。

对比（`imgdiff.py`，原版 1920×1080 用 box 均值缩到 1280×720）：

| 容差 | 差异像素 | 最大通道差 |
|---|---|---|
| 0 | 96.36% | 99 |
| 8 | 4.28% | 99 |
| 16 | 3.21% | 99 |
| 32 | **1.62%** | 99 |

热力图（`out/imgdiff_box32.png`）显示差异**全部落在文字的笔画边缘**，背景与布局完全一致——
这是字体栅格化差异，不是布局或渲染错误。

结论：图像差分链路成立。严格到"容差 0 全等"需要两侧同分辨率、同字体栅格化，
当前口径（1.6% 边缘差异）已经能区分"布局/资源错"和"字体差异"。
## L1 差分（原版 vs 自制运行时）

目标：把原版引擎的**存储访问序**当作 oracle，与自制运行时的同一层轨迹比对。
只比 `storage_open`，不比像素/时序，所以不需要点击、不需要固定随机种子。

- 用例规则：[l1_startup.json](../cases/l1_startup.json)（事件名、前缀剥离、去重、顺序要求）
- 差分脚本：[diff.py](diff.py)（`--original` / `--candidate` / `--case` / `--out`，
  退出码 0=一致、1=有差异、2=输入不可用）
- 原版侧取数：`--script m1_storage.js`（`TVPCreateIStream` / `TVPCreateTextStreamForRead`）
- 自制运行时侧：按同一 schema 输出 `{"t":"storage_open","name":"..."}` 即可，不需要改本目录代码

```sh
# 1) 取原版轨迹（干净存档）
python tools/reference-exe/frida/run.py --exe out/game-copy/サノバウィッチ.exe \
  --child-gating --gate SabbatOfTheWitch --script m1_storage.js \
  --overlay out/overlay-empty --snapshot out/snapshot/savedata \
  --close-graceful 6 --out out/l1_original.jsonl --duration 22

# 2) 自制运行时跑同一段，输出同 schema 的 JSONL，然后比
python tools/reference-exe/frida/diff.py \
  --case tools/reference-exe/cases/l1_startup.json \
  --original out/l1_original.jsonl --candidate out/l1_candidate.jsonl \
  --out out/l1_diff.json
```

归一化：剥掉游戏目录前缀（原版输出 `file://./d/.../game-copy/` 形式）、小写、
连续重复折叠（原版每个打开会经插件壳和实现各记一次）。

**实测（本轮）**：

- 两次独立运行原版 → 归一化后各 **251 条、逐条一致**（`out/l1_diff_runs.json`）；
  说明启动阶段的存储序本身是确定性的，噪声不在这里。
- 把候选里一处 `custom.ks` 改成 `custom2.ks` → diff 精确报出
  `#243 original='custom.ks' candidate='custom2.ks'`，退出码 1。

**候选侧（krkr2）首次实跑**：

构建（Windows Debug，Ninja）：

```sh
cmake --preset "windows-debug"        # 19.7 分钟（vcpkg 现编 ffmpeg）
cmake --build out/windows/debug --target krkr2
```

运行：

```sh
KRKR2_TRACE_STORAGE=<abs>/out/l1_candidate.jsonl \
  out/windows/debug/bin/krkr2/krkr2.exe --game out/game-copy --headless --frames 600 --seed 1
```

结果：轨迹开关本身**工作正常**（写出 6 行，含 `data.xp3`、`data.xp3>startup.tjs`），
但引擎在读完 `startup.tjs` 后以 `startup failed: corrupted execution file` 退出
（exit 0xC0000005）。原因是这款商业作品把归档里的**第一个文件（startup.tjs）做了
私有加密**（文件首行标记 `//!XP3FIRSTFILE!`，原版靠 exe 内置逻辑解密），krkr2 的
XP3 归档层没有这套处理，于是把密文当脚本编译 → 失败。

结论：L1 的取数、归一化、比对链路在**原版侧**已完整验证；候选侧要参与同一份
差分，前提是 krkr2 能解这条 `//!XP3FIRSTFILE!`，或者换一款没有首文件加密的作品
做基准。这不是 trace 的问题，而是引擎兼容性缺口。

### 改用 loose 工程后的第一次真差分

候选侧改跑已解包的 `../../../games-local/sabbat`（无 `//!XP3FIRSTFILE!` 加密），
krkr2 在 headless 下正常启动到标题（exit 0，`out/krkr2_loose2.out`）。

观察边界对齐：原版探针钩的是 `TVPCreateIStream` / `TVPCreateTextStreamForRead`
的**导出壳**，只能看到插件发起的打开；因此把 krkr2 的打点也从 `TVPCreateStream`
挪到这两个入口（`cpp/core/base/impl/StorageImpl.cpp`、`cpp/core/base/TextStream.cpp`）。

归一化（`cases/l1_startup.json`）：剥 `archive://data.xp3/`、两边各自的项目目录前缀，
小写、连续重复折叠，丢弃 `*.xp3>`（归档索引枚举）与 `.tjs`（引擎内部脚本加载，
原版侧探针看不到，属观察盲区）。

第一次结果（`out/l1_diff_extract.json`，候选用 `out/sabbat-extract-1`）：原版 24 条、
候选 39 条。按"共同域"拆开看更清楚：

- **共同域 14 条，顺序与原版完全一致**：`quickmenu.csv/.func` → `main/autoskipmark.asd`
  → `chapter.csv/.func` → `progress.csv/.func` → 再次 `chapter.csv/.func` → `first.ks`
  → `version.ks` → `macro.ks` → `custom.ks` → `select.csv`。
- **只有原版有（10 条）**：8 个内嵌字体 `sysscn/*.ttf|*.otf`，以及
  `touchuibar.csv/.func`——krkr2 在这个边界上没有请求它们（要么走了别的加载路径，
  要么没有加载）。
- **只有候选有（20+ 条）**：`systrans.ini`、`sysse.ini`、`mtl_notice.txt`、
  `*.license.txt`、`imagedressmap.txt`、`imagenamemap.csv`、`imagediffmap.csv`、
  `facezoom.csv`、`charlist.csv`、`charvoice.csv`、`title.ks/.csv/.func`、
  `main/currev.ini`、`bgimage/base.stage`、以及 `savedata/*`。
- **读写分流也没能消掉剩下的差异**：轨迹现在带 `"write"` 标志（`TJS_BS_READ=0`），
  用例只要读打开。原版 24 条 vs 候选 37 条，`savedata/*` 仍在候选侧——因为它们是
  **读**（存档存在性检查、读档），而原版执行同一批操作走的是引擎内部路径（TJS 的
  `Storage` 类直接调内部 `TVPCreateStream`），探针看不到。这一层差异是观察边界的
  上限，不是行为差异。- **`savedata//` 不是候选的 bug**：`data/system/MainWindow.tjs:534` 写的是
  `dummy.save(kag.tmpDataLocation + "/" + "savecheck")`，而 `datapath` 本身以 `/` 结尾
  （原版日志里就是 `.../savedata/`），所以双斜杠是**游戏自己拼出来的**，两个引擎都会得到
  同一个字符串。`savedata/*` 只出现在候选侧，是因为存档是写操作（`save()`），原版的
  写路径走引擎内部、探针看不到；krkr2 侧经 `TVPCreateIStream`（带写标志）被记录了下来。
  也就是说这一层差异属于观察边界，不是行为差异。




## 已知限制

- 子进程门控只对 `--gate` 匹配的子进程装载脚本；启动器自身也会被装载一次（无害）。
- `device.attach()` 不能在 Frida 的 `child-added` 回调线程里调用（会死锁），
  `run.py` 用独立工作线程做 attach + resume。
- `m0_locale.js` 的 CRT 钩子（`mbstowcs`/`wcstombs`）用 `Interceptor.replace` 接管；
  仅在 `fake:true` 时需要，`fake:false` 时只记录。
- Windows「Beta: UTF-8」开启时系统 ACP 是 65001；伪造 932 会让这套整合版无法启动，
  因此 M0a/M0b 默认 `fake:false`。
- 全量哈希 4.4 GiB 约 100 秒，迭代时用 `--no-hash`。
- **只覆盖得到走导出函数的打开**。`TVPCreateStream`（引擎内部函数，不在导出表里）
  抓不到，所以引擎自己加载的 `startup.tjs`、`patch.tjs` 以及部分内部资源不在
  日志里；目前可见的是插件（`KAGParserEx.dll` 等）经 `TVPCreateIStream` /
  `TVPCreateTextStreamForRead` 发出的请求。**不做启动脚本层覆盖**（要覆盖
  `startup.tjs` 必须先定位内部 `TVPCreateStream`，本轮放弃）。
- **不做 `IStream::Read` 内容读取**：两次尝试（COM `IStream::Read`、
  `iTJSTextReadStream::Read`）都拿不到字节，原脚本内容改为从已解包的工程
  `out/sabbat-extract-1/` 取，探针本身不再提供 dump 能力。
- **M3 走 OS 层通道（最新一轮）**：脚本用项目自己的存档写法
  `(Array.saveStruct incontextof arr)(System.exePath + 'savedata/<name>')`
  写 `zz_probe_alive.txt` 与 `zz_out_<seq>_<hex>.txt`；`m2_overlay.js` 的
  `CreateFileW` 钩子识别 `zz_probe_`（`script_probe` 事件）与 `zz_out_`
  （解码成 `script_out`，落盘 `<out>.script_out.txt`）。名字总长限制 100 字符。
  两个注入位置的实测（每个位置 3 次，`--wait-for` 上限 40 s）：

  | 位置 | overlay_hit | script_probe | script_out | 对话框 |
  |---|---|---|---|---|
  | `first.ks`（`@call storage="custom.ks"` 之后，`@eval exp="…"`） | 0/3 | 0 | 0 | 无 |
  | `custom.ks`（首行 `*` 之后，`[eval exp="…"]`） | 1/3 | 0 | 0 | 无 |

  未命中的那几次连 `.ks` 打开都没有（`storage_open` 里没有任何 `.ks`），说明
  游戏直接停在标题画面、根本没走到 `first.ks`——`savedata/` 里已有的
  `datasc.ksd`/`datasu.ksd`/`savecheck` 会让它跳过首次启动流程。所以
  "0 次探针"这一轮不能区分"脚本没执行"与"根本没加载脚本"。
- 哈希规则：`savedata/` 下的变化算预期（引擎自己写 log/ksd/cfu，以及我们探针要写的
  `zz_*` 文件），`savedata/` 之外任何变化都会报警；`run.py` 的 summary 里
  `zz_files` 单独列出 `zz_` 前缀文件。

  - 历史轮次（存储名通道，已被上面的 OS 层通道取代，结论保留作参考）：
    解包工程确认 `data/sysscn/first.ks:15` 有 `@call storage="custom.ks"`，紧跟
    `@call storage="macro.ks"`；`first.ks` 自己就用 `@eval exp="…"`，
    `data/sysscn/end.ks` 用 `[eval exp='…']`（单引号）。项目里**没有** `[iscript]`
    的用例；引擎侧 `data/system/MainWindow.tjs` 的 `onConductorScript` 实现了
    iscript 标签，所以 `[iscript] … [endscript]` 语法是合法的。
  - `Storages.isExistentStorage` 在原版里存在，项目自己的 TJS 就在用
    （`data/sysscn/embFontLoader.tjs:21`、`gamecont.tjs:58`、`helptextman.tjs:187`）。
  - 连续 5 次运行（等到 `custom.ks` 或被请求为止，上限 60 s）：**4/5 次**到达
    `custom.ks` 并产生 `overlay_hit ok:true`，全程**无对话框**；1 次整轮没请求到
    任何 `.ks` 覆盖目标（事件 1142 条，`wait_for_hit=false`）。
  - 插入方式逐个试过，均**不产生** `zz_probe_alive` / `zz_out_` 调用：
    `@iscript … @endscript`、`[iscript] … [endscript]`、
    `[eval exp='(function(){try{Storages.isExistentStorage("zz_probe_alive");}catch(e){}})()']`、
    `@eval exp="…"`，分别插在 `custom.ks` 首行 `*` 之后和 `first.ks` 的
    `@call storage="custom.ks"` 之后。
  - 后两种（`@iscript`、`[eval]` 用双引号）在 `custom.ks` 里会触发
    `#32770` 对话框，标题 `Information`，正文：
    `致命的なエラーが発生しました。\nファイル :    行 : 12\nタグ : 不明 ( ← エラーの発生した前後のタグを示している場合もあります )\nCannot convert the variable type ((void) to Object)`。
    用 `[iscript]` 和 `@eval exp="…"` 时**没有**对话框。
  - **导出桩只看得到插件发起的调用**：`TVPCreateIStream`、`TVPCreateTextStreamForRead`
    这些导出能被插件（KAGParserEx 等）调用到，但引擎与 KAG 内部解析存储名时走的是
    自己的实现，不经过这些导出。
  - 上一轮"四次运行里没有任何 zz 调用"的结论要降级：**通道有盲区，不能说明脚本未执行**。
    要区分"没执行"和"执行了但看不见"，需要调试器。
  - **关键观察**：对 `TVPIsExistentStorage` / `TVPGetPlacedPath` /
    `TVPCheckExistentLocalFile` / `TVPCheckExistentLocalFolder` 四个导出
    （都在导出表里、都成功挂上，`check_hook` 共 28 条）在全部运行中**一次调用都没收到**
    （`check_call=0`）。说明 KAG 与引擎内部解析存储名时走的是自己的内部实现，
    这四个导出只是给插件用的外壳 —— 因此靠"存储名探测"这条路既发不出信号，
    也无法被判为存在。
- `zz_out_<seq>_<hex>` 通道本身已实现并自测可解码：`m2_overlay.js` 解析该前缀 →
  `script_out` 事件（`assembled` 按 seq 拼接，`run.py` 写 `<out>.script_out.txt`），
  名字限制 100 字符、超长可分片；这类名字还会被重定向到 `overlay/m3_sink.ks`。
  缺的只是一次真实的 `zz_out_` 请求。
- 结果通道：`TVPAddLog`（`void ::TVPAddLog(const ttstr &)`）在导出表里，已钩上并
  验证能读到引擎日志行（例如 `extNagano 1.2.4 ...`）；但它是插件的
  `__stdcall` 桩，TJS 侧够不到，所以标记不能由脚本直接写进它。窗口标题作为
  备用通道没有用到（引擎没有可设标题的 TJS 属性）。


## E-mote 调用差分（motionplayer / emoteplayer）

原版 exe 与 krkr2 的 E-mote 原生调用和结构体值可以直接对拍，格式见
[`emote-schema.md`](emote-schema.md)。四个文件：

| 文件 | 作用 |
|---|---|
| `emote-schema.md` | JSONL 事件格式（`C` 调用前 / `R` 返回 / `S` 帧状态 / `O` 对象）与 `this` 对象结构约定 |
| `emote_copy.py` | 给原版建硬链接工作副本（原目录只读，引擎只写 `savedata/`） |
| `emote_state.js` | 只读探针：hook 顶点遍历入口，按 `S` 输出参数表与节点几何 |
| `emote_drive.js` | 自驱动探针：在消息泵线程上执行 TJS（`kag.process` + 反复 `trigger("click")`），同时输出 `S` |
| `emotediff.py` | 两侧 JSONL 对齐比对，报第一处分歧的四项（函数、入参、内存字段、两侧值） |

### 为什么需要自驱动

原版是 GUI exe，`run.py` 没有 `step`。光调 `kag.process("start.ks","*start")` 进不去正篇，
必须像 `tools/game-smoke/games/nekopara-vol1/README.md` 那样连续点击推进对话。
`emote_drive.js` 因此自己捕获插件导出表（`V2Link` → exporter），取
`TVPExecuteExpression`，在**消息泵线程**上按阶段执行 TJS；`TVPExecuteExpression`
不能从 Frida 定时器线程直接调。

### 两条必踩的坑

- **原版不需要解密种子**：`Motion.ResourceManager.setEmotePSBDecryptSeed(...)` 只对本仓库引擎有意义，
  在原版上调用会抛 `system error`。原版 DLL 自带密钥。
- **布局偏移必须验证后再读**：探针按 vol0 实测偏移读 `player+0x2E8` 参数表与
  `player+0x64` 节点数组；换作品或换 DLL 版本先用小样本验证首帧合理，
  读之前用 `Process.findRangeByAddress` 确认可读，否则会访问违例。

### 一份 steps.json 驱动两侧

`tools/game-smoke/games/<id>/steps.json` 不区分引擎：同一份既能喂
`tools/game-smoke/core/run_steps.py`（本仓库），也能喂
`tools/reference-exe/frida/steps_run.py`（原版 exe）。后者把每个 action 翻译成
`steps_drive.js` 里的 TJS 调用，在消息泵线程上顺序执行。

动作语义与 `run_steps.py` 对齐：`step`（按 fps 折算墙钟等待）、`eval`、`text`、
`click`（`kag.conductor.trigger("click")`）、`quit`；`screenshot`/`checkpoint`
在原版侧只记账（帧由 `run.py --gdi --shot-*` 采集）。

**步骤级过滤**：给步骤加 `"only": "engine"` 或 `"only": "reference"`（也可写数组），
两侧都会跳过不属于自己的步骤。典型用途是解密种子——它只对本仓库引擎有意义，
原版 DLL 自带密钥，调 `setEmotePSBDecryptSeed` 会抛 `system error`：

```json
{ "action": "eval", "only": "engine",
  "script": "Motion.ResourceManager.setEmotePSBDecryptSeed(742877301);" }
```

缺省（不写 `only`）两侧都执行。

```sh
python tools/reference-exe/frida/steps_run.py nekopara-vol0 \
    --source "<GAME_ROOT>" --out out/steps_vol0_orig.jsonl
```

### 运行

```sh
# 1) 建只读工作副本（原目录不动）
python tools/reference-exe/frida/emote_copy.py \
    --source "<GAME_ROOT>" --dest out/refgame/<GAME>

# 2) 原版侧：自驱动 + 记录
python tools/reference-exe/frida/run.py --game-dir out/refgame/<GAME> \
    --exe <GAME_EXE> --no-hash --script emote_drive.js \
    --duration 130 --out out/emote_orig.jsonl

# 3) 本仓库侧：同一段流程
KRKR2_MOTION_STATE_DUMP=out/emote_cand.jsonl \
    python tools/game-smoke/core/run_game.py <game-id> --source "<GAME_ROOT>"

# 4) 比对
python tools/reference-exe/frida/emotediff.py \
    --original out/emote_orig.jsonl --candidate out/emote_cand.jsonl \
    --out out/emote_diff.json
```

退出码与 `tjsdiff.py` 一致：`0` 一致、`1` 有差异、`2` 输入不可用。

## 实测结论

**M0a（启动确认）**：`サノバウィッチ.exe` 直接运行即到标题画面，日文渲染正常，
不需要 Locale Emulator，也不需要改系统区域/时区。证据：`TVPMainWindow` 类窗口标题
为 `サノバウィッチ`，截图里 ATTENTION 与标题菜单均为正确日文。
在 Frida 下（启动器 spawn + 子进程门控 + 装载脚本）同样能到同一画面，
只是启动更慢（约 +11 s 才建出主窗口），所以 `--duration` 要给到 20 s 以上。

**M0b（文件打开日志）**：`out/m0_open.jsonl` 中能看到按顺序打开
`SabbatOfTheWitch.cf` → `savedata/SabbatOfTheWitch.cfu` → `data.xp3` →
`video.xp3`/`bgm.xp3`/`fgimage.xp3`/`bgimage.xp3`/`scn.xp3` 等；
路径按 UTF-16 原样解出，日文路径无乱码。哈希比对显示只有 `savedata/` 下的
文件被引擎写入，游戏目录其余部分不变。

**M0L（区域接口留痕）**：引擎、启动器与全部插件都调用 `GetACP`，返回值是
**65001**（系统开了 UTF-8 beta），这正是这套整合版不转区也能跑的原因。
脚本文本转换不走 `MultiByteToWideChar`，而走引擎自带的
`SJISToUnicodeString`（`utils/cp932_uni.cpp`，纯 CP932 查表，与系统区域无关）。
其余区域流量主要来自字体枚举：`LCMapStringW`/`CompareStringW`/`GetThreadLocale`
的调用者多是 `gdi32full.dll`、`SETUPAPI.DLL`、`DEVOBJ.dll`，不是引擎本身。

**M1（存储层日志）**：`out/m1_storage.jsonl`。定位依据：

1. 这个 exe **没有导出表**（`enumerateExports()` 返回 0 条），所以拿不到
   `TVPGetFunctionExporter` 的地址。
2. 引擎把函数导出器通过 `V2Link(exporter)` 交给每个插件（`PluginImpl.cpp:315`）。
   但引擎解析 `V2Link` 的过程不经过我们能看到的那条 `GetProcAddress` 路径，
   因此改成在 `LoadLibraryW` 返回后扫新模块导出表取 `V2Link`，在它被调用时
   截获 exporter 指针。
3. 导出表的键是函数**声明字符串**（`base/win32/FuncStubs.cpp` 里 653 条，
   md5 只是 DLL 内的符号名）。用
   `IStream * ::TVPCreateIStream(const ttstr &,tjs_uint32)` 查询即可取到地址；
   调用约定是 `TJS_INTF_METHOD = __cdecl`，`this` 作为第一个栈参数。
4. `ttstr` 读法：`ttstr` 指向 `tTJSVariantString`，后者是
   `{ tjs_int RefCount; tjs_char *LongString; tjs_char ShortString[22]; }`
   （`tjs2/tjsVariantString.h`，`TJS_VS_SHORT_LEN = 21`）。

已观察到按启动顺序出现的存储名：`first.ks`、`version.ks`、`macro.ks`、`custom.ks`、
`archive://data.xp3/sysscn/*.ttf|*.otf`、`quickmenu.csv/.func`、`chapter.csv/.func`、
`progress.csv/.func`、`touchuibar.csv/.func` 等。

**M2（按名覆盖）**：`overlay/` 下的文件按"相对路径"和"文件名"两种键映射，
命中时把入参 `ttstr` 就地改写成 `file://./d/...` 的本地存储名，调用原函数后
再还原调用者的 `ttstr`（`RefCount` 故意设得很大，避免引擎 `Release` 掉我们的内存）。
实测 `overlay/custom.ks` 命中：`overlay_hit ok:true`，且游戏仍然到达标题窗口。

