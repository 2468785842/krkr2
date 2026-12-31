# 桌面离线启动器

游戏库是独立的 Rust 工作区。GPUI 页面在 `launcher/desktop`，扫描、JSON 存储、图片和子进程在
`launcher/core`。引擎单独用 CMake 编译，不要求安装 Rust。首次构建需要准备 Cargo 和 vcpkg 依赖，
扫描和运行不需要在线服务。桌面端更新入口打开 GitHub Releases 网页。

## 开发启动

先按[构建指南](../guides/building.md)准备本机 CMake、Ninja、vcpkg 和编译器，设置 VCPKG_ROOT。
从仓库根运行以下命令，也可以在 `launcher/desktop` 下直接执行 `cargo run`。

```sh
cargo run --locked --manifest-path launcher/Cargo.toml -p krkr-launcher
```

`launcher/desktop/build.rs` 在本机桌面构建时选择 windows、linux 或 macos 的 debug 预设，
加 `--release` 时选择 release。首次配置或原预设未开启应用时，脚本用 `KRKR2_BUILD_APP=ON`
配置对应的 `out/<平台>/<配置>`。随后只构建 krkr2 目标，由 Ninja 增量编译。
Cargo 跟踪引擎源码、构建配置和产物，副本缺失时下次构建会补回。

构建脚本把引擎复制到启动器旁边，默认在 `launcher/target/debug/` 或 `launcher/target/release/`。
Windows 两个文件为 `krkr-launcher.exe`、`krkr2.exe`，Linux 和 macOS 无扩展名。
macOS 从应用包的 Contents/MacOS 取可执行文件。此步骤仅复制引擎，不打包系统依赖。
需要跳过本机构建时设置 `KRKR2_SKIP_ENGINE_BUILD=1`，启动器仍默认查找同目录引擎，
也可通过 `cargo run -- <可信引擎绝对路径>` 覆盖。单独构建 launcher-core 不触发 CMake。
GPUI 开启 runtime_shaders。已有本机 Cargo 缓存时可加 `--offline`。
GPUI 间接依赖的 `zed-async-tar 0.5.0-zed` 在 Unix 上要求 `xattr 0.2`，该版本仍引用
Linux 新版 `libc` 已删除的 `ENOATTR`。工作区通过 `launcher/compat/xattr` 转发给
`xattr 1.7`。上游升级后可用 `cargo tree --target x86_64-unknown-linux-gnu --manifest-path launcher/Cargo.toml`
确认依赖，再移除此兼容层。

需要隔离试用时，可将 `KRKR2_LAUNCHER_DATA_DIR` 设为独立的绝对路径。未设置或使用相对路径时仍读取系统用户数据目录。

- **游戏库**按文件夹分组，支持按标题搜索、封面筛选、收藏、最近游玩和排除。排除保留收藏与历史，
  在「已排除」中可恢复。继续游戏会重新启动，进度由游戏自身的存读档恢复。
- **添加文件夹**可多次使用。左栏显示封面和最近游玩时间，点击文件夹名展开或收起，游戏按路径归入最深的已添加目录。
  旧库和手动添加的未匹配条目显示在「其他游戏」。重新添加原目录可更新分组及新版图片缓存。
  启动时自动更新旧版图片缓存。右侧有多张横图时，点击标题下的圆点切换，选择按游戏保存。
  点击「管理」或按 F2 切换到管理页，可手动换图、重扫和改名。文件夹右侧刷新只重扫该路径。
  从「设置」移除扫描路径会隐藏不再属于其他来源的目录游戏，保留库记录、游戏文件及存档。
- **设置**支持跟随系统、简体中文、英语、日语、韩语，以及跟随系统、浅色、深色主题。
  启动器读取同目录引擎的 `--list-settings`，仅展示桌面引擎支持的选项，语言随界面设置。
  引擎参数每行一条 `-name[=value]`，空格保留，启动器保留日志目录的控制权。
  单款游戏首次改动时复制全局引擎配置，恢复跟随全局保留可玩确认和图片。
  目录条目可以选择根目录中的 TJS、XP3 或 XP 作为启动文件。配置在下次启动时生效。
- **开始游戏**为每款游戏保留独立进程，切换选择不影响运行。左栏绿点显示运行状态。
  同一条目只能启动一次。确认「结束游戏」会强制终止选中的进程，未保存进度可能丢失。
  游戏自行退出后恢复启动按钮。关闭启动器前需先退出运行中的游戏。
- **游戏菜单**显示在启动页当前游戏的画面下方，内容来自其引擎进程中当前脚本窗口的
  `Window.menu`。可展开子菜单，展示快捷键、禁用、勾选、单选和分隔线。点击交给游戏脚本处理。
