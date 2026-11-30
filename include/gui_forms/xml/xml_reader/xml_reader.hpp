#pragma once

#include "gui_forms/build_profile/build_profile.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/xml/types/xml_types.hpp"

#include <string_view>

namespace gui_forms {

// Reads one document of the subset described in xml_types.hpp. The whole
// input is checked before a result is returned; on any error the result
// holds the error, where it was found and an empty root, and nothing else
// is produced. Expected faults in the input never throw. Allocation failure
// propagates as std::bad_alloc; the limits bound the storage a read can
// retain to a small multiple of maximum_input_bytes.
//
// Not declared in a high-integrity build (GUI_FORMS_HIGH_INTEGRITY), where
// XML is read only into fixed storage set up once and nothing is allocated
// for it afterwards (the owner, 2026-11-29; STXlib's
// STXLIB_XML_BOUNDED_ONLY): a call is a compile error, not a refusal at run
// time. GUI.Forms' own readers (forms, controls, locales, dock layouts) read
// there as everywhere else.
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
[[nodiscard]] GUI_FORMS_API XmlReadResult read_xml(std::string_view utf8, const XmlLimits& limits = {});
#endif

} // namespace gui_forms
