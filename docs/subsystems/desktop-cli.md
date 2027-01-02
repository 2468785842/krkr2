# 桌面命令行启动与设置

Windows/Linux/macOS 默认使用 SDL3。Android 设置页共用同一份 CLI 参数 schema。
独立桌面引擎的对话框默认使用 TGUI，GPUI 启动器可以接管游戏对话框。

静态扫描 `--probe`、候选图 `--probe-image=ID` 和实时事件 `--launcher-events=stdio` 见[离线启动器](offline-launcher.md)。
GPUI 启动器通过[共享对话框通道](dialog-host.md#gpui-和-android)接收窗口菜单并返回点击命令。选定独立 TJS 入口时，启动器同时传入
`--game` 指定的脚本路径和同名 `-startup` 参数，宿主将脚本所在目录作为游戏根目录。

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
krkr2 --game /games/example --sr-mode=fsr1 --sr-sharpness=0.5
krkr2 --game /games/example --fi-mode=blend
krkr2 --game /games/example --rpc=stdio
krkr2 --game /games/example --headless --rpc=stdio
krkr2 --game /games/example --dialog=headless --dialog-result=57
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

## WIN32Dialog 宿主

`--dialog` 选择本次运行的 [Core 提示框与 WIN32Dialog 宿主](dialog-host.md)，不更改游戏窗口、音频、
时钟或随机种子，也不写入启动器的设置 schema。

- `--dialog=auto`（默认）在桌面优先使用 [TGUI](dialog-host.md#桌面截图保存)，覆盖模态与非模态模板。
  不支持的模板在初始化前选择原生实现。引擎 `--headless` 或宿主抑制模态弹窗时使用内存后端。
- `--dialog=tgui` 需要启用 TGUI 的桌面构建，模板检查同上。与 `--headless` 互斥。
- `--dialog=native` 显式选择平台原生实现，便于对照和兼容特殊控件。
- `--dialog=headless` 在内存中维护控件，游戏仍可带窗口运行。可配合 `--headless` 和
  `--rpc=stdio` 测试。只有显式选择此模式时才接受 `--dialog-result=N`（有符号 32 位十进制整数）。
  模态模板将 N 作为模拟命令，脚本调用 `close()` 指定的结果优先。消息框返回 N，省略时采用默认按钮。
- `--dialog=stdio` 供[外部客户端](../../tests/smoke/README.md#外部对话框示例)接管带窗口游戏的模板、消息框、输入框和颜色选择。
  客户端必须为 stdin、stdout 各连接一条管道，并在启动时完成协议握手。日志走 stderr。
  终端、普通文件或握手失败均返回 2。启动诊断和系统文件选择器仍使用平台服务。
  此模式独占标准输入输出，与 `--rpc=stdio`、`--launcher-events=stdio`、`--headless`、探测参数
  及 `--help`、`--list-settings`、`--version`、`--build-info` 不能同时使用。
  配合 `--launcher-events=dialog` 可在同一条连接上收取启动器事件，仍需遵守启动器模式的参数限制。

## 引擎设置

设置只存在于命令行和内建默认值，不再读取或写入任何偏好 JSON。
`--list-settings` 输出 `id`、一级参数、值域和默认值，格式为制表符分隔的四列：

```text
default_font	--default-font	font path or empty	(空)
force_default_font	--force-default-font	0|1	0
memusage	--memory-usage	unlimited|high|medium|low	unlimited
user_language	--user-language	locale code or empty	(空)
show_fps	--show-fps	bool	false
sr_mode	--sr-mode	off|fsr1|lanczos	off
sr_sharpness	--sr-sharpness	number from 0 to 1	0.5
fi_mode	--fi-mode	off|blend|flow	off
fi_target	--fi-target	60	60
```

`renderer`/`--renderer` 已随软件渲染后端删除；传入 `--renderer=...` 按未知参数退出 2。
`--host` 已随多宿主选择代码删除，桌面只有 SDL3 宿主；传入 `--host=...` 按未知参数退出 2。
（Android 构建在表末追加 `fps_limit`/`keep_screen_alive`/`virtual_mouse`/`vcursor_scale`；
以 `--list-settings` 实际输出为准。）

支持的一级设置参数：

| 参数 | 值域 | 说明 |
|---|---|---|
| `--default-font` | 路径或空串 | 默认字体；空串使用平台系统默认字体 |
| `--force-default-font` | `0\|1` | 忽略游戏字体名，强制默认字体 |
| `--memory-usage` | `unlimited\|high\|medium\|low` | 限制引擎内存用量 |
| `--user-language` | locale code 或空串 | 界面语言；空串跟随系统 |
| `--show-fps` | `bool`（无值开关） | 出现即开启窗口左上角荧光绿 FPS 叠加层；默认关闭 |
| `--sr-mode` | `off\|fsr1\|lanczos` | 窗口主画面超分；默认 `off`，仅窗口内容区同时放大宽高时生效 |
| `--sr-sharpness` | `0..1` | FSR1 的 RCAS 锐度；`0` 关闭锐化只保留 EASU，默认 `0.5` |
| `--fi-mode` | `off\|blend\|flow` | overlay 视频补帧；默认 `off`，首期仅支持 60 Hz 输出 |
| `--fi-target` | `60` | 补帧目标帧率；当前只接受 `60` |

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

## 超分与视频补帧

两项功能默认关闭，关闭时不创建额外纹理、不增加 pass，也不改变既有帧哈希、
无头行为或 `KRKR2_CAPTURE` 基线。

- `--sr-mode=fsr1` 在窗口内容区大于图层尺寸时，把合成后的主画面经 FSR1
  EASU（边缘自适应放大）及可选 RCAS（受 `--sr-sharpness` 控制）放大到窗口内容区，
  再按 1:1 绘制。`--sr-mode=lanczos` 使用两趟 Lanczos2。等尺寸或缩小时直接走
  原线性呈现。超分只作用于主画面，视频/光标/FPS 仍按原顺序叠加；输入坐标不变。
- `--fi-mode=blend|flow` 只作用于 `VideoOverlay` 模式（`vomLayer`、`layerExMovie`、
  `AlphaMovie` 不参与）。播放器保留当前帧与下一帧，在宿主 command buffer 中按播放时钟
  相位混合（`blend`）或用 GPU 块匹配运动场做运动补偿（`flow`）。硬切由低分辨率亮度
  签名检测并回退到当前帧；暂停、seek、循环、变速与队列欠载时回退/不推进相位。
  补帧可能带来约一帧的显示延迟；Android 的 `--fps-limit` 低于 60 时无法达到 60 Hz 输出。
- 窗口呈现与 `KRKR2_CAPTURE` 共享同一条超分/补帧路径；默认截图仍不包含叠加层，需加
  `KRKR2_CAPTURE_OVERLAY=1` 才包含视频补帧结果。
- `KRKR2_RENDER_METRICS=1` 的 `present` 对象追加 `sr_passes`、`sr_cpu_us`、
  `sr_texture_bytes`、`fi_frames`、`fi_passes`、`fi_cpu_us`、`fi_texture_bytes`。
  计时为 CPU 提交耗时，不是 GPU 硬件时间。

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
