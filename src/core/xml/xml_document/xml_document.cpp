// The flat-document readers and the direct writers (xml_document.hpp): an
// ordinary build reads with stxlib::xml::read() and writes to a string; a
// high-integrity build reads into the readers' fixed storage and writes into
// the writers' fixed blocks, held one holder at a time.

#include "xml_document.hpp"

#include "../xml_bridge/xml_bridge.hpp"

#if defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../../failure/fail_fast.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <stxlib/thread_safety.hpp>

#include <atomic>
#endif

#include <stxlib/inline_vector.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace gui_forms::detail {

namespace {

using stxlib::xml::Document;
using stxlib::xml::NodeRef;

// The words of a busy storage, for diagnostics.
constexpr std::string_view busy_name = "xml_storage_busy";

[[nodiscard]] XmlSourcePosition standard_position(const stxlib::xml::SourcePosition& position) noexcept {
    XmlSourcePosition result{};
    result.byte_offset = position.byte_offset;
    result.line = position.line;
    result.column = position.column;
    return result;
}

#if defined(GUI_FORMS_HIGH_INTEGRITY)

// The hold of one reader's storage or one writer's block: a capability
// (stxlib/thread_safety.hpp, which Clang's analysis checks; STXC F1) whose
// state is one atomic flag, taken by an exchange (acquire) and given back
// by a store (release). The storage and block it guards are GUARDED_BY it.
// A hold outlives the call that takes it: it passes to an XmlHeldDocument
// or XmlHeldWriter and is given back by its release or destructor, a
// transfer the analysis cannot follow. So only take() and give_back()
// below change a hold, and they and reader_slot()/writer_slot() (which
// hand out the guarded objects' addresses to the holder) are outside the
// analysis; every other use goes through a slot the caller holds.
class STXLIB_CAPABILITY("xml storage hold") XmlStorageHold final {
public:
    constexpr XmlStorageHold() noexcept = default;
    XmlStorageHold(const XmlStorageHold&) = delete;
    XmlStorageHold& operator=(const XmlStorageHold&) = delete;
    XmlStorageHold(XmlStorageHold&&) = delete;
    XmlStorageHold& operator=(XmlStorageHold&&) = delete;

