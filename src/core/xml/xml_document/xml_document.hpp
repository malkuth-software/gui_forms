#pragma once

// GUI.Forms' own XML readers and writers (form, control and fixture
// documents, a composite's children, locale files, dock layouts) read the
// flat document stxlib::xml gives (Document, Walk and its index queries) and
// write through stxlib::xml::Writer directly, instead of building XmlElement
// trees (XML engine map, 2026-11-29, options A and D). Internal: the public
// read_xml, write_xml and XmlElement stay what they are in an ordinary
// build (the membrane rule).
//
// One walker path in every build. Only where a document's tables and a
// writer's output live differs:
// - an ordinary build reads with stxlib::xml::read(): the document owns its
//   tables, grown through STXlib's allocator, and lives as long as its
//   holder; a writer appends to a Utf8String;
// - a high-integrity build (GUI_FORMS_HIGH_INTEGRITY; STXlib built with
//   STXLIB_XML_BOUNDED_ONLY, cmake/HighIntegrity.cmake) allocates nothing
//   for XML after start-up (the owner, 2026-11-29: "the xml implementation
//   would need to have its own memory and be pre-allocated and never use
//   more than that"). Each reader below has one stxlib::xml::Storage and
//   each writer one block, all in static storage sized by the named limits
//   below (constinit, so they cost no code at start-up and live in the
//   image's zero-filled data). A document past a limit is that table's
//   named refusal at its position in the input (docs/XML.md in STXlib),
//   never a truncated document.
//
// Ownership and threads. A reader's storage, or a writer's block, has at
// most one holder at a time (XmlHeldDocument, XmlHeldWriter). The holder
// takes it with an atomic exchange when its read or write begins and gives
// it back when it releases it (release(), its next read, or its
// destructor). A read or write that finds it held, on this thread or on
// another, is refused before any byte is read or written (xml_storage_busy),
// so no storage is ever touched by two threads at once and no borrowed
// document goes stale under its holder. The thread holding a storage owns
// it until it gives it back. In practice each is held for the length of one
// call on the thread that makes it: the UI thread for form, control,
// fixture and composite reads and for dock layouts (DockLayout is
// single-threaded by contract), and whichever thread reads or writes a
// locale file. Every consumer finishes with its document before it returns,
// except a form or control syntax whose model its caller builds next; that
// caller releases it once the model is built (read_form_model,
// read_control_model's callers, the form editor). An ordinary build has no
// storage and no lease: every read owns its document, on any thread.

#include "gui_forms/xml/types/xml_types.hpp"

#include <stxlib/text_view.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>
#include <stxlib/xml.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#if defined(GUI_FORMS_HIGH_INTEGRITY) && !defined(STXLIB_XML_BOUNDED_ONLY)
#error "a high-integrity build reads XML only into fixed storage: build STXlib with STXLIB_XML_BOUNDED_ONLY (cmake/HighIntegrity.cmake)"
#endif

