#include "automation_tools.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"

#include "../../../core/failure/proven_calls.hpp"
#include "../../../core/json/json_reader/json_reader.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <type_traits>
#include <stxlib/casts.hpp>
#include <stxlib/text.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms::automation {

const char* tool_error_name(ToolError error) noexcept {
    switch (error) {
    case ToolError::not_found: return "not_found";
    case ToolError::stale_identity: return "stale_identity";
    case ToolError::ambiguous: return "ambiguous";
    case ToolError::disabled: return "disabled";
    case ToolError::not_visible: return "not_visible";
    case ToolError::unsupported_action: return "unsupported_action";
    case ToolError::dialog_open: return "dialog_open";
    case ToolError::needs_user: return "needs_user";
    case ToolError::user_took_control: return "user_took_control";
    case ToolError::declined: return "declined";
    case ToolError::protected_content: return "protected";
    case ToolError::timeout: return "timeout";
    case ToolError::not_in_this_build: return "not_in_this_build";
    case ToolError::invalid_arguments: return "invalid_arguments";
    case ToolError::unknown_tool: return "unknown_tool";
    case ToolError::window_gone: return "window_gone";
    case ToolError::cancelled: return "cancelled";
    case ToolError::busy: return "busy";
    case ToolError::internal: return "internal";
    case ToolError::expectation_failed: return "expectation_failed";
    }
    // A code outside the enumeration reads as the library's failure.
    return "internal";
}

const char* model_tool_error_name(ModelToolError error) noexcept {
    return tool_error_name(error);
}

const char* tool_registration_name(ToolRegistration registration) noexcept {
    switch (registration) {
    case ToolRegistration::added: return "added";
    case ToolRegistration::invalid_name: return "invalid_name";
    case ToolRegistration::duplicate: return "duplicate";
    case ToolRegistration::full: return "full";
    case ToolRegistration::invalid_spec: return "invalid_spec";
    }
    return "invalid_spec";
}

const char* model_tool_registration_name(ModelToolRegistration registration) noexcept {
    return tool_registration_name(registration);
}

ToolReply ToolReply::success(std::string text) {
    ToolSuccess value{};
    value.text = std::move(text);
    const ToolReply reply(std::variant<ToolSuccess, ToolFailure>(std::move(value)));
    return reply;
}

ToolReply ToolReply::success(ToolSuccess value) {
    const ToolReply reply(std::variant<ToolSuccess, ToolFailure>(std::move(value)));
    return reply;
}

ToolReply ToolReply::failure(ToolError error, std::string message, std::string hint) {
    ToolFailure value{error, std::move(message), std::move(hint)};
    const ToolReply reply(std::variant<ToolSuccess, ToolFailure>(std::move(value)));
    return reply;
}

// A section is named only inside inspect's arguments, which no client
// renames: '.' stays allowed there.
bool valid_section_name(std::string_view name) noexcept {
    if (name.empty() || name.size() > maximum_tool_name_bytes) {
        return false;
    }
    const bool letter_first = (name[0] >= 'a' && name[0] <= 'z') || (name[0] >= 'A' && name[0] <= 'Z');
    if (!letter_first) {
        return false;
    }
    for (const char character : name) {
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool digit = character >= '0' && character <= '9';
        const bool punctuation = character == '_' || character == '-' || character == '.';
        if (!letter && !digit && !punctuation) {
            return false;
        }
    }
    return true;
}

bool valid_tool_name(std::string_view name) noexcept {
    if (name.empty() || name.size() > maximum_tool_name_bytes) {
        return false;
    }
    const bool letter_first = (name[0] >= 'a' && name[0] <= 'z') || (name[0] >= 'A' && name[0] <= 'Z');
    if (!letter_first) {
        return false;
    }
    for (const char character : name) {
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool digit = character >= '0' && character <= '9';
        const bool punctuation = character == '_' || character == '-';
        if (!letter && !digit && !punctuation) {
            return false;
        }
    }
    return true;
}

