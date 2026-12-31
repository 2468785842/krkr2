# XP3 探针兼容非入口诱饵条目并拒绝不完整入口

Status: implemented

## 问题

Android 启动器扫描不到原始归档，重新打包脚本后能识别。桌面和 Android 扫描器都使用
`cpp/core/host/launch/GameProbe.cpp`，遇到首个 `confirmed` 即停止搜索。
探针若拒绝含诱饵的整档会漏报，若接受损坏的入口则会遮蔽同目录下的正常候选。

## 历史取证

- 此前在副本中逐个探测 6 个归档，均得到 `invalid` 和 `corrupt_index`。
  主归档使用链式索引，首块为空的 `CONTINUE` 块。解压后索引 560814 字节、3086 个条目。
  `startup.tjs` 带保护标记，声明原始大小 1300、存储大小 544，与唯一的 zlib 段一致。
- 每个归档只有一条大小不一致的记录。首条提示文本的保护标记为 0，原始和存储大小均声明
  910 字节，唯一的原始段只有 157 字节，相差 753 字节。不能依赖该条目的保护位识别诱饵。
- `cpp/core/archive/xp3/XP3Archive.cpp` 中 `tTVPXP3Archive::ReadIndex` 不要求段总和等于
  声明值。此前副本无头运行 `--frames 0` 退出 0，日志为 `Loaded 8183 file(s)`。
  初步放宽检查后主归档返回 `confirmed` 和 `unsupported_filter`、`size_mismatch` 两项警告，
  其余归档无入口。本轮没有重新运行该副本。
- 在合成归档中，初步修复让空段列表和声明 4 字节、实际 3 字节的入口也返回 `confirmed`。
  运行时 `tTVPXP3ArchiveStream` 构造函数直接取第一个段，空列表不能当成合法零长度段。

## 修复和验收

`Index::parse` 保留段边界与声明上限检查，严格验证默认和显式入口。非入口条目声明偏大时
保留其结构指纹，跳过提取。保护标记单独记录，入口损坏时仍报告对应警告。
协议和扫描顺序见[离线启动器](../../../../docs/subsystems/offline-launcher.md)。

本轮基于 `2cdea57c` 的 dirty working tree，在 Windows x64 Debug 下验证。

- 修复前运行 `launcher_probe_smoke`，空段列表用例失败，实际收到 `confirmed`。
- `cmake --build --preset windows-debug --target krkr2 launch_tests` 成功。引擎 SHA-256 为
  `01CAEFC2273398A62110404082831B848060BC348037D5D1DB2DDE79440289CA`。
  `ctest --test-dir out/windows/debug -I 296,314 --output-on-failure --no-tests=error`
  在本次注册顺序下覆盖启动模块和两个 smoke，共 19/19 通过。
- 设置 `KRKR2_XP3_PROTECTED=reject` 后单独重跑 `launcher_probe_smoke` 也通过。
  用例在 `tests/smoke/core/launcher_probe.py`，覆盖保护标记、链式压缩索引、默认与指定入口、
  空段列表、声明偏大或偏小、元数据跳过、封面提取、结构指纹及入口哈希。
- 另外用临时合成目录调用 Rust 的 `Store::scan`。首选归档的入口声明 4 字节但只存 3 字节，
  另一归档入口完整且含声明偏大的提示文本。默认策略和 `reject` 下都跳过了首选归档，
  仅收录后者，并保留 `size_mismatch`。
- 启动器工作区 `cargo test -p launcher-core` 通过 18 项，忽略 2 项窗口测试；
  `cargo check -p krkr-launcher` 使用默认开发配置通过。

## 边界与下一步

- 上述验证只覆盖扫描协议。Android 真机显示及真实游戏启动仍需在对应环境确认。
- 先前副本中另有链式索引指向文件末尾之外的截断归档，运行时曾触发 Debug CRT 堆校验失败。
  该副本已替换，运行时对截断归档的处理不在此次探针修复范围内。