namespace gui_forms::detail {

// ---- the fixed storage of a high-integrity build ----------------------------
//
// Every table and block size below is a high-integrity setting, so that a
// deployment sizes the storage to its own documents: the
// GUI_FORMS_HIGH_INTEGRITY_XML_* cache entries of cmake/HighIntegrity.cmake,
// passed to every unit as the GUI_FORMS_XML_* definitions read here. The
// defaults here are the settings' defaults (kept equal to the table there),
// used when a definition is absent (an ordinary build, which has no
// storage). The depths are not settings: each is its consumer's depth
// constant (form_xml_maximum_depth, locale_maximum_xml_depth,
// dock_layout_maximum_xml_depth), which static_asserts beside the
// consumers hold them to.
//
// The defaults are sized from the shipped documents (measured 2026-11-29
// over every .form, .control and test document in gui_forms and
// gui_forms_tests: at most 50 nodes, 220 attributes, 7 KiB of decoded names
// and values, 9.8 KiB of input and 5 levels in one form or control
// document), not from storage_limits_for, which would size for the input
// bound. A document past a size is refused with the table's name. Byte
// totals are storage_bytes of each, on 64-bit targets.

#if !defined(GUI_FORMS_XML_FORM_NODES)
#define GUI_FORMS_XML_FORM_NODES 2048
#endif
#if !defined(GUI_FORMS_XML_FORM_ATTRIBUTES)
#define GUI_FORMS_XML_FORM_ATTRIBUTES 8192
#endif
#if !defined(GUI_FORMS_XML_FORM_ARENA_BYTES)
#define GUI_FORMS_XML_FORM_ARENA_BYTES 262144
#endif
#if !defined(GUI_FORMS_XML_CONTROL_NODES)
#define GUI_FORMS_XML_CONTROL_NODES 2048
#endif
#if !defined(GUI_FORMS_XML_CONTROL_ATTRIBUTES)
#define GUI_FORMS_XML_CONTROL_ATTRIBUTES 8192
#endif
#if !defined(GUI_FORMS_XML_CONTROL_ARENA_BYTES)
#define GUI_FORMS_XML_CONTROL_ARENA_BYTES 262144
#endif
#if !defined(GUI_FORMS_XML_LOCALE_NODES)
#define GUI_FORMS_XML_LOCALE_NODES 8192
#endif
#if !defined(GUI_FORMS_XML_LOCALE_ATTRIBUTES)
#define GUI_FORMS_XML_LOCALE_ATTRIBUTES 16384
#endif
#if !defined(GUI_FORMS_XML_LOCALE_ARENA_BYTES)
#define GUI_FORMS_XML_LOCALE_ARENA_BYTES 262144
#endif
#if !defined(GUI_FORMS_XML_DOCK_NODES)
#define GUI_FORMS_XML_DOCK_NODES 4096
#endif
#if !defined(GUI_FORMS_XML_DOCK_ATTRIBUTES)
#define GUI_FORMS_XML_DOCK_ATTRIBUTES 16384
#endif
#if !defined(GUI_FORMS_XML_DOCK_ARENA_BYTES)
#define GUI_FORMS_XML_DOCK_ARENA_BYTES 262144
#endif
#if !defined(GUI_FORMS_XML_COMPOSITE_WRITER_BYTES)
#define GUI_FORMS_XML_COMPOSITE_WRITER_BYTES 262144
#endif
#if !defined(GUI_FORMS_XML_LOCALE_WRITER_BYTES)
#define GUI_FORMS_XML_LOCALE_WRITER_BYTES 262144
#endif
#if !defined(GUI_FORMS_XML_DOCK_WRITER_BYTES)
#define GUI_FORMS_XML_DOCK_WRITER_BYTES 262144
#endif

// Form documents, a form's fixture and a composite's children: by default
// 40 times the largest shipped document's nodes and 37 times its
// attributes and decoded bytes, at form_xml_maximum_depth (64), with
// locations (diagnostics and the editor report against the text). About
// 880 KiB by default.
inline constexpr stxlib::xml::StorageLimits form_xml_storage_limits{
    .maximum_nodes = static_cast<std::uint32_t>(GUI_FORMS_XML_FORM_NODES),
    .maximum_attributes = static_cast<std::uint32_t>(GUI_FORMS_XML_FORM_ATTRIBUTES),
    .maximum_arena_bytes = static_cast<stxlib::usize>(GUI_FORMS_XML_FORM_ARENA_BYTES),
    .maximum_depth = 64U,
    .maximum_entity_bytes = 0U,
    .locations = true,
};

// Composite control documents: as the form's by default, its own storage
// (a composite's children are read into the form storage while its control
// document is held), at the same depth, with locations. About 880 KiB by
// default.
inline constexpr stxlib::xml::StorageLimits control_xml_storage_limits{
    .maximum_nodes = static_cast<std::uint32_t>(GUI_FORMS_XML_CONTROL_NODES),
    .maximum_attributes = static_cast<std::uint32_t>(GUI_FORMS_XML_CONTROL_ATTRIBUTES),
    .maximum_arena_bytes = static_cast<stxlib::usize>(GUI_FORMS_XML_CONTROL_ARENA_BYTES),
    .maximum_depth = 64U,
    .maximum_entity_bytes = 0U,
    .locations = true,
};
static_assert(control_xml_storage_limits.maximum_depth == form_xml_storage_limits.maximum_depth,
              "control documents are read under the form documents' limits");

// Locale files: no file ships with the library, so the default is a
// realistic locale, not locale_xml_limits' 1 MiB input ceiling: 256 KiB of
// input (several thousand records), whose decoded bytes are at most its
// input, with 8192 nodes and two attributes to a node (a <control> carries
// its name and a field or two); at locale_maximum_xml_depth (256), without
// locations. A larger locale is refused with the table's name, and the
// settings raise it. About 1.1 MiB by default.
inline constexpr stxlib::xml::StorageLimits locale_xml_storage_limits{
    .maximum_nodes = static_cast<std::uint32_t>(GUI_FORMS_XML_LOCALE_NODES),
    .maximum_attributes = static_cast<std::uint32_t>(GUI_FORMS_XML_LOCALE_ATTRIBUTES),
    .maximum_arena_bytes = static_cast<stxlib::usize>(GUI_FORMS_XML_LOCALE_ARENA_BYTES),
    .maximum_depth = 256U,
    .maximum_entity_bytes = 0U,
    .locations = false,
};

// Dock layouts: written at run time, so sized from the model's own bounds:
// 4096 nodes hold a layout of several hundred panels with their records
// and memories (a panel writes at most six elements), with four attributes
// each; at dock_layout_maximum_xml_depth (48), without locations. About
// 960 KiB by default.
inline constexpr stxlib::xml::StorageLimits dock_layout_xml_storage_limits{
    .maximum_nodes = static_cast<std::uint32_t>(GUI_FORMS_XML_DOCK_NODES),
    .maximum_attributes = static_cast<std::uint32_t>(GUI_FORMS_XML_DOCK_ATTRIBUTES),
    .maximum_arena_bytes = static_cast<stxlib::usize>(GUI_FORMS_XML_DOCK_ARENA_BYTES),
    .maximum_depth = 48U,
    .maximum_entity_bytes = 0U,
    .locations = false,
};

static_assert(stxlib::xml::storage_bytes(form_xml_storage_limits) != 0U, "the form storage's size is representable");
static_assert(stxlib::xml::storage_bytes(control_xml_storage_limits) != 0U,
              "the control storage's size is representable");
static_assert(stxlib::xml::storage_bytes(locale_xml_storage_limits) != 0U,
              "the locale storage's size is representable");
static_assert(stxlib::xml::storage_bytes(dock_layout_xml_storage_limits) != 0U,
              "the dock layout storage's size is representable");

// The writers' blocks: their depth (the frames) and output bytes. By
// default a composite's children are at most its document (the form
// storage's arena), a locale file at most what the locale storage reads
// back, and a dock layout at most the dock storage's arena, so that what is
// written can be read back.
inline constexpr std::uint32_t composite_children_writer_depth = 64U;
inline constexpr stxlib::usize composite_children_writer_bytes =
    static_cast<stxlib::usize>(GUI_FORMS_XML_COMPOSITE_WRITER_BYTES);
inline constexpr std::uint32_t locale_writer_depth = 256U;
inline constexpr stxlib::usize locale_writer_bytes = static_cast<stxlib::usize>(GUI_FORMS_XML_LOCALE_WRITER_BYTES);
inline constexpr std::uint32_t dock_layout_writer_depth = 48U;
inline constexpr stxlib::usize dock_layout_writer_bytes = static_cast<stxlib::usize>(GUI_FORMS_XML_DOCK_WRITER_BYTES);

// The readers, each with its own storage in a high-integrity build.
enum class XmlReader : std::uint8_t {
    // Form documents, a form's fixture, and a composite's children (read as
    // a form document while the control document is held).
    form,
    // Composite control documents.
    control,
    locale,
    dock_layout,
};

// The writers, each with its own block in a high-integrity build.
enum class XmlWriterKind : std::uint8_t {
    composite_children,
    locale,
    dock_layout,
};

// The limits a reader's storage was sized for (zero-depth limits are never
// returned). The same in every build, so that tests can reach each one.
[[nodiscard]] stxlib::xml::StorageLimits xml_reader_storage_limits(XmlReader reader) noexcept;

// ---- reading ----------------------------------------------------------------

// The outcome of one read: none, the reader's error with its position, or
// the storage held by another reader (busy, before any byte was read).
struct XmlDocumentRead final {
    stxlib::xml::Error error{stxlib::xml::Error::none};
    bool busy{false};
    XmlSourcePosition position{};