namespace {

// The most text and image bytes one reply carries.
constexpr std::size_t maximum_reply_text_bytes = 4U * 1024U * 1024U;
constexpr std::size_t maximum_reply_image_bytes = 16U * 1024U * 1024U;

// Whether `text` is well-formed UTF-8 (no overlong forms, surrogates or
// code points past U+10FFFF).
bool valid_utf8(std::string_view text) noexcept {
    std::size_t index = 0U;
    while (index < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        std::size_t length = 0U;
        unsigned char low = 0x80U;
        unsigned char high = 0xBFU;
        if (lead < 0x80U) {
            ++index;
            continue;
        }
        if (lead >= 0xC2U && lead <= 0xDFU) {
            length = 2U;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            length = 3U;
            if (lead == 0xE0U) {
                low = 0xA0U;
            }
            if (lead == 0xEDU) {
                high = 0x9FU;
            }
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            length = 4U;
            if (lead == 0xF0U) {
                low = 0x90U;
            }
            if (lead == 0xF4U) {
                high = 0x8FU;
            }
        } else {
            return false;
        }
        if (text.size() - index < length) {
            return false;
        }
        for (std::size_t offset = 1U; offset < length; ++offset) {
            const unsigned char next = static_cast<unsigned char>(text[index + offset]);
            const unsigned char floor = offset == 1U ? low : static_cast<unsigned char>(0x80U);
            const unsigned char ceiling = offset == 1U ? high : static_cast<unsigned char>(0xBFU);
            if (next < floor || next > ceiling) {
                return false;
            }
        }
        index += length;
    }
    return true;
}

// A NUL-terminated text as a view; empty for null.
std::string_view view_of(const char* text) noexcept {
    if (text == nullptr) {
        return std::string_view{};
    }
    const std::string_view view(text, std::strlen(text));
    return view;
}

// Names the automation serves itself: the built-in tools and the
// program's commands (command.<id>).
bool reserved_tool_name(std::string_view name) noexcept {
    // Every built-in tool (the core's built_in_name; a test holds the two
    // lists together).
    constexpr std::string_view built_in[] = {"windows", "snapshot", "act",     "pointer", "keyboard",        "text",
                                             "wait",    "capture",  "inspect", "batch",   "release_control", "find",
                                             "reset",   "disconnect", "close", "dialogs", "dialog_answer",
                                             "presentation"};
    for (const std::string_view reserved : built_in) {
        if (name == reserved) {
            return true;
        }
    }
    const bool command = name.size() > 8U && text_slice(name, 0U, 8U) == "command_";
    return command;
}

// An empty schema, or one JSON object.
bool valid_schema(std::string_view schema) {
    if (schema.empty()) {
        return true;
    }
    if (schema.size() > maximum_tool_schema_bytes) {
        return false;
    }
    const gui_forms::detail::JsonReadResult read = gui_forms::detail::read_json(schema);
    const bool object = read && read.root.kind == gui_forms::detail::JsonKind::object;
    return object;
}

} // namespace

namespace {

// The refused registrations (model_tool_refusal): fixed storage, so
// recording one never fails.
struct RefusalTable final {
    stxlib::Mutex mutex{};
    std::array<ModelToolRefusal, maximum_model_tool_refusals> entries{};
    // Every refusal counted, so none passes unseen; the newest
    // maximum_model_tool_refusals kept, refusal n at entries[n % size].
    std::size_t count{};
};

RefusalTable& refusals() noexcept {
    // Never destroyed: a registration refused as the process exits finds it.
    static gui_forms::detail::ProcessStatic<RefusalTable> table{};
    return table.get();
}

void record_refusal(std::string_view name, ModelToolRegistration reason) noexcept {
    RefusalTable& table = refusals();
    const stxlib::ScopedLock lock(table.mutex);
    ModelToolRefusal& entry = table.entries[table.count % table.entries.size()];
    entry = ModelToolRefusal{};
    std::size_t length = 0U;
    while (length < name.size() && length < entry.name.size() - 1U && name[length] != '\0') {
        entry.name[length] = name[length];
        ++length;
    }
    entry.name[length] = '\0';
    entry.reason = reason;
    ++table.count;
}

} // namespace

ToolRegistration ToolRegistry::add(ToolSpec spec, ToolHandler handler, void* context) {
    // A refusal by the process's registry is recorded (model_tool_refusal):
    // the library's own registrations and a program's alike.
    const std::string name = spec.name;
    const ToolRegistration added = add_unrecorded(std::move(spec), handler, context);
    if (added != ToolRegistration::added && this == &model_tool_registry()) {
        record_refusal(name, added);
    }
    return added;
}

