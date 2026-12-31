# Windows 桌面启动器扫描耗时与回归

Status: implemented

## 问题与变更

桌面端每提取一张归档图片都会重新启动引擎并解析 XP3 索引，文件夹刷新也会强制重新探测。
本轮合并探测和提图，主页刷新使用缓存，扫描确认父目录后跳过未入库的下级候选。游戏库先提交，
候选图在后台校验和缓存。协议和缓存规则见[离线启动器](../../../../docs/subsystems/offline-launcher.md)。
另在本机发现 Cargo 将构建输出目录分成包名和哈希两层，按固定层数向上找会把引擎复制到
`debug/build`，启动器可能继续使用同目录旧文件。现由 `launcher/desktop/build.rs` 定位 `build` 的父目录。

## 同机测量

Windows x64，基线和优化版均为 `2cdea57c` 上的 dirty working tree。基线包含此前的
XP3 入口校验与诱饵条目兼容。分别保留两版 `krkr2` 和使用对应 `launcher-core` 的计时程序。
Rust 为 1.101.0，CMake 使用 `windows-release` 和 `windows-debug`。Release 引擎 SHA-256 如下。

- 基线 `0C86B11BEA2871D74DDC59F157E6984E79825F4A3569BED740EBD0EB28D321C1`
- 优化版 `5CFBB38A500BD60CE95A8B4B9627799E7244D20F13806E6BA748E2E23C34B5CD`

每个目录一个合成归档，含根入口及 2999 个小文件，索引用 zlib 压缩，另按场景添加
0、3 或 9 张 1280×720 PNG。多游戏样本为十个平级目录，每个归档另含三张图。
轮次间交替新旧版本的运行顺序，每轮使用空库，依次执行首次扫描、普通刷新、强制重扫。
核对探测计数、候选图数量和收录结果。未清空系统文件缓存。

时间单位为毫秒，表中列出中位数。基线为 `Store::scan` 返回时间，优化版入库时间为
`Store::scan_deferred` 返回时间，完整耗时包含所有 `ArtworkJob::run`。
测量覆盖子进程、解析、图片处理和缓存写入，不含 GPUI 绘制、编译或测试数据准备。
本机临时程序和日志位于 `out/scan-cost/`，单游戏 Release 9 轮，Debug 3 轮，十游戏 Release 5 轮。

| 场景 | 基线完整 | 优化版入库 | 优化版完整 |
|---|---:|---:|---:|
| Release 无图首次 | 63.1 | 59.5 | 63.2 |
| Release 散装 3 图首次 | 92.7 | 55.2 | 73.1 |
| Release 归档 3 图首次 | 231.8 | 53.8 | 68.9 |
| Release 归档 9 图首次 | 598.0 | 56.3 | 94.0 |
| Release 十游戏首次 | 1945.9 | 288.3 | 443.8 |
| Release 十游戏缓存命中 | 12.5 | 8.5 | 8.5 |
| Release 十游戏强制重扫 | 1911.7 | 293.5 | 448.5 |
| Debug 归档 3 图首次 | 1434.1 | 154.9 | 215.4 |
| Debug 归档 9 图首次 | 4230.9 | 148.3 | 325.5 |

## 验证与边界

- 两个预设各执行 `cmake --build --preset <预设> --target krkr2 launch_tests`，
  `ctest --test-dir out/windows/<配置>/tests/unit/core/host/launch --no-tests=error --output-on-failure`
  各通过 19/19。Debug 设置 `KRKR2_XP3_PROTECTED=reject` 单跑 `launcher_probe_smoke` 通过。
- 启动器工作区 `cargo test -p launcher-core` 默认通过 20 项，忽略 3 项。
  设置 `KRKR_ENGINE` 后单独执行 `scan_archive_batch_and_refresh` 通过。在识别后临时移走归档，
  图片任务仍能读取两个候选，另验证取消恢复、手动覆盖、缓存失效和嵌套目录。
  新扫描器配旧引擎也能提取三张图片。
- `cargo build --manifest-path launcher/Cargo.toml --locked --offline -p krkr-launcher` 通过。
  启动器同目录引擎与 CMake 的 Debug 产物 SHA-256 一致，均为
  `F9A2BE11554433B9427EE2CA01E1919F42040BB3D2CA5446FB253B594EA4DCFA`。
  以该副本作为 `KRKR_ENGINE` 再跑同一集成用例通过。
- 无图样本的完整时间基本持平。实际结果受磁盘、压缩率和图像尺寸影响。
  入库前每个成功的批量请求可能暂存最多 9 × 8 MiB 的图片数据，积压量随待处理游戏数增长。
  若大型游戏库出现临时空间压力，下一步可按待处理字节数限制队列。
- 本轮没有测量真实游戏库、其他操作系统或窗口交互延迟。

## 已入库子游戏重扫回归

在 `5dfe0f43` 上，子游戏入库后给父目录添加入口，再将子游戏入口换成损坏的 XP3。
强制重扫只探测父目录。子目录在 `seen` 中，又被父目录过滤，仍显示为已确认。
新增的 `scan_refreshes_known_nested_games` 在修复前因 `game.missing` 为假而失败。

修复后的 dirty working tree 在 Windows x64 Debug 上复测。父目录和已入库子目录各探测一次，
子游戏返回 `invalid` 并标为失联，新出现的同级游戏未入库。修复入口后普通刷新只探测子目录，
保留 UUID 和收藏，再刷新命中缓存。在 `launcher/` 下设置 `KRKR2_SKIP_ENGINE_BUILD=1`，
`cargo test --locked --offline --workspace` 通过 26 项。指定 `KRKR_ENGINE` 后执行
`cargo test --locked --offline -p launcher-core --test library -- --ignored --test-threads=1`
另通过 4 项。仅验证合成样本，未重测上表耗时。