    [[nodiscard]] bool succeeded() const noexcept {
        const bool read = !busy && error == stxlib::xml::Error::none;
        return read;
    }
};

// A read document and, in a high-integrity build, the reader's storage it
// borrows (held until release). Movable, not copyable: moving moves the
// document and the hold; the moved-from holder holds nothing.
class XmlHeldDocument final {
public:
    XmlHeldDocument() noexcept = default;
    XmlHeldDocument(XmlHeldDocument&& other) noexcept;
    XmlHeldDocument& operator=(XmlHeldDocument&& other) noexcept;
    XmlHeldDocument(const XmlHeldDocument&) = delete;
    XmlHeldDocument& operator=(const XmlHeldDocument&) = delete;
    // Releases what it holds.
    ~XmlHeldDocument();

    // Whether it holds a read document (one with a root).
    [[nodiscard]] bool held() const noexcept { return document_.has_root(); }
    // The document. Requirement: held(). Borrowed from this holder: valid
    // until it releases or reads again.
    [[nodiscard]] const stxlib::xml::Document& document() const& noexcept;
    const stxlib::xml::Document& document() const&& = delete;
    // Gives the document up (and the storage back); then holds nothing.
    void release() noexcept;

private:
    friend XmlDocumentRead read_xml_document(XmlReader reader, std::string_view utf8, const XmlLimits& limits,
                                             XmlHeldDocument& held);

