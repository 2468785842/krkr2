# drivers/win32

Role: Windows 桌面输入与窗口接管（`win32_input.py`）。
Lifecycle: 长期；Windows 原生探针共用。
Platform: 仅 Windows；在其他平台导入时打印"需要 Windows"并跳过。
Needs: 可交互桌面会话（非服务会话）；Python 3.11+，`ctypes` 标准库即可。

用法：`from win32_input import Desktop`。提供窗口枚举与接管、`SendInput` 键鼠、裁剪截图、
前台归属检查；不注入脚本事件，也不伪造控件返回值。
