#include "guest_providers.hpp"

#include "guest_wire.hpp"

#include "../../../core/allocation/process_scope/process_lock.hpp"
#include "gui_forms/automation/guests/guest_automation.hpp"
#include "gui_forms/automation/guests/guest_providers.hpp"
#include "gui_forms/c/gf_abi.h"
#include "gui_forms/detail/process_static.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stxlib/threads.hpp>

namespace gui_forms::automation {
namespace detail {
namespace {

// A registered guest: its instance ID, the name for people, the copied
// record, the catalog as last read (the guest's own names) at its
// revision, and the requests in flight there.
struct Provider final {
    std::uint64_t instance{};
    std::string name{};
    gf_guest_automation_callbacks record{};
    bool catalog_read{};
    std::uint64_t revision{};
    std::vector<ToolSpec> guest_specs{};
    std::vector<std::uint64_t> requests{};
};

struct ProviderTable final {
    stxlib::Mutex mutex{};
    std::vector<Provider> providers{};
    // Dispensed monotonically and never reused in the run (owner,
    // 2026-12-21: "dispensed an ID from the host numerically").
    std::uint64_t next_instance{1U};
    std::uint64_t next_request{1U};
    std::uint64_t generation{1U};
    GuestProviderHook hook{};
    void* hook_context{};
};

ProviderTable& table() noexcept {
    // Never destroyed (termination releases nothing): a late call at exit
    // never meets a destroyed lock.
    static gui_forms::detail::ProcessStatic<ProviderTable> instance{};
    return instance.get();
}

constexpr std::size_t first_reply_capacity = 64U * 1024U;
constexpr std::size_t maximum_instance_name_bytes = 128U;

// Whether `text` is UTF-8 with no control character.
bool valid_utf8(std::string_view text) noexcept {
    std::size_t index = 0U;
    while (index < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        std::size_t extra = 0U;
        if (lead < 0x20U) {
            return false;
        }
        if (lead < 0x80U) {
            extra = 0U;
        } else if (lead >= 0xC2U && lead <= 0xDFU) {
            extra = 1U;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            extra = 2U;
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            extra = 3U;
        } else {
            return false;
        }
        if (extra >= text.size() - index) {
            return false;
        }
        for (std::size_t offset = 1U; offset <= extra; ++offset) {
            const unsigned char next = static_cast<unsigned char>(text[index + offset]);
            if ((next & 0xC0U) != 0x80U) {
                return false;
            }
        }
        index += extra + 1U;
    }
    return true;
}

// The provider `instance`, or null; under the table's mutex.
Provider* find_provider(ProviderTable& providers, std::uint64_t instance) noexcept {
    for (Provider& provider : providers.providers) {
        if (provider.instance == instance) {
            return &provider;
        }
    }
    return nullptr;
}

// A copy of the provider's record, false when it is gone.
bool record_of(std::uint64_t instance, gf_guest_automation_callbacks& record) {
    ProviderTable& providers = table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    const Provider* const provider = find_provider(providers, instance);
    if (provider == nullptr) {
        return false;
    }
    record = (*provider).record;
    return true;
}

void forget_request(std::uint64_t instance, std::uint64_t request) noexcept {
    ProviderTable& providers = table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    Provider* const provider = find_provider(providers, instance);
    if (provider == nullptr) {
        return;
    }
    std::vector<std::uint64_t>& requests = (*provider).requests;
    for (std::size_t index = 0U; index < requests.size(); ++index) {
        if (requests[index] == request) {
            requests.erase(requests.begin() + static_cast<std::ptrdiff_t>(index));
            return;
        }
    }
}

// Reads the provider's catalog again when its revision moved. Outside the
// mutex: the guest's slots run with nothing of the registry held.
void refresh_catalog(std::uint64_t instance) {
    gf_guest_automation_callbacks record{};
    if (!record_of(instance, record)) {
        return;
    }
    std::uint64_t revision = 0U;
    if (record.revision(record.context, &revision) != GF_STATUS_OK) {
        return;
    }
    {
        ProviderTable& providers = table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        const Provider* const provider = find_provider(providers, instance);
        if (provider == nullptr || ((*provider).catalog_read && (*provider).revision == revision)) {
            return;
        }
    }
    std::string buffer(first_reply_capacity, '\0');
    std::uint64_t required = 0U;
    gf_status status = record.catalog(record.context, buffer.data(), buffer.size(), &required);
    if (status == GF_STATUS_BUFFER_TOO_SMALL && required <= maximum_guest_catalog_bytes) {
        buffer.assign(static_cast<std::size_t>(required), '\0');
        status = record.catalog(record.context, buffer.data(), buffer.size(), &required);
    }
    if (status != GF_STATUS_OK || required > buffer.size()) {
        return;
    }
    std::vector<ToolSpec> specs{};
    std::string error{};
    if (!read_guest_catalog(std::string_view(buffer.data(), static_cast<std::size_t>(required)), specs, error)) {
        return;
    }
    ProviderTable& providers = table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    Provider* const provider = find_provider(providers, instance);
    if (provider == nullptr) {
        return;
    }
    (*provider).guest_specs = std::move(specs);
    (*provider).revision = revision;
    (*provider).catalog_read = true;
}

// The host's name of the guest's tool `tool` of `instance`; empty when it
// does not fit the tool name bound.
std::string namespaced_name(std::uint64_t instance, std::string_view tool) {
    std::string name = "g" + std::to_string(instance);
    name += guest_tool_separator;
    name += tool;
    if (name.size() > maximum_tool_name_bytes) {
        name.clear();
    }
    return name;
}

// Reads `name` as "g<instance>__<tool>"; false for anything else.
bool split_name(std::string_view name, std::uint64_t& instance, std::string_view& tool) noexcept {
    if (name.size() < 4U || name[0] != 'g') {
        return false;
    }
    const std::size_t separator = name.find(guest_tool_separator);
    if (separator == std::string_view::npos || separator < 2U || separator > 21U) {
        return false;
    }
    std::uint64_t value = 0U;
    for (std::size_t index = 1U; index < separator; ++index) {
        const char digit = name[index];
        if (digit < '0' || digit > '9') {
            return false;
        }
        value = value * 10U + static_cast<std::uint64_t>(digit - '0');
    }
    tool = name.substr(separator + guest_tool_separator.size());
    instance = value;
    return value != 0U && !tool.empty();
}

std::uint32_t operation_flags(const GuestRouteOperations& operations) noexcept {
    std::uint32_t flags = guest_operation_read;
    if (operations.act) {
        flags |= guest_operation_act;
    }
    if (operations.destructive) {
        flags |= guest_operation_destructive;
    }
    if (operations.images) {
        flags |= guest_operation_images;
    }
    return flags;
}

GuestRoute removed_route(std::uint64_t instance) {
    GuestRoute route{};
    route.state = GuestRouteState::revoked;
    route.why = "guest instance " + std::to_string(instance) + " was removed; list the tools again";
    return route;
}

GuestRoute refused_route(gf_status status) {
    GuestRoute route{};
    route.state = GuestRouteState::finished;
    route.reply = ToolReply::failure(ToolError::internal,
                                     "the guest refused the call (status " + std::to_string(status) + ")");
    return route;
}

// What a slot that reports a call (begin or step) said, its reply read
// from `buffer`; `again` when the reply did not fit and is to be fetched
// with a step into `buffer`, now `required` long.
GuestRoute read_route(gf_status status, const gf_guest_call_result& result, std::string& buffer, bool& again) {
    again = false;
    GuestRoute route{};
    if (status == GF_STATUS_BUFFER_TOO_SMALL && result.required <= maximum_guest_reply_bytes) {
        buffer.assign(static_cast<std::size_t>(result.required), '\0');
        again = true;
        return route;
    }
    if (status == GF_STATUS_REMOVED || status == GF_STATUS_NOT_FOUND) {
        route.state = GuestRouteState::revoked;
        return route;
    }
    if (status != GF_STATUS_OK) {
        return refused_route(status);
    }
    if (result.state == GF_GUEST_CALL_PENDING) {
        route.state = GuestRouteState::pending;
        route.resume_after = std::chrono::nanoseconds(static_cast<std::int64_t>(
            std::min<std::uint64_t>(result.resume_after_ns, 60ULL * 1000ULL * 1000ULL * 1000ULL)));
        return route;
    }
    route.state = GuestRouteState::finished;
    std::string error{};
    if (result.required > buffer.size() ||
        !read_guest_reply(std::string_view(buffer.data(), static_cast<std::size_t>(result.required)), route.reply,
                          error)) {
        route.reply = ToolReply::failure(ToolError::internal, error.empty() ? "the guest's reply was cut" : error);
    }
    return route;
}

// Steps `request` at the guest and reads what it said, fetching a reply
// that did not fit once more with the size it gave.
GuestRoute step_request(const gf_guest_automation_callbacks& record, std::uint64_t request, std::uint64_t now_ns) {
    std::string buffer(first_reply_capacity, '\0');
    for (std::size_t attempt = 0U; attempt < 2U; ++attempt) {
        gf_guest_call_result result{};
        result.struct_size = sizeof(result);
        const gf_status status =
            record.step(record.context, request, now_ns, &result, buffer.data(), buffer.size());
        bool again = false;
        GuestRoute route = read_route(status, result, buffer, again);
        if (!again) {
            return route;
        }
    }
    return refused_route(GF_STATUS_BUFFER_TOO_SMALL);
}

} // namespace

GuestRouteGuard::GuestRouteGuard() noexcept = default;

GuestRouteGuard::~GuestRouteGuard() {
    cancel_if_armed();
}

GuestRouteGuard::GuestRouteGuard(GuestRouteGuard&& other) noexcept
    : instance_(other.instance_), request_(other.request_), armed_(other.armed_) {
    other.armed_ = false;
}

GuestRouteGuard& GuestRouteGuard::operator=(GuestRouteGuard&& other) noexcept {
    if (this != &other) {
        cancel_if_armed();
        instance_ = other.instance_;
        request_ = other.request_;
        armed_ = other.armed_;
        other.armed_ = false;
    }
    return *this;
}

void GuestRouteGuard::arm(std::uint64_t instance, std::uint64_t request) noexcept {
    cancel_if_armed();
    instance_ = instance;
    request_ = request;
    armed_ = true;
}

void GuestRouteGuard::cancel_if_armed() noexcept {
    if (!armed_) {
        return;
    }
    armed_ = false;
    gf_guest_automation_callbacks record{};
    bool live = false;
    {
        ProviderTable& providers = table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        Provider* const provider = find_provider(providers, instance_);
        if (provider != nullptr) {
            record = (*provider).record;
            live = true;
        }
    }
    if (!live) {
        return;
    }
    forget_request(instance_, request_);
    static_cast<void>(record.cancel(record.context, request_));
}

std::uint64_t guest_provider_generation() {
    std::vector<gf_guest_automation_callbacks> records{};
    std::uint64_t generation = 0U;
    {
        ProviderTable& providers = table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        generation = providers.generation;
        for (const Provider& provider : providers.providers) {
            records.push_back(provider.record);
        }
    }
    for (const gf_guest_automation_callbacks& record : records) {
        std::uint64_t revision = 0U;
        if (record.revision(record.context, &revision) == GF_STATUS_OK) {
            generation += revision;
        }
    }
    return generation;
}

void append_guest_provider_specs(std::vector<ToolSpec>& specs) {
    std::vector<std::uint64_t> instances{};
    {
        ProviderTable& providers = table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        for (const Provider& provider : providers.providers) {
            instances.push_back(provider.instance);
        }
    }
    for (const std::uint64_t instance : instances) {
        refresh_catalog(instance);
    }
    ProviderTable& providers = table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    for (const Provider& provider : providers.providers) {
        for (const ToolSpec& guest : provider.guest_specs) {
            ToolSpec spec = guest;
            spec.name = namespaced_name(provider.instance, guest.name);
            if (spec.name.empty()) {
                continue;
            }
            spec.description = "Guest \"" + provider.name + "\" (instance " + std::to_string(provider.instance) +
                               "), its tool " + guest.name + ": " + guest.description;
            spec.thread = ToolThread::ui;
            specs.push_back(std::move(spec));
        }
    }
}

bool find_guest_provider_tool(std::string_view name, GuestProviderTool& tool) {
    std::uint64_t instance = 0U;
    std::string_view guest_tool{};
    if (!split_name(name, instance, guest_tool)) {
        return false;
    }
    for (std::size_t attempt = 0U; attempt < 2U; ++attempt) {
        {
            ProviderTable& providers = table();
            const gui_forms::detail::ProcessLock lock(providers.mutex);
            const Provider* const provider = find_provider(providers, instance);
            if (provider == nullptr) {
                return false;
            }
            for (const ToolSpec& spec : (*provider).guest_specs) {
                if (spec.name != guest_tool) {
                    continue;
                }
                tool.instance = instance;
                tool.guest_tool = spec.name;
                tool.spec = spec;
                tool.spec.name = std::string(name);
                return true;
            }
        }
        // Not in the catalog as last read: read it again once.
        refresh_catalog(instance);
    }
    return false;
}

std::uint64_t guest_clock_ns(const FrameTime now) noexcept {
    const std::chrono::nanoseconds since = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch());
    if (since.count() < 0) {
        return 0U;
    }
    return static_cast<std::uint64_t>(since.count());
}

GuestRoute begin_guest_call(std::uint64_t instance, std::string_view tool, std::string_view arguments_json,
                            const GuestRouteOperations& operations, const FrameTime now, GuestRouteGuard& guard) {
    gf_guest_automation_callbacks record{};
    std::uint64_t request = 0U;
    {
        ProviderTable& providers = table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        Provider* const provider = find_provider(providers, instance);
        if (provider == nullptr) {
            return removed_route(instance);
        }
        record = (*provider).record;
        request = providers.next_request;
        ++providers.next_request;
        (*provider).requests.push_back(request);
    }
    // In flight from here: a cancel of the call cancels it at the guest.
    guard.arm(instance, request);
    gf_guest_operations allowed{};
    allowed.struct_size = sizeof(allowed);
    allowed.flags = operation_flags(operations);
    gf_guest_call_result result{};
    result.struct_size = sizeof(result);
    std::string buffer(first_reply_capacity, '\0');
    const gf_utf8_view tool_view{tool.data(), tool.size()};
    const gf_utf8_view arguments_view{arguments_json.data(), arguments_json.size()};
    const std::uint64_t now_ns = guest_clock_ns(now);
    const gf_status status = record.begin(record.context, request, tool_view, arguments_view, &allowed, now_ns,
                                          &result, buffer.data(), buffer.size());
    bool again = false;
    GuestRoute route = read_route(status, result, buffer, again);
    if (again) {
        route = step_request(record, request, now_ns);
    }
    if (route.state != GuestRouteState::pending) {
        guard.disarm();
        forget_request(instance, request);
        if (route.state == GuestRouteState::revoked && route.why.empty()) {
            route.why = "guest instance " + std::to_string(instance) + " has no root attached";
        }
    }
    return route;
}

GuestRoute step_guest_call(GuestRouteGuard& guard, const FrameTime now) {
    const std::uint64_t instance = guard.instance();
    gf_guest_automation_callbacks record{};
    if (!guard.armed() || !record_of(instance, record)) {
        guard.disarm();
        return removed_route(instance);
    }
    GuestRoute route = step_request(record, guard.request(), guest_clock_ns(now));
    if (route.state != GuestRouteState::pending) {
        guard.disarm();
        forget_request(instance, guard.request());
    }
    return route;
}

void install_guest_provider_hook(GuestProviderHook hook, void* context) noexcept {
    ProviderTable& providers = table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    providers.hook = hook;
    providers.hook_context = context;
}

void clear_guest_provider_hook(const void* context) noexcept {
    ProviderTable& providers = table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    if (providers.hook_context == context) {
        providers.hook = nullptr;
        providers.hook_context = nullptr;
    }
}

namespace {

void tell_hook() noexcept {
    GuestProviderHook hook = nullptr;
    void* context = nullptr;
    {
        ProviderTable& providers = table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        hook = providers.hook;
        context = providers.hook_context;
    }
    if (hook != nullptr) {
        hook(context);
    }
}

bool record_valid(const gf_guest_automation_callbacks& record) noexcept {
    const bool valid = record.struct_size >= sizeof(gf_guest_automation_callbacks) && record.reserved == 0U &&
                       record.bind_instance != nullptr && record.revision != nullptr && record.catalog != nullptr &&
                       record.inspect != nullptr && record.begin != nullptr && record.step != nullptr &&
                       record.cancel != nullptr && record.drained != nullptr;
    return valid;
}

} // namespace

} // namespace detail