ToolRegistration ToolRegistry::add_inspect_section(std::string name, std::string description,
                                                   InspectSectionHandler handler, void* context) {
    const std::string kept = name;
    const ToolRegistration added = add_section_unrecorded(std::move(name), std::move(description), handler, context);
    if (added != ToolRegistration::added && this == &model_tool_registry()) {
        record_refusal(kept, added);
    }
    return added;
}

ModelInspectSectionRegistration ToolRegistry::add_owned_inspect_section(std::string name, std::string description,
                                                                       InspectSectionHandler handler, void* context) {
    const std::string kept = name;
    std::uint64_t serial = 0U;
    ModelInspectSectionRegistration result{};
    result.registration =
        add_section_unrecorded(std::move(name), std::move(description), handler, context, &serial);
    if (result.registration != ToolRegistration::added) {
        if (this == &model_tool_registry()) {
            record_refusal(kept, result.registration);
        }
        return result;
    }
    result.section = ModelInspectSection(ModelInspectSection::Key{}, *this, serial);
    return result;
}

ToolRegistration ToolRegistry::add_unrecorded(ToolSpec spec, ToolHandler handler, void* context) {
    if (!valid_tool_name(spec.name)) {
        return ToolRegistration::invalid_name;
    }
    if (handler == nullptr || spec.description.size() > maximum_tool_description_bytes ||
        !valid_utf8(spec.title) || !valid_utf8(spec.description) || !valid_schema(spec.input_schema)) {
        return ToolRegistration::invalid_spec;
    }
    // An acting tool runs on the UI thread, where the dialog rule, the
    // user's hold and the destructive question are applied to it.
    if (spec.access == ToolAccess::acting && spec.thread != ToolThread::ui) {
        return ToolRegistration::invalid_spec;
    }
    if (reserved_tool_name(spec.name)) {
        return ToolRegistration::duplicate;
    }
    const stxlib::ScopedLock lock(mutex_);
    for (const ToolEntry& entry : tools_) {
        if (entry.spec.name == spec.name) {
            return ToolRegistration::duplicate;
        }
    }
    if (tools_.size() >= maximum_registered_tools) {
        return ToolRegistration::full;
    }
    tools_.push_back(ToolEntry{std::move(spec), handler, context, this, next_serial_});
    ++next_serial_;
    ++generation_;
    return ToolRegistration::added;
}

// What a remove waits for: no call of `serial` left on a thread other than
// the remover's.
struct ToolRegistry::RemoveWait final {
    const ToolRegistry* registry;
    std::uint64_t serial;
    stxlib::ThreadIdentity thread;
};

bool ToolRegistry::removal_may_return(const void* context) noexcept {
    const RemoveWait& wait = *static_cast<const RemoveWait*>(context);
    const bool ended = (*wait.registry).others_ended(wait.serial, wait.thread);
    return ended;
}

bool ToolRegistry::others_ended(const std::uint64_t serial, const stxlib::ThreadIdentity thread) const noexcept {
    for (const RunningToolCall* const running : running_) {
        if ((*running).serial == serial && !((*running).thread == thread)) {
            return false;
        }
    }
    return true;
}

bool ToolRegistry::remove(std::string_view name) { return remove_matching(name, false, nullptr); }

bool ToolRegistry::remove_with_context(std::string_view name, const void* context) {
    return remove_matching(name, true, context);
}

bool ToolRegistry::remove_matching(std::string_view name, bool match_context, const void* context) {
    const stxlib::ThreadIdentity self = stxlib::current_thread();
    stxlib::ScopedLock lock(mutex_);
    std::uint64_t serial = 0U;
    for (std::vector<ToolEntry>::iterator entry = tools_.begin(); entry != tools_.end(); ++entry) {
        if ((*entry).spec.name != name || (match_context && (*entry).context != context)) {
            continue;
        }
        serial = (*entry).serial;
        tools_.erase(entry);
        ++generation_;
        break;
    }
    if (serial == 0U) {
        return false;
    }
    // Cancel, then join: every running call of the tool sees the
    // withdrawal before this waits for it. The calling thread's own calls
    // (a handler withdrawing its tool, perhaps nested) are below this frame
    // and are not waited for.
    for (RunningToolCall* const running : running_) {
        if ((*running).serial == serial) {
            (*running).withdrawn.store(true, std::memory_order_release);
        }
    }
    const RemoveWait wait{this, serial, self};
    // stxc-wait: join the withdrawn tool's calls on other threads, each cancelled just above; ended by their handlers' return
    call_ended_.wait(lock, &removal_may_return, &wait);
    return true;
}

