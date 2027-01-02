# 开发文档

这里维护当前实现、可执行的操作指南和使用边界。项目概览见[中文 README](../README_CN.md)，
代码职责见[当前架构](architecture.md)。文档中的命令默认在仓库根目录执行。

## 核心概念

| 文档 | 内容 |
|---|---|
| [引擎核心概念](engine-concepts.md) | 启动链路、虚拟文件系统、TJS2/KAG、窗口图层、插件与常见误解 |

## 操作指南

| 文档 | 内容 |
|---|---|
| [构建与验证](guides/building.md) | 平台预设、独立构建、测试范围与测量方法 |
| [游戏与交互测试](guides/game-testing.md) | 隔离样本、TJS 插装、截图、[资源统计与预加载预算](guides/game-testing.md#资源统计与预加载预算)、[异步图片工作线程与交付预算](guides/game-testing.md#异步图片工作线程与交付预算)、[KAG 图片预测加载](guides/game-testing.md#kag-图片预测加载)、[双帧呈现](guides/game-testing.md#双帧呈现)、[MotionPlayer 逐帧统计](guides/game-testing.md#motionplayer-逐帧统计)、命令缓冲等待、事件与退出验证 |

## 架构决定

| 决定 | 状态 | 入口 |
|---|---|---|
| GPU 是唯一渲染后端；CPU 只做命令提交与资源供给（解码/上传数据/参数/矩形）并按需读像素；软件渲染管理器已删除 | **已落地（2026-12-15 t29 最终验收 PASS 7/7、t31 review pass；macOS arm64）** | [纹理呈现 · 架构决定](subsystems/render-presentation.md#架构决定gpu-唯一渲染后端) · [GPU 唯一渲染后端：决定与落地结果](../.agents/notes/implemented/architecture/2026-12-14-gpu-only-renderer-decision.md) |
| 渲染后端的当前分层、CPU/GPU 算子边界、插装现状与分阶段演进路线 | **现状已核对（基线 `a9b7dc64`）；路线待评审（2026-12-19）** | [渲染后端架构与演进路线](subsystems/render-backend-architecture.md) · [路线提案](../.agents/notes/proposed/architecture/2026-12-19-render-backend-roadmap.md) |

## 已实现的子系统

| 文档 | 内容 |
|---|---|
| [PSBFile](subsystems/psbfile.md) | 文件/Octet 加载、v4 扩展资源表、格式边界与合成测试 |
| [Windows 桌面宿主](subsystems/windows-sdl3.md) | 原生平台服务及游戏验证边界 |
| [桌面离线启动器](subsystems/offline-launcher.md) | GPUI 游戏库、主题与四语界面、全局和单游戏设置、脚本菜单、实时事件、诊断与反馈 |
| [桌面命令行](subsystems/desktop-cli.md) | 游戏启动、引擎设置、FPS 与更新耗时、错误退出码 |
| [日志输出](subsystems/logging.md) | 行格式、级别过滤、控制台重定向、文件轮转、诊断 ZIP 导出、schema 2、版本/构建信息查询与隐私约束 |
| [文本编码识别](subsystems/text-encoding.md) | BOM 优先级、候选打分、粘性默认与已知边界 |
| [无头宿主与控制协议](subsystems/headless-host.md) | 无窗口运行、全速帧推进、图层树状态与可单独启用的 JSON-RPC 通道 |
| [管理界面](subsystems/management-ui.md) | 旧管理界面删除状态、命令行替代和平台恢复边界 |
| [宿主可写目录、语言与字体](subsystems/host-resources.md) | 可写目录、内嵌语言消息、系统字体发现与宿主服务验证 |
| [依赖审计与瘦身](subsystems/dependency-audit.md) | 实际消费者、SDK 清单测量、精简结果与平台边界 |
| [桌面运行时](subsystems/native-runtime.md) | SDL3 独立构建、平台实现布局、原生对话框、资源与依赖验证 |
| [对话框宿主](subsystems/dialog-host.md) | 独立引擎 TGUI、[GPUI 和 Android Compose](subsystems/dialog-host.md#gpui-和-android)、Core 消息与输入、WIN32Dialog 非模态窗口、常用控件、自绘与截图保存、内存模拟、stdio v1 和[慢读与关闭](subsystems/dialog-host.md#慢读与关闭) |
| [窗口接口](subsystems/window-interface.md) | 通用窗口接口与可选 KAG 按钮导航 |
| [共享输入状态](subsystems/input-state.md) | 虚拟键、修饰键、指针坐标与提交文本 |
| [Android SDL3 宿主](subsystems/android-sdl3.md) | Compose 游戏库、[Core 和插件的 Compose 对话框](subsystems/android-sdl3.md#win32dialog-原生弹窗)、游戏内悬浮球、脚本菜单、即时设置、GitHub 更新与系统安装、诊断与 APK 构建 |
| [Android 输入桥](subsystems/android-input.md) | 当前 SDL3 文本接线与旧输入桥的历史验证 |
| [纹理呈现](subsystems/render-presentation.md) | GPU 唯一渲染后端、CPU 保留职责与拒绝语义登记、SDL_GPU 合成与全平台呈现（Windows/Linux/Android 当前树未重新验收）、[超分与视频补帧](subsystems/render-presentation.md#超分与视频补帧默认关闭)、方法 schema 与双源 SD 跨尺寸、显式物化与 CPU 镜像、清屏值复用与字形图集页保留、图层逐行传输、供给上传批、帧内绘制合批、[窗口更新区域](subsystems/render-presentation.md#窗口更新区域)、[渲染命令快照](subsystems/render-presentation.md#渲染命令快照)、[密集更新区的窗口合成](subsystems/render-presentation.md#密集更新区的窗口合成)、[Vulkan/Metal 局部透明混合](subsystems/render-presentation.md#vulkan--metal-局部透明混合)、混合快照与渲染通道共享、图集实例化绘制、算子管线复用、临时纹理回收、网格顶点缓存、Vulkan 小网格 uniform 输入与整层清屏合并、Area 权重与中间纹理容量复用、模板自检、传输计数（`[gpu-stats]`）、[逐帧 GPU 命令与传输](guides/game-testing.md#gpu-命令与传输)、当前基线（`5b5b8e11…`）与历史测量、宿主截图与视频覆盖层 |
| [ImageOps](subsystems/imageops.md) | GPU 系数/矩阵辅助来源、CPU 图像契约、独立测试与历史参考构建说明 |
| [macOS 桌面宿主](subsystems/macos-sdl3.md) | SDL3/Cocoa、Metal 呈现、AppKit 对话框和构建运行 |

## 参考与工具

| 文档 | 内容 |
|---|---|
| [插件来源](reference/plugins.md) | 插件原始资料与 clipAlphaRect 实现/测试边界 |
| [插件移植差异](reference/plugin-parity.md) | 内建插件与 wamsoft 上游的行为对照、[win32dialog 平台支持](reference/plugin-parity.md#win32dialog)、跨平台补齐所需依赖 |
| [游戏验证范围](reference/game-compatibility.md) | 本地样本、已有证据与未验证能力 |
| [外部实现参考](reference/upstream.md) | 资料关系、适用范围与平台库入口 |
| [仓库工具](../tools/README.md) · [XP3 工具](../tools/xp3/README.md) | 实际工具的构建和使用 |
| [motionplayer](../cpp/plugins/motionplayer/docs/README.md) | 模块专属实现与契约、[出场预热](guides/game-testing.md#motionplayer-出场预热)、[动画推进、参数索引与关键帧复用](../cpp/plugins/motionplayer/docs/MOTIONPLAYER_PROGRESS.md)、[分级视觉采样](guides/game-testing.md#motionplayer-分级视觉采样)、[并行与缓存对照](guides/game-testing.md#motionplayer-逐帧统计)、[曲面链求值](../cpp/plugins/motionplayer/docs/MOTIONPLAYER_ARCHITECTURE.md#曲面链求值) |

AI 工作流程和技能在 [.agents](../.agents/README.md)，
问题调查、待实现方案及历史验证在 [notes](../.agents/notes/README.md)。
UI 外壳、Launch 配置和 Rust 迁移草案不作为当前可用功能说明。

新增稳定指南或实现说明时更新本页；新提案和问题记录按 notes 约定归档。