- **扫描目录**递归筛选含 startup.tjs 或候选 .xp3、.xp 包的目录，跳过目录链接、常用存档和缓存目录。
  父目录命中时跳过其 data 子目录。单独的资源包不会自动收录，其他归档可用**添加 XP3**手动选取。
  两个探测进程并发，取消会回收子进程。单条**重扫**强制刷新，可处理同大小同时间的替换。
- **改名**后输入或粘贴文字，回车保存，留空恢复自动标题，Esc 取消。标题依次采用手动、稳定运行标题、
  静态标题、路径末段。搜索使用同一标题。**定位**保留 UUID，换路径后重扫。**移除**仅移除库记录。
- **详情**显示历史结果、标题来源和候选图。可选用候选图或从本地换图，清除覆盖后恢复缓存图。
  结构相似只提示，不自动合并。可玩性由用户确认，后续运行发现引擎版本或指纹变化时提示重验。
- **启动**才会运行目标。未知来源脚本可以使用应用权限，子进程和无头模式均不提供安全沙箱。

## 私有数据与恢复

使用 directories 的 `ProjectDirs::from("org", "krkr2", "KrkrLauncher")` 下的
`data_local_dir()/launcher-data`。macOS 为 `~/Library/Application Support/org.krkr2.KrkrLauncher/launcher-data`。
备份时退出启动器并复制整个目录。游戏路径只在本机库中保存。

| 文件 | 用途 |
|---|---|
| settings.json | 收藏筛选、界面语言（`language`）、主题（`theme`）、全局引擎设置（`engine`） |
| library.json、library.json.bak | v1 游戏列表、标题、收藏、标签、探测摘要、累计时间、每项最近 32 次运行及上一份有效库 |
| games/&lt;uuid&gt;/config.json | 可玩确认、引擎版本、指纹及可选的单游戏 `engine` 配置（含启动文件） |
| games/&lt;uuid&gt;/cover.webp、background.webp | 用户选定的封面和背景 |
| cache/probes、cache/thumbnails | 可删除并重扫生成的探测 JSON、WebP 及缓存标记 |

启动器持有 library.lock 独占文件锁。单个 Store 串行处理修改，扫描线程只更新各自的缓存，
整批结束后提交库，运行中每 30 秒结算时间。先写同目录临时文件并同步到磁盘，再原子替换。
主库损坏或缺失且备份有效时自动恢复。两份均损坏或版本不支持时停止写入，先另存现有文件，
再用已知有效的 v1 备份恢复 library.json。不要在启动器运行时修改文件。运行中断留下的 running 在下次打开时记为 interrupted。

## 关于、诊断与反馈

主界面和设置中的「关于与反馈」打开独立页面，入口与 Android 启动器保持相同的信息结构。

- **版本信息**：显示来自 `vcpkg.json` 的当前产品或预览版本；「构建信息」调用引擎
  `--build-info` 并展示 `version`、`commit`、配置、宿主/目标平台、编译器、C++ 标准、
  CMake、NDK 等信息；「检查更新」和「更新日志」打开仓库 Releases 页。
- **诊断**：「查看日志」打开最近运行游戏的 `savedata/` 目录；「导出诊断报告」先提示日志可能含本机
  路径、用户名或游戏文本，确认后选择 ZIP 目标并打包最近一次运行的
  `krkr.console.log` 与轮转文件（只接受该游戏 savedata 目录下规范的 `krkr.console.log` /
  `krkr.console.N.log`，不递归收集其他文件）；`manifest.json` 的 `build` 为引擎
  `--build-info` 结果，并记录版本、平台、架构、日志清单与导出时间。「复制环境信息」
  生成英文 Markdown 摘要并写入剪贴板。
- **反馈**：Bug、兼容性问题、崩溃三类模板链接使用英语标题前缀、标签和仓库
  `.github/ISSUE_TEMPLATE/` 表单，预填当前产品版本。环境摘要可手动复制。
  反馈说明始终为英语，页面其余文字跟随语言切换。

启动器将游戏自身的 `savedata/` 目录通过 `--log-dir` 传给引擎，与 Android 和引擎默认路径统一；
构建信息头与平台信息由核心在启动时自动写入（归档校验与 GPU 初始化前），启动器不预写日志。
即使游戏异常退出，只要日志已写入磁盘，仍可打开日志目录或从「导出诊断报告」打包现有日志。
诊断信息只保存在本机，不会自动上传。

## 引擎协议 v1

实现见 `cpp/core/host/launch/{DesktopLaunch,GameProbe,ProbeTitle,LauncherEvents}.cpp`。
以下模式均需指定游戏，互斥，并拒绝 RPC、无头、虚拟时钟、指定帧数和种子。

```sh
krkr2 --game "<GAME_ROOT>" --probe
krkr2 --game "<GAME_ROOT>/data.xp3" --probe-image=1
krkr2 --game "<GAME_ROOT>" --launcher-events=stdio
```

