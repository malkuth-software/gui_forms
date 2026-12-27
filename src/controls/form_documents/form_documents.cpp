#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/forms/form_documents/form_documents.hpp"

#include "form_documents_detail.hpp"

#include "../form_catalog/form_catalog.hpp"

#include "../../core/form_language/form_loader/form_loader.hpp"
#include "../../core/form_language/form_loader/form_window_loader.hpp"
#include "../../core/form_language/form_model/form_model.hpp"
#include "../../core/resources/theme_bakes/theme_bakes.hpp"
#include "../../core/theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../core/theme_language/source_text/theme_source_text.hpp"

#include "gui_forms/window/window.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {


namespace {

[[nodiscard]] stxlib::View<char> view_of(std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::View<char> view(text.data(), static_cast<stxlib::usize>(text.size()));
    return view;
}

template <typename Element>
[[nodiscard]] stxlib::View<Element> view_of(const std::vector<Element>& elements GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::View<Element> view(elements.data(), static_cast<stxlib::usize>(elements.size()));
    return view;
}

[[nodiscard]] std::string_view text_of(const char* text, stxlib::usize bytes) noexcept {
    if (text == nullptr) {
        return std::string_view();
    }
    const std::string_view view(text, static_cast<std::size_t>(bytes));
    return view;
}

} // namespace

namespace detail {

// The diagnostics kept, in order; empty when the state could not be made.
stxlib::Unique<FormDocumentCheckState> form_document_check_state(
    const theme_language::ThemeDiagnosticList& diagnostics, bool compiled) {
    stxlib::OperationResult<stxlib::Unique<FormDocumentCheckState>> made =
        stxlib::Unique<FormDocumentCheckState>::make();
    if (made.failed()) {
        return stxlib::Unique<FormDocumentCheckState>();
    }
    stxlib::Unique<FormDocumentCheckState> state = std::move(made).take_value();
    (*state).compiled = compiled;
    (*state).errors = diagnostics.error_count();
    (*state).records.reserve(diagnostics.records().size());
    for (const theme_language::ThemeDiagnostic& record : diagnostics.records()) {
        FormDocumentCheckRecord kept{};
        kept.record = record;
        kept.label = theme_language::diagnostic_code_label(record.code);
        (*state).records.push_back(std::move(kept));
    }
    return state;
}

// The schema's types; the registry's when the schema holds none.
const form_language::FormSchema& form_document_schema(const FormDocumentSchemaState* state) {
    if (state == nullptr || (*state).schema == nullptr) {
        return form_catalog::process_registry_schema();
    }
    return *(*state).schema;
}

} // namespace detail

// ----- FormDocumentType -----

stxlib::View<char> FormDocumentType::name() const noexcept {
    return view_of(std::string_view((*(*state_).schema).types[index_].name));
}

bool FormDocumentType::holds_children() const noexcept {
    return (*(*state_).schema).types[index_].holds_children;
}

stxlib::View<PropertyDescriptor> FormDocumentType::properties() const noexcept {
    return view_of((*(*state_).schema).types[index_].properties);
}

stxlib::View<PropertyDescriptor> FormDocumentType::child_properties() const noexcept {
    return view_of((*(*state_).schema).types[index_].child_properties);
}

stxlib::usize FormDocumentType::interaction_count() const noexcept {
    return static_cast<stxlib::usize>((*(*state_).schema).types[index_].interactions.size());
}

stxlib::View<char> FormDocumentType::interaction(stxlib::usize index) const noexcept {
    const std::vector<std::string>& interactions = (*(*state_).schema).types[index_].interactions;
    if (index >= interactions.size()) {
        return stxlib::View<char>();
    }
    return view_of(std::string_view(interactions[static_cast<std::size_t>(index)]));
}

// ----- FormDocumentSchema -----

namespace {

detail::FormDocumentSchemaState registry_schema_state() {
    const detail::FormDocumentSchemaState state{&form_catalog::process_registry_schema()};
    return state;
}

} // namespace

const FormDocumentSchema& FormDocumentSchema::registry() {
    // Never destroyed, like the schema it borrows.
    static const detail::ProcessStatic<const detail::FormDocumentSchemaState> state{&registry_schema_state};
    static const detail::ProcessStatic<const FormDocumentSchema> schema{&detail::FormDocumentAccess::make_schema,
                                                                        &state.get()};
    return schema.get();
}

stxlib::usize FormDocumentSchema::type_count() const noexcept {
    return static_cast<stxlib::usize>((*(*state_).schema).types.size());
}

FormDocumentType FormDocumentSchema::type(stxlib::usize index) const noexcept {
    const FormDocumentType type(state_, index < type_count() ? index : 0U);
    return type;
}

