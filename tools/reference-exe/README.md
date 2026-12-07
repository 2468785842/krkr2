# tools/reference-exe

Role: 用原版游戏 exe 观察真实引擎行为，给自制运行时提供对照。
Lifecycle: 长期（每个需要对照原版 exe 的任务复用）。
Platform: 仅 Windows（Frida、x32dbg/x64dbg、Ghidra、桌面控制 MCP）。
Needs: 见下方前置条件表；只用游戏副本，原目录保持只读。

## 用途

当自制运行时与正版行为不一致时，在**原版 exe**上取一次真实数据（调用序列、参数类型、
图层状态、窗口像素），再回到本仓库复现。它不参与 CI，也不在开发机日常运行。

## 源码基准（布局依据）

结构体布局、字段偏移、枚举顺序、函数签名与调用约定一律从 **`external/krkrz`** 读取：
不手填、不猜、不靠逆向反推。本仓库是移植版（`cpp/core`），只能对照，不能当作原版布局的
依据；源码给不了的（内部函数在本 exe 的 RVA、exe 与源码不一致）才用 Ghidra。
每条结论记来源：源码 `external/krkrz/<文件>:<行号>` 或 `Ghidra:<地址>`。

`external/krkrz` 是 git submodule：

| 项 | 值 |
|---|---|
| 上游 | https://github.com/krkrz/krkrz |
| 固定 commit | `fd5c4baa6a2ef5978db1bd043634351f48667daf`（2021-05-26，master） |
| 注册方式 | `.gitmodules` + gitlink（`160000`） |

```sh
git submodule update --init --recursive external/krkrz      # 首次 clone 后
git submodule update --init --recursive external/Ciallang   # 同上
```

子模块内容不入库，由 gitlink 钉住 commit；在里面改文件不会进入本仓库，长期保留的说明写在
本文件。上游自己的二级子模块（`external/baseclasses`、`freetype`、`libjpeg-turbo`、
`lpng`、`onig`、`zlib`、`jxrlib`）默认不拉，需要其实现细节时再 `--recursive`，
不要凭记忆假设接口。

### 与基准 exe 的版本差异（记录，不阻断）

基准是商业 exe `SabbatOfTheWitch.exe`（KiriKiri Z core **1.2.0.3**，32 位，无导出表）。
上游 master 的 `vcproj/tvpwin32.rc` 声明 `FILEVERSION 1, 4, 0, 8`，即子模块比基准 exe **新**。
上游 tag 只有 `v1.0.0`、`v1.1.0`、`1.4.0`、`1.4.0r2`，**没有 1.2.0.3**，无法按 tag 精确对齐。

- 布局、偏移、签名首选子模块源码，标注 `external/krkrz/<文件>:<行号>`。
- 已知 `1.2.0.3` ↔ `1.4.0.8` 的改动会让取值不一致时，以 exe 实测为准，标注 `Ghidra:<地址>`，
  并在同一条结论里写明两者不一致，不静默择一。
- 版本差异本身**不是停止条件**，不阻断流程；只有"源码说一套、exe 实测另一套、且无法判断
  哪个对"时，才把该条目标为未验证并记进 [queue.md](queue.md)。

### 自测

每个新布局在用之前先用已知值验证（例：`TVPExecuteExpression("1+1")` 应读回 integer `2`）。
验证通过的结果写进对应的 `hooks/<场景>-<意图>.md`「自测结果」一节。

## 前置条件

默认观测手段是 Frida（`frida/`），只需 Python + frida + 游戏副本。其余组件按需安装，
缺失只影响对应能力，不是启动前提：

| 组件 | 版本 | 用途 | 来源 |
|---|---|---|---|
| Python + frida | 实测 3.13 / 17.30.2 | 默认观测：存储、插件、eval、抓帧 | `pip install frida frida-tools` |
| Node.js | 实测 24.19 | 把 `frida/src/*.ts` 编译成 `out/*.js` | https://nodejs.org/ |
| Ghidra | 实测 12.1.4 | 静态定位函数与字符串 | https://ghidra-sre.org/ |
| x32dbg / x64dbg | 未验证 | Frida 解释不了的疑难点才下断点 | https://x64dbg.com/ |
| x64dbg MCP 插件 | 未验证 | 让调试器可被脚本驱动 | 插件仓库自述 |
| Ghidra MCP 桥 | 未验证 | 把反编译结果取到命令行 | 桥接工具自述 |
| Windows 桌面控制 MCP | 未验证 | 点击、输入、截图 | 桌面控制工具自述 |

`python tools/reference-exe/doctor.py` 只检查并列出缺失项与下载地址，不自动安装任何东西；
退出码非零表示有检查项缺失，按上表判断该缺失是否阻塞当前任务。