bool ToolRegistry::begin_call(RunningToolCall& call) {
    const stxlib::ScopedLock lock(mutex_);
    bool registered = false;
    for (const ToolEntry& entry : tools_) {
        if (entry.serial == call.serial) {
            registered = true;
        }
    }
    for (const InspectSectionEntry& entry : sections_) {
        if (entry.serial == call.serial) {
            registered = true;
        }
    }
    if (!registered) {
        return false;
    }
    running_.push_back(&call);
    return true;
}

void ToolRegistry::end_call(RunningToolCall& call) {
    const stxlib::ScopedLock lock(mutex_);
    for (std::size_t index = 0U; index < running_.size(); ++index) {
        if (running_[index] != &call) {
            continue;
        }
        running_.erase(running_.begin() + static_cast<std::ptrdiff_t>(index));
        break;
    }
    call_ended_.notify_all();
}

bool ToolRegistry::find(std::string_view name, ToolEntry& entry) const {
    const stxlib::ScopedLock lock(mutex_);
    for (const ToolEntry& candidate : tools_) {
        if (candidate.spec.name != name) {
            continue;
        }
        entry = candidate;
        return true;
    }
    return false;
}

void ToolRegistry::fill_specs(std::vector<ToolSpec>& specs) const {
    const stxlib::ScopedLock lock(mutex_);
    specs.clear();
    specs.reserve(tools_.size());
    for (const ToolEntry& entry : tools_) {
        specs.push_back(entry.spec);
    }
}

ToolRegistration ToolRegistry::add_section_unrecorded(std::string name, std::string description,
                                                      InspectSectionHandler handler, void* context,
                                                      std::uint64_t* const serial_out) {
    if (!valid_section_name(name)) {
        return ToolRegistration::invalid_name;
    }
    if (handler == nullptr || description.size() > maximum_tool_description_bytes || !valid_utf8(description)) {
        return ToolRegistration::invalid_spec;
    }
    const stxlib::ScopedLock lock(mutex_);
    for (const InspectSectionEntry& entry : sections_) {
        if (entry.name == name) {
            return ToolRegistration::duplicate;
        }
    }
    if (sections_.size() >= maximum_inspect_sections) {
        return ToolRegistration::full;
    }
    const std::uint64_t serial = next_serial_;
    ++next_serial_;
    sections_.push_back(InspectSectionEntry{std::move(name), std::move(description), handler, context, this, serial});
    if (serial_out != nullptr) {
        *serial_out = serial;
    }
    return ToolRegistration::added;
}

bool ToolRegistry::remove_inspect_section(std::string_view name) {
    stxlib::ScopedLock lock(mutex_);
    for (std::size_t index = 0U; index < sections_.size(); ++index) {
        if (sections_[index].name == name) {
            return remove_section_at(index, lock);
        }
    }
    return false;
}

bool ToolRegistry::remove_inspect_section_serial(const std::uint64_t serial) {
    stxlib::ScopedLock lock(mutex_);
    for (std::size_t index = 0U; index < sections_.size(); ++index) {
        if (sections_[index].serial == serial) {
            return remove_section_at(index, lock);
        }
    }
    return false;
}

bool ToolRegistry::remove_section_at(const std::size_t index, stxlib::ScopedLock& lock) {
    const stxlib::ThreadIdentity self = stxlib::current_thread();
    const std::uint64_t serial = sections_[index].serial;
    sections_.erase(sections_.begin() + static_cast<std::ptrdiff_t>(index));
    // As remove: a section's handler running on another thread (it holds a
    // copied entry and its context) is waited for, so the owner may free
    // the context once this returns; the calling thread's own call is below
    // this frame and is not waited for.
    for (RunningToolCall* const running : running_) {
        if ((*running).serial == serial) {
            (*running).withdrawn.store(true, std::memory_order_release);
        }
    }
    const RemoveWait wait{this, serial, self};
    // stxc-wait: join the removed section's calls on other threads; ended by their handlers' return
    call_ended_.wait(lock, &removal_may_return, &wait);
    return true;
}

