#pragma once

// The membrane between GUI.Forms' public XML types (xml_types.hpp: standard
// strings and vectors, the types GUI.Forms' interface reflects) and
// stxlib::xml, which reads and writes since 1.0.7 (STXC audit item J8).
// Internal: the read and write adapters (xml_reader.cpp, xml_writer.cpp)
// share it. The two Error sets name the same faults in the same order;
// stxlib::xml's two additions are the bridge's to handle: out_of_memory
// becomes std::bad_alloc (read_xml's and write_xml's stated allocation
// failure), and writer_misuse, which the adapters' call order cannot
// produce, is a defect reported as std::logic_error.

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/xml/types/xml_types.hpp"

#include <stxlib/text_view.hpp>
#include <stxlib/view.hpp>
#include <stxlib/xml.hpp>

#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

namespace gui_forms::detail {

static_assert(xml_depth_ceiling == stxlib::xml::depth_ceiling,
              "GUI.Forms' XML depth ceiling is stxlib::xml's");

// The same bounds, field for field.
[[nodiscard]] inline stxlib::xml::Limits library_xml_limits(const XmlLimits& limits) noexcept {
    stxlib::xml::Limits result{};
    result.maximum_input_bytes = limits.maximum_input_bytes;
    result.maximum_depth = limits.maximum_depth;
    result.maximum_elements = limits.maximum_elements;
    result.maximum_attributes_per_element = limits.maximum_attributes_per_element;
    result.maximum_name_bytes = limits.maximum_name_bytes;
    result.maximum_value_bytes = limits.maximum_value_bytes;
    return result;
}

// Borrows `text` for the length of a call into stxlib::xml.
[[nodiscard]] inline stxlib::View<char> library_bytes(const std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::View<char> result(text.data(), text.size());
    return result;
}

// A copy of text an stxlib::xml document or writer holds.
[[nodiscard]] inline std::string standard_text(const stxlib::TextView text) {
    std::string result{};
    if (!text.empty()) {
        result.assign(text.data(), text.count());
    }
    return result;
}

// Throws for the two library errors GUI.Forms' set does not hold (header
// comment); otherwise does nothing.
inline void throw_unrepresented_xml_error(const stxlib::xml::Error error) {
    if (error == stxlib::xml::Error::out_of_memory) {
        throw std::bad_alloc();
    }
    if (error == stxlib::xml::Error::writer_misuse) {
        throw std::logic_error("gui_forms XML adapter: stxlib::xml::Writer calls out of order");
    }
}

// GUI.Forms' name for a library error. Requirement: not out_of_memory or
// writer_misuse (throw_unrepresented_xml_error first).
[[nodiscard]] inline XmlError standard_xml_error(const stxlib::xml::Error error) noexcept {
    switch (error) {
    case stxlib::xml::Error::none: return XmlError::none;
    case stxlib::xml::Error::invalid_limits: return XmlError::invalid_limits;
    case stxlib::xml::Error::input_too_large: return XmlError::input_too_large;
    case stxlib::xml::Error::unsupported_encoding: return XmlError::unsupported_encoding;
    case stxlib::xml::Error::invalid_utf8: return XmlError::invalid_utf8;
    case stxlib::xml::Error::invalid_character: return XmlError::invalid_character;
    case stxlib::xml::Error::unexpected_end: return XmlError::unexpected_end;
    case stxlib::xml::Error::syntax_error: return XmlError::syntax_error;
    case stxlib::xml::Error::invalid_name: return XmlError::invalid_name;
    case stxlib::xml::Error::name_too_long: return XmlError::name_too_long;
    case stxlib::xml::Error::value_too_long: return XmlError::value_too_long;
    case stxlib::xml::Error::depth_exceeded: return XmlError::depth_exceeded;
    case stxlib::xml::Error::element_limit_exceeded: return XmlError::element_limit_exceeded;
    case stxlib::xml::Error::attribute_limit_exceeded: return XmlError::attribute_limit_exceeded;
    case stxlib::xml::Error::duplicate_attribute: return XmlError::duplicate_attribute;
    case stxlib::xml::Error::mismatched_end_tag: return XmlError::mismatched_end_tag;
    case stxlib::xml::Error::unknown_entity: return XmlError::unknown_entity;
    case stxlib::xml::Error::invalid_character_reference: return XmlError::invalid_character_reference;
    case stxlib::xml::Error::doctype_refused: return XmlError::doctype_refused;
    case stxlib::xml::Error::processing_instruction_refused: return XmlError::processing_instruction_refused;
    case stxlib::xml::Error::cdata_refused: return XmlError::cdata_refused;
    case stxlib::xml::Error::invalid_declaration: return XmlError::invalid_declaration;
    case stxlib::xml::Error::invalid_comment: return XmlError::invalid_comment;
    case stxlib::xml::Error::missing_root_element: return XmlError::missing_root_element;
    case stxlib::xml::Error::content_after_root: return XmlError::content_after_root;
    case stxlib::xml::Error::mixed_content: return XmlError::mixed_content;
    // out_of_memory and writer_misuse are thrown before this is called;
    // entity_refused and expansion_limit_exceeded come only from lenient
    // reads, which the adapters never make; the storage errors come only from
    // bounded reads and writes, which public_xml_error (xml_document.hpp)
    // maps first. Each case leaves, so the switch keeps the compliant form
    // (house style section 2: every enumerator listed, every case leaves).
    case stxlib::xml::Error::out_of_memory:
    case stxlib::xml::Error::writer_misuse:
    case stxlib::xml::Error::entity_refused:
    case stxlib::xml::Error::expansion_limit_exceeded:
    case stxlib::xml::Error::storage_not_ready:
    case stxlib::xml::Error::node_storage_exceeded:
    case stxlib::xml::Error::attribute_storage_exceeded:
    case stxlib::xml::Error::arena_storage_exceeded:
    case stxlib::xml::Error::entity_storage_exceeded:
    case stxlib::xml::Error::output_storage_exceeded:
    case stxlib::xml::Error::generation_exhausted: return XmlError::syntax_error;
    }
    // The one fallback: a value outside the enumeration is a malformed input
    // to the adapter.
    return XmlError::syntax_error;
}

} // namespace gui_forms::detail
