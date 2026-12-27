#include "gui_forms/automation/guests/guest_automation.hpp"

#include "automation_scope.hpp"
#include "guest_wire.hpp"

#include "../control/automation_control.hpp"
#include "../core/automation_core.hpp"
#include "../../../core/failure/proven_calls.hpp"
#include "gui_forms/c/gf_abi_guest.h"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <limits>
#include <new>
#include <vector>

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

namespace {

constexpr std::size_t maximum_root_id_bytes = 64U;

bool root_id_valid(std::string_view id) noexcept {
    if (id.empty() || id.size() > maximum_root_id_bytes) {
        return false;
    }
    for (const char character : id) {
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool digit = character >= '0' && character <= '9';
        if (!letter && !digit && character != '_' && character != '-' && character != '.') {
            return false;
        }
    }
    return true;
}

std::string_view view_of(const char* text) noexcept {
    return text == nullptr ? std::string_view{} : std::string_view(text);
}

// A guest's core and its control. The control has no presenter and
// reviews appearance (acts need no control, nothing is held, no input gate
// is installed): the host's control and presenter are the user's, and a
// guest's consent is set by its embedder for each call.
struct GuestCore final : public LibraryAllocated {
    AutomationControl control;
    AutomationCore core;

    GuestCore(AutomationScope& scope, ControlSettings settings) : control(settings, nullptr), core(control, scope) {}
};

ControlSettings guest_control_settings() noexcept {
    ControlSettings settings{};
    settings.appearance_review = true;
    return settings;
}

} // namespace

// The guest's state. The record's instance points here.
struct GuestAutomation::State final : public LibraryAllocated {
    // A call in flight: the embedder's number, the attachment generation it
    // began in, the core's id and the operations it was begun with.
    struct Request final {
        std::uint64_t request{};
        std::uint64_t generation{};
        CallId call{};
        GuestOperations operations{};
    };
    // A finished reply the C record could not deliver into the buffer it
    // was given, kept until a step delivers it whole.
    struct Undelivered final {
        std::uint64_t request{};
        std::string json{};
    };

    GuestOperations policy{};
    AutomationScope scope{};
    std::unique_ptr<GuestCore> core{};
    // Cores a detach ended while one of their steps was on the stack (a
    // handler detached the root): destroyed when the outermost step
    // returns, so no step runs on a destroyed core.
    std::vector<std::unique_ptr<GuestCore>> retired{};
    std::size_t depth{};
    WindowRef root{};
    std::string local_root_id{};
    std::uint64_t generation{};
    std::uint64_t instance_id{};
    std::vector<Request> requests{};
    // Requests a detach revoked, each said once.
    std::vector<std::uint64_t> revoked{};
    std::vector<Undelivered> undelivered{};
    gf_guest_automation_callbacks record{};

    [[nodiscard]] std::string root_path() const {
        if (instance_id == 0U) {
            return local_root_id;
        }
        return "g" + std::to_string(instance_id) + "." + local_root_id;
    }

    void apply(const GuestOperations& operations) noexcept {
        scope.set_operations(operations);
        if (core) {
            (*core).control.set_embedder_consent(operations.destructive);
        }
    }

    // Room for one more retired core, made before a core is: end_core then
    // retires it without allocating.
    void make_retired_room() { retired.reserve(retired.size() + 1U); }

    // Room to revoke every request held and one more, made before one is
    // recorded in requests or undelivered: detach then allocates nothing.
    void make_revoked_room() { revoked.reserve(revoked.size() + requests.size() + undelivered.size() + 1U); }

    void end_core() noexcept {
        if (!core) {
            return;
        }
        // Its question scopes end with it, the virtual dialogs they hold
        // cancelled: no question of the old root stays the model's (G1).
        (*core).core.drop_model_work();
        if (depth == 0U) {
            core.reset();
            return;
        }
        // attach made the room (make_retired_room), so this allocates nothing.
        push_within_capacity(retired, std::move(core), "guest_automation.retired");
    }

