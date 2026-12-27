// GUI.Forms guest automation in a build without the automation
// (GUI_FORMS_MCP off, or high integrity): the declarations of
// guest_automation.hpp and guest_providers.hpp, answering that nothing is
// served. A guest's record refuses every call with
// GF_STATUS_UNSUPPORTED_CAPABILITY, and a host refuses every provider.

#include "gui_forms/automation/guests/guest_automation.hpp"
#include "gui_forms/automation/guests/guest_providers.hpp"
#include "gui_forms/c/gf_abi_guest.h"

namespace gui_forms::automation {

GuestOperations narrow_guest_operations(const GuestOperations& embedder, const GuestOperations& policy) noexcept {
    GuestOperations narrowed{};
    narrowed.read = embedder.read && policy.read;
    narrowed.act = embedder.act && policy.act;
    narrowed.destructive = embedder.destructive && policy.destructive;
    narrowed.images = embedder.images && policy.images;
    narrowed.host_wide = embedder.host_wide && policy.host_wide;
    return narrowed;
}

struct GuestAutomation::State final : public LibraryAllocated {
    std::uint64_t instance_id{};
    gf_guest_automation_callbacks record{};
};

namespace {

gf_status GF_CALL absent_bind_instance(void*, std::uint64_t) {
    return GF_STATUS_UNSUPPORTED_CAPABILITY;
}

gf_status GF_CALL absent_revision(void*, std::uint64_t* revision) {
    if (revision != nullptr) {
        *revision = 0U;
    }
    return GF_STATUS_UNSUPPORTED_CAPABILITY;
}

gf_status GF_CALL absent_catalog(void*, char*, std::uint64_t, std::uint64_t* required) {
    if (required != nullptr) {
        *required = 0U;
    }
    return GF_STATUS_UNSUPPORTED_CAPABILITY;
}

gf_status GF_CALL absent_inspect(void*, gf_utf8_view, const gf_guest_operations*, std::uint64_t, char*,
                                 std::uint64_t, std::uint64_t* required) {
    if (required != nullptr) {
        *required = 0U;
    }
    return GF_STATUS_UNSUPPORTED_CAPABILITY;
}

gf_status GF_CALL absent_begin(void*, std::uint64_t, gf_utf8_view, gf_utf8_view, const gf_guest_operations*,
                               std::uint64_t, gf_guest_call_result*, char*, std::uint64_t) {
    return GF_STATUS_UNSUPPORTED_CAPABILITY;
}

gf_status GF_CALL absent_step(void*, std::uint64_t, std::uint64_t, gf_guest_call_result*, char*, std::uint64_t) {
    return GF_STATUS_UNSUPPORTED_CAPABILITY;
}

gf_status GF_CALL absent_cancel(void*, std::uint64_t) {
    return GF_STATUS_OK;
}

gf_status GF_CALL absent_drained(void*, std::uint32_t* drained) {
    if (drained != nullptr) {
        *drained = 1U;
    }
    return GF_STATUS_OK;
}

GuestCallStep not_in_this_build(std::uint64_t request) {
    GuestCallStep step{};
    step.state = GuestCallState::finished;
    step.reply_json = "{\"instance\":0,\"generation\":0,\"request\":" + std::to_string(request) +
                      ",\"ok\":false,\"error\":\"not_in_this_build\",\"message\":\"this build has no automation\","
                      "\"hint\":\"\",\"detail\":null,\"text\":\"\"}";
    return step;
}

} // namespace

GuestAutomation::GuestAutomation(GuestOperations) : state_(std::make_unique<State>()) {
    gf_guest_automation_callbacks& record = (*state_).record;
    record.struct_size = sizeof(gf_guest_automation_callbacks);
    record.abi_major = GF_ABI_MAJOR;
    record.abi_minor = GF_ABI_MINOR;
    record.context = state_.get();
    record.bind_instance = &absent_bind_instance;
    record.revision = &absent_revision;
    record.catalog = &absent_catalog;
    record.inspect = &absent_inspect;
    record.begin = &absent_begin;
    record.step = &absent_step;
    record.cancel = &absent_cancel;
    record.drained = &absent_drained;
}

GuestAutomation::~GuestAutomation() = default;

bool GuestAutomation::attach(Window&, std::string_view) {
    return false;
}

void GuestAutomation::detach() noexcept {}

bool GuestAutomation::attached() const noexcept {
    return false;
}

std::uint64_t GuestAutomation::generation() const noexcept {
    return 0U;
}

bool GuestAutomation::bind_instance(std::uint64_t) noexcept {
    return false;
}

std::uint64_t GuestAutomation::instance_id() const noexcept {
    return (*state_).instance_id;
}

ModelToolRegistration GuestAutomation::register_tool(const ModelToolSpec&, ModelToolHandler, void*) {
    return ModelToolRegistration::invalid_spec;
}

bool GuestAutomation::unregister_tool(const char*) {
    return false;
}

bool GuestAutomation::add_command(Command&) {
    return false;
}

void GuestAutomation::remove_command(const Command&) noexcept {}

bool GuestAutomation::set_action_destructive(const char*, SemanticAction, bool) {
    return false;
}

bool GuestAutomation::set_command_hidden(const char*, bool) {
    return false;
}

bool GuestAutomation::require_user_step(const char*, const char*) {
    return false;
}

void GuestAutomation::complete_user_step(const char*) noexcept {}

std::uint64_t GuestAutomation::revision() const {
    return 0U;
}

void GuestAutomation::catalog(std::string& json) const {
    json = "{\"instance\":0,\"revision\":0,\"attached\":false,\"root\":\"\",\"tools\":[]}";
}

GuestCallStep GuestAutomation::begin(std::uint64_t request, std::string_view, std::string_view,
                                     const GuestOperations&, FrameTime) {
    return not_in_this_build(request);
}

GuestCallStep GuestAutomation::step(std::uint64_t, FrameTime) {
    GuestCallStep step{};
    step.state = GuestCallState::refused;
    step.refusal = GuestRefusal::unknown_request;
    return step;
}

void GuestAutomation::cancel(std::uint64_t) noexcept {}

bool GuestAutomation::drained() const noexcept {
    return true;
}

const gf_guest_automation_callbacks& GuestAutomation::c_record() const noexcept {
    return (*state_).record;
}

GuestProviderAdded add_guest_automation_provider(const gf_guest_automation_callbacks&, const char*) {
    GuestProviderAdded added{};
    added.refusal = GuestProviderRefusal::not_in_this_build;
    return added;
}

bool remove_guest_automation_provider(std::uint64_t) noexcept {
    return false;
}

std::size_t guest_automation_provider_count() noexcept {
    return 0U;
}

} // namespace gui_forms::automation