stxlib::usize FormDocumentSchema::find(const char* name, stxlib::usize name_bytes) const noexcept {
    const std::string_view wanted = text_of(name, name_bytes);
    const std::vector<form_language::FormSchemaType>& types = (*(*state_).schema).types;
    for (std::size_t index = 0U; index < types.size(); ++index) {
        if (types[index].name == wanted) {
            return static_cast<stxlib::usize>(index);
        }
    }
    return type_count();
}

// ----- FormDocumentCheck -----

FormDocumentCheck::FormDocumentCheck() noexcept = default;
FormDocumentCheck::FormDocumentCheck(FormDocumentCheck&& other) noexcept = default;
FormDocumentCheck& FormDocumentCheck::operator=(FormDocumentCheck&& other) noexcept = default;
FormDocumentCheck::~FormDocumentCheck() = default;

FormDocumentCheck::FormDocumentCheck(stxlib::Unique<detail::FormDocumentCheckState> state) noexcept
    : state_(std::move(state)) {}

bool FormDocumentCheck::compiled() const noexcept {
    return state_.present() && (*state_).compiled;
}

stxlib::usize FormDocumentCheck::count() const noexcept {
    if (!state_.present()) {
        return 0U;
    }
    return static_cast<stxlib::usize>((*state_).records.size());
}

stxlib::usize FormDocumentCheck::error_count() const noexcept {
    if (!state_.present()) {
        return 0U;
    }
    return static_cast<stxlib::usize>((*state_).errors);
}

FormDocumentDiagnostic FormDocumentCheck::diagnostic(stxlib::usize index) const& noexcept {
    FormDocumentDiagnostic diagnostic{};
    if (index >= count()) {
        return diagnostic;
    }
    const detail::FormDocumentCheckRecord& kept = (*state_).records[static_cast<std::size_t>(index)];
    const theme_language::ThemeDiagnostic& record = kept.record;
    diagnostic.error =
        theme_language::diagnostic_severity(record.code) == theme_language::DiagnosticSeverity::error;
    diagnostic.line = static_cast<stxlib::usize>(record.position.line.value);
    diagnostic.column = static_cast<stxlib::usize>(record.position.column.value);
    diagnostic.code_label = view_of(std::string_view(kept.label));
    diagnostic.code_name = view_of(theme_language::diagnostic_code_name(record.code));
    diagnostic.file = view_of(std::string_view(record.file));
    diagnostic.rule = view_of(std::string_view(record.rule));
    diagnostic.property = view_of(std::string_view(record.property));
    diagnostic.detail = view_of(std::string_view(record.detail));
    return diagnostic;
}

FormDocumentCheck check_form_document(const FormDocumentSchema& schema, const char* file, stxlib::usize file_bytes,
                                      const char* document, stxlib::usize document_bytes) {
    theme_language::ThemeSource source{};
    source.file = text_of(file, file_bytes);
    source.text = text_of(document, document_bytes);
    form_language::FormSyntax syntax{};
    form_language::FormModel model{};
    theme_language::ThemeDiagnosticList diagnostics{};
    const form_language::FormModelOutcome built =
        form_language::read_form_model(source, syntax, detail::form_document_schema(detail::FormDocumentAccess::state(schema)), model, diagnostics);
    const bool compiled = built == form_language::FormModelOutcome::model_built;
    return detail::FormDocumentAccess::make_check(detail::form_document_check_state(diagnostics, compiled));
}

// ----- FormDocumentControls -----

FormDocumentControls::FormDocumentControls() noexcept = default;
FormDocumentControls::FormDocumentControls(FormDocumentControls&& other) noexcept = default;
FormDocumentControls& FormDocumentControls::operator=(FormDocumentControls&& other) noexcept = default;
FormDocumentControls::~FormDocumentControls() = default;

FormDocumentControls::FormDocumentControls(stxlib::Unique<detail::FormDocumentControlsState> state,
                                           FormDocumentCheck check) noexcept
    : state_(std::move(state)), check_(std::move(check)) {}

std::shared_ptr<Control> FormDocumentControls::root() const noexcept {
    if (!state_.present()) {
        return nullptr;
    }
    std::shared_ptr<Control> root = (*state_).root;
    return root;
}