## 隔离要求

- **只用副本**：原版 exe 常带反调试与联网校验，且需要主机级输入注入。把安装目录复制一份到
  仓库外或 `out/game-copy/` 再运行，原目录只读，不对它启动或写入。
- 不参与 CI、不进日常开发；需要对照时才手动运行。
- MCP 服务只绑定 `127.0.0.1` 并设置令牌；不要监听 `0.0.0.0`，不要把令牌写进仓库。
- 配置模板在 `mcp/`，端口、地址、令牌一律用占位符。

## 标准循环

1. 运行 `doctor.py`；缺失项按上表判断是否阻塞当前任务。
2. 从 [queue.md](queue.md) 取任务，`cases/` 下的 REGRESSION 优先。
3. 查 `out/golden/<case>/`；有就直接用，不启动原版。
4. 没有才录原版：`frida/run.py` + 对应脚本，写 `session.json`（exe 大小与 SHA256、模块基址、
   窗口尺寸、DPI、是否窗口模式）。
5. 候选侧跑同一个 case（`krkr2 --headless`、`krkr2_mcp.py`、`tools/trace/headless_*.py`）。
6. 调对应的 diff 工具（`tjsdiff` / `plugindiff` / `dispatchdiff` / `diff` / `imgdiff` /
   `tools/trace/diff_exec_trace.py`），输出报告 JSON；退出码 0=一致、1=有差异、2=输入不可用。
7. 每条差异归入且只归入一类：真差异 / 观察边界 / 传输限制 / 环境噪声。
8. 只有真差异进根因分析：先 `external/krkrz` 源码，再 Ghidra 对照，最后才用 dbgx64。
9. 修复后把 case 入库（`cases/`），接进 ctest 与 `tests/python/game-smoke/test_trace_tools.py`，
   更新 `queue.md`。

工具分工：Frida 是默认观测手段（`frida/run.py`、`probe_eval.js`、`m1_storage.js`、
`m3_plugin.js`）；Ghidra MCP 只用于"为什么不一样"的静态定位；dbgx64 MCP 只处理 Frida
解释不了的疑难点。事件格式遵循 [schema.md](schema.md) 的 `C/R/N/B`，不自造第二套命名。

## 输出

`out/` 下按会话分目录，只有两类文件：`*.jsonl`（事件流）与 `*.png`（窗口像素）。
JSONL 每行一个事件，字段定义见 [schema.md](schema.md)；事件尽量复用引擎自身追踪的
`C/R/N/B` 语义，不自造第二套命名。

`out/golden/<case>/` 缓存已录好的原版数据，避免重复启动原版；因版权约束**不入库**，
只保留 `session.json` 与校验和，可随时重建。会话目录布局（`session.json` / `events.jsonl` /
`window-*.png`）见 [capture/README.md](capture/README.md)。

## 已知限制

- 原版侧 eval 只能批量跑**不抛错**的表达式；抛错会污染引擎状态，后续全部 `system error`。
  需要异常信息时用 Frida 钩异常抛出函数，不要靠 TJS 的 try/catch 包装。
- 导出壳只看得见插件发起的存储打开，看不到引擎内部加载；这类差异先归"观察边界"，不要当 bug 修。
- 直接 spawn 引擎会失败，必须从原版入口 exe 启动并用 `--child-gating`。
- `//!XP3FIRSTFILE!` 首文件加密：krkr2 不能直接读原版 xp3，对照时用已解包的 loose 工程。
- 不要在 Frida 的 `child-added` 回调线程里调用 `device.attach()`。
- 全屏独占模式下窗口截图可能黑屏；必须在窗口模式运行并记录该设置。
- 反调试会让 attach 失败或变慢；失败要记录现象，不靠猜。
- 版本栏写"未验证"的组件，表示没有在本仓库记录过可用版本，不代表不能用。

## 钩子文档

每新增或修改一个钩子，必须同时写 `hooks/<场景>-<意图>.md`（例：`title-mesh-order.md`），
脚本本身放 `out/`（一次性、含绝对路径），不入库。文档必含八项：目标函数（模块 + RVA）、
函数签名与调用约定、进入条件与线程、导出字段、失败记录方式、信息来源、自测结果、
适用版本（exe 大小、SHA256 前 8 位、源码 commit）。缺文档视为钩子未完成。

## 不做什么

- 不分发游戏文件、插件或存档；本目录只存脚本与模板。
- 日志不含对白原文、图片内容或任何可还原商业素材的信息；`String` 超过 40 字符截断。
- 不用它替代本仓库的自动化测试；它只产出对照数据。
