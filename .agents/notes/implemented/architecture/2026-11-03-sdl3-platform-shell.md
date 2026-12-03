# 平台壳选型：SDL3

Status: implemented

## 问题

Cocos2d-x 同时承担窗口、GL 上下文、输入与主循环；它停更、表现力不足以支撑新宿主，
而音频与渲染本体是自研/独立模块，替换范围只是"应用壳"。需要一次选型决定后续平台层方向。

## 决定

- 平台壳选 **SDL3**：桌面（Windows/Linux/macOS）与 Android 共用同一库承担窗口、GL 上下文、
  键盘/鼠标/触摸/手柄输入、主循环与生命周期事件。
- **ANGLE 不是 Cocos 替代品**：它是 GLES→D3D11/Vulkan/Metal 的翻译层，不提供窗口、输入或 UI，
  与窗口库正交；本仓库最终使用 SDL3 软件呈现，ANGLE 未引入。
- **音频与渲染本体不在替换范围**：sound 模块与 Cocos 零耦合（OpenAL/Oboe），
  GL 渲染器为自研（`visual/ogl/RenderManager_ogl.cpp`），替换的只是"应用壳"。
- 独立 SDL3/TJS 壳实验（`tools/sdl3-prototype/`）只用于指针/输入取证，不接入生产 Window/Layer/KAG。

## 落地结果

Cocos 宿主、管理 UI 与构建配置已删除，SDL3 成为 Windows/Linux/macOS 唯一宿主；
Android 使用 SDL3 + Material 3 启动器。当前实现、平台布局与验证命令见
[桌面运行时](../../../../docs/subsystems/native-runtime.md)，平台细节见
[Windows](../../../../docs/subsystems/windows-sdl3.md)、[macOS](../../../../docs/subsystems/macos-sdl3.md)、
[Android](../../../../docs/subsystems/android-sdl3.md) 宿主文档。

## 完成条件

四子系统（窗口、输入、主循环、生命周期事件）由 SDL3 承担，Cocos 不参与配置、编译、链接与运行；
真实窗口、原生菜单/对话框与游戏验收有独立证据。删除过程见
[桌面收敛记录](2026-11-25-desktop-only-cocos-removal.md)。

## 未覆盖

物理高 DPI、Wayland 专项、实体 GPU 与移动端生命周期仍需单独验收；
输入契约的后续拆分见 [B2 契约](../../proposed/architecture/2026-11-03-platform-contracts.md)。
