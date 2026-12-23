Android 文本编码检测与探针改用 GNU libiconv

Status: implemented

## 问题

Android 上 Boost.Locale 未启用 ICU，落到 Bionic 自带 iconv：

- Bionic iconv 只支持少数 Unicode 编码，`cp932`/`gb18030`/`big5`/`euc-kr`/`windows-1252`
  的 `iconv_open` 都返回 `EINVAL`。`TVPDetectTextEncoding` 的所有候选都被淘汰，
  `<GAME_CP932>` 的 cp932 `main/config.tjs`、ini 等被当成 `UTF-8`（`confident=0`）。
- Bionic `iconv(cd, NULL, NULL, ...)` 刷写空 input 会直接空指针崩溃；Boost.Locale 的
  iconv 转换收尾必然调用它。因此 `ProbeTitle.cpp` 对检测为 UTF-8 的脚本走
  `boost::locale::conv::to_utf` 时会在 Android 崩溃（如 `<GAME_UTF8>` 的 UTF-8 `startup.tjs`，
  导入时会在 `ProbeTitle.cpp` 的 `to_utf<char>` 调用处失败并留下 `.import-*`）。

Windows 上 Boost.Locale 走 WinAPI，两个游戏的探测都正常，问题只在 Android 编码后端。

## 决定

- 新增 overlay 端口 `vcpkg/ports/libiconv`（`1.18#5`），Android 不再因 API >= 28 跳过
  GNU libiconv；所有 Android API 级别都构建 GNU libiconv。
- `vcpkg/ports/libiconv/vcpkg-cmake-wrapper.cmake` 在 Android 上强制
  `Iconv_IS_BUILT_IN=FALSE`，并把 `Iconv_INCLUDE_DIR`/`Iconv_LIBRARY` 指向 vcpkg 的
  GNU libiconv（Debug/Release 目录按构建类型选择），使 Boost.Locale 的既有 iconv 后端
  链接 GNU libiconv 而不是 Bionic iconv。
- boost-locale 在非 Windows 平台本来就声明了 `libiconv` 依赖，因此 `vcpkg.json` 未新增
  依赖；libarchive/libxml2/ffmpeg 因 libiconv ABI 变化随 manifest 重建。
- `cpp/core/host/launch/ProbeTitle.cpp`：`detected.charset == "UTF-8"` 时直接用
  `utf_to_utf<char>(..., stop)`，不再经过 iconv 后端；UTF-16 仍走既有分支。

## 验证

- Android x86_64 Debug 配置与构建（emulator API 30）：
  - vcpkg boost-locale 重新配置日志：`Found Iconv: .../debug/lib/libiconv.a (found version "1.18")`；
    主工程配置日志同样发现 GNU libiconv，`krkr2_settings` 链接成功。
  - `libkrkr2_settings.so` 定义 `libiconv_open`/`libiconv`，无未解析的 iconv 符号。
  - 同一套 `TextEncoding.cpp` + `ProbeTitle.cpp` 在模拟器上实测：
    - `<GAME_UTF8>/startup.tjs`（UTF-8）：`decoded=984`，无崩溃；
    - `<GAME_CP932>/@fhd_launcher.xp3/startup.tjs`（UTF-16LE BOM）：`decoded=979`；
    - `<GAME_CP932>/main/config.tjs`（cp932）：`charset=cp932 confident=1 decoded=35722 title=[吉里吉里]`。
  - GNU libiconv 小测试：`cp932`/`gb18030`/`windows-1252` 可打开并转换，
    `iconv(cd, NULL, NULL, ...)` flush 返回 0。
- Windows Debug 构建 `krkr2` 通过；`tests/smoke/core/launcher_probe.py` 通过；
  `<GAME_CP932>/@fhd_launcher.xp3` 与 `<GAME_UTF8>/data.xp3` 的 `--probe` 仍为 `confirmed`。

## 未验证与风险

- arm64-v8a 的 vcpkg 重建与 APK 真机导入未在本机验证；同一 overlay 端口按 Android
  工具链构建，需 CI/后续设备测试确认。
- GNU libiconv 为 LGPL；静态链接进入 Android 应用需按发布要求处理许可/可重链接义务。
- Bionic iconv 崩溃的原始日志与早期导入残留属于调查证据，未保留原始设备 tombstone。