bool ToolRegistry::find_inspect_section(std::string_view name, InspectSectionEntry& entry) const {
    const stxlib::ScopedLock lock(mutex_);
    for (const InspectSectionEntry& candidate : sections_) {
        if (candidate.name != name) {
            continue;
        }
        entry = candidate;
        return true;
    }
    return false;
}

void ToolRegistry::fill_inspect_sections(std::vector<InspectSectionEntry>& sections) const {
    const stxlib::ScopedLock lock(mutex_);
    sections = sections_;
}

std::uint64_t ToolRegistry::generation() const {
    const stxlib::ScopedLock lock(mutex_);
    const std::uint64_t generation = generation_;
    return generation;
}

ToolRegistration ToolRegistry::add_skill(RegisteredSkill skill) {
    const stxlib::ScopedLock lock(mutex_);
    for (const RegisteredSkill& known : skills_) {
        if (known.name == skill.name) {
            return ToolRegistration::duplicate;
        }
    }
    if (skills_.size() >= maximum_model_skills) {
        return ToolRegistration::full;
    }
    skills_.push_back(std::move(skill));
    ++skill_generation_;
    return ToolRegistration::added;
}

bool ToolRegistry::remove_skill(const std::string_view name) {
    const stxlib::ScopedLock lock(mutex_);
    std::vector<RegisteredSkill>::iterator at = skills_.begin();
    while (at != skills_.end() && (*at).name != name) {
        ++at;
    }
    if (at == skills_.end()) {
        return false;
    }
    skills_.erase(at);
    ++skill_generation_;
    return true;
}

void ToolRegistry::fill_skills(std::vector<RegisteredSkill>& skills) const {
    const stxlib::ScopedLock lock(mutex_);
    skills = skills_;
}

std::uint64_t ToolRegistry::skill_generation() const {
    const stxlib::ScopedLock lock(mutex_);
    const std::uint64_t generation = skill_generation_;
    return generation;
}

namespace {

// Built once behind the fail-fast gate: running out of memory for it is a
// defect, and the accessor is noexcept.
// Built in place on the first call and never destroyed (process_static.hpp);
// the caller's gate covers the build, where only memory can fail.
using HeldToolRegistry = gui_forms::detail::ProcessStatic<ToolRegistry>;
static_assert(std::is_trivially_destructible_v<HeldToolRegistry>);

ToolRegistry* make_tool_registry() {
    static const HeldToolRegistry held{};
    return &held.get();
}

} // namespace

ToolRegistry& model_tool_registry() noexcept {
    // Never destroyed: a program's tools stay registered through exit, and a
    // late unregister never meets a destroyed lock.
    static ToolRegistry* const registry =
        gui_forms::detail::call_failing_fast("automation.tool_registry", &make_tool_registry);
    return *registry;
}

// ---- the replies a handler fills -------------------------------------------------

bool ModelToolReply::text(const char* utf8, std::size_t bytes) {
    ModelToolReplyState& state = *state_;
    if (bytes == 0U) {
        return true;
    }
    if (utf8 == nullptr) {
        return false;
    }
    const std::string_view text(utf8, bytes);
    if (!valid_utf8(text) || state.success.text.size() + bytes > maximum_reply_text_bytes) {
        return false;
    }
    state.success.text.append(text);
    return true;
}

bool ModelToolReply::structured(const char* json, std::size_t bytes) {
    ModelToolReplyState& state = *state_;
    if (state.failed || json == nullptr || bytes == 0U || bytes > maximum_reply_text_bytes) {
        return false;
    }
    const std::string_view text(json, bytes);
    if (!valid_utf8(text)) {
        return false;
    }
    const gui_forms::detail::JsonReadResult read = gui_forms::detail::read_json(text);
    if (!read || read.root.kind != gui_forms::detail::JsonKind::object) {
        return false;
    }
    state.success.structured_json.assign(text);
    return true;
}