探测返回一行 UTF-8 JSON，包含 v、status、target、entry、evidence、warnings、metadata，
可选 fingerprint。目录目标为点，文件目标为文件名。退出码 0 表示得到结论，非零表示调用失败。
confirmed 只表示存在入口，直接传入归档时缺少入口返回 probable，目录找不到入口或 XP3 判定依据
返回 unknown（带 `entry_missing`），invalid 表示损坏或不支持；unknown 也用于达到限制。
无法读取不推断为加密。Rust 拒绝未知协议主版本。
缓存键含探测版本、路径、引擎修改时间及相关文件的大小和修改时间。

- 启动器先选散装 startup.tjs，否则枚举根级 .xp3 和 .xp，跳过 patch、savedata、bgm 等资源包，优先 `data.xp3`，再按文件名
  选择第一个根含 startup.tjs 的归档；找不到入口目录探测失败（unknown + `entry_missing`）。
  探针只检查传入的目录或单个归档，不枚举相邻文件。提图和启动沿用选中的目标。
  只读标准 XP3 和 MZ 前 64 MiB 内按 16 字节对齐的包头。
  索引输入、解压各累计至多 64 MiB，最多 4096 段、20 万条，每进程限时 10 秒。不挂载补丁、不调用游戏过滤器。
- 结构 SHA-256 按规范化 UTF-8 名、原始大小排序，串联小端 u32 名长、名称和小端 u64 大小。
  松散目录只计入口和根目录、system 下的 Config.tjs。可读入口和配置各最多读 1 MiB。
  仅提取可确定编码的独立 System.title 字面量语句。动态表达式、冲突或不确定编码不提供标题。
- 合并游戏根目录及 bgimage、image、system、title 一级子目录与 XP3 索引的图片候选。
  优先使用 title_bg、titlebg、title_background、bg_title、mainmenu_bg、menu_bg、background，
  其次为 cover、poster、banner。title、mainmenu 仅供手动选取。按文件名筛选无法去除已绘入图片的按钮。
  识别 title_bg、titlebg、title_bg_ 后的 1 到 3 位数字，按文件名排序，同尺寸默认第一张。
  XP3 中的 title@背景%base 可用同目录 title.csv 的 type 行定位角色和标志图层
  （title@キャラ%layer、title@ロゴ%layer），按顺序叠加，跳过 button。布局缺失时只显示底图。
  标记为受保护的图片只尝试识别原始标准图片，KRKR2_XP3_PROTECTED=reject 时跳过。
  probe-image 仅接受 1–9，
  stdout 为原图二进制，启动器重定向至私有临时文件。只串行解码 PNG、JPEG、WebP，
  单图输入上限 8 MiB、1600 万像素，最多缓存九张候选图。自动图片长边上限 1920 像素。主页优先显示横图，缺少时显示竖版封面或渐变底色。不支持 TLG。
- 实时通道只输出带 v、seq、event 的 JSON Lines。started 带引擎版本，storage_ready 位于启动脚本初始化前，
  script_started 位于调用入口或回退脚本前，first_frame 以主窗口成功呈现或交换链提交的 fence 完成为据。
  另有 title_changed、error、user_close 和 exiting。运行标题需稳定至少 500 毫秒。
  有界队列拥塞时允许丢事件，最终以进程退出状态和已有阶段结算。原[控制协议](headless-host.md)仍用于确定性测试。
- `--launcher-events=stdio` 下，窗口完成呈现后由 `cpp/core/host/sdl3/MenuBridge.cpp`
  按变更生成 `menu` 事件。其同名字段包含 `session`、`window`、`version` 与递归的 `items`。
  启动器把选中叶子的整数 ID 和原快照的三个标识写入该进程的标准输入管道，每行一条
  `{"v":1,"command":"menu_click","session":1,"window":1,"version":1,"id":1}`。
  引擎不读取交互终端，派发和交付均检查当前窗口、菜单版本、节点与祖先状态，旧点击失效。
  脚本进入模态窗口时菜单随之切换。未注册菜单或窗口失效时发送空列表。

## 回归

```sh
cmake --preset macos-debug -DENABLE_TESTS=ON
cmake --build --preset macos-debug --target krkr2 launch_tests
ctest --test-dir out/macos/debug -R launch --output-on-failure --no-tests=error
cargo test --manifest-path launcher/Cargo.toml --workspace
export KRKR_ENGINE="$PWD/launcher/target/debug/krkr2"
cargo test --manifest-path launcher/Cargo.toml -p launcher-core --test library -- --ignored --nocapture --test-threads=1
```

最后一条需要上文的 KRKR_ENGINE 和可用的图形会话。它在临时目录生成样本并打开窗口，
覆盖双游戏独立运行、图片选择、指定入口脚本、超分参数以及游戏菜单点击和过期快照拒绝。
