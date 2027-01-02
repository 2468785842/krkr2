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
Windows 版启动器使用 GUI 子系统，扫描、查询设置和构建信息、启动游戏时均不新建控制台窗口。
引擎的标准输入输出管道仍用于传递命令和事件。
macOS 从应用包的 Contents/MacOS 取可执行文件。此步骤仅复制引擎，不打包系统依赖。
需要跳过本机构建时设置 `KRKR2_SKIP_ENGINE_BUILD=1`，启动器仍默认查找同目录引擎，
也可通过 `cargo run -- <可信引擎绝对路径>` 覆盖。单独构建 launcher-core 不触发 CMake。

桌面应用图标只用于启动器，图源见[图标母版](../../branding/README.md)。
Windows 在 Cargo 构建时将图标嵌入 `krkr-launcher.exe`，跳过引擎构建时也会嵌入。
使用 `scripts/package_native_runtime.py --launcher` 打包时，macOS 的 `krkr2.app` 以启动器为入口并带图标。
Linux 包在 `share/` 下提供桌面入口和 SVG 图标，按包内 `README.txt` 安装后，桌面环境可通过
应用 ID `krkr-launcher` 匹配窗口和图标。直接运行 Linux 可执行文件不会安装桌面入口。

GPUI 开启 runtime_shaders。已有本机 Cargo 缓存时可加 `--offline`。
GPUI 间接依赖的 `zed-async-tar 0.5.0-zed` 在 Unix 上要求 `xattr 0.2`，该版本仍引用
Linux 新版 `libc` 已删除的 `ENOATTR`。工作区通过 `launcher/compat/xattr` 转发给
`xattr 1.7`。上游升级后可用 `cargo tree --target x86_64-unknown-linux-gnu --manifest-path launcher/Cargo.toml`
确认依赖，再移除此兼容层。

仅当 Windows 上 MSVC 编译 `ring` 或 `stacker` 报 `D8050` 时，可在本次 `cargo run` 或
`cargo check` 命令末尾加 `--config profile.dev.package.ring.debug=false` 和
`--config profile.dev.package.stacker.debug=false`，临时关闭这两个依赖的调试信息。

需要隔离试用时，可将 `KRKR2_LAUNCHER_DATA_DIR` 设为独立的绝对路径。未设置或使用相对路径时仍读取系统用户数据目录。

- **游戏库**按文件夹分组，支持按标题搜索、封面筛选、收藏、最近游玩和排除。排除保留收藏与历史，
  在「已排除」中可恢复。继续游戏会重新启动，进度由游戏自身的存读档恢复。
  顶栏可切换游戏库、收藏和最近游玩。空库可直接扫描目录或添加 XP3。筛选无结果时，
  「查看全部游戏」会清除搜索和筛选，并显示已排除的条目。
- **添加文件夹**可多次使用。左栏显示封面和最近游玩时间，点击文件夹名展开或收起，游戏按路径归入最深的已添加目录。
  旧库和手动添加的未匹配条目显示在「其他游戏」。重新添加原目录可更新分组及新版图片缓存。
  启动时自动更新旧版图片缓存。右侧有多张横图时，点击标题上方的圆点切换，选择按游戏保存。
  点击「管理」或按 F2 切换到管理页，可手动换图、重扫和改名。文件夹右侧刷新只重扫该路径。
  从「设置」移除扫描路径会隐藏不再属于其他来源的目录游戏，保留库记录、游戏文件及存档。
- **设置**支持跟随系统、简体中文、英语、日语、韩语，以及跟随系统、浅色、深色主题。
  启动器读取同目录引擎的 `--list-settings`，仅展示桌面引擎支持的选项，语言随界面设置。
  引擎参数每行一条 `-name[=value]`，空格保留，启动器保留日志目录的控制权。
  单款游戏首次改动时复制全局引擎配置，恢复跟随全局保留可玩确认和图片。
  目录条目可以选择根目录中的 TJS、XP3 或 XP 作为启动文件。配置在下次启动时生效。
- **启动页背景**按原始比例居中铺满右侧内容区，超出区域的部分裁切。顶部导航、底部状态栏和
  左侧游戏库使用实色背景，侧栏从导航栏一直延伸至状态栏。右侧的启动栏、日志或菜单面板
  使用背景对应位置的模糊图层，展开面板不会改变背景构图。
  只有封面时完整展示封面，用模糊副本补足周围空白。