FormDocumentControls load_form_document_controls(const FormDocumentSchema& schema, const char* file,
                                                 stxlib::usize file_bytes, const char* document,
                                                 stxlib::usize document_bytes) {
    theme_language::ThemeSource source{};
    source.file = text_of(file, file_bytes);
    source.text = text_of(document, document_bytes);
    form_language::FormSyntax syntax{};
    form_language::FormModel model{};
    theme_language::ThemeDiagnosticList diagnostics{};
    const form_language::FormSchema& types = detail::form_document_schema(detail::FormDocumentAccess::state(schema));
    const form_language::FormModelOutcome built =
        form_language::read_form_model(source, syntax, types, model, diagnostics);
    bool made = built == form_language::FormModelOutcome::model_built;
    // A form root describes a window: load_form_document_window's.
    if (made && types.types[model.objects[0].schema_type].name == form_language::form_root_type_name) {
        made = false;
    }
    form_language::LoadedForm loaded{};
    if (made) {
        const form_language::FormSources sources{};
        const form_language::FormLoadOutcome outcome =
            form_language::load_form(source, types, model, sources, loaded, diagnostics);
        made = outcome == form_language::FormLoadOutcome::loaded;
    }
    FormDocumentCheck check =
        detail::FormDocumentAccess::make_check(detail::form_document_check_state(diagnostics, made));
    if (!made) {
        return detail::FormDocumentAccess::make_controls(stxlib::Unique<detail::FormDocumentControlsState>(),
                                                         std::move(check));
    }
    stxlib::OperationResult<stxlib::Unique<detail::FormDocumentControlsState>> state =
        stxlib::Unique<detail::FormDocumentControlsState>::make();
    if (state.failed()) {
        return detail::FormDocumentAccess::make_controls(stxlib::Unique<detail::FormDocumentControlsState>(),
                                                         std::move(check));
    }
    stxlib::Unique<detail::FormDocumentControlsState> kept = std::move(state).take_value();
    (*kept).root = loaded.root;
    for (Component::Ptr& object : loaded.objects) {
        if (!object || std::dynamic_pointer_cast<Control>(object)) {
            continue;
        }
        (*kept).components.push_back(std::move(object));
    }
    return detail::FormDocumentAccess::make_controls(std::move(kept), std::move(check));
}

// ----- FormDocumentWindow -----

FormDocumentWindow::FormDocumentWindow() noexcept = default;
FormDocumentWindow::FormDocumentWindow(FormDocumentWindow&& other) noexcept = default;
FormDocumentWindow& FormDocumentWindow::operator=(FormDocumentWindow&& other) noexcept = default;
FormDocumentWindow::~FormDocumentWindow() = default;

FormDocumentWindow::FormDocumentWindow(stxlib::Unique<detail::FormDocumentWindowState> state,
                                       FormDocumentCheck check) noexcept
    : state_(std::move(state)), check_(std::move(check)) {}

Window* FormDocumentWindow::window() const& noexcept {
    if (!state_.present()) {
        return nullptr;
    }
    return (*state_).window.get();
}

stxlib::View<char> FormDocumentWindow::title() const& noexcept {
    if (!state_.present()) {
        return stxlib::View<char>();
    }
    return view_of(std::string_view((*state_).title));
}

FormDocumentWindow load_form_document_window(const FormDocumentSchema& schema, const char* file,
                                             stxlib::usize file_bytes, const char* document,
                                             stxlib::usize document_bytes) {
    // A program that declared its windows fixed at build time carries only
    // the bakes its declared themes reach (theme_bakes.hpp): a window made
    // here is a path its build did not prove.
    if (detail::program_theme_bakes().fixed_windows) {
        detail::report_dynamic_window_in_fixed_program();
    }
    const form_language::FormSources sources{};
    theme_language::ThemeDiagnosticList diagnostics{};
    form_language::LoadedWindowResult loaded = form_language::load_window(
        text_of(file, file_bytes), text_of(document, document_bytes), detail::form_document_schema(detail::FormDocumentAccess::state(schema)), sources,
        diagnostics);
    const bool made = static_cast<bool>(loaded);
    FormDocumentCheck check = detail::FormDocumentAccess::make_check(detail::form_document_check_state(diagnostics, made));
    if (!made) {
        return detail::FormDocumentAccess::make_window(stxlib::Unique<detail::FormDocumentWindowState>(),
                                                       std::move(check));
    }
    stxlib::OperationResult<stxlib::Unique<detail::FormDocumentWindowState>> state =
        stxlib::Unique<detail::FormDocumentWindowState>::make();
    if (state.failed()) {
        return detail::FormDocumentAccess::make_window(stxlib::Unique<detail::FormDocumentWindowState>(),
                                                       std::move(check));
    }
    stxlib::Unique<detail::FormDocumentWindowState> kept = std::move(state).take_value();
    (*kept).window = std::move(loaded.window);
    (*kept).components = std::move(loaded.components);
    (*kept).title = std::move(loaded.title);
    return detail::FormDocumentAccess::make_window(std::move(kept), std::move(check));
}

} // namespace gui_forms