    // True when no one held it; the caller then holds it.
    STXLIB_TRY_LOCK_FUNCTION
    [[nodiscard]] bool try_take() noexcept {
        const bool was_held = held_.exchange(true, std::memory_order_acquire);
        return !was_held;
    }
    STXLIB_UNLOCK_FUNCTION
    void give_back() noexcept { held_.store(false, std::memory_order_release); }

private:
    std::atomic<bool> held_{false};
};

// The storages and blocks, static (constinit, so zero-filled data with no
// code at start-up), each guarded by its hold. set_up only records where
// the tables lie, and is done by the first holder, under its hold.
constinit XmlStorageHold form_hold{};
constinit stxlib::xml::Storage form_storage STXLIB_GUARDED_BY(form_hold){};
constinit stxlib::xml::StorageBlock<stxlib::xml::storage_bytes(form_xml_storage_limits)>
    form_block STXLIB_GUARDED_BY(form_hold){};

constinit XmlStorageHold control_hold{};
constinit stxlib::xml::Storage control_storage STXLIB_GUARDED_BY(control_hold){};
constinit stxlib::xml::StorageBlock<stxlib::xml::storage_bytes(control_xml_storage_limits)>
    control_block STXLIB_GUARDED_BY(control_hold){};

constinit XmlStorageHold locale_hold{};
constinit stxlib::xml::Storage locale_storage STXLIB_GUARDED_BY(locale_hold){};
constinit stxlib::xml::StorageBlock<stxlib::xml::storage_bytes(locale_xml_storage_limits)>
    locale_block STXLIB_GUARDED_BY(locale_hold){};

constinit XmlStorageHold dock_hold{};
constinit stxlib::xml::Storage dock_storage STXLIB_GUARDED_BY(dock_hold){};
constinit stxlib::xml::StorageBlock<stxlib::xml::storage_bytes(dock_layout_xml_storage_limits)>
    dock_block STXLIB_GUARDED_BY(dock_hold){};

constinit XmlStorageHold composite_writer_hold{};
constinit stxlib::xml::StorageBlock<
    stxlib::xml::writer_storage_bytes(composite_children_writer_depth, composite_children_writer_bytes)>
    composite_writer_block STXLIB_GUARDED_BY(composite_writer_hold){};

constinit XmlStorageHold locale_writer_hold{};
constinit stxlib::xml::StorageBlock<stxlib::xml::writer_storage_bytes(locale_writer_depth, locale_writer_bytes)>
    locale_writer_block STXLIB_GUARDED_BY(locale_writer_hold){};

constinit XmlStorageHold dock_writer_hold{};
constinit stxlib::xml::StorageBlock<
    stxlib::xml::writer_storage_bytes(dock_layout_writer_depth, dock_layout_writer_bytes)>
    dock_writer_block STXLIB_GUARDED_BY(dock_writer_hold){};

// One reader's storage, its block and limits, and its hold, as the holder
// uses them.
struct ReaderSlot final {
    XmlStorageHold* hold{nullptr};
    stxlib::xml::Storage* storage{nullptr};
    unsigned char* block{nullptr};
    stxlib::usize bytes{0U};
    stxlib::xml::StorageLimits limits{};
};

// One writer's block, its depth, and its hold.
struct WriterSlot final {
    XmlStorageHold* hold{nullptr};
    unsigned char* block{nullptr};
    stxlib::usize bytes{0U};
    std::uint32_t depth{0U};
};

// Outside the analysis: it takes the guarded objects' addresses, not their
// values; the caller touches them only while it holds the slot's hold.
[[nodiscard]] ReaderSlot reader_slot(const XmlReader reader) noexcept STXLIB_NO_THREAD_SAFETY_ANALYSIS {
    ReaderSlot slot{};
    switch (reader) {
    case XmlReader::form:
        slot = ReaderSlot{&form_hold, &form_storage, form_block.bytes, sizeof(form_block.bytes),
                          form_xml_storage_limits};
        return slot;
    case XmlReader::control:
        slot = ReaderSlot{&control_hold, &control_storage, control_block.bytes, sizeof(control_block.bytes),
                          control_xml_storage_limits};
        return slot;
    case XmlReader::locale:
        slot = ReaderSlot{&locale_hold, &locale_storage, locale_block.bytes, sizeof(locale_block.bytes),
                          locale_xml_storage_limits};
        return slot;
    case XmlReader::dock_layout:
        slot = ReaderSlot{&dock_hold, &dock_storage, dock_block.bytes, sizeof(dock_block.bytes),
                          dock_layout_xml_storage_limits};
        return slot;
    }
    // A value outside the enumeration is a defect of the caller.
    fail_fast("xml.reader_slot", "an XmlReader outside its enumeration");
}

[[nodiscard]] WriterSlot writer_slot(const XmlWriterKind kind) noexcept STXLIB_NO_THREAD_SAFETY_ANALYSIS {
    WriterSlot slot{};
    switch (kind) {
    case XmlWriterKind::composite_children:
        slot = WriterSlot{&composite_writer_hold, composite_writer_block.bytes, sizeof(composite_writer_block.bytes),
                          composite_children_writer_depth};
        return slot;
    case XmlWriterKind::locale:
        slot = WriterSlot{&locale_writer_hold, locale_writer_block.bytes, sizeof(locale_writer_block.bytes),
                          locale_writer_depth};
        return slot;
    case XmlWriterKind::dock_layout:
        slot = WriterSlot{&dock_writer_hold, dock_writer_block.bytes, sizeof(dock_writer_block.bytes),
                          dock_layout_writer_depth};
        return slot;
    }
    fail_fast("xml.writer_slot", "an XmlWriterKind outside its enumeration");
}

// Takes a hold for a holder that keeps it past this call (XmlStorageHold):
// true when no one held it.
[[nodiscard]] bool take(XmlStorageHold& hold) noexcept STXLIB_NO_THREAD_SAFETY_ANALYSIS {
    const bool taken = hold.try_take();
    return taken;
}

// Gives back a hold its holder took in an earlier call.
void give_back(XmlStorageHold& hold) noexcept STXLIB_NO_THREAD_SAFETY_ANALYSIS {
    hold.give_back();
}

// Sets the storage up on its first hold. The limits and the block are this
// file's own constants, so a refusal is a defect here.
void ensure_set_up(const ReaderSlot& slot) noexcept {
    if ((*slot.storage).ready()) {
        return;
    }
    const stxlib::xml::SetUp answer = (*slot.storage).set_up(slot.block, slot.bytes, slot.limits);
    if (answer != stxlib::xml::SetUp::accepted) {
        fail_fast("xml.storage_set_up", xml_view(stxlib::xml::set_up_name(answer)));
    }
}

#endif

} // namespace