- **开始游戏**为每款游戏保留独立进程，切换选择不影响运行。左栏绿点显示运行状态。
  创建进程后，右侧显示加载动画和引擎启动阶段，收到主窗口首帧事件后显示「运行中」。
  报错、停止或进程退出时收起动画。加载期间仍可使用「结束游戏」。
  同一条目只能启动一次。确认「结束游戏」会强制终止选中的进程，未保存进度可能丢失。
  游戏自行退出后恢复启动按钮。关闭启动器前需先退出运行中的游戏。
- **运行日志**在启动期间自动展开，显示当前游戏进程标准错误流最近的 16 KiB。
  收到首帧或可用的游戏菜单后自动收起。点击「日志」可以再次查看、复制或打开日志目录。
  启动失败或异常退出会展开日志。每款游戏保留最近一次的输出，重新启动该游戏或关闭启动器时清除内存副本。
  日志可能包含本机路径，分享前请检查。日志文件的保存位置见下文「诊断」。
- **游戏菜单**显示在启动页当前游戏的画面下方，内容来自其引擎进程中当前脚本窗口的
  `Window.menu`。可展开子菜单，展示快捷键、禁用、勾选、单选和分隔线。点击交给游戏脚本处理。
  未启动、未取得有效窗口或只有空菜单和分隔线时，页面不预留菜单区域。
  主窗口首帧前若模态窗口已经提供菜单，仍可操作。
  游戏隐藏窗口菜单栏后，启动页仍显示已注册的可见子项，便于重新打开菜单栏。