bool ModelToolReply::image(const unsigned char* bytes, std::size_t count, const char* mime_type) {
    ModelToolReplyState& state = *state_;
    if (state.failed || bytes == nullptr || count == 0U || count > maximum_reply_image_bytes) {
        return false;
    }
    const std::string_view mime = mime_type == nullptr ? std::string_view("image/png") : view_of(mime_type);
    if (mime.size() < 7U || mime.size() > 64U || mime.substr(0U, 6U) != "image/" || !valid_utf8(mime)) {
        return false;
    }
    ToolImage image{};
    image.mime_type.assign(mime);
    image.bytes.resize(count);
    std::memcpy(image.bytes.data(), bytes, count);
    state.success.images.push_back(std::move(image));
    return true;
}

void ModelToolReply::fail(ModelToolError error, const char* message, const char* hint) {
    ModelToolReplyState& state = *state_;
    if (state.failed) {
        return;
    }
    state.failed = true;
    state.failure.error = error;
    const std::string_view message_text = view_of(message);
    const std::string_view hint_text = view_of(hint);
    state.failure.message.assign(valid_utf8(message_text) ? message_text : std::string_view("the tool failed"));
    if (valid_utf8(hint_text)) {
        state.failure.hint.assign(hint_text);
    }
}

bool ModelToolReply::cancelled() const noexcept {
    const std::atomic<bool>* const withdrawn = (*state_).withdrawn;
    const bool stopped = withdrawn != nullptr && (*withdrawn).load(std::memory_order_acquire);
    return stopped;
}

ToolReply finished_reply(ModelToolReplyState& state) {
    if (state.failed) {
        ToolReply failed = ToolReply::failure(state.failure.error, std::move(state.failure.message),
                                              std::move(state.failure.hint));
        // The text the handler gave with its failure, kept (round 3).
        (*failed.failure_value()).text = std::move(state.success.text);
        return failed;
    }
    ToolReply succeeded = ToolReply::success(std::move(state.success));
    return succeeded;
}

namespace {

// A tool's handler, relayed: a std::exception it throws reaches the call's
// error reply (the protocol's channel for that request); anything else is
// a defect and fails fast.
struct ToolHandlerRun final {
    const ToolEntry* entry;
    const ModelToolCall* call;
    ModelToolReply* reply;

    void operator()() const {
        (*entry).handler((*entry).context, *call, *reply);
    }
};

// One tool call, behind the fail-fast gate: past the relayed handler, only
// building the reply is left, and running out of memory there is a defect.
struct ToolCallTurn final {
    const ToolEntry* entry;
    const ModelToolCall* call;
    const std::atomic<bool>* withdrawn;

    ToolReply operator()() const {
        ModelToolReplyState state{};
        state.withdrawn = withdrawn;
        try {
            ModelToolReply reply(state);
            const ToolHandlerRun run{entry, call, &reply};
            // The turn holds pointers its caller keeps for the call: held.
            gui_forms::detail::call_out_held_relaying("automation.tool_handler", run);
        } catch (const std::exception& failure) {
            ToolReply failed =
                ToolReply::failure(ToolError::internal, (*entry).spec.name + " failed: " + failure.what());
            return failed;
        }
        ToolReply finished = finished_reply(state);
        return finished;
    }
};

// The reply to a call of a tool withdrawn since its entry was copied,
// behind the fail-fast gate: building it is all that is left, and running
// out of memory there is a defect.
struct WithdrawnToolReply final {
    const ToolEntry* entry;

    ToolReply operator()() const {
        ToolReply withdrawn = ToolReply::failure(ToolError::unknown_tool, (*entry).spec.name + " was withdrawn",
                                                 "list the tools again");
        return withdrawn;
    }
};

// Lists a call with its registry, behind the fail-fast gate: the listing
// allocates, and running out of memory there is a defect, as in the turn.
struct BeginToolCall final {
    ToolRegistry* registry;
    RunningToolCall* running;

    bool operator()() const {
        const bool listed = (*registry).begin_call(*running);
        return listed;
    }
};

} // namespace