stxlib::xml::StorageLimits xml_reader_storage_limits(const XmlReader reader) noexcept {
    switch (reader) {
    case XmlReader::form: return form_xml_storage_limits;
    case XmlReader::control: return control_xml_storage_limits;
    case XmlReader::locale: return locale_xml_storage_limits;
    case XmlReader::dock_layout: return dock_layout_xml_storage_limits;
    }
    return form_xml_storage_limits;
}

// ---- XmlHeldDocument --------------------------------------------------------

XmlHeldDocument::XmlHeldDocument(XmlHeldDocument&& other) noexcept
    : document_(std::move(other.document_))
#if defined(GUI_FORMS_HIGH_INTEGRITY)
      ,
      storage_(other.storage_)
#endif
{
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    other.storage_.reset();
#endif
}

XmlHeldDocument& XmlHeldDocument::operator=(XmlHeldDocument&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    release();
    document_ = std::move(other.document_);
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    storage_ = other.storage_;
    other.storage_.reset();
#endif
    return *this;
}

XmlHeldDocument::~XmlHeldDocument() {
    release();
}

const stxlib::xml::Document& XmlHeldDocument::document() const& noexcept {
    return document_;
}

void XmlHeldDocument::release() noexcept {
    // The document is given up before the storage is given back, so no
    // holder ever has a document of a storage it does not hold.
    document_ = Document{};
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    if (!storage_.has_value()) {
        return;
    }
    const XmlReader reader = *storage_;
    storage_.reset();
    const ReaderSlot slot = reader_slot(reader);
    (*slot.storage).reset();
    give_back(*slot.hold);
#endif
}

// ---- reading ----------------------------------------------------------------

XmlDocumentRead read_xml_document(const XmlReader reader, const std::string_view utf8, const XmlLimits& limits,
                                  XmlHeldDocument& held) {
    held.release();
    XmlDocumentRead result{};
    stxlib::xml::Limits library_limits = library_xml_limits(limits);
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    const ReaderSlot slot = reader_slot(reader);
    if (!take(*slot.hold)) {
        result.busy = true;
        return result;
    }
    ensure_set_up(slot);
    if (library_limits.maximum_depth > slot.limits.maximum_depth) {
        library_limits.maximum_depth = slot.limits.maximum_depth;
    }
    stxlib::xml::ReadResult read = (*slot.storage).read(xml_bytes(utf8), library_limits, stxlib::xml::ReadMode::strict);
    const stxlib::xml::ReadFailure* const failure = read.error();
    if (failure != nullptr) {
        result.error = (*failure).error;
        result.position = standard_position((*failure).position);
        // Nothing is held after a failure: the storage goes back.
        (*slot.storage).reset();
        give_back(*slot.hold);
        return result;
    }
    held.document_ = std::move(*read.document());
    held.storage_ = reader;
#else
    static_cast<void>(reader);
    stxlib::xml::ReadResult read = stxlib::xml::read(xml_bytes(utf8), library_limits, stxlib::xml::ReadMode::strict);
    const stxlib::xml::ReadFailure* const failure = read.error();
    if (failure != nullptr) {
        throw_unrepresented_xml_error((*failure).error);
        result.error = (*failure).error;
        result.position = standard_position((*failure).position);
        return result;
    }
    held.document_ = std::move(*read.document());
#endif
    return result;
}

