#pragma once

#include "TextureStorageSettings.h"

#include <string>

namespace krkr::render {
    std::string RendererName();
    // GPU 是唯一渲染后端（t5）：设备不可用时抛出带原因的错误，宿主在启动
    // 阶段调用它并以非零码终止，绝不回落到 CPU 合成。
    void RequireGpuBackend();
    render::TextureStorage SoftwareStorage();
    void CheckMemory();
    void ConsoleLog(const char *message);
    void DecodePVRTC(const void *compressed, int width, int height,
                     void *pixels, bool twoBitsPerPixel);
    void ReportTextureTooLarge();
    void ReportUnsupportedOperation(const char *operation,
                                    const char *renderer);
} // namespace krkr::render
