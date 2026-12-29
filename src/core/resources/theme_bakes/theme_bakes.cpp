#include "theme_bakes.hpp"

#include "../../failure/fail_fast.hpp"
#include "../../failure/proven_calls.hpp"

#include "../../theme/theme_bake/theme_bake.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/theme/program_theme_bake/program_theme_bake.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include <atomic>
#include <memory>
#include <cstddef>
#include <cstdio>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

namespace gui_forms::detail {
namespace {

// `name` without a variant's "-<digits>" and a store's "_up" or "_down": the
// stem the left-out list names.
std::string_view bake_stem(std::string_view name GUI_FORMS_LIFETIMEBOUND) noexcept {
    for (const std::string_view suffix : {std::string_view("_up"), std::string_view("_down")}) {
        if (name.size() > suffix.size() && name.ends_with(suffix)) {
            return text_slice(name, 0U, name.size() - suffix.size());
        }
    }
    const std::size_t dash = name.rfind('-');
    if (dash == std::string_view::npos || dash + 1U >= name.size()) {
        return name;
    }
    for (std::size_t at = dash + 1U; at < name.size(); ++at) {
        if (name[at] < '0' || name[at] > '9') {
            return name;
        }
    }
    return text_slice(name, 0U, dash);
}

#if defined(NDEBUG)
// Set by the first release-build report: later ones are not written.
std::atomic<bool> reported{};
#endif

// Fails fast in a debug build, or writes `text` once to stderr.
void report(const stxlib::Operation site, const std::string& text) noexcept {
#if !defined(NDEBUG)
    fail_fast(site, text);
#else
    static_cast<void>(site);
    // Nowhere to report a failed write to standard error.
    if (!reported.exchange(true, std::memory_order_acq_rel)) {
        static_cast<void>(std::fprintf(stderr, "%s\n", text.c_str()));
    }
#endif
}

} // namespace

const BakedTheme* program_baked_theme(const std::string_view key) noexcept {
    for (const BakedTheme& theme : program_theme_bakes().themes) {
        if (theme.key == key) {
            return &theme;
        }
    }
    return nullptr;
}

bool theme_bake_left_out(std::string_view name) noexcept {
    const std::string_view stem = bake_stem(name);
    for (const std::string_view left_out : program_theme_bakes().left_out) {
        if (left_out == name || left_out == stem) {
            return true;
        }
    }
    return false;
}

void report_left_out_theme_bake(std::string_view name) noexcept {
    try {
        std::string text = "GUI.Forms: the theme bake ";
        text.append(name);
        text.append(" was asked for, but this program's build left it out (");
        text.append(program_theme_bakes().declaration);
        text.append("). Declare the theme that names it, or name it in BAKES, in gui_forms_theme_bakes; a program "
                    "whose windows are made at run time declares DYNAMIC_WINDOWS and carries every bake.");
        report("theme_bakes.left_out", text);
    } catch (const std::bad_alloc&) {
        // No storage for a diagnostic. Leave the caller's decision intact.
        return;
    } catch (const std::length_error&) {
        // The assembled diagnostic exceeds the string limit.
        return;
    }
}

void report_unreadable_theme_bake(const std::string_view key) noexcept {
    try {
        std::string text = "GUI.Forms: the theme ";
        text.append(key);
        text.append(" baked by ");
        text.append(program_theme_bakes().declaration);
        text.append(" does not read with this engine; rebuild the program so theme_check bakes it again.");
        report("theme_bakes.unreadable_theme", text);
    } catch (const std::bad_alloc&) {
        // No storage for a diagnostic. Leave the caller's decision intact.
        return;
    } catch (const std::length_error&) {
        // The assembled diagnostic exceeds the string limit.
        return;
    }
}

void report_dynamic_window_in_fixed_program() noexcept {
    try {
        std::string text = "GUI.Forms: a form document was made into a window at run time, but this program "
                           "declared its windows fixed at build time (";
        text.append(program_theme_bakes().declaration);
        text.append("), so its build may have left out bakes the window's theme reaches. Declare DYNAMIC_WINDOWS "
                    "in gui_forms_theme_bakes instead.");
        report("theme_bakes.dynamic_window", text);
    } catch (const std::bad_alloc&) {
        // No storage for a diagnostic. Leave the caller's decision intact.
        return;
    } catch (const std::length_error&) {
        // The assembled diagnostic exceeds the string limit.
        return;
    }
}

} // namespace gui_forms::detail

namespace gui_forms {

std::shared_ptr<const Theme> read_program_theme_bake(const std::string_view package_name) {
    const std::string key = detail::program_theme_bake_key(package_name);
    const detail::BakedTheme* const baked = detail::program_baked_theme(key);
    if (baked == nullptr) {
        return nullptr;
    }
    ThemeDefinition definition{};
    theme_language::KeptPalette palette{};
    const std::span<const std::byte> bytes = std::as_bytes((*baked).bytes);
    if (!detail::read_theme_bake(bytes, definition, palette)) {
        detail::report_unreadable_theme_bake(key);
        return nullptr;
    }
    std::shared_ptr<const Theme> theme = detail::theme_from_bake(definition, palette);
    return theme;
}

} // namespace gui_forms