    stxlib::xml::Document document_{};
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // The reader whose storage it holds; none when it holds nothing.
    std::optional<XmlReader> storage_{};
#endif
};

// Reads `utf8` strictly under `limits` into `held`, which first releases
// what it held. On success `held` holds the document (with locations for the
// form and control readers, in every build); on failure it holds nothing.
// An ordinary build's allocation failure propagates as std::bad_alloc (read
// with read_xml's contract). In a high-integrity build `limits.maximum_depth`
// is capped at the storage's depth, and the storage's own bounds give their
// named failures (node_, attribute_ and arena_storage_exceeded).
[[nodiscard]] XmlDocumentRead read_xml_document(XmlReader reader, std::string_view utf8, const XmlLimits& limits,
                                                XmlHeldDocument& held);

// The name a diagnostic gives a failed read: stxlib::xml's error name (the
// same words as xml_error_name for every XmlError), or "xml_storage_busy".
// Static storage.
[[nodiscard]] std::string_view xml_document_error_name(const XmlDocumentRead& read) noexcept;

// The public XmlError for a failed read or write, for results that carry
// one (LocaleReadResult, XmlWriteResult, DockLayoutWriteResult). The
// storage refusals of a high-integrity build, which XmlError does not name,
// are the content refusals nearest them: node_storage_exceeded is
// element_limit_exceeded, attribute_storage_exceeded is
// attribute_limit_exceeded, arena_ and output_storage_exceeded are
// input_too_large, and a busy or unready storage (refused before any input
// was read) is invalid_limits.
[[nodiscard]] XmlError public_xml_error(const XmlDocumentRead& read) noexcept;
[[nodiscard]] XmlError public_xml_error(stxlib::xml::Error error) noexcept;

// ---- writing ----------------------------------------------------------------

// An stxlib::xml::Writer over the kind's block (high integrity) or a string
// it owns (ordinary), strict, with `options`. In a high-integrity build the
// block is held from construction to destruction; when another writer of
// the kind holds it, every call does nothing and finish() reports busy.
// `limits.maximum_depth` is capped at the block's depth there. Not copyable
// or movable (the writer borrows its output).
class XmlHeldWriter final {
public:
    XmlHeldWriter(XmlWriterKind kind, const XmlWriteOptions& options, const XmlLimits& limits) noexcept;
    XmlHeldWriter(const XmlHeldWriter&) = delete;
    XmlHeldWriter& operator=(const XmlHeldWriter&) = delete;
    ~XmlHeldWriter();

