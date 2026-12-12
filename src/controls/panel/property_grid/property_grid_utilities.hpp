#pragma once

#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/inspection/inspection_types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::detail {

struct CompoundFieldSpec final {
    CompoundFieldSpec(std::string_view authored_name,
                      BindingValueKind authored_kind,
                      PropertyEditorKind authored_editor =
                          PropertyEditorKind::text,
                      std::vector<std::string> authored_choices = {})
        : name(authored_name), kind(authored_kind), editor(authored_editor),
          choices(std::move(authored_choices)) {}

    std::string_view name;
    BindingValueKind kind;
    PropertyEditorKind editor{PropertyEditorKind::text};
    std::vector<std::string> choices;
};

inline std::vector<CompoundFieldSpec> compound_fields(BindingValueKind kind) {
    switch (kind) {
    case BindingValueKind::point:
        return {{"x", BindingValueKind::number},
                {"y", BindingValueKind::number}};
    case BindingValueKind::size:
        return {{"width", BindingValueKind::number},
                {"height", BindingValueKind::number}};
    case BindingValueKind::rectangle:
        return {{"x", BindingValueKind::number},
                {"y", BindingValueKind::number},
                {"width", BindingValueKind::number},
                {"height", BindingValueKind::number}};
    case BindingValueKind::insets:
        return {{"left", BindingValueKind::number},
                {"top", BindingValueKind::number},
                {"right", BindingValueKind::number},
                {"bottom", BindingValueKind::number}};
    case BindingValueKind::color:
        return {{"red", BindingValueKind::unsigned_integer},
                {"green", BindingValueKind::unsigned_integer},
                {"blue", BindingValueKind::unsigned_integer},
                {"alpha", BindingValueKind::unsigned_integer}};
    case BindingValueKind::font:
        return {{"role", BindingValueKind::text, PropertyEditorKind::choice,
                 {"control", "content", "monospace"}},
                {"size", BindingValueKind::number},
                {"weight", BindingValueKind::unsigned_integer},
                {"italic", BindingValueKind::boolean,
                 PropertyEditorKind::boolean},
                {"letter_spacing", BindingValueKind::number}};
    case BindingValueKind::null:
    case BindingValueKind::boolean:
    case BindingValueKind::signed_integer:
    case BindingValueKind::unsigned_integer:
    case BindingValueKind::number:
    case BindingValueKind::text:
    case BindingValueKind::image:
    case BindingValueKind::enumeration:
    case BindingValueKind::object:
    case BindingValueKind::collection:
        // Not compound: edited as one value.
        return {};
    }
    // A kind outside the enumeration has no fields.
    return {};
}

inline std::optional<BindingValue> compound_field_value(
    const BindingValue& value, std::string_view field_name) {
    const std::string field = registered_name(field_name);
    if (const gui_forms::Point* item = std::get_if<Point>(&value)) {
        if (field == "x") {
            return BindingValue{(*item).x};
        }
        if (field == "y") {
            return BindingValue{(*item).y};
        }
    } else if (const gui_forms::Size* item = std::get_if<Size>(&value)) {
        if (field == "width") {
            return BindingValue{(*item).width};
        }
        if (field == "height") {
            return BindingValue{(*item).height};
        }
    } else if (const gui_forms::Rect* item = std::get_if<Rect>(&value)) {
        if (field == "x") {
            return BindingValue{(*item).x};
        }
        if (field == "y") {
            return BindingValue{(*item).y};
        }
        if (field == "width") {
            return BindingValue{(*item).width};
        }
        if (field == "height") {
            return BindingValue{(*item).height};
        }
    } else if (const gui_forms::Insets* item = std::get_if<Insets>(&value)) {
        if (field == "left") {
            return BindingValue{(*item).left};
        }
        if (field == "top") {
            return BindingValue{(*item).top};
        }
        if (field == "right") {
            return BindingValue{(*item).right};
        }
        if (field == "bottom") {
            return BindingValue{(*item).bottom};
        }
    } else if (const gui_forms::Color* item = std::get_if<Color>(&value)) {
        if (field == "red") {
            return BindingValue{static_cast<std::uint64_t>((*item).red)};
        }
        if (field == "green") {
            return BindingValue{static_cast<std::uint64_t>((*item).green)};
        }
        if (field == "blue") {
            return BindingValue{static_cast<std::uint64_t>((*item).blue)};
        }
        if (field == "alpha") {
            return BindingValue{static_cast<std::uint64_t>((*item).alpha)};
        }
    } else if (const gui_forms::FontSpec* item = std::get_if<FontSpec>(&value)) {
        if (field == "role") {
            switch ((*item).role) {
            case FontRole::control: return BindingValue{std::string("control")};
            case FontRole::content: return BindingValue{std::string("content")};
            case FontRole::monospace: return BindingValue{std::string("monospace")};
            }
            // A role outside the enumeration has no spelling.
            return {};
        }
        if (field == "size") {
            return BindingValue{(*item).size};
        }
        if (field == "weight") {
            return BindingValue{static_cast<std::uint64_t>((*item).weight)};
        }
        if (field == "italic") {
            return BindingValue{(*item).italic};
        }
        if (field == "letter_spacing") {
            return BindingValue{(*item).letter_spacing};
        }
    }
    return {};
}

