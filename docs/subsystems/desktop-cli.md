# 桌面命令行启动与设置

Windows/Linux/macOS 默认使用 SDL3。Android 设置页共用同一份 CLI 参数 schema。
旧 Cocos 宿主与游戏管理界面已删除，脚本菜单及对话框使用原生平台服务。

静态扫描 `--probe`、候选图 `--probe-image=ID` 和实时事件 `--launcher-events=stdio` 见[离线启动器](offline-launcher.md)。

## 使用

```sh
krkr2 --game /games/example
krkr2 --game /games/example/data.xp3
krkr2 --xp3 /games/example/data.xp3
krkr2 /games/example/data.xp3
krkr2 --game /games/example -- -debug=yes -contfreq=60
krkr2 --game /games/example --script-backend=ciallang
krkr2 --game /games/example --language zh_cn
krkr2 --game /games/example --headless --frames 600
krkr2 --game /games/example --headless --frames 600 --seed 7
krkr2 --game /games/example --virtual-clock --frames 600
krkr2 --game /games/example --log-dir ./logs --export-logs ./report.zip
krkr2 --game /games/example --show-fps
krkr2 --game /games/example --rpc=stdio
krkr2 --game /games/example --headless --rpc=stdio
krkr2 --list-settings
krkr2 --help
krkr2 --version
krkr2 --build-info
```

桌面运行时默认开启文件日志，`--log-file` 作为显式开关保留；`--log-dir` 和 `--export-logs`
同样写入文件。轮转限制和诊断包内容见[日志输出](logging.md)。

路径含空格时加引号。入口将参数转换为 UTF-8 交给共享解析器。
`--game=PATH`、`--xp3=PATH` 也可使用，只允许一个目标。
目录优先使用散装 `startup.tjs`，否则扫描根级所有 XP3（`data.xp3` 优先）并选择根索引含
`startup.tjs` 的归档；显式归档沿用原读取器检查根启动脚本。
patch 搜索顺序和存档路径继续由引擎处理，不解包合并游戏。

`--script-backend=NAME` 选择本次进程使用的脚本后端：`tjs2`（默认）或 `ciallang`。
名称无效时返回 2；构建中未包含 Ciallang 时启动报错而不是静默回退。
等价的引擎参数写法为 `-- -scriptbackend=ciallang`。

`--language CODE` 是 `--user-language` 的别名，接受 `zh_cn`、`zh-CN`、`en_us` 等写法，
并校验字符集和长度；两者同时出现时 `--language` 优先。未指定时回退
`TVPGetCurrentLanguage()`；没有匹配的语言表时回退 `en_us`。

`--headless`、`--frames N`、`--seed N`、`--virtual-clock`、`--rpc=stdio` 互不隐含：

- `--headless` 不创建窗口、不初始化显示与音频设备；渲染后端固定为 GPU（无头与窗口宿主共用
  `hardware`），GPU 不可用时启动期报错并以退出码 1 结束。
- `--frames N` 跑满 N 帧后退出；`N` 为 0 时只做启动。
- `--seed N` 以该种子做确定性运行：固定环境噪声与 `Math.random`，并使用帧步进虚拟时钟。
- `--virtual-clock` 只把时间源换成虚拟时钟，不改变随机源；带窗口时也能用。
- `--rpc=stdio` 在 stdio 上提供 JSON-RPC 控制通道，可与窗口或无头组合。