- **扫描目录**递归筛选含 startup.tjs 或候选 .xp3、.xp 包的目录，跳过目录链接、常用存档和缓存目录。
  发现散装入口时不遍历其 data 子目录。先探测父目录，确认后只跳过尚未入库的下级候选。
  已入库的下级候选照常刷新。入口损坏时标为「失联」，恢复后沿用原记录和收藏。
  父目录仅有无入口的归档时继续查找下级游戏。
  单独的资源包不会自动收录，其他归档可用**添加 XP3**手动选取。
  同时最多有两个探测进程，取消会回收子进程。主页文件夹旁的 **↻** 和**扫描目录**会复用有效缓存。
  设置页文件夹的**重扫**和单游戏**重扫**强制刷新，可处理同大小同时间的替换。
  识别结果先写入游戏库，随后在后台生成图片。此时可以浏览或启动游戏。
  取消图片处理会保留入库结果，下次扫描会重建未完成的缓存。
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
| cache/probes、cache/thumbnails | 可删除并重扫生成的探测 JSON、PNG/JPEG/WebP 候选图及缓存标记 |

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
krkr2 --game "<GAME_ROOT>/data.xp3" --probe --probe-images
krkr2 --game "<GAME_ROOT>/data.xp3" --probe-image=1
krkr2 --game "<GAME_ROOT>" --launcher-events=stdio
krkr2 --game "<GAME_ROOT>" --dialog=stdio --launcher-events=dialog
```

探测返回一行 UTF-8 JSON，包含 v、status、target、entry、evidence、warnings、metadata，
可选 fingerprint。目录目标为点，文件目标为文件名。退出码 0 表示得到结论，非零表示调用失败。
confirmed 只表示探针找到入口。目录或归档缺少根级 `startup.tjs` 时返回 unknown（带
`entry_missing`），有默认入口但找不到 `-startup` 指定的脚本时返回 probable。
invalid 表示损坏或不支持，unknown 也用于达到限制。
无法读取不推断为加密。Rust 拒绝未知协议主版本。
缓存键含探测版本、路径、引擎修改时间及相关文件的大小和修改时间。

- 启动器先选散装 startup.tjs，否则枚举根级 .xp3 和 .xp，跳过 patch、savedata、bgm 等资源包，优先 `data.xp3`，再按文件名
  选择第一个根含 startup.tjs 的归档；找不到入口目录探测失败（unknown + `entry_missing`）。
  探针只检查传入的目录或单个归档，不枚举相邻文件。提图和启动沿用选中的目标。
  只读标准 XP3 和 MZ 前 64 MiB 内按 16 字节对齐的包头。
  索引输入、解压各累计至多 64 MiB，最多 4096 段、20 万条，每进程限时 10 秒。不挂载补丁、不调用游戏过滤器。
  每段必须在归档内，原始和存储字节总数均不能超过 `info` 声明值。根级 `startup.tjs` 和
  `-startup` 指定的脚本必须至少有一条段记录，且两项总数都须与声明值相等，否则返回
  `invalid` 和 `corrupt_index`，扫描器继续检查下一个候选。零长度段与空段列表有区别。
  非入口条目（例如受保护归档中的提示文本）声明偏大时仍计入结构指纹，但跳过元数据提取。
  声明偏大时报告 `size_mismatch`，指定入口带保护标记时同时保留 `unsupported_filter`。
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
- 桌面端用 `--probe --probe-images` 在同一进程内解析一次归档索引。stdout 先输出一行与
  `--probe` 相同的 JSON，随后按 `metadata.images` 的顺序逐张写小端 u32 字节数和原图数据。
  不可读图片用零长度占位，后续 ID 不变。JSON 行上限为 64 KiB，图片最多 9 张，
  每张不超过 8 MiB。输出重定向到临时文件，在图片任务中按偏移读取，完成或取消时释放。
  旧引擎拒绝组合选项时回退到 `--probe` 和逐张 `--probe-image=1` 至 `--probe-image=9`。
- 后台串行解码校验 PNG、JPEG、WebP，每张最多 1600 万像素。长边不超过 1920 像素的普通候选图
  直接缓存原始数据，大图缩放后编码为 WebP。合成图和手动覆盖图使用 WebP。缓存标记版本 4
  记录各槽位的格式、默认竖图及横图，兼容版本 3 的 WebP 缓存。主页优先显示横图，缺少时显示竖版封面。不支持 TLG。
  空库及没有图片时使用内置插画 `launcher/desktop/assets/coast.jpg`。插画、字标和图标由
  `launcher/desktop/src/assets.rs` 编入启动器，无需联网或额外分发资源目录。
- `launcher/desktop/src/glass.rs` 在后台对当前背景的缩小副本做高斯模糊，切换图片时更新。
  面板按右侧内容区的实际边界裁切同一纹理，拖动窗口边缘和刷新日志时复用它。
- `launcher/core/src/run.rs` 单独读取 stderr，用有界缓冲区保留末尾输出。
  启动器每 200 毫秒轮询进程，有新内容时更新日志。读取快照不会清除退出诊断。
- 标准输出事件通道只输出带 v、seq、event 的 JSON Lines。started 带引擎版本，storage_ready 位于启动脚本初始化前，
  script_started 位于调用入口或回退脚本前，first_frame 以主窗口成功呈现或交换链提交的 fence 完成为据。
  另有 title_changed、error、user_close 和 exiting。运行标题需稳定至少 500 毫秒。
  独立的 `--launcher-events=stdio` 有界队列拥塞时允许丢事件，最终以进程退出状态和已有阶段结算。
  原[控制协议](headless-host.md)仍用于确定性测试。
- GPUI 通过 `--dialog=stdio --launcher-events=dialog` 接管 Core 和 WIN32Dialog 的窗口。
  [启动器和对话框共用一条有序连接](dialog-host.md#gpui-和-android)，每个游戏单独握手和管理窗口。
  [界面](../../launcher/desktop/src/dialogs/mod.rs)沿用启动器的外观设置。
  Rust 的 `Store::launch` 和 `Store::play` 仍可单独运行旧事件通道，由游戏引擎绘制对话框。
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
cargo test --manifest-path launcher/Cargo.toml -p launcher-core --test library scan_ -- --ignored
cargo test --manifest-path launcher/Cargo.toml -p launcher-core --test library -- --ignored --nocapture --test-threads=1
```

两项 `scan_` 测试只需要可执行的桌面引擎。`scan_archive_batch_and_refresh` 检查批量提图、缓存、
取消恢复和嵌套目录。`scan_refreshes_known_nested_games` 检查父目录新增入口后子游戏的失联与恢复。
最后一条还需要可用的图形会话。它在临时目录生成样本并打开窗口，
覆盖双游戏独立运行、图片选择、指定入口脚本、超分参数以及游戏菜单点击和过期快照拒绝。
