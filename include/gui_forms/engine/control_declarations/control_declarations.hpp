#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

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
//         [initial=#rrggbbaa]                            colour
//         [choices=<keyword>,... initial=<keyword>]      choice
//         [initial=true|false]                           boolean
//         [animatable=yes]
//   primitive <name> introduced=<major>.<minor> roles=<role>,... cost=<per-pixel>,<fixed>,<preparation>
//         [states=<state>,...] [inputs=<input>,...] [outsets=<l>,<t>,<r>,<b>] [prepared=<n>]
//   parameter <name> <number|colour|choice> [minimum=<n> maximum=<n>]
//         [default=<n>|#rrggbbaa|<choice>] [choices=<choice>,...] [animated=yes]
//
// A `parameter` belongs to the `primitive` above it; every other entry to
// the `control` above it. Numbers are written as the shortest text that
// reads back the same double. The first line is `# gui-forms control
// declarations 1`, which the reader requires.

// The text of `controls` and of the primitives `primitives` holds beyond
// the built-in ones (null: none), ending in a line feed. Each anatomy
// should be valid (validate_control_anatomy); the text of an invalid one
// is refused when it is read. Allocates.
[[nodiscard]] GUI_FORMS_API std::string write_control_declarations(std::span<const ControlAnatomy> controls,
                                                                  const PrimitiveRegistry* primitives);

namespace detail {
struct DeclaredControl;
struct DeclaredPrimitive;
} // namespace detail

// Read declarations: the control types, each an anatomy whose views refer
// to this object's storage (valid while it lives), and a primitive registry
// holding the built-in primitives and, after them, one stand-in for each
// declared primitive. A stand-in has the declared descriptor, so a sheet
// naming the primitive checks by name and parameter as the program's own
// would, and draws nothing (blank). Immutable once read; not copied.
class GUI_FORMS_API ControlDeclarations final {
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

private:
    friend struct ControlDeclarationsReader;
    std::vector<std::unique_ptr<detail::DeclaredControl>> storage_{};
    std::vector<std::unique_ptr<detail::DeclaredPrimitive>> declared_primitives_{};
    std::vector<ControlAnatomy> anatomies_{};
    PrimitiveRegistry registry_{};
};

// What reading gave: the declarations, or none with the first defect's
// line (from 1) and what it is: an entry that is not of the grammar above,
// a name of no vocabulary (role, state, kind, input), an anatomy
// validate_control_anatomy refuses (its defect's name), or a primitive the
// registry refuses (its outcome's name).
struct GUI_FORMS_API ControlDeclarationsRead final {
    std::unique_ptr<const ControlDeclarations> declarations{};
    std::size_t line{};
    std::string error{};
};

[[nodiscard]] GUI_FORMS_API ControlDeclarationsRead read_control_declarations(std::string_view text);

} // namespace gui_forms