参数或目标无效时返回 2，写 stderr，并在创建游戏窗口前结束。
`--help` 和 `--list-settings` 返回 0，不安装宿主服务或创建窗口。
`--version` 只输出产品版本号，`--build-info` 输出单行纯 JSON（字段与隐私约束见
[日志输出](logging.md#诊断包-schema-2-与构建信息)）；两者在启动早期解析，输出后返回 0，
不创建窗口、加载游戏或初始化运行时服务。

`--` 后仅接受吉里吉里 `-name` / `-name=value`，省略值等同 `yes`；保留空值、第二个等号和顺序。
未知双横线选项明确拒绝。

## 引擎设置

设置只存在于命令行和内建默认值，不再读取或写入任何偏好 JSON。
`--list-settings` 输出 `id`、一级参数、值域和默认值，格式为制表符分隔的四列：

```text
default_font	--default-font	font path or empty	(空)
force_default_font	--force-default-font	0|1	0
memusage	--memory-usage	unlimited|high|medium|low	unlimited
user_language	--user-language	locale code or empty	(空)
software_draw_thread	--software-draw-thread	integer from 0 to 8	0
software_compress_tex	--software-texture	none|halfline|lz4|lz4+tlg5	none
show_fps	--show-fps	bool	false
```

`renderer`/`--renderer` 已随软件渲染后端删除；传入 `--renderer=...` 按未知参数退出 2。
`--host` 已随多宿主选择代码删除，桌面只有 SDL3 宿主；传入 `--host=...` 按未知参数退出 2。
`--software-draw-thread` 与 `--software-texture` 仍被 CLI 接受并在 `--list-settings` 中列出，
但 GPU-only 下不再影响渲染（线程数无消费者、纹理存储统一普通位图），属兼容保留项。
（Android 构建在表末追加 `fps_limit`/`keep_screen_alive`/`virtual_mouse`/`vcursor_scale`；
以 `--list-settings` 实际输出为准。）

支持的一级设置参数：

| 参数 | 值域 | 说明 |
|---|---|---|
| `--default-font` | 路径或空串 | 默认字体；空串使用平台系统默认字体 |
| `--force-default-font` | `0\|1` | 忽略游戏字体名，强制默认字体 |
| `--memory-usage` | `unlimited\|high\|medium\|low` | 限制引擎内存用量 |
| `--user-language` | locale code 或空串 | 界面语言；空串跟随系统 |
| `--software-draw-thread` | `0..8` | 兼容保留；当前无渲染消费者 |
| `--software-texture` | `none\|halfline\|lz4\|lz4+tlg5` | 兼容保留；当前纹理存储统一普通位图 |
| `--show-fps` | `bool`（无值开关） | 出现即开启窗口左上角荧光绿 FPS 叠加层；默认关闭 |

Android 额外提供 `--fps-limit`、`--keep-screen-alive`、
`--virtual-mouse`、`--vcursor-scale`；桌面端不注册这些参数。
`--language` 是 `--user-language` 的兼容别名，不出现在 `--list-settings` 的 schema 中。

`--show-fps` 是 presence-only 布尔开关，不带值；直接传 `--show-fps`，不再接受 `--show-fps=1`/`=0`
这类数字写法。窗口左上角约每 0.5 秒更新一次，例如 `FPS:24 UPS:60 3.2ms`。
`FPS` 是每秒成功呈现的窗口帧数（含叠加层重绘），`UPS` 是每秒完成的引擎更新次数，
`ms` 是一次 `TVPUpdateEngineFrame()` 的平均耗时。静止画面也可以持续更新引擎。
更新耗时不含宿主等待事件、回收上一帧呈现及本轮窗口呈现，不能直接取倒数当作实际帧率。

SDL 自带的调试字体按 2 倍（16×16）绘制，
数值和背景使用固定左上角位置。SDL_Renderer 呈现临时调整并恢复 render scale 后直接绘制；SDL_GPU 呈现
先用离屏软件 surface 生成文字，再上传为纹理，在呈现的 render pass 里按最近邻放大、alpha 混合画一个
quad。叠加层只出现在真实窗口呈现中，不写入引擎纹理，不影响无头运行、引擎软件帧、帧哈希和
`KRKR2_CAPTURE` 截帧。

同一值型设置参数重复出现时，最后一个值生效；`--show-fps` 这类布尔开关出现即开启。设置只在当前进程生效，不写回任何文件。
旧 `GlobalPreference.json` / `Kirikiroid2Preference.json` 不再读取、迁移或生成。
`--set` 与 OGL/`GL_*` 兼容参数已删除。

## Linux SDL3 游戏宿主

```sh
cmake --preset "linux-release"
cmake --build --preset "linux-release" --parallel 2
out/linux/release/bin/krkr2/krkr2 --game /path/to/game
```

## 自动验证

```sh
cmake -S . -B out/launch-tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DKRKR2_BUILD_APP=OFF -DBUILD_TOOLS=OFF -DENABLE_TESTS=ON -DKRKR2_TEST_SCOPE=launch
cmake --build out/launch-tests --target launch_tests
ctest --test-dir out/launch-tests --output-on-failure --no-tests=error
python tests/smoke/core/cli_smoke.py /path/to/krkr2
```

`cli_smoke.py` 的 GPU-unavailable 检查在临时副本上运行 `blend-matrix` 夹具并断言夹具目录不被
污染（夹具目录带 `.gitignore` 兜底 `savedata/`）；它验证 GPU 不可用时非零退出且不进入 CPU 合成。
