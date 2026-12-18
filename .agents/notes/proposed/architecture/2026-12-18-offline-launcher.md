# 桌面离线启动器验收记录
Status: proposed

决定已锁定、实施进行中。首版采用 JSON、内存查询与独立 WebP，桌面优先，Android 本轮暂停。
基线 dev ca0b81df（dirty working tree），上游 origin/dev，用户原有子模块改动保留。
运行和恢复见[离线启动器](../../../../docs/subsystems/offline-launcher.md)。

## 依赖与入口

GPUI → launcher-core → 可信引擎进程 → PrepareDesktopLaunch。只读分支经 ResolveTarget → GameProbe，
不调用 prepareServices 或 ValidateDesktopArchive。原 tTVPXP3Archive::ReadIndex 有日志、全局过滤器和按声明长度分配，
故单独使用有界索引读取。正常运行经存储初始化、TVPCheckArchive、SDL3、TVPInitializeStartupScript。
ScriptMgnIntf.cpp 从 -startup 取名，执行 patch.tjs 后经 TVPSearchPlacedPath 查找入口，
另有 system/Initialize.tjs 回退，运行时搜索路径不属于静态结论。

| 输入 | 选择 |
|---|---|
| 双入口目录 | startup.tjs 所在目录 |
| 仅 data.xp3 | 该文件 |
| 普通文件 | 直接验证 |
| 仅 data/startup.tjs | 扫描器提交 data 子目录 |

## 本机验证

macOS arm64、macos-debug、full、ENABLE_TESTS=ON、UI_TEST_DRIVER=OFF。各行共用下列验证集，不累加重复执行数。

- A：`cmake --preset macos-debug -DENABLE_TESTS=ON`、`cmake --build --preset macos-debug --target krkr2 launch_tests`，
  `ctest --test-dir out/macos/debug -N -R 'launch|archive|control'` 后以同筛选和 `--output-on-failure --no-tests=error` 执行。
  基线 31/31，最终 33/33，含名称命中 control 的其他模块。合成 CLI 测试在 tests/smoke/core/launcher_probe.py。
- B：`python3 tools/trace/headless_probe.py --engine "$KRKR_ENGINE" --output-dir out/launcher-rpc-pipe`，16/16。
- C：launcher 工作区 `cargo test --workspace`，7 项通过。单独执行 `cargo test -p launcher-core offline_desktop -- --ignored --nocapture`，1 项通过。
  最终使用 CARGO_NET_OFFLINE=true，cargo fmt、clippy --workspace --all-targets -- -D warnings、build --locked 均成功。
  GPUI 依赖 block 0.1.6 有未来兼容警告，缺 Metal 编译器用 runtime_shaders 解决。
- D：GPUI 本地应用包选合成目录，显示两条、改名、点击启动、退出次数更新。测试库已移出正式数据目录。

| 任务 | 文件与证据 | 尚待验证 |
|---|---|---|
| 00 | LaunchTarget.cpp、launch_parser_test.cpp、A 基线 | 其他桌面平台 |
| 01 | LaunchParser.cpp、LaunchSettings.h、A 互斥参数 | 跨平台协议一致性 |
| 02 | GameProbe.cpp、DesktopLaunch.cpp、A 原始、压缩、多段、MZ、越界、循环、限额，C 脚本标记正反对照 | VM、音频、窗口无独立调用计数 |
| 03 | launcher/core/src/lib.rs、C 锁、损坏备份、拒绝未来版本、取消、重定位、重扫 | 权限丢失及断电故障注入 |
| 04 | LauncherEvents.cpp、Application.cpp、SdlHost.cpp、run.rs、B/C 实时与 RPC | 其他平台慢读和断管 |
| 05 | launcher/desktop/src/main.rs、C/D 两款样本 | Windows、Linux 交互与输入法 |
| 06 | ProbeTitle.cpp、GameProbe.cpp、A SHA-256 向量、UTF-16、动态赋值和注释。字段依据 krkrz/kag3 1f3ab30 data/system/Config.tjs 第 17 行 | CP932 边界语料 |
| 07 | artwork.rs、A 归档候选，C 损坏图、横竖图、清缓存保留手动图 | 极端尺寸及解码器内存峰值 |
| 08 | ScriptMgnIntf.cpp、run.rs、C 首帧、启动失败、强杀、未闭合、乱序行 | 真实关闭否决和系统中断 |
| 09 | docs/subsystems/offline-launcher.md、A–D | 物理断网、跨平台验收 |

最终两样本首次 432 ms，缓存重扫 0.49 ms、零次探测。取消后替身 PID 不存在。
这些是 Debug 功能检查，不能外推为大型游戏库性能。下一步补齐表内未验收项，跨平台运行结果和
边界证据齐备后再迁移。禁止用自动试运行补足静态信息。

补充验证：macOS 断管曾导致 SIGPIPE（子进程 -13），事件通道改用 F_SETNOSIGPIPE。
4500 次标题更新，读端关闭和不读两种模式均退出 0，已并入 C 的窗口测试。
独立 CP932 假名标题正确识别，单独用 /usr/bin/time -l 测该探测进程最大驻留 35,667,968 字节；
不代表启动器与多个子进程的合计峰值。

桌面构建接续：`launcher/desktop/build.rs` 将本机预设的 krkr2 复制到 Cargo 配置目录。
macOS Debug 复用现有 CMake 缓存，移走引擎副本后在 launcher/desktop 运行
`cargo run --locked --offline` 自动补回并启动。cmp 一致，副本 --probe 返回 confirmed，
用该副本执行 C 中的 offline_desktop 通过 1/1，fmt 与 clippy 通过。首次全新配置、
Release、Windows 和 Linux 尚未实测。

### 主页与多开补验

macOS Debug 构建及 Cargo Clippy 通过。launcher-core 含 ignored 合成窗口共 9 项通过。
新增 independent_sessions_and_folders 使用两个模拟进程验证重复启动拦截、分别结束、目录持久化和松散背景优先级。
tests/smoke/core/launcher_probe.py 验证压缩与未压缩 XP3 的独立背景排序。未验证真实游戏素材或跨平台交互。

### 真实素材补验

使用三份本地归档副本，只执行静态探测和游戏库缓存生成。旧库三项均无候选。
新版分别识别 1、3、9 个图片条目，输出 1、1、9 张候选。逐张查看三款默认图，均未见菜单按键。
分层样本按同目录布局叠加角色与标志，编号样本保留九张横图。受保护标记样本原始内容为标准 WebP，
reject 模式不返回该候选。用独立数据目录启动 GPUI 验证旧缓存自动升级。
macOS Debug 两项 CTest 和 launcher-core 九项测试通过。并发运行期间取消测试曾缺 PID 文件，
已改为等待有效 PID 后再取消，串行复测通过。未验证跨平台和真实窗口点击。
