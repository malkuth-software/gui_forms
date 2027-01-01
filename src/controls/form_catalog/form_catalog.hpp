#pragma once

// The form schema of every registry type: what the form compiler checks and
// generates documents against, and what GUI.Forms' public form documents
// (gui_forms/forms/form_documents) read. The registry's types come from the
// generated catalog (form_registry_catalog.hpp, `python3
// tools/control_registry.py emit-forms`), each described from a fresh
// prototype with its C++ class and header. Internal; part of the controls
// library, which holds every registry type.
//
// A type joins the schema when the loader and the generated code can make
// it alone: a control from its stable ID, or a component from nothing.
// Types that need another object (a dock site's workspace, a command's
// owner) are left out until a document can name that object. A type made
// only from a definition (CompositeControl) stays in the catalog but never
// joins the schema by its id: each composite joins as its own type, from
// its .control definition (the form compiler's add_composite_type).

#include "../../core/form_language/form_model/form_model.hpp"
#include "../scrollable_control/container_control/form_style_check.hpp"

#include "gui_forms/component.hpp"
#include "gui_forms/control.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace gui_forms::form_catalog {

struct FormCatalogEntry;

// Adds one catalog entry's type to a schema, or nothing when the type
// cannot be made alone.
using FormCatalogAdd = void (*)(const FormCatalogEntry& entry, form_language::FormSchema& schema);

// How a registry type is made (manifests/controls.json, `construction`):
// from a stable id alone (a component: from nothing), or only from a
// definition.
enum class CatalogConstruction : std::uint8_t {
    stable_id,
    definition,
};

struct FormCatalogEntry final {
    // The registered name, the C++ class in namespace gui_forms and its
    // public header: static storage, the generated catalog's literals.
    std::string_view id{};
    std::string_view cpp_type{};
    std::string_view header{};
    FormCatalogAdd add{};
    CatalogConstruction construction{CatalogConstruction::stable_id};
    // The registry's by-function category ("Text editing") and one-sentence
    // purpose: the MCP interface skill's control families
    // (src/controls/automation/skills).
    std::string_view category{};
    std::string_view purpose{};
};

// Every registry type, in registry order (manifests/controls.json, through
// the generated catalog). Static storage; any thread.
[[nodiscard]] std::span<const FormCatalogEntry> registry_catalog() noexcept;

template <typename Type>
inline constexpr bool form_control_alone = std::is_base_of_v<Control, Type> && std::is_constructible_v<Type, StableId>;

template <typename Type>
inline constexpr bool form_component_alone = std::is_base_of_v<Component, Type> &&
                                             !std::is_base_of_v<Control, Type> &&
                                             std::is_default_constructible_v<Type>;

// The registry types whose objects place their children by their bounds,
// with Dock and Anchor (the Windows Forms model; docs/user/layout.md), and
// so admit `placement="absolute"` in a document (form_model.hpp,
// Placement). A type absent here either places its children its own way
// (a split container, a strip, a CSS layout panel) or holds none a
// document places.
inline constexpr std::array<std::string_view, 9> form_absolute_containers{
    "panel",        "group_box",    "scaled_panel", "scaled_group_box", "material_panel",
    "user_control", "tab_page",     "splitter_panel", "wizard_page"};

// Whether the registry type `id` is one of form_absolute_containers.
[[nodiscard]] constexpr bool form_places_by_bounds(std::string_view id) noexcept {
    for (const std::string_view container : form_absolute_containers) {
        if (container == id) {
            return true;
        }
    }
    return false;
}

// The registry types whose objects open as an overlay: a composite's
// `<open target="@child"/>` and `<close target="@child"/>` take a child of
// one of these alone (control_model.cpp, E918 otherwise), and the
// composite shows and hides it (composite_control.cpp, open_overlay).
inline constexpr std::array<std::string_view, 4> form_overlay_types{
    "popup_container_box", "drop_down_button", "combo_box", "date_time_picker"};

// Whether the registry type `id` is one of form_overlay_types.
[[nodiscard]] constexpr bool form_opens_as_overlay(std::string_view id) noexcept {
    for (const std::string_view overlay : form_overlay_types) {
        if (overlay == id) {
            return true;
        }
    }
    return false;
}

// The CSS layout panels' style checks (E831), by registry type.
struct FormStyleCheckEntry final {
    std::string_view id;
    form_language::FormStyleCheck check;
};
inline constexpr std::array<FormStyleCheckEntry, 3> form_style_checks{{
    {"flex_panel", &layout_style_property::flex_panel_style_check},
    {"grid_panel", &layout_style_property::grid_panel_style_check},
    {"block_panel", &layout_style_property::block_panel_style_check},
}};

// The style check of the CSS layout panel `id` (E831), or none.
[[nodiscard]] constexpr form_language::FormStyleCheck form_style_check(std::string_view id) noexcept {
    for (const FormStyleCheckEntry& entry : form_style_checks) {
        if (entry.id == id) {
            return entry.check;
        }
    }
    return nullptr;
}

// A TabControl's document children: a TabPage becomes a page (add_page),
// anything else is left to add_child. The loader's FormChildAdopter.
[[nodiscard]] bool adopt_tab_page(Control& owner, const Control::Ptr& child);

template <typename Type>
void add_catalog_type(const FormCatalogEntry& entry, form_language::FormSchema& schema) {
    if constexpr (form_control_alone<Type>) {
        form_language::FormSchemaType type = form_language::form_control_type<Type>(std::string(entry.id));
        type.cpp_type = "gui_forms::" + std::string(entry.cpp_type);
        type.header = std::string(entry.header);
        type.places_by_bounds = form_places_by_bounds(entry.id);
        type.opens_as_overlay = form_opens_as_overlay(entry.id);
        type.check_style = form_style_check(entry.id);
        if (entry.id == "tab_control") {
            type.adopt_child = &adopt_tab_page;
            type.adopted_type = "gui_forms::TabPage";
            type.adopt_method = "add_page";
        }
        schema.types.push_back(std::move(type));
    } else if constexpr (form_component_alone<Type>) {
        form_language::FormSchemaType type = form_language::form_component_type<Type>(std::string(entry.id));
        type.cpp_type = "gui_forms::" + std::string(entry.cpp_type);
        type.header = std::string(entry.header);
        schema.types.push_back(std::move(type));
    } else {
        static_cast<void>(entry);
        static_cast<void>(schema);
    }
}

// Appends every registry type that can be made alone, in registry order.
// Makes and releases one prototype of each type. UI thread.
void add_registry_types(form_language::FormSchema& schema);

// The schema of every registry type that can be made alone, in registry
// order, then the reserved form root. UI thread.
[[nodiscard]] form_language::FormSchema registry_form_schema();

// The process's registry schema: registry_form_schema, made on the first
// call (UI thread) and never destroyed. Read by the public form documents
// and the forms.* model tools.
[[nodiscard]] const form_language::FormSchema& process_registry_schema();

} // namespace gui_forms::form_catalog