    void detach() noexcept {
        // Acts already posted to the root drop unrun from here (G2).
        scope.revoke_posted_acts();
        if (core) {
            for (const Request& entry : requests) {
                (*core).core.cancel(entry.call);
            }
        }
        // Whatever recorded each of these made its room (make_revoked_room),
        // so these allocate nothing.
        for (const Request& entry : requests) {
            push_within_capacity(revoked, entry.request, "guest_automation.revoked");
        }
        for (const Undelivered& kept : undelivered) {
            push_within_capacity(revoked, kept.request, "guest_automation.revoked");
        }
        requests.clear();
        undelivered.clear();
        end_core();
        scope.set_root_id(std::string{});
        root = WindowRef{};
        ++generation;
    }

    // Leaves a step: the retired cores go once no step is on the stack.
    void leave() noexcept {
        --depth;
        if (depth == 0U) {
            retired.clear();
        }
    }

    // One call into the core, on the stack for the scope's life: a core
    // detached meanwhile is retired, and goes when the outermost scope ends.
    class CoreCall final {
    public:
        explicit CoreCall(State& state) noexcept : state_(&state) { ++(*state_).depth; }
        CoreCall(const CoreCall&) = delete;
        CoreCall& operator=(const CoreCall&) = delete;
        CoreCall(CoreCall&&) = delete;
        CoreCall& operator=(CoreCall&&) = delete;
        ~CoreCall() { (*state_).leave(); }

    private:
        State* state_{};
    };

