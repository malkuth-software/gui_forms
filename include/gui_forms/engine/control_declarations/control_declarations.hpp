#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/engine/effect_registry/effect_registry.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {

// Control declarations as text (the theme extension): what a theme compile
// needs to know of a program's own control types and primitives, written
// once by the program's build and read by tools that do not run the
// program (gui_forms_theme_check --controls, the schema export). The text
// extends a composite's lock grammar (`<category> <words>`, one entry a
// line, `#` comments and blank lines ignored); names are written in kebab
// case, as documents write them, and a word `key=value` sets one attribute:
//
//   control <type>
//   part <name> <role> [composed-from=<type>] [states=<state>,...]
//   publish <state>                       a standard state the type publishes
//   state <name>                          a custom state
//   item <system>                         an item system, then its own:
//   item-part <system> <name> <role> [composed-from=<type>] [states=...]
//   item-publish <system> <state>
//   item-state <system> <name>
//   style <--name> <part, or - for the control> <kind> use=<use>
//         [minimum=<n> maximum=<n> initial=<n>]          number, length, angle, integer
//         [initial=#rrggbbaa]                            color
//         [choices=<keyword>,... initial=<keyword>]      choice
//         [initial=true|false]                           boolean
//         [animatable=yes]
//   primitive <name> introduced=<major>.<minor> roles=<role>,... cost=<per-pixel>,<fixed>,<preparation>
//         [states=<state>,...] [inputs=<input>,...] [outsets=<l>,<t>,<r>,<b>] [prepared=<n>]
//   parameter <name> <number|color|choice> [minimum=<n> maximum=<n>]
//         [default=<n>|#rrggbbaa|<choice>] [choices=<choice>,...] [animated=yes]
//   effect <name> parent=<type> version=<n> rate=<frames per second>
//         [outsets=<l>,<t>,<r>,<b>] [backdrop=<margin>]
//   published-value <name>                 a value the program publishes
//                                          (Window::publish_value), as written
//
// A `parameter` belongs to the `primitive` above it; `effect` and
// `published-value` belong to no control; every other entry to the
// `control` above it. A theme compile checks an effect by its name alone
// (E417); the rest of the line is what EffectRegistry::add checks of a
// declaration, so a stand-in registers as the program's entry does. Numbers are written as the shortest text that
// reads back the same double. The first line is `# gui-forms control
// declarations 1`, which the reader requires.

// The text of `controls` and of the primitives `primitives` holds beyond
// the built-in ones (null: none), ending in a line feed. Each anatomy
// should be valid (validate_control_anatomy); the text of an invalid one
// is refused when it is read. Allocates.
[[nodiscard]] GUI_FORMS_API std::string write_control_declarations(std::span<const ControlAnatomy> controls,
                                                                  const PrimitiveRegistry* primitives);

// Everything a theme compile needs of a program, for the fuller writer
// below: its control types, its primitive registry (null: none of its
// own), its effect registry with the entries of `built_in_effects` left out
// (pass built_in_effect_registry(), which gui_forms_core cannot name; null
// for either: no effects, or every entry of `effects`), and the values it
// publishes. All borrowed for the call.
struct GUI_FORMS_API ControlDeclarationsSource final {
    std::span<const ControlAnatomy> controls{};
    const PrimitiveRegistry* primitives{};
    const EffectRegistry* effects{};
    const EffectRegistry* built_in_effects{};
    std::span<const std::string> published_values{};
};

// The text of `source`, ending in a line feed; the two-argument form is
// this with no effects and no published values.
[[nodiscard]] GUI_FORMS_API std::string write_control_declarations(const ControlDeclarationsSource& source);

namespace detail {
struct DeclaredControl;
struct DeclaredPrimitive;
struct DeclaredEffect;
} // namespace detail

// Read declarations: the control types, each an anatomy whose views refer
// to this object's storage (valid while it lives), and a primitive registry
// holding the built-in primitives and, after them, one stand-in for each
// declared primitive. A stand-in has the declared descriptor, so a sheet
// naming the primitive checks by name and parameter as the program's own
// would, and draws nothing (blank); a registry of stand-ins for the
// declared effects alone (EffectRegistry::add checked each; none is
// verified, since verification is a record in the program's binary, so
// each counts as unverified and the first writes its one line to standard
// error, as any unverified registration does); and the published values.
// Immutable once read; not copied.
class GUI_FORMS_API ControlDeclarations final : public LibraryAllocated {
public:
    ControlDeclarations();
    ~ControlDeclarations();
    ControlDeclarations(const ControlDeclarations&) = delete;
    ControlDeclarations& operator=(const ControlDeclarations&) = delete;
    ControlDeclarations(ControlDeclarations&&) = delete;
    ControlDeclarations& operator=(ControlDeclarations&&) = delete;

    [[nodiscard]] std::span<const ControlAnatomy> controls() const& noexcept { return anatomies_; }
    std::span<const ControlAnatomy> controls() const&& = delete;
    [[nodiscard]] const PrimitiveRegistry& primitives() const& noexcept { return registry_; }
    const PrimitiveRegistry& primitives() const&& = delete;
    [[nodiscard]] const EffectRegistry& effects() const& noexcept { return effects_; }
    const EffectRegistry& effects() const&& = delete;
    [[nodiscard]] std::span<const std::string> published_values() const& noexcept { return published_values_; }
    std::span<const std::string> published_values() const&& = delete;

private:
    friend struct ControlDeclarationsReader;
    std::vector<std::unique_ptr<detail::DeclaredControl>> storage_{};
    std::vector<std::unique_ptr<detail::DeclaredPrimitive>> declared_primitives_{};
    std::vector<std::unique_ptr<detail::DeclaredEffect>> declared_effects_{};
    std::vector<ControlAnatomy> anatomies_{};
    PrimitiveRegistry registry_{};
    EffectRegistry effects_{};
    std::vector<std::string> published_values_{};
};

// What reading gave: the declarations, or none with the first defect's
// line (from 1) and what it is: an entry that is not of the grammar above,
// a name of no vocabulary (role, state, kind, input), an anatomy
// validate_control_anatomy refuses (its defect's name), a primitive the
// registry refuses (its outcome's name), an effect EffectRegistry::add
// refuses, or a published value named twice.
struct GUI_FORMS_API ControlDeclarationsRead final {
    std::unique_ptr<const ControlDeclarations> declarations{};
    std::size_t line{};
    std::string error{};
};

[[nodiscard]] GUI_FORMS_API ControlDeclarationsRead read_control_declarations(std::string_view text);

} // namespace gui_forms
