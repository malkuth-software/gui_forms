#pragma once

// Form bindings made at creation (stage FD, FD-6; owner rulings R1, R2 and
// R4 of 2026-11-07). A form document binds a property with a `bind`
// element, `<bind property="value" to="interval_"/>`, and the generated
// code or the loader calls one of these while it builds the form: the
// property takes the source's value at the element's place in document
// order, and the subscription is made in the same
// call, so there is no default-then-overwrite and no separate connect step.
// The control keeps what each call made and ends it when it is destroyed.
//
// - A scalar Value: bind_form_value. One way, the property follows the
//   Value; two way, a change of the property (the user's) is also written
//   to the Value. The Value must outlive the control, or be disposed first:
//   a disposed Value is no longer written.
// - A field of a BindingSource's records: bind_form_field, through the
//   control's data_bindings() (Binding), with the direction and the
//   update trigger mapped onto its DataSourceUpdateMode.
// - A Command: the button's own bind(Command&), called directly.
// - A named converter (`converter="<name>"` on a field binding): a
//   FormConverter, passed to bind_form_field, converts the field's value to
//   the property's and back.
// - An image (`image="<name>"`): form_image_resource resolves the name to
//   an image of the application's resources when the object is made.
//
// Every call is UI-thread only and validates before it changes anything:
// an unknown or unbindable property, a kind the source cannot carry, a two
// way binding of a property that raises no change, or a disposed source
// throws std::invalid_argument and leaves the control as it was.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/types/binding_contract_types.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/binding/value/binding_value_kind/binding_value_kind.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/value.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {

class ApplicationResources;
class BindingSource;
class Control;

// A named converter of a form's field binding (`converter="<name>"`): the
// program derives one and gives it as the owner's member `<name>` (the
// generated code) or under `<name>` in a run-time load's FormConverters.
// `format` turns the field's value into the property's kind on its way to
// the control (Binding::format), `parse` the property's back on its way to
// the field (Binding::parse); each sets the event's value and `handled`, or
// leaves it unhandled for the standard conversion. The base converts
// nothing. A Component, so the binding's subscriptions end with it; it must
// outlive the bound control or be disposed first. UI thread.
class GUI_FORMS_API FormConverter : public Component {
public:
    FormConverter() = default;
    FormConverter(const FormConverter&) = delete;
    FormConverter& operator=(const FormConverter&) = delete;
    FormConverter(FormConverter&&) = delete;
    FormConverter& operator=(FormConverter&&) = delete;
    ~FormConverter() override;
    virtual void format(BindingConvertEvent& event);
    virtual void parse(BindingConvertEvent& event);
};

// Named converters, by the name a `converter="<name>"` writes: what a
// run-time load's field bindings take (load_form) and what a composite is
// made with (CompositeControl), as generated code takes the owner's member
// `<name>`. Caller-owned and borrowed for the call; each converter must
// outlive the controls bound through it, or be disposed first.
class GUI_FORMS_API FormConverters final : public LibraryAllocated {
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

// When a two-way binding of a text field writes the control's text back
// (owner ruling FD-6 R1): when the control validates (`on_validate`, the
// default, WinForms' DataSourceUpdateMode::OnValidation), or on every
// change (`on_change`).
enum class FormUpdateTrigger : std::uint8_t {
    on_validate,
    on_change,
};

// The kind of property a Value<T> carries: boolean for bool, a signed
// integer for int, a number for double. Other Value types are not bound.
template <typename T>
inline constexpr BindingValueKind form_value_kind = BindingValueKind::null;
template <>
inline constexpr BindingValueKind form_value_kind<bool> = BindingValueKind::boolean;
template <>
inline constexpr BindingValueKind form_value_kind<std::int32_t> = BindingValueKind::signed_integer;
template <>
inline constexpr BindingValueKind form_value_kind<double> = BindingValueKind::number;

// Binds `property` of `target` to `source`. See the header comment.
GUI_FORMS_API void bind_form_value(Control& target, std::string_view property, Value<bool>& source,
                     PropertyBindingDirection direction);
GUI_FORMS_API void bind_form_value(Control& target, std::string_view property, Value<std::int32_t>& source,
                     PropertyBindingDirection direction);
GUI_FORMS_API void bind_form_value(Control& target, std::string_view property, Value<double>& source,
                     PropertyBindingDirection direction);

// The generated code's spelling: `Kind` is the bound property's kind as
// the form schema recorded it, so a Value whose type does not carry that
// kind does not compile.
template <BindingValueKind Kind, typename T>
void bind_form_value(Control& target, std::string_view property, Value<T>& source,
                     PropertyBindingDirection direction) {
    static_assert(form_value_kind<T> != BindingValueKind::null,
                  "a form binds a Value<bool>, Value<int> or Value<double>");
    static_assert(form_value_kind<T> == Kind, "the Value's type does not carry the bound property's kind");
    bind_form_value(target, property, source, direction);
}

// Binds `property` of `target` to the field `field` of `source`'s current
// record. `trigger` matters only for a two-way binding.
GUI_FORMS_API void bind_form_field(Control& target, std::string_view property, const std::shared_ptr<BindingSource>& source,
                     std::string field, PropertyBindingDirection direction, FormUpdateTrigger trigger);
// The same, the value converted by `converter` both ways (FormConverter).
GUI_FORMS_API void bind_form_field(Control& target, std::string_view property, const std::shared_ptr<BindingSource>& source,
                     std::string field, PropertyBindingDirection direction, FormUpdateTrigger trigger,
                     FormConverter& converter);

// The image resource `name` of `resources` (ApplicationResources::icon), or
// of the current Application's resources: what a form's `image="<name>"`
// is when the object is made. std::invalid_argument naming it when no
// resource holds that name (or there are no resources). UI thread.
[[nodiscard]] GUI_FORMS_API ImageId form_image_resource(const ApplicationResources& resources, std::string_view name);
[[nodiscard]] GUI_FORMS_API ImageId form_image_resource(std::string_view name);

} // namespace gui_forms