    [[nodiscard]] bool take_revoked(std::uint64_t request) noexcept {
        for (std::vector<std::uint64_t>::iterator held = revoked.begin(); held != revoked.end(); ++held) {
            if (*held == request) {
                revoked.erase(held);
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool in_flight(std::uint64_t request) const noexcept {
        for (const Request& entry : requests) {
            if (entry.request == request) {
                return true;
            }
        }
        for (const Undelivered& kept : undelivered) {
            if (kept.request == request) {
                return true;
            }
        }
        return false;
    }

    GuestCallStep outcome_step(std::uint64_t request, StepOutcome& outcome, const GuestOperations& operations,
                               FrameTime now) const {
        GuestCallStep step{};
        if (!outcome.done()) {
            step.state = GuestCallState::pending;
            const FrameTime when = *outcome.resume_time();
            step.resume_after = when > now ? std::chrono::duration_cast<std::chrono::nanoseconds>(when - now)
                                           : std::chrono::nanoseconds{0};
            return step;
        }
        step.state = GuestCallState::finished;
        detail::write_guest_reply(*outcome.reply(), instance_id, generation, request, operations.images,
                                  step.reply_json);
        return step;
    }

    GuestCallStep begin(std::uint64_t request, std::string_view tool, std::string_view arguments_json,
                        const GuestOperations& operations, FrameTime now);
    GuestCallStep step(std::uint64_t request, FrameTime now);
    void cancel(std::uint64_t request) noexcept;
};

namespace {

GuestCallStep refused(GuestRefusal refusal) {
    GuestCallStep step{};
    step.state = GuestCallState::refused;
    step.refusal = refusal;
    return step;
}

} // namespace

GuestCallStep GuestAutomation::State::begin(std::uint64_t request, std::string_view tool,
                                            std::string_view arguments_json, const GuestOperations& operations,
                                            FrameTime now) {
    if (!core || root.get() == nullptr) {
        return refused(GuestRefusal::not_attached);
    }
    if (in_flight(request)) {
        return refused(GuestRefusal::request_in_flight);
    }
    // A number revoked and not yet stepped is the embedder's again.
    static_cast<void>(take_revoked(request));
    const GuestOperations allowed = narrow_guest_operations(operations, policy);
    apply(allowed);
    const std::uint64_t begun_in = generation;
    CallStart start{};
    {
        const CoreCall call(*this);
        start = (*core).core.begin(tool, std::string(arguments_json), now);
    }
    if (generation != begun_in) {
        // The call's own step detached the root: nothing of it is
        // reported, and the new root never sees it.
        return refused(GuestRefusal::revoked);
    }
    if (!start.outcome.done()) {
        make_revoked_room();
        requests.push_back(Request{request, generation, start.id, allowed});
    }
    GuestCallStep step = outcome_step(request, start.outcome, allowed, now);
    return step;
}

GuestCallStep GuestAutomation::State::step(std::uint64_t request, FrameTime now) {
    if (take_revoked(request)) {
        return refused(GuestRefusal::revoked);
    }
    for (std::vector<Undelivered>::iterator kept = undelivered.begin(); kept != undelivered.end(); ++kept) {
        if ((*kept).request != request) {
            continue;
        }
        GuestCallStep step{};
        step.state = GuestCallState::finished;
        step.reply_json = std::move((*kept).json);
        undelivered.erase(kept);
        return step;
    }
    std::size_t found = requests.size();
    for (std::size_t index = 0U; index < requests.size(); ++index) {
        if (requests[index].request == request) {
            found = index;
        }
    }
    if (found == requests.size() || !core) {
        return refused(GuestRefusal::unknown_request);
    }
    const Request entry = requests[found];
    apply(entry.operations);
    StepOutcome outcome = StepOutcome::resume_at(now);
    {
        const CoreCall call(*this);
        outcome = (*core).core.step(entry.call, now);
    }
    if (generation != entry.generation) {
        // Detached during the step: revoked (the detach recorded it),
        // said now and not again.
        static_cast<void>(take_revoked(request));
        return refused(GuestRefusal::revoked);
    }
    if (outcome.done()) {
        for (std::vector<Request>::iterator held = requests.begin(); held != requests.end(); ++held) {
            if ((*held).request == request) {
                requests.erase(held);
                break;
            }
        }
    }
    GuestCallStep step = outcome_step(request, outcome, entry.operations, now);
    return step;
}

void GuestAutomation::State::cancel(std::uint64_t request) noexcept {
    static_cast<void>(take_revoked(request));
    for (std::vector<Undelivered>::iterator kept = undelivered.begin(); kept != undelivered.end(); ++kept) {
        if ((*kept).request == request) {
            undelivered.erase(kept);
            return;
        }
    }
    for (std::vector<Request>::iterator held = requests.begin(); held != requests.end(); ++held) {
        if ((*held).request != request) {
            continue;
        }
        const CallId call = (*held).call;
        requests.erase(held);
        if (core) {
            (*core).core.cancel(call);
        }
        return;
    }
}

namespace {

// ---- the C record (G3): the guest's own slots, reached only through it ----

GuestAutomation::State& state_of(void* instance) noexcept {
    return *static_cast<GuestAutomation::State*>(instance);
}

// The operations a record call names; none (not even reads) for a record
// missing or too small.
GuestOperations operations_from(const gf_guest_operations* operations) noexcept {
    GuestOperations read{};
    read.read = false;
    if (operations == nullptr || (*operations).struct_size < sizeof(gf_guest_operations)) {
        return read;
    }
    const std::uint32_t flags = (*operations).flags;
    read.read = (flags & detail::guest_operation_read) != 0U;
    read.act = (flags & detail::guest_operation_act) != 0U;
    read.destructive = (flags & detail::guest_operation_destructive) != 0U;
    read.images = (flags & detail::guest_operation_images) != 0U;
    read.host_wide = (flags & detail::guest_operation_host_wide) != 0U;
    return read;
}

std::string_view text_of(const gf_utf8_view& view GUI_FORMS_LIFETIMEBOUND) noexcept {
    if (view.data == nullptr) {
        return std::string_view{};
    }
    return std::string_view(view.data, static_cast<std::size_t>(view.size));
}

// Writes `json` by the buffer rule: *required its size, a short buffer
// refused with nothing written.
gf_status write_text(const std::string& json, char* buffer, std::uint64_t capacity, std::uint64_t* required) noexcept {
    *required = json.size();
    if (buffer == nullptr || capacity < json.size()) {
        return GF_STATUS_BUFFER_TOO_SMALL;
    }
    std::copy(json.begin(), json.end(), buffer);
    return GF_STATUS_OK;
}

// Reports `step` into the caller's result and buffer; a finished reply that
// does not fit is kept for the next step.
gf_status report(GuestAutomation::State& state, std::uint64_t request, GuestCallStep& step,
                 gf_guest_call_result& result, char* buffer, std::uint64_t capacity) {
    if (step.state == GuestCallState::refused) {
        switch (step.refusal) {
        case GuestRefusal::not_attached:
        case GuestRefusal::revoked:
            return GF_STATUS_REMOVED;
        case GuestRefusal::request_in_flight:
            return GF_STATUS_INVALID_STATE;
        case GuestRefusal::unknown_request:
        case GuestRefusal::none:
            return GF_STATUS_NOT_FOUND;
        }
        return GF_STATUS_NOT_FOUND;
    }
    result.resume_after_ns = 0U;
    result.required = 0U;
    if (step.state == GuestCallState::pending) {
        result.state = GF_GUEST_CALL_PENDING;
        result.resume_after_ns = static_cast<std::uint64_t>(step.resume_after.count());
        return GF_STATUS_OK;
    }
    result.state = GF_GUEST_CALL_FINISHED;
    result.required = step.reply_json.size();
    if (buffer == nullptr || capacity < step.reply_json.size()) {
        state.make_revoked_room();
        state.undelivered.push_back(GuestAutomation::State::Undelivered{request, std::move(step.reply_json)});
        return GF_STATUS_BUFFER_TOO_SMALL;
    }
    std::copy(step.reply_json.begin(), step.reply_json.end(), buffer);
    return GF_STATUS_OK;
}

bool result_valid(const gf_guest_call_result* result) noexcept {
    const bool valid = result != nullptr && (*result).struct_size >= sizeof(gf_guest_call_result);
    return valid;
}

gf_status GF_CALL record_bind_instance(void* instance, std::uint64_t instance_id) {
    if (instance == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    try {
        GuestAutomation::State& state = state_of(instance);
        if (instance_id == 0U) {
            return GF_STATUS_INVALID_ARGUMENT;
        }
        if (state.instance_id != 0U && state.instance_id != instance_id) {
            return GF_STATUS_INVALID_STATE;
        }
        if (state.instance_id == instance_id) {
            return GF_STATUS_OK;
        }
        state.instance_id = instance_id;
        Window* const root = state.root.get();
        if (state.core && root != nullptr) {
            // The root's path carries the instance from now on; the calls in
            // flight hold the window itself and go on.
            (*state.core).core.detach_window(*root);
            static_cast<void>((*state.core).core.attach_window(*root, state.root_path()));
            state.scope.set_root_id(state.root_path());
        }
        return GF_STATUS_OK;
    } catch (const std::bad_alloc&) {
        return GF_STATUS_OUT_OF_MEMORY;
    } catch (const std::exception&) {
        return GF_STATUS_INTERNAL;
    }
}

gf_status GF_CALL record_revision(void* instance, std::uint64_t* revision) {
    if (instance == nullptr || revision == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    try {
        const GuestAutomation::State& state = state_of(instance);
        const std::uint64_t tools = state.core ? (*state.core).core.tool_generation() : 0U;
        *revision = (state.generation << 32U) + tools + state.instance_id;
        return GF_STATUS_OK;
    } catch (const std::bad_alloc&) {
        return GF_STATUS_OUT_OF_MEMORY;
    } catch (const std::exception&) {
        return GF_STATUS_INTERNAL;
    }
}

gf_status GF_CALL record_catalog(void* instance, char* buffer, std::uint64_t capacity, std::uint64_t* required) {
    if (instance == nullptr || required == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    try {
        GuestAutomation::State& state = state_of(instance);
        std::uint64_t revision = 0U;
        static_cast<void>(record_revision(instance, &revision));
        std::vector<ToolSpec> specs{};
        if (state.core) {
            (*state.core).core.fill_tool_specs(specs);
        }
        std::string json{};
        detail::write_guest_catalog(specs, state.instance_id, revision, state.core != nullptr, state.root_path(),
                                    json);
        return write_text(json, buffer, capacity, required);
    } catch (const std::bad_alloc&) {
        return GF_STATUS_OUT_OF_MEMORY;
    } catch (const std::exception&) {
        return GF_STATUS_INTERNAL;
    }
}

// The embedder's now_ns as this copy's frame time: the call's clock is the
// embedder's alone (its waits and settling), never read here.
FrameTime embedder_time(const std::uint64_t now_ns) noexcept {
    const std::uint64_t largest = static_cast<std::uint64_t>(std::numeric_limits<std::chrono::nanoseconds::rep>::max());
    const std::chrono::nanoseconds since(static_cast<std::chrono::nanoseconds::rep>(std::min(now_ns, largest)));
    return FrameTime(std::chrono::duration_cast<FrameClock::duration>(since));
}

gf_status GF_CALL record_inspect(void* instance, gf_utf8_view arguments_json, const gf_guest_operations* operations,
                                 std::uint64_t now_ns, char* buffer, std::uint64_t capacity,
                                 std::uint64_t* required) {
    if (instance == nullptr || required == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    try {
        GuestAutomation::State& state = state_of(instance);
        // inspect answers at once, so it runs as a call of a number no
        // embedder's call has: the largest.
        const std::uint64_t request = ~std::uint64_t{0};
        GuestCallStep step = state.begin(request, "inspect", text_of(arguments_json), operations_from(operations),
                                         embedder_time(now_ns));
        if (step.state == GuestCallState::pending) {
            state.cancel(request);
            return GF_STATUS_INTERNAL;
        }
        if (step.state == GuestCallState::refused) {
            return step.refusal == GuestRefusal::request_in_flight ? GF_STATUS_INVALID_STATE : GF_STATUS_REMOVED;
        }
        return write_text(step.reply_json, buffer, capacity, required);
    } catch (const std::bad_alloc&) {
        return GF_STATUS_OUT_OF_MEMORY;
    } catch (const std::exception&) {
        return GF_STATUS_INTERNAL;
    }
}

gf_status GF_CALL record_begin(void* instance, std::uint64_t request, gf_utf8_view tool, gf_utf8_view arguments_json,
                               const gf_guest_operations* operations, std::uint64_t now_ns,
                               gf_guest_call_result* result, char* buffer, std::uint64_t capacity) {
    if (instance == nullptr || !result_valid(result) || tool.data == nullptr || tool.size == 0U ||
        (arguments_json.data == nullptr && arguments_json.size != 0U)) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    try {
        GuestAutomation::State& state = state_of(instance);
        GuestCallStep step = state.begin(request, text_of(tool), text_of(arguments_json), operations_from(operations),
                                         embedder_time(now_ns));
        return report(state, request, step, *result, buffer, capacity);
    } catch (const std::bad_alloc&) {
        return GF_STATUS_OUT_OF_MEMORY;
    } catch (const std::exception&) {
        return GF_STATUS_INTERNAL;
    }
}

gf_status GF_CALL record_step(void* instance, std::uint64_t request, std::uint64_t now_ns,
                              gf_guest_call_result* result, char* buffer, std::uint64_t capacity) {
    if (instance == nullptr || !result_valid(result)) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    try {
        GuestAutomation::State& state = state_of(instance);
        GuestCallStep step = state.step(request, embedder_time(now_ns));
        return report(state, request, step, *result, buffer, capacity);
    } catch (const std::bad_alloc&) {
        return GF_STATUS_OUT_OF_MEMORY;
    } catch (const std::exception&) {
        return GF_STATUS_INTERNAL;
    }
}

gf_status GF_CALL record_cancel(void* instance, std::uint64_t request) {
    if (instance == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    state_of(instance).cancel(request);
    return GF_STATUS_OK;
}

gf_status GF_CALL record_drained(void* instance, std::uint32_t* drained) {
    if (instance == nullptr || drained == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    const GuestAutomation::State& state = state_of(instance);
    const bool idle = state.requests.empty() && state.undelivered.empty() && state.revoked.empty();
    *drained = idle ? 1U : 0U;
    return GF_STATUS_OK;
}

} // namespace

// ---- the C++ face ----

GuestAutomation::GuestAutomation(GuestOperations policy) : state_(std::make_unique<State>()) {
    (*state_).policy = policy;
    gf_guest_automation_callbacks& record = (*state_).record;
    record.struct_size = sizeof(gf_guest_automation_callbacks);
    record.abi_major = GF_ABI_MAJOR;
    record.abi_minor = GF_ABI_MINOR;
    record.reserved = 0U;
    record.context = state_.get();
    record.bind_instance = &record_bind_instance;
    record.revision = &record_revision;
    record.catalog = &record_catalog;
    record.inspect = &record_inspect;
    record.begin = &record_begin;
    record.step = &record_step;
    record.cancel = &record_cancel;
    record.drained = &record_drained;
}

GuestAutomation::~GuestAutomation() {
    (*state_).detach();
    (*state_).revoked.clear();
}

bool GuestAutomation::attach(Window& root, std::string_view root_id) {
    State& state = *state_;
    state.detach();
    const std::string_view id = root_id.empty() ? std::string_view("root") : root_id;
    if (!root_id_valid(id)) {
        return false;
    }
    state.make_retired_room();
    state.core = std::make_unique<GuestCore>(state.scope, guest_control_settings());
    state.local_root_id = std::string(id);
    if (!(*state.core).core.attach_window(root, state.root_path())) {
        state.core.reset();
        return false;
    }
    state.root = root.window_ref();
    state.scope.set_root_id(state.root_path());
    ++state.generation;
    return true;
}

void GuestAutomation::detach() noexcept {
    (*state_).detach();
}

bool GuestAutomation::attached() const noexcept {
    const bool live = (*state_).core != nullptr && (*state_).root.get() != nullptr;
    return live;
}

std::uint64_t GuestAutomation::generation() const noexcept {
    return (*state_).generation;
}

bool GuestAutomation::bind_instance(std::uint64_t instance_id) noexcept {
    const bool bound = record_bind_instance(state_.get(), instance_id) == GF_STATUS_OK;
    return bound;
}

std::uint64_t GuestAutomation::instance_id() const noexcept {
    return (*state_).instance_id;
}

ModelToolRegistration GuestAutomation::register_tool(const ModelToolSpec& spec, ModelToolHandler handler,
                                                     void* context) {
    ToolSpec copied{};
    copied.name.assign(view_of(spec.name));
    copied.title.assign(view_of(spec.title));
    copied.description.assign(view_of(spec.description));
    copied.input_schema.assign(view_of(spec.input_schema));
    copied.access = spec.access;
    copied.destructive = spec.destructive;
    copied.thread = spec.thread;
    copied.settles = spec.settles;
    const ModelToolRegistration added = (*state_).scope.tools().add(std::move(copied), handler, context);
    return added;
}

bool GuestAutomation::unregister_tool(const char* name) {
    const bool removed = name != nullptr && (*state_).scope.tools().remove(name);
    return removed;
}

bool GuestAutomation::add_command(Command& command) {
    return (*state_).scope.add_command(command);
}

void GuestAutomation::remove_command(const Command& command) noexcept {
    (*state_).scope.remove_command(command);
}

bool GuestAutomation::set_action_destructive(const char* stable_id, SemanticAction action, bool destructive) {
    return (*state_).scope.set_action_destructive(view_of(stable_id), action, destructive);
}

bool GuestAutomation::set_command_hidden(const char* stable_id, bool hidden) {
    return (*state_).scope.set_command_hidden(view_of(stable_id), hidden);
}

bool GuestAutomation::require_user_step(const char* stable_id, const char* what_user_must_do) {
    return (*state_).scope.require_user_step(view_of(stable_id), view_of(what_user_must_do));
}

void GuestAutomation::complete_user_step(const char* stable_id) noexcept {
    (*state_).scope.complete_user_step(view_of(stable_id));
}

std::uint64_t GuestAutomation::revision() const {
    std::uint64_t revision = 0U;
    static_cast<void>(record_revision(state_.get(), &revision));
    return revision;
}

void GuestAutomation::catalog(std::string& json) const {
    State& state = *state_;
    std::vector<ToolSpec> specs{};
    if (state.core) {
        (*state.core).core.fill_tool_specs(specs);
    }
    detail::write_guest_catalog(specs, state.instance_id, revision(), state.core != nullptr, state.root_path(), json);
}

GuestCallStep GuestAutomation::begin(std::uint64_t request, std::string_view tool, std::string_view arguments_json,
                                     const GuestOperations& operations, FrameTime now) {
    return (*state_).begin(request, tool, arguments_json, operations, now);
}

GuestCallStep GuestAutomation::step(std::uint64_t request, FrameTime now) {
    return (*state_).step(request, now);
}

void GuestAutomation::cancel(std::uint64_t request) noexcept {
    (*state_).cancel(request);
}

bool GuestAutomation::drained() const noexcept {
    std::uint32_t drained = 0U;
    static_cast<void>(record_drained(state_.get(), &drained));
    return drained != 0U;
}

const gf_guest_automation_callbacks& GuestAutomation::c_record() const noexcept {
    return (*state_).record;
}

} // namespace gui_forms::automation