GuestProviderAdded add_guest_automation_provider(const gf_guest_automation_callbacks& record,
                                                 const char* instance_name) {
    GuestProviderAdded added{};
    // The record's own size first: a smaller record (a guest of another
    // version) is read no further than it says.
    gf_guest_automation_callbacks copied{};
    const std::size_t size = record.struct_size < sizeof(copied) ? record.struct_size : sizeof(copied);
    std::memcpy(&copied, &record, size);
    copied.struct_size = record.struct_size;
    if (size >= sizeof(std::uint32_t) * 2U && copied.abi_major != GF_ABI_MAJOR) {
        added.refusal = GuestProviderRefusal::other_major;
        return added;
    }
    if (!detail::record_valid(copied)) {
        added.refusal = GuestProviderRefusal::invalid_record;
        return added;
    }
    const std::string_view name = instance_name == nullptr ? std::string_view{} : std::string_view(instance_name);
    if (name.empty() || name.size() > detail::maximum_instance_name_bytes || !detail::valid_utf8(name)) {
        added.refusal = GuestProviderRefusal::invalid_name;
        return added;
    }
    std::uint64_t instance = 0U;
    {
        detail::ProviderTable& providers = detail::table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        if (providers.providers.size() >= maximum_guest_providers) {
            added.refusal = GuestProviderRefusal::full;
            return added;
        }
        // Taken even when the guest refuses it: an ID is never dispensed
        // twice.
        instance = providers.next_instance;
        ++providers.next_instance;
    }
    if (copied.bind_instance(copied.context, instance) != GF_STATUS_OK) {
        added.refusal = GuestProviderRefusal::bind_refused;
        return added;
    }
    {
        detail::ProviderTable& providers = detail::table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        detail::Provider provider{};
        provider.instance = instance;
        provider.name = std::string(name);
        provider.record = copied;
        providers.providers.push_back(std::move(provider));
        ++providers.generation;
    }
    detail::tell_hook();
    added.instance_id = instance;
    return added;
}

