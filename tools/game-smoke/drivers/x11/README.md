# drivers/x11

Role: X11 系统输入（`keyboard_x11.py`、`controller_focus_x11.py`）。
Lifecycle: 长期；Linux 原生探针与 CI 共用。
Platform: 仅 Linux/X11；无 DISPLAY 时打印"需要 Linux"并跳过。
Needs: X 服务器（CI 用 `xvfb-run`）、`xdotool`。

两个脚本都由 ctest 在 `KRKR2_ENABLE_X11_INPUT_SMOKE=ON` 时注册；`controller_focus_x11.py`
复用 `keyboard_x11.run`，只换脚本场景。
