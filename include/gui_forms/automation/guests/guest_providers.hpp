#pragma once

// GUI.Forms guest providers (guest automation, G6; notes: work/embedded/
// PLAN.md, section 8): a GUI.Forms application that embeds guests (a DAW
// hosting GUI.Forms plug-ins) offers each guest's automation through its
// own MCP. The embedder registers a guest's gf_guest_automation record
// (gui_forms/c/gf_abi.h; the guest's GuestAutomation::c_record) with a
// name for people; the application's MCP then lists the guest's tools
// under the instance ID it dispensed ("g<id>__<tool>"), routes their calls
// through the guest's begin and step, asks its own user (the host's
// presenter) before a destructive one, and withdraws them, with
// tools/list_changed, when the provider is removed.
//
// - The instance ID is dispensed here: monotonic, never reused in the
//   host's run, and given to the guest through the record (bind_instance).
//   Two guests of one form, with the same IDs inside, are told apart by it.
// - The guest may be another GUI.Forms copy at another version: only the
//   record and JSON cross, a record of another ABI major is refused, and
//   slots past its struct_size are never called.
// - Discovery, instance naming and the plug-in format's extension are the
//   embedder's.
//
// Thread: the host's UI thread, the thread the guests are driven on. In a
// build without the automation, registration is refused.

#include "gui_forms/export/application_export.hpp"

#include <cstddef>
#include <cstdint>

struct gf_guest_automation;

namespace gui_forms::automation {

enum class GuestProviderRefusal : std::uint8_t {
    none,
    // A slot required is null, the record is smaller than this copy's
    // first version of it, or its reserved field is not zero.
    invalid_record,
    // The guest's ABI major is not this copy's.
    other_major,
    // The name is not 1 to 128 bytes of UTF-8 without control characters.
    invalid_name,
    // 64 providers are registered.
    full,
    // The guest refused its instance ID (one bound already by another host).
    bind_refused,
    // This build has no automation.
    not_in_this_build,
};

struct GuestProviderAdded final {
    // The instance ID dispensed, or 0 when refused.
    std::uint64_t instance_id{};
    GuestProviderRefusal refusal{GuestProviderRefusal::none};
};

inline constexpr std::size_t maximum_guest_providers = 64U;

// Registers the guest `record` under `instance_name` (shown to the model
// beside each tool). The record is copied, so only the guest's instance and
// slots must stay valid until remove_guest_automation_provider.
[[nodiscard]] GUI_FORMS_API GuestProviderAdded add_guest_automation_provider(const gf_guest_automation& record,
                                                                             const char* instance_name);
// Withdraws the provider `instance_id`: its calls in flight are cancelled at
// the guest and answer cancelled, its tools leave the list. False for an ID
// not registered.
GUI_FORMS_API bool remove_guest_automation_provider(std::uint64_t instance_id) noexcept;
[[nodiscard]] GUI_FORMS_API std::size_t guest_automation_provider_count() noexcept;

} // namespace gui_forms::automation
