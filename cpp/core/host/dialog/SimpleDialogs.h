#pragma once

#include "HostDecls.h"

#include <cstddef>
#include <optional>

namespace krkr::dialog {
    // Platform APIs return zero-based button positions. By default the last
    // button handles Escape. An empty optional requests the platform path
    // before any interaction took place.
    std::optional<int> TryShowSimpleDialog(const ttstr &caption,
                                           const ttstr &prompt,
                                           const std::vector<ttstr> &buttons,
                                           ttstr *input = nullptr,
                                           std::size_t defaultButton = 0,
                                           int cancelButton = -1);
} // namespace krkr::dialog