inline std::optional<BindingValue> replace_compound_field(
    BindingValue value, std::string_view field_name,
    const BindingValue& replacement) {
    const std::string field = registered_name(field_name);
    if (gui_forms::Point* item = std::get_if<Point>(&value)) {
        const std::optional<double> number = as_type(replacement, types::float64);
        if (!number) {
            return {};
        }
        if (field == "x") {
            (*item).x = *number;
        } else if (field == "y") {
            (*item).y = *number;
        } else {
            return {};
        }
    } else if (gui_forms::Size* item = std::get_if<Size>(&value)) {
        const std::optional<double> number = as_type(replacement, types::float64);
        if (!number) {
            return {};
        }
        if (field == "width") {
            (*item).width = *number;
        } else if (field == "height") {
            (*item).height = *number;
        } else {
            return {};
        }
    } else if (gui_forms::Rect* item = std::get_if<Rect>(&value)) {
        const std::optional<double> number = as_type(replacement, types::float64);
        if (!number) {
            return {};
        }
        if (field == "x") {
            (*item).x = *number;
        } else if (field == "y") {
            (*item).y = *number;
        } else if (field == "width") {
            (*item).width = *number;
        } else if (field == "height") {
            (*item).height = *number;
        } else {
            return {};
        }
    } else if (gui_forms::Insets* item = std::get_if<Insets>(&value)) {
        const std::optional<double> number = as_type(replacement, types::float64);
        if (!number) {
            return {};
        }
        if (field == "left") {
            (*item).left = *number;
        } else if (field == "top") {
            (*item).top = *number;
        } else if (field == "right") {
            (*item).right = *number;
        } else if (field == "bottom") {
            (*item).bottom = *number;
        } else {
            return {};
        }
    } else if (gui_forms::Color* item = std::get_if<Color>(&value)) {
        // A channel outside uint8 has no form of it.
        const std::optional<std::uint8_t> read = as_type(replacement, TypeTag<std::uint8_t>{});
        if (!read) {
            return {};
        }
        const std::uint8_t channel = *read;
        if (field == "red") {
            (*item).red = channel;
        } else if (field == "green") {
            (*item).green = channel;
        } else if (field == "blue") {
            (*item).blue = channel;
        } else if (field == "alpha") {
            (*item).alpha = channel;
        } else {
            return {};
        }
    } else if (gui_forms::FontSpec* item = std::get_if<FontSpec>(&value)) {
        if (field == "role") {
            const std::string role = registered_name(
                binding_value_to_string(replacement));
            if (role == "control") {
                (*item).role = FontRole::control;
            } else if (role == "content") {
                (*item).role = FontRole::content;
            } else if (role == "monospace") {
                (*item).role = FontRole::monospace;
            } else {
                return {};
            }
        } else if (field == "size" || field == "letter_spacing") {
            const std::optional<double> number = as_type(replacement, types::float64);
            if (!number) {
                return {};
            }
            if (field == "size") {
                (*item).size = *number;
            } else {
                (*item).letter_spacing = *number;
            }
        } else if (field == "weight") {
            const std::optional<std::uint64_t> weight = as_type(replacement, types::uint64);
            if (!weight || *weight == 0U || *weight > 1000U) {
                return {};
            }
            (*item).weight = static_cast<std::uint16_t>(*weight);
        } else if (field == "italic") {
            const std::optional<bool> italic = as_type(replacement, types::boolean);
            if (!italic) {
                return {};
            }
            (*item).italic = *italic;
        } else {
            return {};
        }
    } else {
        return {};
    }
    return value;
}

} // namespace gui_forms::detail
