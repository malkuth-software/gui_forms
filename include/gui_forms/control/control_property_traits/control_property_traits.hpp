#pragma once

#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/control/control_layout_styles/control_layout_styles.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"
#include "gui_forms/types.hpp"

#include <optional>
#include <stxlib/optional.hpp>

namespace gui_forms {

// Control's enumerations as property values: their choice sets are
// Control's descriptors, so the definitions live in control.cpp. The cursor
// travels as cursor_kind with inherit (empty) at 0 and each kind at its
// value plus one.
template <>
struct PropertyValueTraits<DockStyle> {
    static PropertyType type();
    static BindingValue to_binding(DockStyle value);
    static DockStyle from_binding(const BindingValue& value);
};

template <>
struct PropertyValueTraits<AnchorStyles> {
    static PropertyType type();
    static BindingValue to_binding(AnchorStyles value);
    static AnchorStyles from_binding(const BindingValue& value);
};

template <>
struct PropertyValueTraits<SelfAlignment> {
    static PropertyType type();
    static BindingValue to_binding(SelfAlignment value);
    static SelfAlignment from_binding(const BindingValue& value);
};

template <>
struct PropertyValueTraits<AutoSizeMode> {
    static PropertyType type();
    static BindingValue to_binding(AutoSizeMode value);
    static AutoSizeMode from_binding(const BindingValue& value);
};

template <>
struct PropertyValueTraits<LayoutDirection> {
    static PropertyType type();
    static BindingValue to_binding(LayoutDirection value);
    static LayoutDirection from_binding(const BindingValue& value);
};

// The landmark property's choices (Control::landmark): none, main,
// navigation, search, form and region at SemanticLandmark's values.
template <>
struct PropertyValueTraits<SemanticLandmark> {
    static PropertyType type();
    static BindingValue to_binding(SemanticLandmark value);
    static SemanticLandmark from_binding(const BindingValue& value);
};

template <>
struct PropertyValueTraits<stxlib::Optional<CursorKind>> {
    static PropertyType type();
    static BindingValue to_binding(stxlib::Optional<CursorKind> value);
    static stxlib::Optional<CursorKind> from_binding(const BindingValue& value);
};

namespace types {

inline constexpr TypeTag<stxlib::Optional<CursorKind>> optional_cursor_kind{};

} // namespace types

} // namespace gui_forms
