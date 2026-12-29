// GF_TABLE_SUBSURFACES (since 1.1): threaded sub-surfaces over the C++
// SubSurfaceHost, whose content a C callback builds on the sub-surface's
// own thread. See gf_abi.h and notes:planning THREADED_SUBSURFACES_DESIGN.md
// section 11.

#include "abi_tables.hpp"

#include "../registry/abi_registry.hpp"
#include "../ic/abi_subsurfaces_ic_checks.hpp"

#include "gui_forms/control.hpp"
#include "gui_forms/surface_root/sub_surface/sub_surface.hpp"
#include "gui_forms/surface_root/sub_surface/sub_surface_host.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "../../../core/surface_root/sub_surface/sub_surface_let_go.hpp"

#include "abi_managed_diagnostics.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace gui_forms::abi1 {
namespace {

constexpr SlotIdentity set_content_slot{GF_TABLE_SUBSURFACES, 0U};
constexpr SlotIdentity set_root_slot{GF_TABLE_SUBSURFACES, 1U};
constexpr SlotIdentity state_slot{GF_TABLE_SUBSURFACES, 2U};
constexpr SlotIdentity content_epoch_slot{GF_TABLE_SUBSURFACES, 3U};
constexpr SlotIdentity failure_slot{GF_TABLE_SUBSURFACES, 4U};
constexpr SlotIdentity set_termination_grace_slot{GF_TABLE_SUBSURFACES, 5U};
constexpr SlotIdentity managed_diagnostics_slot{GF_TABLE_SUBSURFACES, 6U};

// The 1.1 size of gf_subsurface_content.
constexpr std::uint32_t content_size_1_1 = 40U;
// The longest budget read from a record: a year, in milliseconds (a longer
// one is lowered; it cannot overflow the run's clock).
constexpr std::uint64_t maximum_budget_ms = 365ULL * 24ULL * 3600ULL * 1000ULL;
// The 1.12 size: the ManagedThread budget appended.
constexpr std::uint32_t content_size_1_12 = 56U;
static_assert(sizeof(gf_subsurface_content) == content_size_1_12);

class AbiSubSurfaceContent;

// The content's registry domain, shared with its SubSurfaceThread as the
// let-go hook (sub_surface_let_go.hpp), so a run STXlib lets go
// unreclaimed has its objects stale and its posts dropped at once. Three
// ends race for the domain: the destructor (end_domain), abandoned() on
// the reclaimed run's root, and let_go() on the owner's thread; the
// exchange gives it to exactly one. A let-go seen before the build began
// the domain is kept in let_go_seen_, so begin() abandons it at once
// (the two are sequentially consistent: one of them sees the other).
class AbiDomainLatch final : public gui_forms::detail::SubSurfaceLetGo {
public:
    void begin(const ThreadDomain domain) noexcept {
        domain_.store(domain.value, std::memory_order_seq_cst);
        if (let_go_seen_.load(std::memory_order_seq_cst)) {
            abandon();
        }
    }

    // The domain while this content still holds it.
    [[nodiscard]] std::optional<ThreadDomain> held() const noexcept {
        const std::uint32_t value = domain_.load(std::memory_order_seq_cst);
        std::optional<ThreadDomain> result;
        if (value != 0U) {
            result = ThreadDomain{value};
        }
        return result;
    }

    // The sub-surface stopped: its objects are destroyed on its thread.
    void end() noexcept {
        const std::uint32_t value = domain_.exchange(0U, std::memory_order_seq_cst);
        if (value != 0U) {
            registry().end_domain(ThreadDomain{value});
        }
    }

    // The run was killed or crashed, or let go: the objects are kept.
    void abandon() noexcept {
        const std::uint32_t value = domain_.exchange(0U, std::memory_order_seq_cst);
        if (value != 0U) {
            registry().abandon_domain(ThreadDomain{value});
        }
    }

    void let_go() noexcept override {
        let_go_seen_.store(true, std::memory_order_seq_cst);
        abandon();
    }

private:
    std::atomic<std::uint32_t> domain_{0U};
    std::atomic<bool> let_go_seen_{false};
};

// The content whose build callback runs on this thread now; set_root hands
// its root to it. Null outside a build.
thread_local AbiSubSurfaceContent* building_content = nullptr;

// What a C caller's gf_subsurface_content describes, run as a C++
// SubSurfaceContent. Made on the UI thread by set_content; moved to the
// sub-surface's thread when the host starts it, and destroyed there (or on
// the UI thread when it never started).
//
// On its thread it makes that thread a registry domain before the build
// callback can create an object, so every object created there belongs to
// the sub-surface; it gives the domain the sub-surface's dispatcher once
// the root exists; and its destructor ends the domain, destroying the
// domain's objects on that thread after the sub-surface released its tree.
//
// A callback that fails on its thread (dispatch.callback_failed) ends this
// sub-surface alone, at the end of the loop's turn: it reads as failed, with
// the exception's type and message as its failure text, and the UI thread's
// next call about the host returns the failure.
class AbiSubSurfaceContent final : public SubSurfaceContent, public gui_forms::LibraryAllocated {
public:
    AbiSubSurfaceContent(const gf_callback& build, const ContentBudget budget, std::shared_ptr<FailureHome> failures)
        : failures_(std::move(failures)), build_(std::make_unique<CallbackBinding>(build)), budget_(budget),
          domain_(gui_forms::detail::make_library_shared<AbiDomainLatch>()) {}

