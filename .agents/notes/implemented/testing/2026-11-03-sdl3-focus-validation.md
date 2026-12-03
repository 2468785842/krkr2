# SDL3 原型的失焦释放与平台契约验证

Status: implemented

## 问题

共享输入状态没有"失焦释放全部按键"的入口，SDL3 原型在切焦后保留按下状态；
三平台 CI 也没有覆盖输入状态与帧钩子的独立范围，负向像素检查与显示服务退出码混在一起。

## 决定

- `KeyState::releaseAll()` 按 VK 升序释放全部按下的键并返回列表，保留未查询的按下标记，
  返回前状态已全部更新；重复调用为空。
- 原型先逐个发送释放回调、再发 `onFocus(false)`，恢复时不重新按下旧键；忽略失焦期间输入、
  重复焦点通知、无对应按下的抬起与其他窗口事件。
- 平台契约自测扩到七帧，覆盖重复按下、迟到抬起、外来窗口事件与关闭否决/接受；
  验证器记录实际 video driver、脚本计数、事件顺序与像素。
- 无窗口 CI 增加三平台 `platform` 范围，检查实际注册数、编译源与仅 Catch2 的安装闭包；
  Linux 另跑 SDL 原型与 X11 系统输入探针（`tools/sdl3-prototype/verify_x11.py`，按 PID 找窗口，
  XSetInputFocus/XTest/`WM_DELETE_WINDOW`，按本轮事件推进）。
- 关闭缺陷按 override 优先级设置 `SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE`，应用自己的 QUIT 仍执行脚本查询。
- 负向检查改为一台 Xvfb 包住两项检查、子进程直接运行验证器，保持严格 `exit=1`/engine `exit=0`/像素原因断言。

当前使用与边界见[输入状态](../../../../docs/subsystems/input-state.md)与
[原型工具](../../../../tools/sdl3-prototype/README.md)。

## 结果与证据入口

- 本地 Xvfb：七帧自测与反向场景通过（反向时验证器退出 1、`passed=false`，报告点名错误像素）；
  应用 SHA256 `1719a45f55ec0dc51fe4fefc853d329a394335b59ebb1cba806a276d1cb75904`，
  fixture SHA256 `6800308e31d8921fe76583f94b56d96b231f3d5a09d74898e64e6a809d97bc6d`。
- 最终 CI 13 个 job 全通过：三平台各 12 项输入/帧契约，Linux SDL 完整依赖安装、七帧像素、
  窗口就绪回归、X11 系统输入与两次关闭否决；原型应用 SHA256 `b3d4b46baf69c868db52241021923b2e9892b030b15dcf4c896b98b8d1fcb419`。
- 期间修掉的真实问题：隔离 SDL 把静态 X11 库当作 dlopen 名、`X_SetInputFocus` 在窗口未映射时 BadMatch、
  SDL 因 ibus/dbus feature 组合导致的 `SDL_IBus_*` 链接失败、CI 宿主机缺 Autotools/libltdl-dev。
- 构建与契约命令见 [CONTRIBUTING](../../../../CONTRIBUTING.md) 与
  [构建指南](../../../../docs/guides/building.md#独立平台契约与-sdl3-原型)；日志在 `out/linux/`。

## 完成条件

失焦释放与恢复在自测与真实 X11 输入下顺序正确、像素可判定，负向场景必须被拒绝，
且三平台 `platform` 范围各自注册并通过；这些都不构成生产 Window/Layer 或 KAG 的失焦验收。

## 未验证与下一步

Windows/macOS 原型未运行；SDL_PushEvent 不更新物理设备状态，X11 探针也不是物理设备或 IME 验收。
生产宿主的真实切焦、暂停恢复与销毁另见[平台契约](../../proposed/architecture/2026-11-03-platform-contracts.md)；
坐标/DPI/IME 与手柄释放仍待处理。
