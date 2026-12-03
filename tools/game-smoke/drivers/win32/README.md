# drivers/win32

Role: Windows 桌面输入与窗口接管（`win32_input.py`），以及依赖它的一组原生交互用法。
Lifecycle: 长期；Windows 原生探针共用。
Platform: 仅 Windows；在其他平台导入时打印"需要 Windows"并跳过。
Needs: 可交互桌面会话（非服务会话）；Python 3.11+，`ctypes` 标准库即可；提交文本探针另需 Pillow。

## 能力

`from win32_input import Desktop`：窗口枚举与接管、`SendInput` 键鼠、裁剪截图、前台归属检查、
`raise_without_activation`（只抬高自己启动的窗口）。不注入脚本事件，也不伪造控件返回值。

## 交互场景用法

下面这些用法都需要**显式测试驱动构建**，组件输入默认关闭，功能仅对本地测试构建生效：

```sh
cmake -S . -B out/windows/debug -DKRKR2_ENABLE_UI_TEST_DRIVER=ON
cmake --build out/windows/debug --target krkr2
```

驱动只在同时满足"应用带驱动 + 直启目录含 `interaction-fixture.json`"时才启用；正常构建不编译
`UIContractDriver.cpp`，移动端不支持。向副本 `ui-action.txt` 写"唯一序号 操作 目标"，每行一次，
等 `ui-driver-events.txt` 确认后再写下一行（`tree`、`capture`、`click-name`、`click-text`、
`touch-begin/move/end/cancel ID x y`，坐标是窗口左上角起的归一化 `[0,1]`）。

| 探针 | 命令 | 覆盖 |
|---|---|---|
| 组件交互 | `repros/interaction_smoke.py run <krkr2> <目录> --component-input` | 菜单 checked、消息框返回、文件选择确认/取消、关闭否决/接受 |
| 跨帧触摸 | `repros/pointer_repro.py <krkr2> <目录>` | begin/move/end/cancel 顺序、拖动取消不点击、失焦旧触点不触发 |
| 双窗口 | `repros/pointer_windows_repro.py <krkr2> <目录>` | 切换/失效后的触点归属与坐标范围 |
| 原生焦点 | `repros/focus_repro.py <krkr2> <目录>` | 真实 `SendInput` 切焦、失焦期间输入抑制 |
| 最小化恢复 | `repros/focus_repro.py <krkr2> <目录> --minimize` | `ShowWindowAsync` 最小化、请求排队、恢复后迟到输入 |
| 提交文本 | `repros/text_repro.py <krkr2> <目录>` | `imeMode` 13 阶段、VK_PACKET 的 UTF-16 回调 |
| 连续复现 + CDB | `repros/interaction_repro.py <krkr2> <目录> --rounds 3 [--cdb <cdb.exe>]` | 三轮文件/菜单操作、关闭否决、崩溃取证 |

要点：

- 组件输入只证明场景内分发，不替代 OS 鼠标、触摸设备、DPI 或输入法验收；原生消息框仍需人工或系统 UI 自动化确认。
- `--us-keyboard-layout` 可向自有窗口线程请求 US 布局（不安装、不改系统默认），用于输入法过滤原生 A 键时；
  它不构成 IME 兼容验收。
- CDB 模式要求匹配的 PDB；`evidence/` 保留 exe/PDB 副本与 SHA256，复制前后哈希不一致即失败。
  观察到访问冲突或调试器异常退出时报告失败；成功重复运行不能关闭没有根因的偶发崩溃。
- Windows CI 的 `native_interaction` 输入默认关闭（需要可交互桌面），开启后跑同一组探针并上传
  `windows-pointer-contracts` / `windows-pointer-contract-reports` artifact。

## 已知限制

物理键盘/触摸屏、真实 IME 组合与候选窗、OS 挂起与移动端 surface 生命周期都不在这些探针的覆盖内；
最小化探针只检查中心像素 `(48,64,80)`，不覆盖整帧。