    // A C caller's content: a ManagedThread, with the record's budget.
    [[nodiscard]] ContentExecution execution() const override {
        const ContentExecution result = ContentExecution::managed_thread(budget_);
        return result;
    }

    ~AbiSubSurfaceContent() override {
        root_.reset();
        (*domain_).end();
        // The build callback's release, if the build never ran, goes here.
        build_.reset();
    }

    AbiSubSurfaceContent(const AbiSubSurfaceContent&) = delete;
    AbiSubSurfaceContent& operator=(const AbiSubSurfaceContent&) = delete;

    [[nodiscard]] Control::Ptr build_root() override {
        // The thread's failures go to the home from here to the destructor.
        thread_home_.emplace(*failures_);
        (*domain_).begin(registry().begin_domain());
        const BuildScope scope(*this);
        gf_event event{};
        event.struct_size = sizeof(gf_event);
        event.sender = 0U;
        event.name.data = "build";
        event.name.size = 5U;
        (*build_).invoke(event);
        // Released after its one invoke, on this thread.
        build_.reset();
        end_when_failed();
        Control::Ptr built = std::move(root_);
        return built;
    }

    // A domain the let-go hook abandoned meanwhile is not woken
    // (set_domain_wake acts only on the domain's own thread).
    void root_started(const WindowDispatcher& dispatcher) override {
        const std::optional<ThreadDomain> held = (*domain_).held();
        if (held) {
            registry().set_domain_wake(*held, dispatcher);
        }
    }

    void turn_finished() override { end_when_failed(); }

    // The run was killed or crashed: the domain's objects are kept, never
    // destroyed, and their handles answer GF_STATUS_STALE_HANDLE; the
    // domain ends, unless the let-go hook ended it already. A failure
    // nobody took is forgotten, since its exception may be the run's. root_
    // and build_ are not touched (made on the run, or the build's binding
    // mid-invoke).
    void abandoned() noexcept override {
        (*domain_).abandon();
        (*failures_).forget();
    }

    void hand_over(Control::Ptr root) noexcept { root_ = std::move(root); }

    // set_content failed before the host took this content: the caller
    // keeps the build callback, so its destruction releases nothing.
    void disarm() noexcept {
        if (build_) {
            (*build_).disarm();
        }
    }

private:
    // Marks the content as building on this thread for the callback's
    // duration, so a set_root inside finds it, whatever the callback does.
    class BuildScope final {
    public:
        explicit BuildScope(AbiSubSurfaceContent& content) noexcept : previous_(building_content) {
            building_content = &content;
        }
        ~BuildScope() { building_content = previous_; }
        BuildScope(const BuildScope&) = delete;
        BuildScope& operator=(const BuildScope&) = delete;

    private:
        AbiSubSurfaceContent* previous_;
    };

    // Ends the loop as failed once a callback has failed on it.
    void end_when_failed() const {
        if (!(*failures_).failed()) {
            return;
        }
        const FailureText text = describe_failure("a callback failed", (*failures_).report());
        throw std::runtime_error(std::string(text.view()));
    }

    // Shared with the list of the host's homes, which keeps a failure past
    // this content.
    std::shared_ptr<FailureHome> failures_;
    std::optional<ThreadHomeScope> thread_home_;
    // The let-go hook: the domain, shared with the SubSurfaceThread.
    [[nodiscard]] std::shared_ptr<gui_forms::detail::SubSurfaceLetGo> let_go_hook() const override {
        const std::shared_ptr<gui_forms::detail::SubSurfaceLetGo> result = domain_;
        return result;
    }