    // The writer to describe the document to.
    [[nodiscard]] stxlib::xml::Writer& writer() & noexcept { return writer_; }
    stxlib::xml::Writer& writer() && = delete;
    // Finishes the document: none, the writer's first failure, or busy. An
    // ordinary build's out_of_memory propagates as std::bad_alloc.
    [[nodiscard]] XmlDocumentRead finish() noexcept(false);
    // The text written. Borrowed from this writer: valid while it lives and
    // no further call is made.
    [[nodiscard]] std::string_view output() const& noexcept;
    std::string_view output() const&& = delete;

private:
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // The kind whose block it holds; none when it was busy.
    std::optional<XmlWriterKind> block_{};
#else
    stxlib::Utf8String text_{};
#endif
    stxlib::xml::Writer writer_;
};

// ---- the document's queries as standard views -----------------------------
//
// Each view borrows from the document: valid while it lives and is current.

[[nodiscard]] inline std::string_view xml_view(const stxlib::TextView text) noexcept {
    const std::string_view result(text.data(), text.count());
    return result;
}

// Borrows `text` for the length of a call into stxlib::xml.
[[nodiscard]] inline stxlib::View<char> xml_bytes(const std::string_view text) noexcept {
    const stxlib::View<char> result(text.data(), text.size());
    return result;
}

[[nodiscard]] std::string_view xml_name(const stxlib::xml::Document& document, stxlib::xml::NodeRef element) noexcept;
[[nodiscard]] std::string_view xml_attribute_name(const stxlib::xml::Document& document,
                                                  stxlib::xml::NodeRef element, std::size_t index) noexcept;
[[nodiscard]] std::string_view xml_attribute_value(const stxlib::xml::Document& document,
                                                   stxlib::xml::NodeRef element, std::size_t index) noexcept;
// The value of the attribute named `name`, or none.
[[nodiscard]] std::optional<std::string_view> xml_find_attribute(const stxlib::xml::Document& document,
                                                                 stxlib::xml::NodeRef element,
                                                                 std::string_view name) noexcept;
// An element's character data (strict mode: the one text node of an element
// without child elements), or empty.
[[nodiscard]] std::string_view xml_element_text(const stxlib::xml::Document& document,
                                                stxlib::xml::NodeRef element) noexcept;
// An element's first child element, and the next element after `node`
// among its parent's children: text nodes are passed over.
[[nodiscard]] std::optional<stxlib::xml::NodeRef> xml_first_element(const stxlib::xml::Document& document,
                                                                    stxlib::xml::NodeRef element) noexcept;
[[nodiscard]] std::optional<stxlib::xml::NodeRef> xml_next_element(const stxlib::xml::Document& document,
                                                                   stxlib::xml::NodeRef node) noexcept;
// Whether `element` has a child element.
[[nodiscard]] bool xml_has_element_children(const stxlib::xml::Document& document,
                                            stxlib::xml::NodeRef element) noexcept;
// A copy of a view, for model fields that keep it past the document.
[[nodiscard]] inline std::string xml_string(const std::string_view text) {
    std::string result(text);
    return result;
}

// ---- writer calls from standard views ---------------------------------------

inline void xml_start(stxlib::xml::Writer& writer, const std::string_view name) noexcept {
    writer.start_element(xml_bytes(name));
}
inline void xml_attribute(stxlib::xml::Writer& writer, const std::string_view name,
                          const std::string_view value) noexcept {
    writer.attribute(xml_bytes(name), xml_bytes(value));
}
inline void xml_text(stxlib::xml::Writer& writer, const std::string_view text) noexcept {
    writer.text(xml_bytes(text));
}
// Writes `element` and everything below it as write_xml would (its
// attributes in order, its text, its children), level by level in the
// writer's own frames: no recursion. For trees the model keeps
// (DockUnknownChild).
void xml_write_element(stxlib::xml::Writer& writer, const XmlElement& element);

} // namespace gui_forms::detail
