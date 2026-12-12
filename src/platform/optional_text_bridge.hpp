#pragma once

// The membrane's optional text (gui_forms::String, the D15 Optional sweep)
// against the standard optional text that events, Delegates and property
// views still carry (their payloads are reflected and catalogued, so they
// stay std::optional<std::string>). Kept apart from stxlib_bridge.hpp so
// the general bridge does not pull in gui_forms::String; the optional
// rewrite includes this header where it writes either form.
//
// A present String copies into a std::string (std::bad_alloc as any
// std::string); a std::string becomes a String, which throws
// std::invalid_argument for text that is not UTF-8, as String's own
// constructor does.

#include "gui_forms/types/string/string.hpp"

#include <stxlib/optional.hpp>

#include <optional>
#include <string>

namespace gui_forms::platform {

[[nodiscard]] inline std::optional<std::string> standard_optional_text(
    const stxlib::Optional<gui_forms::String>& source) {
    const gui_forms::String* const held = source.value();
    if (held == nullptr) {
        const std::optional<std::string> absent;
        return absent;
    }
    std::optional<std::string> result((*held).to_std_string());
    return result;
}

[[nodiscard]] inline stxlib::Optional<gui_forms::String> membrane_optional_text(
    const std::optional<std::string>& source) {
    if (!source.has_value()) {
        return stxlib::Optional<gui_forms::String>::none();
    }
    const stxlib::Optional<gui_forms::String> result = stxlib::Optional<gui_forms::String>::of(gui_forms::String(*source));
    return result;
}

} // namespace gui_forms::platform
