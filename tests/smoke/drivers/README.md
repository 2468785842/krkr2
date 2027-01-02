# drivers

Role: 平台输入与窗口捕获的最小适配层——点击、按键、取窗口画面、关闭。
Lifecycle: 长期；新平台接入时按同一接口补一个目录。
Platform: 各目录只对应自己的平台，导入不对应平台时打印"需要 Windows/macOS/Linux"并跳过。
Needs: 见各子目录；Windows 需要可交互桌面，X11 需要 X 服务器（可用 Xvfb）。

## 统一接口（约定，不是抽象基类）

每个驱动至少提供下列能力，命名遵循各自文件现有实现；新脚本只依赖这些能力：

| 能力 | 语义 |
|---|---|
| 启动/接管 | 用引擎与实际游戏目录启动，或接管已启动的进程 |
| `click(x, y)` | 窗口客户区坐标（像素）；由驱动负责转换到屏幕坐标 |
| `key(code, down)` | 物理按键的按下/抬起，不使用脚本回调伪造 |
| `capture(path)` | 取游戏窗口客户区画面；不含桌面与任务栏 |
| `close()` | 请求关闭并观察脚本的否决/接受 |
| `ready(timeout)` | 等待窗口可交互（映射完成、获得焦点），不用固定延时顶替 |

跨平台差异写在各自目录的说明里；`repros/` 只调用上面的能力，不判断操作系统。

## 目录

| 目录 | 状态 |
|---|---|
| `win32/` | `win32_input.py`：SendInput + 窗口接管；Windows 探针共用 |
| `x11/` | `keyboard_x11.py`、`controller_focus_x11.py`：XTest+xdotool，xvfb-run 下可跑 |
| `macos/` | 空：macOS 目前用仓库外 CUA 工具驱动，接入时再补 |
| `Sdl*ContractDriver.cpp` | 引擎侧契约驱动，`KRKR2_ENABLE_UI_TEST_DRIVER=ON` 时编入，用于合成事件回归 |

[对话框驱动](SdlDialogContractDriver.cpp)仅在隔离夹具显式传入 `-sdl-dialog-contract=yes`
时读取 `sdl-dialog-input.txt`。通过 [双窗口探针](../repros/README.md#非模态多窗口和控件)
逐帧投递带目标窗口 ID 的 SDL 事件。只测应用内分流和控件行为，系统焦点另用 Win32 探针检查。
