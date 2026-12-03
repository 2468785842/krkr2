# 依赖瘦身实施记录

Status: implemented

## 问题

构建范围与依赖边界过粗：单一 full 配置连带安装 Cocos、OpenCV、Catch2、FFmpeg、libarchive 等；
插件子库反向链接聚合库形成环；公共头传递 Boost.Locale/Regex 与 OpenCV 总头；归档层与 XP3 格式耦合。

## 决定

- 根 CMake 在 `project()` 前按开关选择 vcpkg features（engine/tools/tests/psd/crash-upload）；
  `KRKR2_BUILD_APP`/`ENABLE_TESTS`/`BUILD_TOOLS` 与 `KRKR2_TEST_SCOPE` 决定最小范围，
  XP3 工具与 strings、archives、imageops 等范围各自独立配置。
- 插件拆成 `krkr2plugin_api`（头与依赖接口）、`krkr2plugin_impl`（PRIVATE 实现）与聚合接口；
  含静态注册对象的库用 WHOLE_ARCHIVE 保留注册，两者必须同时存在。
- 公共头只包含自用依赖：`tjsString` 去掉 Boost.Locale 总头、PSB 索引读取改 C++17
  `string_view`/`from_chars`、TextStream 去掉 OpenCV 总头；spdlog 编译定义与 LibXml2 CONFIG
  目标向消费者传播，不靠允许重复符号隐藏模式混用。
- 归档模块隔离：共享句柄缓存迁到 `storage/impl/ArchiveHandleCache.*`，`core_storage_archive`
  不再链接 XP3，注册器只在成功时转移输入所有权；归档名称转换检查实际结果，非法序列不再截断。
- 图像算法先提取不暴露 OpenCV 的 `core_imageops` 接口，再逐算法原生化（最近邻、x86 线性）；
  ARM 线性保留 OpenCV 后端以避免自动向量化差异。全部替换见[OpenCV 剔除记录](2026-11-20-opencv-removal.md)。
- 保留仍有消费者的库：`vcpkg/ports/ffmpeg` 3.3.9 overlay 启用 small 但保留 avfilter，
  JPEG/PNG/WebP/JXR/BPG、Vorbis/Opus、Oniguruma、OpenAL 均按实际调用保留，不静默换用能力更少的库。

## 结果与证据入口

- 独立 XP3 闭包：安装状态无 cocos/OpenCV/FFmpeg/Catch2/libarchive/unrar，raw/zlib 解包与无效签名 smoke 通过。
- strings-only 2 项、archives 与 XP3 联合 9 项、ASan/UBSan 8 项、ImageOps 13 项（41,377 断言）通过；
  三平台 headless CI 各 9 项与 13 项通过，实际 vcpkg status 只含 catch2、opencv4、zlib 与 host 辅助 port。
- 插件源去重后 82 个源各编译一次，链接命令含 WHOLEARCHIVE；依赖守卫覆盖 10–11 个 foundation 目标，
  负向检查拒绝渲染器/插件重新引入 OpenCV。
- 构建范围、独立验证命令与排错见[构建与验证](../../../../docs/guides/building.md)；
  ImageOps 的接口与基准见 [ImageOps 专题](../../../../docs/subsystems/imageops.md)。

## 完成条件

各最小范围能用独立安装目录配置、构建并通过对应 CTest，依赖闭包检查（`check_native_runtime.py`、
vcpkg status、编译清单）不含被剔除的库；只改 PRIVATE 或删 `find_package` 而留下空实现不算完成。

## 未验证与边界

本记录的多轮验证复用既有依赖目录或临时前缀，不等同于全新 manifest 安装；未测得可归因于本轮的
体积或耗时收益（`/Zi` 与 `/Z7` 库不可比）。最小配置仍间接引入 Boost.Locale/Regex。
PSD 解析器重写、音频设备统一与归档格式合并尚未实施，需像素/事件/格式语料与真机验收。
Cocos 与平台壳的后续收敛见[桌面收敛记录](../architecture/2026-11-25-desktop-only-cocos-removal.md)。
