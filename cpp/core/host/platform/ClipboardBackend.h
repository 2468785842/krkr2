#pragma once

// 由窗口宿主安装 SDL3 实现的剪贴板后端；无头宿主不调用，剪贴板保持不可用。
void TVPInitNativeClipboardBackend();
