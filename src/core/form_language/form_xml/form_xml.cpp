// A form document's XML front end (cp34).

#include "form_xml.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace gui_forms::form_language {

XmlLimits form_xml_limits() noexcept {
    XmlLimits limits{};
    limits.maximum_input_bytes = theme_language::maximum_sheet_bytes;
    limits.maximum_depth = form_xml_maximum_depth;
    return limits;
}

FormSyntaxOutcome read_form_syntax(const theme_language::ThemeSource& source, FormSyntax& syntax,
                                   theme_language::ThemeDiagnosticList& diagnostics) {
    const XmlLimits limits = form_xml_limits();
    const detail::XmlDocumentRead read = detail::read_xml_document(detail::XmlReader::form, source.text, limits, syntax.held);
    if (!read.succeeded()) {
        theme_language::ThemeDiagnostic diagnostic{};
        diagnostic.code = theme_language::DiagnosticCode::form_xml_invalid;
        diagnostic.file = std::string(source.file);
        diagnostic.position.offset = theme_language::ByteOffset{static_cast<std::uint32_t>(read.position.byte_offset)};
        diagnostic.position.line = theme_language::LineNumber{read.position.line};
        diagnostic.position.column = theme_language::ColumnNumber{read.position.column};
        diagnostic.detail = std::string(detail::xml_document_error_name(read));
        diagnostics.add(std::move(diagnostic));
        syntax.lines.clear();
        return FormSyntaxOutcome::refused;
    }
    // The reader admitted the input, so it is within maximum_sheet_bytes,
    // the line table's bound.
    syntax.lines.reset(source.text);
    return FormSyntaxOutcome::read;
}

} // namespace gui_forms::form_language