bool remove_guest_automation_provider(std::uint64_t instance_id) noexcept {
    gf_guest_automation_callbacks record{};
    std::vector<std::uint64_t> requests{};
    {
        detail::ProviderTable& providers = detail::table();
        const gui_forms::detail::ProcessLock lock(providers.mutex);
        std::size_t found = providers.providers.size();
        for (std::size_t index = 0U; index < providers.providers.size(); ++index) {
            if (providers.providers[index].instance == instance_id) {
                found = index;
            }
        }
        if (found == providers.providers.size()) {
            return false;
        }
        record = providers.providers[found].record;
        requests.swap(providers.providers[found].requests);
        providers.providers.erase(providers.providers.begin() + static_cast<std::ptrdiff_t>(found));
        ++providers.generation;
    }
    // The calls in flight end at the guest; each host call's next step
    // finds the provider gone and answers that it was revoked.
    for (const std::uint64_t request : requests) {
        static_cast<void>(record.cancel(record.context, request));
    }
    detail::tell_hook();
    return true;
}

std::size_t guest_automation_provider_count() noexcept {
    detail::ProviderTable& providers = detail::table();
    const gui_forms::detail::ProcessLock lock(providers.mutex);
    const std::size_t count = providers.providers.size();
    return count;
}

} // namespace gui_forms::automation
