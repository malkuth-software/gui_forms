#pragma once

// A form document's XML front end (cp34: forms move to XML before 1.0).
// A form document is XML in GUI.Forms' bounded subset (xml_types.hpp, DK
// decision 43), read with where each element and attribute was written, so
// the model can locate its diagnostics and the editor can splice its edits.
// Internal until stage D.
//
// The vocabulary (docs/user/forms.md; form_model.hpp checks it):
//
//   <?xml version="1.0" encoding="UTF-8"?>
//   <form xmlns="urn:gui-forms:form:1" id="settings.window" text="Settings"
//       accept-button="settings.ok">
//     <panel id="settings.root">
//       <check-box id="settings.autosave">
//         <bind property="checked" to="autosave"/>
//       </check-box>
//     </panel>
//   </form>
//
// - An element is an object, named by its type in kebab case; `form` is the
//   window root. Its child elements are its children, in document order.
// - `id` holds the stable ID; `xmlns` (the root only) the language and its
//   version, form_namespace. Every other attribute is a property, always
//   set to its literal value.
// - `<bind property to field? mode? update?/>` directly inside an object
//   binds one of its properties instead.
// - `<span name? anchor rows? columns?/>` directly inside a type that holds
//   spans declares one region of its grid.
// - Whitespace between elements is indentation; an object holds no other
//   text.

#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../theme_language/source_text/theme_source_text.hpp"
#include "../../xml/xml_document/xml_document.hpp"

#include "gui_forms/xml/types/xml_types.hpp"

#include <cstdint>
#include <string_view>

namespace gui_forms::form_language {

// The default namespace a form document's root declares: the vocabulary
// and its version. An incompatible later vocabulary is `:2`.
inline constexpr std::string_view form_namespace = "urn:gui-forms:form:1";

// The attribute that holds an object's stable ID, and the root's namespace
// declaration; neither is a property.
inline constexpr std::string_view form_identity_attribute = "id";
inline constexpr std::string_view form_namespace_attribute = "xmlns";

// The deepest form document read. The model, fixture and composite
// definition walks no longer recurse (they follow stxlib::xml::Walk over
// the flat document); the bound is the reader's, and the depth of the form
// reader's fixed storage in a high-integrity build
// (detail::form_xml_storage_limits).
inline constexpr std::uint32_t form_xml_maximum_depth = 64U;
static_assert(form_xml_maximum_depth == detail::form_xml_storage_limits.maximum_depth,
              "the form reader's storage is as deep as a form document");

// The limits a form document is read under: XmlLimits with the input bound
// to a theme sheet's (theme_language::maximum_sheet_bytes), which the line
// table the diagnostics use admits, and the depth at form_xml_maximum_depth.
[[nodiscard]] XmlLimits form_xml_limits() noexcept;

// One read document: the flat document (its elements, and where each
// element and attribute was written), and the line table that turns those
// offsets into lines and columns. Caller-owned and reused; replaced whole
// by read_form_syntax, left empty by one that refuses. The model and the
// editor borrow it with the text it was read from.
//
// An element is named by its node (stxlib::xml::NodeRef): FormObject::
// element and the other positions the model records are node indices of
// this document, which in a form document (no text beside elements) are
// the elements' document order.
//
// In a high-integrity build the document is borrowed from the form
// reader's fixed storage (xml_document.hpp), which this syntax holds until
// release(): release it once the model is built, so that the next form
// read finds the storage free (read_form_model does).
struct FormSyntax final {
    detail::XmlHeldDocument held{};
    theme_language::LineStartTable lines{};

    // Whether a document is read. Requirement for document(): read().
    [[nodiscard]] bool read() const noexcept { return held.held(); }
    [[nodiscard]] const stxlib::xml::Document& document() const& noexcept { return held.document(); }
    const stxlib::xml::Document& document() const&& = delete;
    // Gives the document (and, in a high-integrity build, the storage) up;
    // the line table stays.
    void release() noexcept { held.release(); }
};

enum class FormSyntaxOutcome : std::uint8_t {
    read,
    // Not a document of the subset: one E821 (form_xml_invalid) whose
    // detail is the reader's error name (xml_error_name's words; in a
    // high-integrity build also node_storage_exceeded,
    // attribute_storage_exceeded, arena_storage_exceeded and
    // xml_storage_busy), at the reader's position.
    refused,
};

// Reads `source` (its text and, for the diagnostics, its file name) into
// `syntax`. Both are borrowed for the call.
[[nodiscard]] FormSyntaxOutcome read_form_syntax(const theme_language::ThemeSource& source, FormSyntax& syntax,
                                                 theme_language::ThemeDiagnosticList& diagnostics);

} // namespace gui_forms::form_language
