#pragma once

// Whether a stdio hard disconnect ends the model's session (owner, MCP
// 1.0.6: it does when no socket client is live), with a client that is
// attaching counted as live from the moment its connection is accepted.
// Counted only once its attach had completed, a client could have its
// session begun and then ended under it by a stdio end that the UI thread
// ran between the two (Windows, GUI_FORMS_MCP=fcfs with standard input
// closed: "your session ended (disconnect)" on the client's first read).
//
// Shared between the attach threads (begin, refuse, end) and the UI thread
// (the stdio end's decision). Owner: AutomationRun.

#include <atomic>
#include <cstdint>

namespace gui_forms::automation {

// What the stdio end does to the session.
enum class StdioEndOutcome : std::uint8_t {
    // A socket client is live or attaching: only the stdio client's work
    // is dropped.
    drop_model_work,
    // No client is live: the session ends and control returns to the user.
    end_session,
};

class AttachSessionGate final {
public:
    // A connection was accepted and starts to attach: live from now on.
    void attaching() noexcept { live_.fetch_add(1); }

    // An attaching connection was refused (it never served). True when it
    // was the last live client and standard input has ended: the stdio
    // end's rule, deferred while it attached, applies now.
    [[nodiscard]] bool refused() noexcept {
        const bool last = live_.fetch_sub(1) == 1;
        return last && stdio_ended_.load();
    }

    // A served connection ended. True when it was the last live client.
    [[nodiscard]] bool ended() noexcept {
        const bool last = live_.fetch_sub(1) == 1;
        return last;
    }

    // Standard input ended (the transport's thread).
    void note_stdio_ended() noexcept { stdio_ended_.store(true); }

    // The stdio end's decision, on the UI thread.
    [[nodiscard]] StdioEndOutcome stdio_end_outcome() const noexcept {
        if (live_.load() > 0) {
            return StdioEndOutcome::drop_model_work;
        }
        return StdioEndOutcome::end_session;
    }

    [[nodiscard]] std::int32_t live() const noexcept { return live_.load(); }

private:
    // Connections accepted and not yet refused or ended.
    std::atomic<std::int32_t> live_{0};
    std::atomic<bool> stdio_ended_{false};
};

} // namespace gui_forms::automation