ToolReply call_tool_handler(const ToolEntry& entry, const ModelToolCall& call) {
    ToolRegistry* const registry = entry.registry;
    if (registry == nullptr) {
        const ToolCallTurn untracked{&entry, &call, nullptr};
        ToolReply reply = gui_forms::detail::call_out_last_gated("automation.tool_call", untracked);
        return reply;
    }
    // Listed while the handler runs, so a remove on another thread cancels
    // and waits for this call; a tool withdrawn since its entry was copied
    // is not called.
    RunningToolCall running{};
    running.serial = entry.serial;
    running.thread = stxlib::current_thread();
    // The begin holds the registry and this frame's call, both kept for it: held.
    const BeginToolCall begin{registry, &running};
    const bool listed = gui_forms::detail::call_out_held_gated("automation.tool_begin", begin);
    if (!listed) {
        const WithdrawnToolReply withdrawn{&entry};
        ToolReply reply = gui_forms::detail::call_out_last_gated("automation.tool_withdrawn", withdrawn);
        return reply;
    }
    const ToolCallTurn turn{&entry, &call, &running.withdrawn};
    // The turn holds pointers this frame keeps for the call: held.
    ToolReply reply = gui_forms::detail::call_out_held_gated("automation.tool_call", turn);
    (*registry).end_call(running);
    return reply;
}

bool ModelInspectText::append(const char* utf8, std::size_t bytes) {
    if (bytes == 0U) {
        return true;
    }
    if (utf8 == nullptr) {
        return false;
    }
    const std::string_view text(utf8, bytes);
    if (!valid_utf8(text)) {
        return false;
    }
    (*state_).text.append(text);
    return true;
}

namespace {

// An inspect section's handler, relayed: a std::exception it throws is
// written into the section's text (its reply); anything else is a defect
// and fails fast.
struct InspectHandlerRun final {
    const InspectSectionEntry* entry;
    const InspectRequest* request;
    ModelInspectText* text;

    void operator()() const {
        (*entry).handler((*entry).context, *request, *text);
    }
};

// One section, behind the fail-fast gate: past the relayed handler, only
// writing the text is left, and running out of memory there is a defect.
struct InspectTurn final {
    const InspectSectionEntry* entry;
    const InspectRequest* request;

    std::string operator()() const {
        ModelInspectTextState state{};
        try {
            ModelInspectText text(state);
            const InspectHandlerRun run{entry, request, &text};
            // The turn holds pointers its caller keeps for the call: held.
            gui_forms::detail::call_out_held_relaying("automation.inspect_section", run);
        } catch (const std::exception& failure) {
            state.text += "(the section failed: ";
            state.text += failure.what();
            state.text += ")\n";
        }
        std::string written = std::move(state.text);
        return written;
    }
};

} // namespace

std::string call_inspect_section(const InspectSectionEntry& entry, const InspectRequest& request) {
    ToolRegistry* const registry = entry.registry;
    if (registry == nullptr) {
        const InspectTurn untracked{&entry, &request};
        std::string text = gui_forms::detail::call_out_last_gated("automation.inspect_section_call", untracked);
        return text;
    }
    // Listed while the handler runs, as a tool call is: a removal on another
    // thread waits for it, and a section removed since its entry was copied
    // is not called (its text is empty).
    RunningToolCall running{};
    running.serial = entry.serial;
    running.thread = stxlib::current_thread();
    const BeginToolCall begin{registry, &running};
    const bool listed = gui_forms::detail::call_out_held_gated("automation.inspect_section_begin", begin);
    if (!listed) {
        return std::string{};
    }
    const InspectTurn turn{&entry, &request};
    std::string text = gui_forms::detail::call_out_held_gated("automation.inspect_section_call", turn);
    (*registry).end_call(running);
    return text;
}

// ---- the public calls --------------------------------------------------------------


namespace {

bool skill_name(const std::string_view name) noexcept {
    if (name.empty() || name.size() > 64U || name.front() == '-' || name.back() == '-') {
        return false;
    }
    char previous = '\0';
    for (const char character : name) {
        const bool allowed = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
                             character == '-';
        if (!allowed || (character == '-' && previous == '-')) {
            return false;
        }
        previous = character;
    }
    return true;
}

bool utf8_text(const std::string_view text) noexcept {
    const bool valid = stxlib::validate_utf8(text.data(), text.size()).succeeded();
    return valid;
}

} // namespace