// lifetimebound: none, the names are static
std::string_view xml_document_error_name(const XmlDocumentRead& read) noexcept {
    if (read.busy) {
        return busy_name;
    }
    switch (read.error) {
    case stxlib::xml::Error::storage_not_ready:
    case stxlib::xml::Error::node_storage_exceeded:
    case stxlib::xml::Error::attribute_storage_exceeded:
    case stxlib::xml::Error::arena_storage_exceeded:
    case stxlib::xml::Error::entity_storage_exceeded:
    case stxlib::xml::Error::output_storage_exceeded:
    case stxlib::xml::Error::generation_exhausted: {
        // The storage refusals, which XmlError does not name, by STXlib's name.
        const std::string_view storage = xml_view(stxlib::xml::error_name(read.error));
        return storage;
    }
    case stxlib::xml::Error::none:
    case stxlib::xml::Error::invalid_limits:
    case stxlib::xml::Error::input_too_large:
    case stxlib::xml::Error::unsupported_encoding:
    case stxlib::xml::Error::invalid_utf8:
    case stxlib::xml::Error::invalid_character:
    case stxlib::xml::Error::unexpected_end:
    case stxlib::xml::Error::syntax_error:
    case stxlib::xml::Error::invalid_name:
    case stxlib::xml::Error::name_too_long:
    case stxlib::xml::Error::value_too_long:
    case stxlib::xml::Error::depth_exceeded:
    case stxlib::xml::Error::element_limit_exceeded:
    case stxlib::xml::Error::attribute_limit_exceeded:
    case stxlib::xml::Error::duplicate_attribute:
    case stxlib::xml::Error::mismatched_end_tag:
    case stxlib::xml::Error::unknown_entity:
    case stxlib::xml::Error::invalid_character_reference:
    case stxlib::xml::Error::doctype_refused:
    case stxlib::xml::Error::processing_instruction_refused:
    case stxlib::xml::Error::cdata_refused:
    case stxlib::xml::Error::invalid_declaration:
    case stxlib::xml::Error::invalid_comment:
    case stxlib::xml::Error::missing_root_element:
    case stxlib::xml::Error::content_after_root:
    case stxlib::xml::Error::mixed_content:
    case stxlib::xml::Error::out_of_memory:
    case stxlib::xml::Error::writer_misuse:
    case stxlib::xml::Error::entity_refused:
    case stxlib::xml::Error::expansion_limit_exceeded:
        // Not a storage refusal: named below by its XmlError name.
        break;    default:
        // Not an stxlib::xml::Error (a value cast in from outside the
        // enumeration): named below by its XmlError name, as the others.
        break;
    }
    // Every other error by its XmlError name, as read_xml's callers wrote it.
    const std::string_view name = xml_error_name(standard_xml_error(read.error));
    return name;
}

XmlError public_xml_error(const stxlib::xml::Error error) noexcept {
    switch (error) {
    case stxlib::xml::Error::node_storage_exceeded: return XmlError::element_limit_exceeded;
    case stxlib::xml::Error::attribute_storage_exceeded: return XmlError::attribute_limit_exceeded;
    case stxlib::xml::Error::arena_storage_exceeded: return XmlError::input_too_large;
    case stxlib::xml::Error::output_storage_exceeded: return XmlError::input_too_large;
    case stxlib::xml::Error::storage_not_ready: return XmlError::invalid_limits;
    case stxlib::xml::Error::generation_exhausted: return XmlError::invalid_limits;
    case stxlib::xml::Error::none:
    case stxlib::xml::Error::invalid_limits:
    case stxlib::xml::Error::input_too_large:
    case stxlib::xml::Error::unsupported_encoding:
    case stxlib::xml::Error::invalid_utf8:
    case stxlib::xml::Error::invalid_character:
    case stxlib::xml::Error::unexpected_end:
    case stxlib::xml::Error::syntax_error:
    case stxlib::xml::Error::invalid_name:
    case stxlib::xml::Error::name_too_long:
    case stxlib::xml::Error::value_too_long:
    case stxlib::xml::Error::depth_exceeded:
    case stxlib::xml::Error::element_limit_exceeded:
    case stxlib::xml::Error::attribute_limit_exceeded:
    case stxlib::xml::Error::duplicate_attribute:
    case stxlib::xml::Error::mismatched_end_tag:
    case stxlib::xml::Error::unknown_entity:
    case stxlib::xml::Error::invalid_character_reference:
    case stxlib::xml::Error::doctype_refused:
    case stxlib::xml::Error::processing_instruction_refused:
    case stxlib::xml::Error::cdata_refused:
    case stxlib::xml::Error::invalid_declaration:
    case stxlib::xml::Error::invalid_comment:
    case stxlib::xml::Error::missing_root_element:
    case stxlib::xml::Error::content_after_root:
    case stxlib::xml::Error::mixed_content:
    case stxlib::xml::Error::out_of_memory:
    case stxlib::xml::Error::writer_misuse:
    case stxlib::xml::Error::entity_refused:
    case stxlib::xml::Error::expansion_limit_exceeded:
    case stxlib::xml::Error::entity_storage_exceeded:
        // Not one of the storage refusals above: standard_xml_error maps it below.
        break;    default:
        // Not an stxlib::xml::Error (a value cast in from outside the
        // enumeration): standard_xml_error maps it below, as the others.
        break;
    }
    // Every other error is one XmlError names (xml_bridge.hpp).
    const XmlError result = standard_xml_error(error);
    return result;
}

