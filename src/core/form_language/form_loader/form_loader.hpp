#pragma once

// A form document's run-time loader (stage FD, phase FD3; owner decision
// FD-5): the objects a FormModel describes, made and wired. Internal until
// stage D. Generated C++ (FD5) and the loader build the same tree.
//
// Order: objects are made in document order, each control added to its
// parent control as it is made, so child order is document order (owner
// decision FD-2: later on top); then each property is set or bound in
// document order. A bound property takes its source's value and is
// subscribed in the same step (owner ruling FD-6 R2): the sources are the
// load's input (FormSources), and a missing or mistyped source refuses the
// whole load (E819). A form names no program code (FD-6 R6): behaviour is
// attached by the caller from program logic.

#include "../form_model/form_model.hpp"

#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../theme_language/source_text/theme_source_text.hpp"

#include "gui_forms/component.hpp"
#include "gui_forms/control.hpp"

#include "gui_forms/binding/binding_source/binding_source.hpp"
#include "gui_forms/binding/form_binding/form_binding.hpp"
#include "gui_forms/value.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::form_language {

// The window a form root describes, for the caller to apply: its title,
// client size, and the stable IDs of its accept and cancel buttons.
// `client-size="content"` sets size_to_content and leaves client_size
// empty: the caller sizes the window from its root
// (Window::size_client_to_content).
struct LoadedWindow final {
    std::string title{};
    std::optional<Size> client_size{};
    bool size_to_content{};
    std::string accept_button{};
    std::string cancel_button{};
};

// One source a run-time load binds: what generated code reaches as an
// owner member. The pointers are borrowed: each source must outlive the
// controls bound to it, or be disposed first.
using FormSourceReference =
    std::variant<Value<bool>*, Value<std::int32_t>*, Value<double>*, Command*, std::shared_ptr<BindingSource>>;

// The sources a run-time load binds, by the names the document's bindings
// write. Caller-owned; borrowed by load_form for its call.
class FormSources final : public LibraryAllocated {
public:
    // Adds `source` under `name`. A name added before, or one that is not a
    // binding source's spelling (one C++ identifier), is
    // std::invalid_argument, adding nothing.
    void add(std::string name, Value<bool>& source);
    void add(std::string name, Value<std::int32_t>& source);
    void add(std::string name, Value<double>& source);
    void add(std::string name, Command& source);
    void add(std::string name, std::shared_ptr<BindingSource> source);
    // The source added under `name`, or null.
    [[nodiscard]] const FormSourceReference* find(std::string_view name) const noexcept;
    // The resources a document's image names (`image="<name>"`) are
    // resolved in (form_image_resource); without them, the current
    // Application's. Borrowed: they must outlive the load.
    void use_resources(const ApplicationResources& resources) noexcept { resources_ = &resources; }
    [[nodiscard]] const ApplicationResources* resources() const noexcept { return resources_; }

private:
    struct NamedFormSource final {
        std::string name{};
        FormSourceReference source{};
    };
    void add_entry(std::string name, FormSourceReference source);
    std::vector<NamedFormSource> entries_{};
    const ApplicationResources* resources_{};
};

// The named converters a run-time load's field bindings name
// (`converter="<name>"`), what generated code reaches as an owner member.
// Caller-owned; borrowed by load_form for its call; each converter must
// outlive the controls bound through it, or be disposed first.
class FormConverters final : public LibraryAllocated {
public:
    // Adds `converter` under `name`. A name added before, or one that is
    // not one C++ identifier, is std::invalid_argument, adding nothing.
    void add(std::string name, FormConverter& converter);
    // The converter added under `name`, or null.
    [[nodiscard]] FormConverter* find(std::string_view name) const noexcept;

private:
    struct NamedFormConverter final {
        std::string name{};
        FormConverter* converter{};
    };
    std::vector<NamedFormConverter> entries_{};
};

// What a load made. Caller-owned: replaced whole by a load that succeeds,
// left as it was by one that refuses.
struct LoadedForm final {
    // The root object's control; for a form root, the form's control.
    Control::Ptr root{};
    // A form root's window; none for a control root.
    std::optional<LoadedWindow> window{};
    // Every object, at its FormModel::objects index (null for a form
    // root). Controls other than the root are also owned by their parents;
    // components are owned here only.
    std::vector<Component::Ptr> objects{};
};

enum class FormLoadOutcome : std::uint8_t {
    loaded,
    // A creator is missing, or a run-time type refused an object, a child
    // or a value (E811), or a binding's source is missing, of another kind
    // or refused (E819), every refusal reported: everything made is
    // released and `loaded` is unchanged.
    refused,
};

// Loads `model`, which build_form_model built from `source` against
// `schema`, binding its bound properties to `sources`; the model's source
// positions locate the diagnostics, and the source names the file.
// Everything is borrowed for the call. UI thread. Throws
// std::invalid_argument for a model with no objects (one that was never
// built, or whose build was refused).
[[nodiscard]] FormLoadOutcome load_form(const theme_language::ThemeSource& source, const FormSchema& schema,
                                        const FormModel& model, const FormSources& sources, LoadedForm& loaded,
                                        theme_language::ThemeDiagnosticList& diagnostics);
// The same, a binding's named converter found in `converters`: one it
// lacks refuses the load (E819).
[[nodiscard]] FormLoadOutcome load_form(const theme_language::ThemeSource& source, const FormSchema& schema,
                                        const FormModel& model, const FormSources& sources,
                                        const FormConverters& converters, LoadedForm& loaded,
                                        theme_language::ThemeDiagnosticList& diagnostics);

} // namespace gui_forms::form_language