ModelToolRegistration register_model_skill(const ModelSkillSpec& spec) {
    const std::string_view name = view_of(spec.name);
    if (!skill_name(name)) {
        return ModelToolRegistration::invalid_name;
    }
    const std::string_view description = view_of(spec.description);
    const std::string_view body = view_of(spec.body);
    if (description.empty() || !utf8_text(description) || !utf8_text(body)) {
        return ModelToolRegistration::invalid_spec;
    }
    if (spec.file_count > 0U && spec.files == nullptr) {
        return ModelToolRegistration::invalid_spec;
    }
    RegisteredSkill skill{};
    skill.name.assign(name);
    skill.description.assign(description);
    skill.body.assign(body);
    for (std::size_t index = 0U; index < spec.file_count; ++index) {
        const ModelSkillFile& file = spec.files[index];
        const std::string_view path = view_of(file.path);
        if (path.empty() || !utf8_text(path) || (file.byte_count > 0U && file.bytes == nullptr)) {
            return ModelToolRegistration::invalid_spec;
        }
        RegisteredSkillFile copied{};
        copied.path.assign(path);
        if (file.byte_count > 0U) {
            copied.bytes.assign(stxlib::byte_view<const char>(file.bytes), file.byte_count);
        }
        skill.files.push_back(std::move(copied));
    }
    const ModelToolRegistration added = model_tool_registry().add_skill(std::move(skill));
    return added;
}

bool unregister_model_skill(const char* name) {
    const bool removed = model_tool_registry().remove_skill(view_of(name));
    return removed;
}

std::uint64_t registered_skill_generation() {
    const std::uint64_t generation = model_tool_registry().skill_generation();
    return generation;
}

void fill_registered_skills(std::vector<RegisteredSkill>& skills) {
    model_tool_registry().fill_skills(skills);
}

ModelToolRegistration register_model_tool(const ModelToolSpec& spec, ModelToolHandler handler, void* context) {
    ToolSpec copied{};
    copied.name.assign(view_of(spec.name));
    copied.title.assign(view_of(spec.title));
    copied.description.assign(view_of(spec.description));
    copied.input_schema.assign(view_of(spec.input_schema));
    copied.access = spec.access;
    copied.destructive = spec.destructive;
    copied.thread = spec.thread;
    copied.settles = spec.settles;
    const ModelToolRegistration added = model_tool_registry().add(std::move(copied), handler, context);
    return added;
}

std::size_t model_tool_refusal_count() noexcept {
    RefusalTable& table = refusals();
    const stxlib::ScopedLock lock(table.mutex);
    const std::size_t count = table.count;
    return count;
}

bool model_tool_refusal(std::size_t index, ModelToolRefusal& refusal) noexcept {
    RefusalTable& table = refusals();
    const stxlib::ScopedLock lock(table.mutex);
    // Kept: one of the newest entries.size() refusals.
    if (index >= table.count || table.count - index > table.entries.size()) {
        return false;
    }
    refusal = table.entries[index % table.entries.size()];
    return true;
}

bool unregister_model_tool(const char* name) {
    const bool removed = model_tool_registry().remove(view_of(name));
    return removed;
}

ModelInspectSectionRegistration register_model_inspect_section(const char* name, const char* description,
                                                               ModelInspectHandler handler, void* context) {
    ModelInspectSectionRegistration added = model_tool_registry().add_owned_inspect_section(
        std::string(view_of(name)), std::string(view_of(description)), handler, context);
    return added;
}

ModelInspectSection& ModelInspectSection::operator=(ModelInspectSection&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    static_cast<void>(withdraw());
    registry_ = other.registry_;
    serial_ = other.serial_;
    other.registry_ = nullptr;
    other.serial_ = 0U;
    return *this;
}

ModelInspectSection::~ModelInspectSection() { static_cast<void>(withdraw()); }

bool ModelInspectSection::withdraw() noexcept {
    if (serial_ == 0U || registry_ == nullptr) {
        return false;
    }
    ToolRegistry& registry = *registry_;
    const std::uint64_t serial = serial_;
    registry_ = nullptr;
    serial_ = 0U;
    // The registry never throws here (a lock, an erase, a wait); a throw is
    // a defect, stopped at the gate.
    const bool removed = gui_forms::detail::call_failing_fast(
        "automation.withdraw_inspect_section", &ToolRegistry::remove_inspect_section_serial, registry, serial);
    return removed;
}

} // namespace gui_forms::automation
