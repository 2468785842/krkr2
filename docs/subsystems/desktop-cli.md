# 桌面命令行启动与设置

Windows/Linux/macOS 默认使用 SDL3。Android 设置页共用同一份 CLI 参数 schema。
旧 Cocos 宿主与游戏管理界面已删除，脚本菜单及对话框使用原生平台服务。

## 使用

```sh
krkr2 --game /games/example
krkr2 --game /games/example/data.xp3
krkr2 --xp3 /games/example/data.xp3
krkr2 /games/example/data.xp3
krkr2 --game /games/example -- -debug=yes -contfreq=60
krkr2 --game /games/example --renderer=software --software-texture=lz4
krkr2 --game /games/example --script-backend=ciallang
krkr2 --game /games/example --language zh_cn
krkr2 --game /games/example --headless --frames 600
krkr2 --game /games/example --headless --frames 600 --seed 7
krkr2 --game /games/example --virtual-clock --frames 600
krkr2 --game /games/example --rpc=stdio
krkr2 --game /games/example --headless --rpc=stdio
krkr2 --list-settings
krkr2 --help
```

路径含空格时加引号。入口将参数转换为 UTF-8 交给共享解析器。
`--game=PATH`、`--xp3=PATH` 也可使用，只允许一个目标。
目录优先使用散装 `startup.tjs`，否则使用 `data.xp3`；显式归档沿用原读取器检查根启动脚本。
patch 搜索顺序和存档路径继续由引擎处理，不解包合并游戏。

`--script-backend=NAME` 选择本次进程使用的脚本后端：`tjs2`（默认）或 `ciallang`。
名称无效时返回 2；构建中未包含 Ciallang 时启动报错而不是静默回退。
等价的引擎参数写法为 `-- -scriptbackend=ciallang`。

`--language CODE` 是 `--user-language` 的别名，接受 `zh_cn`、`zh-CN`、`en_us` 等写法，
并校验字符集和长度；两者同时出现时 `--language` 优先。未指定时回退
`TVPGetCurrentLanguage()`；没有匹配的语言表时回退 `en_us`。

`--headless`、`--frames N`、`--seed N`、`--virtual-clock`、`--rpc=stdio` 互不隐含：

- `--headless` 不创建窗口、不初始化显示与音频设备；无头模式仍需 `renderer=software`。
- `--frames N` 跑满 N 帧后退出；`N` 为 0 时只做启动。
- `--seed N` 以该种子做确定性运行：固定环境噪声与 `Math.random`，并使用帧步进虚拟时钟。
- `--virtual-clock` 只把时间源换成虚拟时钟，不改变随机源；带窗口时也能用。
- `--rpc=stdio` 在 stdio 上提供 JSON-RPC 控制通道，可与窗口或无头组合。

参数或目标无效时返回 2，写 stderr，并在创建游戏窗口前结束。
`--help` 和 `--list-settings` 返回 0，不安装宿主服务或创建窗口。

`--` 后仅接受吉里吉里 `-name` / `-name=value`，省略值等同 `yes`；保留空值、第二个等号和顺序。
未知双横线选项明确拒绝。

## 引擎设置

设置只存在于命令行和内建默认值，不再读取或写入任何偏好 JSON。
`--list-settings` 输出 `id`、一级参数、值域和默认值，格式为制表符分隔的四列：

```text
renderer	--renderer	software|hardware	software
default_font	--default-font	font path or empty	<empty>
```

支持的一级设置参数：

| 参数 | 值域 | 说明 |
|---|---|---|
| `--renderer` | `software\|hardware` | 渲染后端 |
| `--default-font` | 路径或空串 | 默认字体；空串使用内置字体 |
| `--force-default-font` | `0\|1` | 忽略游戏字体名，强制默认字体 |
| `--memory-usage` | `unlimited\|high\|medium\|low` | 限制引擎内存用量 |
| `--user-language` | locale code 或空串 | 界面语言；空串跟随系统 |
| `--software-draw-thread` | `0..8` | 软件渲染线程数 |
| `--software-texture` | `none\|halfline\|lz4\|lz4+tlg5` | 软件纹理存储/压缩模式 |

Android 额外提供 `--show-fps`、`--fps-limit`、`--keep-screen-alive`、
`--virtual-mouse`、`--vcursor-scale`；桌面端不注册这些参数。
`--language` 是 `--user-language` 的兼容别名，不出现在 `--list-settings` 的 schema 中。

同一设置参数重复出现时，最后一个值生效。设置只在当前进程生效，不写回任何文件。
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
python tools/game-smoke/core/cli_smoke.py /path/to/krkr2
```
