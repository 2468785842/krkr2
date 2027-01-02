#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>

namespace krkr::launch {
    // Engine thread only. A protocol error terminates this connection. Never
    // reopen a dialog on another host after a client may have acted on it.
    void StartDialogChannel();
    // In-process UI. Transfer one complete UTF-8 frame without a line ending.
    // The callbacks run on the engine thread and must not wait for the UI.
    enum class DialogTransfer { Accepted, Busy, Closed };
    struct DialogEndpoint {
        DialogTransfer (*post)(std::string_view);
        DialogTransfer (*poll)(std::string &);
    };
    void StartLocalDialogChannel(DialogEndpoint endpoint);
    bool LocalDialogChannel();
    void FinishDialogChannel();
    bool DialogChannelActive();
    // EOF on stdin still permits replies to commands already received.
    enum class DialogInputState { Ready, Backpressure, Closed };
    DialogInputState GetDialogInputState();
    // Continue a short pipe write without waiting. True when the active
    // channel has no buffered bytes. Keep pumping after the last dialog closes.
    bool FlushDialogOutput();
    bool SendDialogEvent(nlohmann::json event);
    // Null when no complete command is available. Check GetDialogInputState
    // to distinguish that case from a paused or closed input pipe.
    nlohmann::json ReadDialogCommand();
} // namespace krkr::launch
