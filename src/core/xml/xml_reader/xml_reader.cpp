// read_xml and read_xml_located: thin adapters over stxlib::xml's strict
// reader (STXC audit item J8; the reader itself moved to STXlib in 1.0.7).
// The subset, every limit, every refusal and every reported position are
// stxlib::xml's strict mode; this file only converts its flat document into
// GUI.Forms' public XmlElement tree (and, for the located read, its
// recorded offsets into XmlLocations), so the public types stay the
// standard ones the interface reflects. GUI.Forms' own readers read the
// flat document directly (src/core/xml/xml_document); the located tree is
// built only for a caller that asks for it. Not compiled in a
// high-integrity build, which reads XML only into fixed storage
// (xml_reader.hpp, xml_located_reader.hpp).

#include "../../collections/chunked.hpp"
#include "gui_forms/xml/xml_reader/xml_reader.hpp"

#if !defined(GUI_FORMS_HIGH_INTEGRITY)

#include "../xml_bridge/xml_bridge.hpp"
#include "xml_located_reader.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/xml.hpp>

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

using stxlib::Optional;
using stxlib::xml::Document;
using stxlib::xml::NodeRef;

// One element's own fields: name, attributes, and (strict mode: at most one
// text node, and only without child elements) its text.
void copy_fields(const Document& document, const NodeRef node, XmlElement& element) {
    element.name = detail::standard_text(document.name(node));
    const std::size_t attribute_count = document.attribute_count(node);
    element.attributes.reserve(attribute_count);
    for (std::size_t index = 0; index < attribute_count; ++index) {
        XmlAttribute attribute{};
        attribute.name = detail::standard_text(document.attribute_name(node, index));
        attribute.value = detail::standard_text(document.attribute_value(node, index));
        element.attributes.push_back(std::move(attribute));
    }
    const Optional<NodeRef> first = document.first_child(node);
    if (first.present() && !document.is_element(*first.value())) {
        element.text = detail::standard_text(document.text(*first.value()));
    }
}

// A document element and the XmlElement being filled from it.
struct ConvertStep final {
    NodeRef source{};
    XmlElement* destination{nullptr};
};

// The document as a tree, level by level in a work list (no recursion,
// HOUSE_STYLE section 1). A destination's child list is reserved before it
// is filled, so the queued pointers into it stay valid.
XmlElement convert(const Document& document) {
    XmlElement root{};
    copy_fields(document, document.root(), root);
    stx::Chunked<ConvertStep> pending{};
    pending.append_or_throw(ConvertStep{document.root(), &root});
    std::vector<NodeRef> sources{};
    while (!pending.empty()) {
        const ConvertStep step = pending.take_last();
        sources.clear();
        Optional<NodeRef> child = document.first_child(step.source);
        while (child.present()) {
            const NodeRef node = *child.value();
            if (document.is_element(node)) {
                sources.push_back(node);
            }
            child = document.next_sibling(node);
        }
        if (sources.empty()) {
            continue;
        }
        std::vector<XmlElement>& children = (*step.destination).children;
        children.reserve(sources.size());
        for (const NodeRef source : sources) {
            XmlElement shallow{};
            copy_fields(document, source, shallow);
            children.push_back(std::move(shallow));
        }
        for (std::size_t index = 0; index < sources.size(); ++index) {
            if (document.child_count(sources[index]) == 0U) {
                continue;
            }
            pending.append_or_throw(ConvertStep{sources[index], &children[index]});
        }
    }
    return root;
}

// Every element's recorded offsets, in document order of its start tag
// (the order of the document's element nodes).
void copy_locations(const Document& document, detail::XmlLocations& locations) {
    locations.elements.reserve(document.element_count());
    for (std::size_t index = 0; index < document.node_count(); ++index) {
        const NodeRef node{static_cast<stxlib::u32>(index)};
        if (!document.is_element(node)) {
            continue;
        }
        const stxlib::xml::ElementLocation where = document.location(node);
        detail::XmlElementLocation record{};
        record.start_offset = where.start_offset;
        record.start_tag_end = where.start_tag_end;
        record.end_tag_offset = where.end_tag_offset;
        record.end_offset = where.end_offset;
        record.empty_element_tag = where.empty_element_tag;
        const std::size_t attribute_count = document.attribute_count(node);
        record.attributes.reserve(attribute_count);
        for (std::size_t attribute = 0; attribute < attribute_count; ++attribute) {
            const stxlib::xml::AttributeLocation written = document.attribute_location(node, attribute);
            detail::XmlAttributeLocation location{};
            location.name_offset = written.name_offset;
            location.value_offset = written.value_offset;
            location.value_end = written.value_end;
            record.attributes.push_back(location);
        }
        locations.elements.push_back(std::move(record));
    }
}

// One strict read; `locations`, when given, is filled on success and left
// empty on failure.
XmlReadResult read_document(std::string_view utf8, const XmlLimits& limits, detail::XmlLocations* locations) {
    if (locations != nullptr) {
        (*locations).elements.clear();
    }
    const stxlib::xml::ReadResult read =
        stxlib::xml::read(detail::library_bytes(utf8), detail::library_xml_limits(limits), stxlib::xml::ReadMode::strict);
    XmlReadResult result{};
    const stxlib::xml::ReadFailure* const failure = read.error();
    if (failure != nullptr) {
        detail::throw_unrepresented_xml_error((*failure).error);
        result.error = detail::standard_xml_error((*failure).error);
        result.position.byte_offset = (*failure).position.byte_offset;
        result.position.line = (*failure).position.line;
        result.position.column = (*failure).position.column;
        return result;
    }
    const Document& document = *read.document();
    result.root = convert(document);
    if (locations != nullptr) {
        copy_locations(document, *locations);
    }
    return result;
}

} // namespace

XmlReadResult read_xml(std::string_view utf8, const XmlLimits& limits) {
    XmlReadResult result = read_document(utf8, limits, nullptr);
    return result;
}

namespace detail {

XmlReadResult read_xml_located(std::string_view utf8, const XmlLimits& limits, XmlLocations& locations) {
    XmlReadResult result = read_document(utf8, limits, &locations);
    return result;
}

} // namespace detail

} // namespace gui_forms

#endif