XmlError public_xml_error(const XmlDocumentRead& read) noexcept {
    if (read.busy) {
        return XmlError::invalid_limits;
    }
    const XmlError result = public_xml_error(read.error);
    return result;
}

// ---- XmlHeldWriter ----------------------------------------------------------

namespace {

[[nodiscard]] stxlib::xml::WriteOptions library_write_options(const XmlWriteOptions& options) noexcept {
    stxlib::xml::WriteOptions result{};
    result.indent_spaces = options.indent_spaces;
    result.declaration = options.declaration;
    result.allow_mixed_content = false;
    return result;
}

#if defined(GUI_FORMS_HIGH_INTEGRITY)

// The writer's block when the hold is taken, else null (every call then
// does nothing: storage_not_ready).
[[nodiscard]] unsigned char* held_block(const XmlWriterKind kind, std::optional<XmlWriterKind>& block) noexcept {
    const WriterSlot slot = writer_slot(kind);
    if (!take(*slot.hold)) {
        return nullptr;
    }
    block = kind;
    return slot.block;
}

[[nodiscard]] stxlib::xml::Limits writer_limits(const XmlWriterKind kind, const XmlLimits& limits) noexcept {
    stxlib::xml::Limits result = library_xml_limits(limits);
    const std::uint32_t depth = writer_slot(kind).depth;
    if (result.maximum_depth > depth) {
        result.maximum_depth = depth;
    }
    return result;
}

#endif

} // namespace

#if defined(GUI_FORMS_HIGH_INTEGRITY)

XmlHeldWriter::XmlHeldWriter(const XmlWriterKind kind, const XmlWriteOptions& options,
                             const XmlLimits& limits) noexcept
    : block_(), writer_(held_block(kind, block_), writer_slot(kind).bytes, library_write_options(options),
                        writer_limits(kind, limits)) {}

XmlHeldWriter::~XmlHeldWriter() {
    if (!block_.has_value()) {
        return;
    }
    const XmlWriterKind kind = *block_;
    block_.reset();
    give_back(*writer_slot(kind).hold);
}

XmlDocumentRead XmlHeldWriter::finish() {
    XmlDocumentRead result{};
    if (!block_.has_value()) {
        result.busy = true;
        return result;
    }
    result.error = writer_.finish();
    return result;
}

#else

XmlHeldWriter::XmlHeldWriter(const XmlWriterKind kind, const XmlWriteOptions& options,
                             const XmlLimits& limits) noexcept
    : text_(), writer_(text_, library_write_options(options), library_xml_limits(limits)) {
    static_cast<void>(kind);
}

XmlHeldWriter::~XmlHeldWriter() = default;

XmlDocumentRead XmlHeldWriter::finish() {
    XmlDocumentRead result{};
    result.error = writer_.finish();
    throw_unrepresented_xml_error(result.error);
    return result;
}

#endif

std::string_view XmlHeldWriter::output() const& noexcept {
    const std::string_view text = xml_view(writer_.output());
    return text;
}

// ---- queries ----------------------------------------------------------------

std::string_view xml_name(const Document& document GUI_FORMS_LIFETIMEBOUND, const NodeRef element) noexcept {
    const std::string_view name = xml_view(document.name(element));
    return name;
}

