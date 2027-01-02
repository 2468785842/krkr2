#pragma once

#include "Win32DialogBackend.h"

#include <cstddef>

namespace krkr::dialog {
    // Decode the bounded RT_DIALOG payload. The plugin classifies each
    // item exactly as it would a script-supplied template.
    DialogTemplate ParseDialogResource(const void *bytes, std::size_t size);
    DialogTemplate LoadDialogResource(const std::string &filename,
                                      const std::string &name);
} // namespace krkr::dialog