    std::unique_ptr<CallbackBinding> build_;
    ContentBudget budget_{};
    std::shared_ptr<AbiDomainLatch> domain_;
    Control::Ptr root_;
};

// The SubSurfaceHost behind host, on the UI thread.
gf_status enter_host(gf_object host, SlotIdentity slot, std::shared_ptr<SubSurfaceHost>& found) {
    const gf_status entered = registry().enter_ui(slot, false);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    Control::Ptr control;
    const gf_status looked_up = registry().find_object(host, slot, control);
    if (looked_up != GF_STATUS_OK) {
        return looked_up;
    }
    std::shared_ptr<SubSurfaceHost> typed = std::dynamic_pointer_cast<SubSurfaceHost>(control);
    if (!typed) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is not a sub_surface_host");
    }
    if (!(*typed).is_alive()) {
        return fail(GF_STATUS_DISPOSED, slot, "the object has been disposed");
    }
    found = std::move(typed);
    return GF_STATUS_OK;
}

gf_subsurface_state state_value(SubSurfaceState state) noexcept {
    switch (state) {
    case SubSurfaceState::starting:
        return GF_SUBSURFACE_STATE_STARTING;
    case SubSurfaceState::running:
        return GF_SUBSURFACE_STATE_RUNNING;
    case SubSurfaceState::failed:
        return GF_SUBSURFACE_STATE_FAILED;
    case SubSurfaceState::abandoned:
        return GF_SUBSURFACE_STATE_ABANDONED;
    case SubSurfaceState::killed:
        return GF_SUBSURFACE_STATE_KILLED;
    case SubSurfaceState::crashed:
        return GF_SUBSURFACE_STATE_CRASHED;
    case SubSurfaceState::stopped:
        return GF_SUBSURFACE_STATE_STOPPED;
    default:
        // A state this table does not know reads as no thread.
        return GF_SUBSURFACE_STATE_STOPPED;
    }
}

gf_status subsurfaces_set_content_body(gf_object host, const gf_subsurface_content* content) {
    gf_callback build{};
    bool opaque = false;
    ContentBudget budget{};
    if (content != nullptr) {
        if ((*content).struct_size < content_size_1_1 || (*content).opaque > 1U) {
            return fail(GF_STATUS_INVALID_ARGUMENT, set_content_slot,
                        "a gf_subsurface_content needs struct_size of at least 40 and opaque 0 or 1");
        }
        const gf_status read = read_callback(&(*content).build, set_content_slot, build);
        if (read != GF_STATUS_OK) {
            return read;
        }
        opaque = (*content).opaque == 1U;
        // A 1.1 record has no budget.
        if ((*content).struct_size >= content_size_1_12) {
            budget.deadline = std::chrono::milliseconds(
                static_cast<std::int64_t>(std::min<std::uint64_t>((*content).deadline_ms, maximum_budget_ms)));
            budget.heartbeat = std::chrono::milliseconds(
                static_cast<std::int64_t>(std::min<std::uint64_t>((*content).heartbeat_ms, maximum_budget_ms)));
        }
    }
    std::shared_ptr<SubSurfaceHost> found;
    const gf_status entered = enter_host(host, set_content_slot, found);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    std::unique_ptr<SubSurfaceContent> made;
    AbiSubSurfaceContent* view = nullptr;
    if (content != nullptr) {
        std::unique_ptr<AbiSubSurfaceContent> typed =
            std::make_unique<AbiSubSurfaceContent>(build, budget, make_component_home(found));
        view = typed.get();
        made = std::move(typed);
    }
    // One rule for every table (N20): the callback is the library's only
    // when this returns OK. adopt_content moves from `made` at its take;
    // a throw before it leaves the content here, disarmed, so the caller
    // keeps the callback and no release follows. Once taken, the host
    // holds the content and the call succeeds: a failure after the take
    // (configuring the region, invalidating) is redone by the host's
    // next layout.
    try {
        (*found).adopt_content(made, opaque);
    } catch (...) {
        // No content (a stop) or content not taken: the failure stands.
        if (view == nullptr || made) {
            if (view != nullptr) {
                (*view).disarm();
            }
            throw;
        }
    }
    return GF_STATUS_OK;
}

gf_status GF_CALL subsurfaces_set_content(gf_object host, const gf_subsurface_content* content) noexcept {
    return call_slot(set_content_slot, subsurfaces_set_content_body, host, content);
}

gf_status subsurfaces_set_root_body(gf_object root) {
    const gf_status entered = registry().enter_ui(set_root_slot, false);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    if (building_content == nullptr) {
        return fail(GF_STATUS_INVALID_STATE, set_root_slot,
                    "set_root is called inside a sub-surface's build callback only");
    }
    Control::Ptr control;
    const gf_status found = registry().find_object(root, set_root_slot, control);
    if (found != GF_STATUS_OK) {
        return found;
    }
    if (!(*control).is_alive()) {
        return fail(GF_STATUS_DISPOSED, set_root_slot, "the object has been disposed");
    }
    if ((*control).parent()) {
        return fail(GF_STATUS_INVALID_STATE, set_root_slot, "a sub-surface's root has no parent");
    }
    (*building_content).hand_over(std::move(control));
    return GF_STATUS_OK;
}