std::string_view xml_attribute_name(const Document& document GUI_FORMS_LIFETIMEBOUND, const NodeRef element, const std::size_t index) noexcept {
    const std::string_view name = xml_view(document.attribute_name(element, index));
    return name;
}

std::string_view xml_attribute_value(const Document& document GUI_FORMS_LIFETIMEBOUND, const NodeRef element,
                                     const std::size_t index) noexcept {
    const std::string_view value = xml_view(document.attribute_value(element, index));
    return value;
}

std::optional<std::string_view> xml_find_attribute(const Document& document, const NodeRef element,
                                                   const std::string_view name) noexcept {
    // Compared here, as Document::find_attribute does, since a TextView is
    // made only from validated bytes and `name` is the caller's.
    const std::size_t count = document.attribute_count(element);
    for (std::size_t index = 0U; index < count; ++index) {
        if (xml_attribute_name(document, element, index) != name) {
            continue;
        }
        const std::string_view value = xml_attribute_value(document, element, index);
        return value;
    }
    return std::nullopt;
}

std::string_view xml_element_text(const Document& document GUI_FORMS_LIFETIMEBOUND, const NodeRef element) noexcept {
    const stxlib::Optional<NodeRef> first = document.first_child(element);
    if (!first.present()) {
        return std::string_view{};
    }
    const NodeRef node = *first.value();
    if (document.is_element(node)) {
        return std::string_view{};
    }
    const std::string_view text = xml_view(document.text(node));
    return text;
}

std::optional<NodeRef> xml_first_element(const Document& document, const NodeRef element) noexcept {
    stxlib::Optional<NodeRef> child = document.first_child(element);
    while (child.present()) {
        const NodeRef node = *child.value();
        if (document.is_element(node)) {
            return node;
        }
        child = document.next_sibling(node);
    }
    return std::nullopt;
}

std::optional<NodeRef> xml_next_element(const Document& document, const NodeRef node) noexcept {
    stxlib::Optional<NodeRef> sibling = document.next_sibling(node);
    while (sibling.present()) {
        const NodeRef next = *sibling.value();
        if (document.is_element(next)) {
            return next;
        }
        sibling = document.next_sibling(next);
    }
    return std::nullopt;
}

bool xml_has_element_children(const Document& document, const NodeRef element) noexcept {
    const bool has = xml_first_element(document, element).has_value();
    return has;
}

// ---- writing a kept tree ----------------------------------------------------

namespace {

// One element whose children are being written, and the next child.
struct KeptFrame final {
    const XmlElement* element{nullptr};
    std::size_t next_child{0U};
};

// The deepest kept tree written: the writers that write kept trees (the dock
// layout's) refuse deeper documents first (dock_layout_writer_depth).
constexpr std::size_t kept_tree_depth = 64U;

// The element's start tag, attributes and text; one without children is
// closed at once (write_xml's order).
void open_kept(stxlib::xml::Writer& writer, const XmlElement& element) noexcept {
    xml_start(writer, element.name);
    for (const XmlAttribute& attribute : element.attributes) {
        xml_attribute(writer, attribute.name, attribute.value);
    }
    xml_text(writer, element.text);
    if (element.children.empty()) {
        writer.end_element();
    }
}

} // namespace

void xml_write_element(stxlib::xml::Writer& writer, const XmlElement& element) {
    // Fixed frames, no allocation: a level past them is past every writer
    // depth that writes kept trees, which refuses it first (depth_exceeded),
    // and the walk stops at the first failure.
    // A push past them refuses (the frame is not kept, as before).
    stxlib::InlineVector<KeptFrame, kept_tree_depth> open{};
    open_kept(writer, element);
    if (!element.children.empty()) {
        static_cast<void>(open.push(KeptFrame{&element, 0U}));
    }
    while (!open.empty() && writer.error() == stxlib::xml::Error::none) {
        KeptFrame& frame = *open.last();
        const std::vector<XmlElement>& children = (*frame.element).children;
        if (frame.next_child == children.size()) {
            writer.end_element();
            open.remove_last();
            continue;
        }
        const XmlElement& child = children[frame.next_child];
        ++frame.next_child;
        open_kept(writer, child);
        if (!child.children.empty()) {
            static_cast<void>(open.push(KeptFrame{&child, 0U}));
        }
    }
}

} // namespace gui_forms::detail
