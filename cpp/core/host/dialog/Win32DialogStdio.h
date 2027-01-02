#pragma once

namespace krkr::dialog {
    // Shared launcher sessions must service input even without an open dialog.
    void PumpDialogCommands();
} // namespace krkr::dialog