gf_status GF_CALL subsurfaces_set_root(gf_object root) noexcept {
    return call_slot(set_root_slot, subsurfaces_set_root_body, root);
}

gf_status subsurfaces_state_body(gf_object host, gf_subsurface_state* state) {
    if (!ic_subsurfaces::admits_state_state(state)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, state_slot, "state needs an output");
    }
    std::shared_ptr<SubSurfaceHost> found;
    const gf_status entered = enter_host(host, state_slot, found);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    *state = state_value((*found).state());
    return GF_STATUS_OK;
}

gf_status GF_CALL subsurfaces_state(gf_object host, gf_subsurface_state* state) noexcept {
    return call_slot(state_slot, subsurfaces_state_body, host, state);
}

gf_status subsurfaces_content_epoch_body(gf_object host, std::uint64_t* epoch) {
    if (!ic_subsurfaces::admits_content_epoch_epoch(epoch)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, content_epoch_slot, "content_epoch needs an output");
    }
    std::shared_ptr<SubSurfaceHost> found;
    const gf_status entered = enter_host(host, content_epoch_slot, found);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    *epoch = (*found).content_epoch();
    return GF_STATUS_OK;
}

gf_status GF_CALL subsurfaces_content_epoch(gf_object host, std::uint64_t* epoch) noexcept {
    return call_slot(content_epoch_slot, subsurfaces_content_epoch_body, host, epoch);
}

gf_status subsurfaces_failure_body(gf_object host, char* buffer, std::uint64_t capacity,
                                   std::uint64_t* required) {
    std::shared_ptr<SubSurfaceHost> found;
    const gf_status entered = enter_host(host, failure_slot, found);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    std::string text;
    if ((*found).state() == SubSurfaceState::failed || (*found).state() == SubSurfaceState::crashed) {
        text = (*found).failure();
    }
    const gf_status written = write_text(text, buffer, capacity, required, failure_slot);
    return written;
}

gf_status GF_CALL subsurfaces_failure(gf_object host, char* buffer, std::uint64_t capacity,
                                      std::uint64_t* required) noexcept {
    return call_slot(failure_slot, subsurfaces_failure_body, host, buffer, capacity, required);
}

gf_status subsurfaces_set_termination_grace_body(gf_object host, std::uint64_t milliseconds) {
    std::shared_ptr<SubSurfaceHost> found;
    const gf_status entered = enter_host(host, set_termination_grace_slot, found);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    // Longer graces are lowered (gf_abi.h), as the C++ setter lowers them.
    const std::uint64_t capped = std::min<std::uint64_t>(milliseconds, GF_SUBSURFACE_MAXIMUM_TERMINATION_GRACE_MS);
    (*found).set_termination_grace(std::chrono::milliseconds(static_cast<std::int64_t>(capped)));
    return GF_STATUS_OK;
}

gf_status GF_CALL subsurfaces_set_termination_grace(gf_object host, std::uint64_t milliseconds) noexcept {
    return call_slot(set_termination_grace_slot, subsurfaces_set_termination_grace_body, host, milliseconds);
}

gf_status subsurfaces_managed_diagnostics_body(gf_object host, gf_managed_diagnostics* diagnostics) {
    std::shared_ptr<SubSurfaceHost> found;
    const gf_status entered = enter_host(host, managed_diagnostics_slot, found);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const gf_status written =
        write_managed_diagnostics((*found).managed_diagnostics(), diagnostics, managed_diagnostics_slot);
    return written;
}

gf_status GF_CALL subsurfaces_managed_diagnostics(gf_object host, gf_managed_diagnostics* diagnostics) noexcept {
    return call_slot(managed_diagnostics_slot, subsurfaces_managed_diagnostics_body, host, diagnostics);
}

static_assert(GF_SUBSURFACE_MAXIMUM_TERMINATION_GRACE_MS ==
              static_cast<std::uint64_t>(maximum_sub_surface_termination_grace.count()));

constexpr gf_subsurfaces_table table{
    .struct_size = sizeof(gf_subsurfaces_table),
    .abi_minor = GF_ABI_MINOR,
    .set_content = &subsurfaces_set_content,
    .set_root = &subsurfaces_set_root,
    .state = &subsurfaces_state,
    .content_epoch = &subsurfaces_content_epoch,
    .failure = &subsurfaces_failure,
    .set_termination_grace = &subsurfaces_set_termination_grace,
    .managed_diagnostics = &subsurfaces_managed_diagnostics,
};

} // namespace

const gf_subsurfaces_table& subsurfaces_table() noexcept {
    return table;
}

} // namespace gui_forms::abi1
