# drivers/macos

Role: macOS 输入与窗口捕获。
Lifecycle: 未实现（占位）。
Platform: 仅 macOS。

现状：macOS 的真实交互目前用仓库外的 CUA 工具完成（见 `.agents/notes/implemented/simplification/2026-11-27-macos-sdl3-runtime.md`），
本目录没有驱动。接入时按 `drivers/README.md` 的接口补 `cua.py` 或 AppKit 驱动，
并在 `repros/` 里换成统一调用；在此之前不要把 CUA 步骤写成可复用脚本。
