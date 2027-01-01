#include "Win32DialogBackend.h"

namespace krkr::dialog {
    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend() {
        return nullptr;
    }

    bool PlatformDialogBackendAvailable() { return false; }
} // namespace krkr::dialog
