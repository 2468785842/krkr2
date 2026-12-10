#pragma once

#include "RenderSettings.h"

#include <string>

namespace krkr::renderhost {
    std::string RendererName();
    render::TextureStorage SoftwareStorage();
    void CheckMemory();
    void ConsoleLog(const char *message);
    void DecodePVRTC(const void *compressed, int width, int height,
                     void *pixels, bool twoBitsPerPixel);
    void ReportTextureTooLarge();
    void ReportUnsupportedOperation(const char *operation,
                                    const char *renderer);
} // namespace krkr::renderhost
