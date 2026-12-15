#include "bridge_panels.hpp"

#include "lodestar_theme_package.hpp"

#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <stxlib/numeric_text.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/view.hpp>
#include <utility>
#include <variant>

namespace gui_forms::gallery::pages {

namespace {

// The package's sheet, as theme.json names it.
constexpr std::string_view lodestar_sheet_path = "lodestar.theme.css";

// The lamp words, in BridgeLamp's order.
constexpr std::array<std::string_view, 4> lamp_words{"off", "on", "error", "fault"};

} // namespace

void set_lodestar_theme(Control& panel) {
    const ThemePackage package = gui_forms::gallery::lodestar_theme_package();
    for (const ThemePackageFile& file : package.files) {
        if (file.path != lodestar_sheet_path) {
            continue;
        }
        // Compiled at attachment; the result is the panel's to report.
        static_cast<void>(panel.set_theme_sheet(file.bytes, "lodestar"));
        return;
    }
}

std::string fixed_text(const double value, const std::size_t decimals, const std::string_view suffix) {
    std::array<char, 48> storage{};
    stxlib::text::RealFormat format{};
    format.notation = stxlib::text::Notation::fixed;
    format.precision = decimals;
    const stxlib::MutableView<char> output(storage.data(), storage.size());
    const stxlib::text::Formatted formatted = stxlib::text::format_real(output, value, format);
    std::string text{};
    const stxlib::TextView* const written = formatted.text();
    if (written != nullptr) {
        text.assign((*written).data(), (*written).count());
    }
    text += suffix;
    return text;
}

void write_lamp(CompositeControl& composite, const std::string_view property, const BridgeLamp lamp) {
    const std::optional<BindingValue> current = composite.property_value(property);
    const PropertyEnumValue* const held = current ? std::get_if<PropertyEnumValue>(&*current) : nullptr;
    if (held == nullptr) {
        return;
    }
    const std::size_t index = static_cast<std::size_t>(lamp);
    PropertyEnumValue next = *held;
    next.name = std::string(lamp_words[index]);
    next.value = static_cast<std::int64_t>(index);
    composite.set_property_value(property, BindingValue{std::move(next)});
}

} // namespace gui_forms::gallery::pages
