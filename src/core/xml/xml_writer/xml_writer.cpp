// write_xml: a thin adapter over stxlib::xml::Writer (STXC audit item J8;
// the writer itself moved to STXlib in 1.0.7). The writer validates and
// formats; this file walks GUI.Forms' public XmlElement tree in explicit
// work storage and describes it to the writer, strict content only, so an
// element with both children and text is refused with mixed_content as
// before. A failed write returns no text. Not compiled in a high-integrity
// build, whose writers write into fixed blocks (src/core/xml/xml_document).

#include "gui_forms/xml/xml_writer/xml_writer.hpp"

#if !defined(GUI_FORMS_HIGH_INTEGRITY)

#include "../../collections/bounded.hpp"
#include "../xml_bridge/xml_bridge.hpp"

#include <stxlib/text.hpp>
#include <stxlib/xml.hpp>

#include <cstddef>
#include <vector>

namespace gui_forms {

namespace {

// One element whose children are being written, and the next child.
struct WriteFrame final {
    const XmlElement* element{nullptr};
    std::size_t next_child{0U};
};

// The element's start tag, attributes and text. An element without
// children is closed at once.
void open_element(stxlib::xml::Writer& writer, const XmlElement& element) {
    writer.start_element(detail::library_bytes(element.name));
    for (const XmlAttribute& attribute : element.attributes) {
        writer.attribute(detail::library_bytes(attribute.name), detail::library_bytes(attribute.value));
    }
    writer.text(detail::library_bytes(element.text));
    if (element.children.empty()) {
        writer.end_element();
    }
}

} // namespace

XmlWriteResult write_xml(const XmlElement& root, const XmlWriteOptions& options, const XmlLimits& limits) {
    XmlWriteResult result{};
    if (limits.maximum_depth == 0U || limits.maximum_depth > xml_depth_ceiling) {
        result.error = XmlError::invalid_limits;
        return result;
    }
    stxlib::Utf8String output{};
    stxlib::xml::WriteOptions library_options{};
    library_options.indent_spaces = options.indent_spaces;
    library_options.declaration = options.declaration;
    library_options.allow_mixed_content = false;
    stxlib::xml::Writer writer(output, library_options, detail::library_xml_limits(limits));
    // At most maximum_depth frames: the writer refuses the element past it
    // and the walk stops at the first failure.
    stx::Bounded<WriteFrame> open(limits.maximum_depth);
    open_element(writer, root);
    if (!root.children.empty() && limits.maximum_depth != 0U) {
        open.append_or_throw(WriteFrame{&root, 0U});
    }
    while (!open.empty() && writer.error() == stxlib::xml::Error::none) {
        WriteFrame frame = open.last();
        const std::vector<XmlElement>& children = (*frame.element).children;
        if (frame.next_child == children.size()) {
            writer.end_element();
            open.take_last();
            continue;
        }
        const XmlElement& child = children[frame.next_child];
        ++frame.next_child;
        open.replace_last(frame);
        open_element(writer, child);
        if (!child.children.empty() && open.size() < limits.maximum_depth) {
            open.append_or_throw(WriteFrame{&child, 0U});
        }
    }
    const stxlib::xml::Error error = writer.finish();
    detail::throw_unrepresented_xml_error(error);
    if (error != stxlib::xml::Error::none) {
        result.error = detail::standard_xml_error(error);
        return result;
    }
    result.text = detail::standard_text(output.view());
    return result;
}

} // namespace gui_forms

#endif
