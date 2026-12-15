#pragma once

// The guidance providers' reach into the controls they annotate
// (restructure plan section 3.1): an ErrorProvider's error text and a
// HelpProvider's help text on a control, and the help request a
// HelpProvider raises on it.
//
// Holder: ErrorProvider and HelpProvider (src/controls/guidance/), each for
// the controls it has an entry for, under its own provider id.
//
// Rights: set and clear the text kept under the caller's provider id
// (another provider's text is untouched); raise on_help_requested, the
// control's protected help hook, as the target phase of a help request.
// Nothing else of Control's private parts.
//
// Stale use: the caller holds the control (a shared pointer from its entry)
// for the call. The functions are static, inline, one call each and keep
// nothing, so Release builds give the code friendship gave (section 3.4);
// the text forwards as given (no extra copy or move).

#include "gui_forms/control/control/control.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace gui_forms::detail {

class ControlProviderAccess final {
public:
    ControlProviderAccess() = delete;

    template <class Text>
    static void set_provider_error(Control& control, std::uint64_t provider_id, Text&& error) {
        control.set_provider_error(provider_id, std::forward<Text>(error));
    }
    static void clear_provider_error(Control& control, std::uint64_t provider_id) {
        control.clear_provider_error(provider_id);
    }
    template <class Text>
    static void set_provider_help(Control& control, std::uint64_t provider_id, Text&& description) {
        control.set_provider_help(provider_id, std::forward<Text>(description));
    }
    static void clear_provider_help(Control& control, std::uint64_t provider_id) {
        control.clear_provider_help(provider_id);
    }
    // The node showing a provider's message for `control` (item 5); empty
    // clears it.
    static void set_provider_error_node(Control& control, std::uint64_t provider_id, std::string stable_id) {
        control.set_provider_error_node(provider_id, std::move(stable_id));
    }
    static void on_help_requested(Control& control, HelpRequestEvent& request) { control.on_help_requested(request); }
};

} // namespace gui_forms::detail
