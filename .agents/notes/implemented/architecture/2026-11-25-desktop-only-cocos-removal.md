# Windows/Linux 收敛与 Cocos 删除

Status: implemented

## 问题

Cocos2d-x 同时承担外壳 UI 与游戏视口，`cpp/core/environ` 与 vcpkg 清单把它当作必需依赖，
移动端和 Apple 平台入口也各自维护一套宿主。用户要求只保留 Windows/Linux、删除全部 Cocos 集成。

## 决定

- 根 CMake 在 `project()`/vcpkg 安装前拒绝已暂停的平台及对应 triplet/toolchain；正式应用唯一宿主为 SDL3。
  macOS 与 Android 在后续批次按 SDL3 宿主恢复（见 [macOS 记录](../simplification/2026-11-27-macos-sdl3-runtime.md)），当前仅拒绝 iOS。
- 删除 Cocos overlay port、`cocos`/`crash-upload` feature、Cocos CMake helpers、窗口/管理 UI、
  移动文件后端、网络上报、旧平台入口与旧 minizip 写入器。
- 保留独立 PVRTC 解码与许可、软件 Layer、存储、插件及音视频消费者；旧 GL 工厂不编译不注册，
  motionplayer 私有 GL 消费者与其依赖继续保留。
- 只保留标准 Debug/Release 应用预设（XP3、strings、lean 属功能范围）；
  `cmake/retired-runtime-assets.txt` 显式列出已删除资源，复用旧输出目录时按清单清理。
- 增加 `scripts/check_desktop_sources.py` 与平台拒绝回归；CI 统一到 Windows/Linux 原生桌面流程。
- 暂停平台的本地缓存与签名文件不删除，其忽略规则随后一并移除，历史实现保留在 Git。

当前实现与操作说明见[桌面运行时](../../../../docs/subsystems/native-runtime.md)与
[Windows 桌面宿主](../../../../docs/subsystems/windows-sdl3.md)。

## 结果与证据入口

- Windows 普通应用 Debug/full：119 项测试通过；`check_native_runtime.py` 374 编译单元、109 SDK ports，
  无旧宿主依赖或管理 UI 残留；CLI 拒绝 `--host=cocos`。
- 软件图像探针与 Windows 原生交互探针退出 0、`forced_stop=false`，选中路径精确匹配本轮 fixture。
- 真实游戏（《天神乱漫》）三轮：标题 → START → 存档 File01 → 同进程读档 `１.ks:24` →
  两个新进程读档并推进到 `１.ks:38`，均退出 0、未强停；原始 13 个资源文件哈希不变
  （`data.xp3` SHA256 `6791e688118c95924281a51e9e182f6e4bc512c6ef29447f994a803364f93282`）。
- 本轮 exe SHA256 `fc3a45e69f57f6bdcbb9640462ead40ecbe248a87e61639c76d9b44239e21058`；
  标准预设重建后为 `2aec6552d8e517e9e95ca5860a68f979c9e75212a8f484b86fc893977fa21e2d`。
- 日志与报告在 `out/desktop-*`、`out/desktop-evidence/`（`windows-04`、`tslm-02`）。

## 失败记录（保留，不当作通过）

- 原生探针三轮失败：窗口遮挡、切焦后第二次按键超时、系统对话框复用旧目录导致同名 fixture。
  修正为只抬高自己启动的窗口、按完整返回路径判定后，`windows-04` 通过；旧失败日志保留。
- 真实游戏首轮 `tslm-01` 双击标题栏最大化导致坐标漂移，停在 `load.ks:30`；改为仅非前台才点击标题栏。
- 首次 12 并行链接内存占用过高，主动中止后以并行 2 重跑；中止日志保留。

## 完成条件

删除后 Windows 应用构建、通用测试、原生交互、真实游戏存读档与正常退出均有独立证据，
且 `check_desktop_sources.py`、`check_native_runtime.py` 与平台拒绝回归通过。商业游戏完整剧情、
物理 DPI/IME/手柄与移动端生命周期不在本轮范围。

## 2026-12-05 后续事实

- 依赖与旧包回归检查脚本（`scripts/check_desktop_sources.py`、`scripts/check_native_runtime.py` 等）
  与 `cmake/retired-runtime-assets.txt` 清理逻辑均已移除，上文相关行属当时记录。
- 当前仅拒绝 iOS；macOS 与 Android 已按 SDL3 宿主恢复。
