#include "../../src/abi/stable/tables/abi_tables.hpp"
#include "../../src/abi/stable/registry/abi_registry.hpp"
#include "../../src/abi/stable/tables/abi_focus_attachment.hpp"
#include "gui_forms/host/session/host_session.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/basic_controls.hpp"
#include "../../src/core/control/control/control_tree_access.hpp"
#include "../../src/core/dispatcher/state/dispatcher_state.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace gui_forms;
using Clock = std::chrono::steady_clock;
using Stamp = Clock::time_point;

void require(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        std::abort();
    }
}

struct Life final {
    std::weak_ptr<Control> probe;
    unsigned disposed{};
    unsigned destroyed{};
    std::thread::id owner{std::this_thread::get_id()};
};

class Node final : public Control {
public:
    Node(StableId id, Life& life) : Control(std::move(id)), life_(life) {}
    Control::WeakPtr remove_anchor;
    Size measure(Size available) override {
        if (const Control::Ptr anchor = remove_anchor.lock()) {
            remove_anchor.reset();
            const Control::Ptr parent = (*anchor).parent();
            static_cast<void>((*parent).remove_child((*anchor).runtime_id()));
        }
        return Control::measure(available);
    }
    HostSession* close_on_focus{};
    void on_got_focus() override {
        Control::on_got_focus();
        if (close_on_focus) {
            require((*close_on_focus).dispatch({2, 0, HostCloseRequest{}}).accepted(), "authorize from focus");
        }
    }
    ~Node() override {
        require(life_.owner == std::this_thread::get_id(), "foreign destruction");
        ++life_.destroyed;
    }
    void on_dispose() noexcept override {
        ++life_.disposed;
        if (disposing) { disposing(); }
        Control::on_dispose();
    }
    void child_leaving(const Control&) noexcept override {
        if (leaving) { leaving(); }
    }
    void on_detaching_from_window(SurfaceRoot& former) noexcept override {
        if (detaching) { detaching(); }
        Control::on_detaching_from_window(former);
    }
    std::function<void()> leaving;
    std::function<void()> disposing;
    std::function<void()> detaching;
    std::uint64_t value{};
private:
    Life& life_;
};

using Owner = std::shared_ptr<Node>;
Owner node(Life& life, unsigned id) {
    Owner result = make_control<Node>(StableId("proof." + std::to_string(id)), life);
    life.probe = result;
    return result;
}

struct Capture final {
    Owner target;
    void operator()() const noexcept {}
};

void survivors() {
    std::array<Life, 3> lives{};
    std::function<void()> service;
    {
        Owner cycle = node(lives[0], 0);
        (*cycle).leaving = Capture{cycle};
        service = Capture{node(lives[1], 1)};
        static_cast<void>(node(lives[2], 2));
    }
    for (std::size_t i = 0; i < lives.size(); ++i) {
        require(lives[i].probe.expired() == (i == 2), "survivor identity");
    }
    {
        Owner held = std::static_pointer_cast<Node>(lives[0].probe.lock());
        (*held).leaving = {};
    }
    service = {};
    for (Life& record : lives) {
        require(record.probe.expired() && record.destroyed == 1, "survivor cleanup");
    }
}

struct Calls final {
    unsigned invoked{};
    unsigned released{};
    static void GF_CALL invoke(void* context, gf_event*) { ++(*static_cast<Calls*>(context)).invoked; }
    static void GF_CALL release(void* context) { ++(*static_cast<Calls*>(context)).released; }
};
constexpr abi1::SlotIdentity entry{GF_TABLE_DISPATCH, 0U};

struct Release final {
    gf_object handle;
    void operator()() const {
        require(abi1::registry().release(handle, entry) == GF_STATUS_OK, "foreign last release");
    }
};

void registry_boundaries() {
    for (bool dispose : {false, true}) {
        Life life{};
        Calls calls{};
        Owner target = node(life, 9);
        require(abi1::registry().enter_ui(entry, true) == GF_STATUS_OK, "bind");
        const gf_object handle = abi1::registry().add_reference(target);
        const gf_callback callback{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &calls};
        require(abi1::dispatch_table().begin_invoke(handle, &callback) == GF_STATUS_OK, "post");
        if (dispose) { (*target).dispose(); }
        target.reset();
        require(abi1::registry().release(handle, entry) == GF_STATUS_OK, "external release");
        require(!life.probe.expired() && calls.released == 0, "missing queued owner");
        std::uint64_t invoked{};
        require(abi1::dispatch_table().run_pending(&invoked) == GF_STATUS_OK, "run pending");
        require(life.probe.expired() && life.destroyed == 1 && calls.released == 1 &&
                calls.invoked == (dispose ? 0U : 1U) && invoked == calls.invoked, "post survived drain");
    }
    Life life{};
    require(abi1::registry().enter_ui(entry, true) == GF_STATUS_OK, "bind worker");
    const gf_object handle = abi1::registry().add_reference(node(life, 10));
    std::thread thread(Release{handle});
    // stxc-wait: join the single release call returns without an owner drain
    thread.join();
    require(!life.probe.expired(), "destroyed before owner drain");
    std::uint64_t drained{};
    require(abi1::dispatch_table().run_pending(&drained) == GF_STATUS_OK && !drained, "owner drain");
    require(life.probe.expired() && life.destroyed == 1, "deferred target survived drain");
    require(abi1::registry().idle_at_module_end(), "registry still busy");
}

struct Reenter final {
    gf_object late{};
    gf_status status{};
    unsigned releases{};
    gf_object peer{};
    std::weak_ptr<Control> pending_peer;
    std::weak_ptr<Control> probe;
    static void GF_CALL unexpected(void*, gf_event*) { require(false, "invoked during domain stop"); }
    static void GF_CALL release(void* context) {
        Reenter& test = *static_cast<Reenter*>(context);
        ++test.releases;
        std::uint64_t count = 42;
        require(abi1::dispatch_table().run_pending(&count) == GF_STATUS_INVALID_STATE && count == 42,
                "nested drain during stop");
        if (test.peer) {
            require(!test.pending_peer.expired(), "peer was swept before the reentry test");
            Calls unused{};
            const gf_callback attempt{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &unused};
            require(abi1::dispatch_table().begin_invoke(test.peer, &attempt) == GF_STATUS_STALE_HANDLE &&
                    !unused.released, "admitted post during teardown");
            std::thread worker(Release{test.peer});
            // stxc-wait: join the peer release finishes before the teardown callback returns
            worker.join();
        }
        test.status = abi1::objects_table().create({"panel", 5}, {"late", 4}, &test.late);
        if (test.status == GF_STATUS_OK) {
            Control::Ptr live;
            require(abi1::registry().find_object(test.late, entry, live) == GF_STATUS_OK, "late lookup");
            test.probe = live;
        }
    }
};

// A subscription release can reenter while other slots are still live.
// The peer's last release races the sweep deterministically: the owner
// is inside the callback while the worker gives back its handle.
void stopping_subscription() {
    Reenter test{};
    Life life{};
    const abi1::ThreadDomain domain = abi1::registry().begin_domain();
    require(!abi1::registry().idle_at_module_end(), "active domain reported idle");
    gf_object source{};
    require(abi1::objects_table().create({"panel", 5}, {"first", 5}, &source) == GF_STATUS_OK, "panel");
    test.peer = abi1::registry().add_reference(node(life, 11));
    test.pending_peer = life.probe;
    const gf_callback callback{sizeof(gf_callback), 0, Reenter::unexpected, Reenter::release, &test};
    gf_subscription subscription{};
    require(abi1::events_table().subscribe(source, {"initialization_completed", 24}, &callback,
                                          &subscription) == GF_STATUS_OK, "subscription");
    abi1::registry().end_domain(domain);
    require(test.releases == 1 && test.status == GF_STATUS_INVALID_STATE &&
            life.probe.expired() && life.destroyed == 1, "release during sweep");
    require(abi1::objects_table().release(source) == GF_STATUS_OK && abi1::registry().idle_at_module_end(),
            "stopped handle must remain releasable");
}

void stopped_domain() {
    Reenter test{};
    const abi1::ThreadDomain domain = abi1::registry().begin_domain();
    gf_object target{};
    require(abi1::objects_table().create({"panel", 5}, {"early", 5}, &target) == GF_STATUS_OK, "create");
    const gf_callback callback{sizeof(gf_callback), 0, Reenter::unexpected, Reenter::release, &test};
    require(abi1::dispatch_table().begin_invoke(target, &callback) == GF_STATUS_OK, "post to domain");
    require(abi1::objects_table().release(target) == GF_STATUS_OK, "drop external owner");
    abi1::registry().end_domain(domain);
    require(test.releases == 1, "missing release");
    if (test.late) {
        require(abi1::objects_table().release(test.late) == GF_STATUS_OK, "release late");
    }
    std::fprintf(stderr, "late create status=%d alive after last release=%d idle=%d\n",
                 static_cast<int>(test.status), !test.probe.expired(), abi1::registry().idle_at_module_end());
    require(test.status == GF_STATUS_INVALID_STATE && !test.late, "domain admitted late create");
    require(test.probe.expired(), "late object outlived domain and final release");
    require(abi1::registry().idle_at_module_end(), "domain survived shutdown");
}

// The reference model knows only the public ownership contract. No
// shared owner survives setup in the fixture. Check each prefix so a later
// shutdown or a reused domain cannot hide the first missed release.
class Reclamation final {
public:
    Reclamation(unsigned posts, const std::string& order)
        : order_(order), domain_(abi1::registry().begin_domain()), waiting_(posts) {
        check(abi1::objects_table().create({"panel", 5}, {"subject", 7}, &object_) == GF_STATUS_OK, "create");
        Control::Ptr source;
        check(abi1::registry().find_object(object_, entry, source) == GF_STATUS_OK, "lookup");
        source_ = source;
        source.reset();
        const gf_callback events{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &events_};
        check(abi1::events_table().subscribe(object_, {"initialization_completed", 24},
                                            &events, &subscription_) == GF_STATUS_OK, "subscribe");
        const gf_callback work{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &work_};
        for (unsigned i = 0; i < posts; ++i) {
            check(abi1::dispatch_table().begin_invoke(object_, &work) == GF_STATUS_OK, "post");
        }
        total_ = posts;
        verify();
    }

    void step(char action) {
        ++step_;
        switch (action) {
        case 'D':
            check(abi1::objects_table().dispose(object_) == GF_STATUS_OK, "dispose");
            disposed_ = true;
            break;
        case 'U':
            if (events_.released) {
                check(abi1::events_table().disconnect(subscription_) == GF_STATUS_STALE_HANDLE, "ended subscription");
            } else {
                check(abi1::events_table().disconnect(subscription_) == GF_STATUS_OK, "disconnect");
            }
            disconnected_ = true;
            break;
        case 'R':
            release_client();
            break;
        case 'P': {
            std::uint64_t invoked{};
            expected_ = disposed_ ? 0U : waiting_;
            check(abi1::dispatch_table().run_pending(&invoked) == GF_STATUS_OK && invoked == expected_, "drain");
            waiting_ = 0;
            break;
        }
        default:
            require(false, "unknown action");
        }
        verify();
    }

    void finish() {
        abi1::registry().end_domain(domain_);
        stopped_ = true;
        waiting_ = 0;
        verify();
        if (external_) {
            gf_object_state state{};
            check(abi1::objects_table().state(object_, &state) == GF_STATUS_STALE_HANDLE, "stopped identity");
            release_client();
        }
        verify();
        check(abi1::registry().idle_at_module_end(), "registry still owns work");
    }

private:
    void release_client() {
        check(abi1::objects_table().release(object_) == GF_STATUS_OK, "release");
        external_ = false;
    }
    void verify() const {
        const bool gone = stopped_ || (!external_ && waiting_ == 0);
        check(source_.expired() == gone, "source lifetime");
        check(events_.released == static_cast<unsigned>(gone || disposed_ || disconnected_), "event release");
        check(work_.released == total_ - waiting_ && work_.invoked == expected_, "posted ownership");
    }
    void check(bool ok, const char* reason) const {
        if (!ok) {
            std::fprintf(stderr, "subject posts=%u order=%s step=%u stopped=%d: %s\n",
                         total_, order_.c_str(), step_, stopped_, reason);
            std::abort();
        }
    }
    const std::string& order_;
    abi1::ThreadDomain domain_;
    unsigned waiting_{}, total_{}, expected_{}, step_{};
    gf_object object_{};
    gf_subscription subscription_{};
    std::weak_ptr<Control> source_;
    Calls events_{}, work_{};
    bool disposed_{}, disconnected_{}, stopped_{}, external_{true};
};

// Each transition may occur once. Dispose requires the client reference.
// Stop is legal at every prefix. Reuse the same registry across all paths.
unsigned schedules(const std::string& prefix) {
    for (unsigned posts : {0U, 1U, 2U}) {
        Reclamation trial(posts, prefix);
        for (const char action : prefix) { trial.step(action); }
        trial.finish();
    }
    unsigned count = 3;
    for (const char action : std::string_view("DURP")) {
        if (prefix.find(action) == std::string::npos &&
            !(action == 'D' && prefix.find('R') != std::string::npos)) {
            count += schedules(prefix + action);
        }
    }
    return count;
}

void full_queue(bool run) {
    const abi1::ThreadDomain domain = abi1::registry().begin_domain();
    Life life{};
    Calls accepted{};
    Calls refused{};
    const gf_object target = abi1::registry().add_reference(node(life, 12));
    const gf_callback callback{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &accepted};
    const gf_callback extra{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &refused};
    for (std::size_t i = 0; i < abi1::maximum_posted_callbacks; ++i) {
        require(abi1::dispatch_table().begin_invoke(target, &callback) == GF_STATUS_OK, "queue capacity");
    }
    require(abi1::dispatch_table().begin_invoke(target, &extra) == GF_STATUS_LIMIT_EXCEEDED, "overflow");
    require(abi1::objects_table().release(target) == GF_STATUS_OK, "last external reference");
    if (run) {
        std::uint64_t invoked{};
        require(abi1::dispatch_table().run_pending(&invoked) == GF_STATUS_OK &&
                invoked == abi1::maximum_posted_callbacks && life.probe.expired(), "full drain");
    }
    abi1::registry().end_domain(domain);
    require(!refused.invoked && !refused.released, "refused loan was taken");
    require(accepted.released == abi1::maximum_posted_callbacks &&
            accepted.invoked == (run ? abi1::maximum_posted_callbacks : 0U), "lost callback at capacity");
    require(life.probe.expired() && life.destroyed == 1 && abi1::registry().idle_at_module_end(),
            "queue retained a payload");
}

void overlay_boundary(bool revoke, bool focus) {
    std::array<Life, 3> lives{};
    Owner root = node(lives[0], 0);
    Owner anchor = node(lives[1], 1);
    Owner content = node(lives[2], 2);
    (*root).add_child(anchor);
    Window window(root, Size{80, 60});
    require(abi1::registry().enter_ui(entry, true) == GF_STATUS_OK, "overlay bind");
    const gf_object owner = abi1::registry().add_reference(anchor);
    const gf_object item = abi1::registry().add_reference(content);
    Calls events{};
    const gf_callback callback{sizeof(gf_callback), 0, Calls::invoke, Calls::release, &events};
    gf_anchored_overlay_options options{};
    options.struct_size = sizeof(options);
    options.events = &callback;
    if (focus) { options.flags = GF_ANCHORED_OVERLAY_TAKE_FOCUS; }
    if (revoke) { (*content).remove_anchor = anchor; }
    const gf_status opened = abi1::overlays_table().open_anchored(owner, item, &options);
    if (!revoke) {
        require(opened == GF_STATUS_OK, "ordinary overlay");
        static_cast<void>((*root).remove_child((*anchor).runtime_id()));
    }
    require(!(*anchor).attached(), "anchor still connected");
    require(abi1::objects_table().release(item) == GF_STATUS_OK, "overlay release");
    require(abi1::objects_table().release(owner) == GF_STATUS_OK, "anchor release");
    content.reset();
    std::fprintf(stderr, "overlay revoked during open=%d status=%d alive=%d released=%u\n",
                 revoke, static_cast<int>(opened), !lives[2].probe.expired(), events.released);
    require(lives[2].probe.expired(), "overlay content orphan");
    require(opened == (revoke ? GF_STATUS_INVALID_STATE : GF_STATUS_OK), "revoked overlay admitted");
    require(events.released == (revoke ? 0U : 1U), "callback ownership on open");
}

void focus_call(bool close) {
    Life parent{};
    Life child{};
    Owner root = node(parent, 0);
    Owner field = node(child, 1);
    (*field).focusable = true;
    (*root).add_child(field);
    Window window(root, Size{80, 60});
    HostSession session(window, HostCapabilities{});
    require(session.dispatch({1, 0, HostAttachEvent{{80, 60}, 1}}).accepted(), "focus window");
    if (close) { (*field).close_on_focus = &session; }
    require(abi1::registry().enter_ui(entry, true) == GF_STATUS_OK, "focus bind");
    const gf_object handle = abi1::registry().add_reference(field);
    std::uint32_t result = 99;
    const gf_status status = abi1::controls_table().focus(handle, &result);
    (*field).close_on_focus = nullptr;
    std::fprintf(stderr, "focus close=%d status=%d output=%u\n", close, static_cast<int>(status), result);
    require(status == (close ? GF_STATUS_INVALID_STATE : GF_STATUS_OK), "focus result");
    require(!close || (result == 99 && window.host_lifecycle_phase() == HostLifecyclePhase::close_authorized),
            "closed callback published a result");
    require(abi1::registry().release(handle, entry) == GF_STATUS_OK, "focus release");
}

void focus_attachment() {
    std::array<Life, 3> lives{};
    Owner root = node(lives[0], 0);
    Owner field = node(lives[1], 1);
    Owner part = node(lives[2], 2);
    (*root).add_child(field);
    (*field).add_child(part);
    const std::int64_t before = part.use_count();
    std::unique_ptr<Window> window = std::make_unique<Window>(root, Size{80, 60});
    const abi1::FocusAttachment original(*window, *field, *part);
    require(original.current(*field, *part), "initial focus attachment");
    static_cast<void>((*field).remove_child((*part).runtime_id()));
    (*field).add_child(part);
    require(!original.current(*field, *part), "same parent, new edit part attachment");
    const abi1::FocusAttachment fresh(*window, *field, *part);
    require(fresh.current(*field, *part), "fresh attachment");
    HostSession session(*window, HostCapabilities{});
    require(session.dispatch({1, 0, HostAttachEvent{{80, 60}, 1}}).accepted(), "attach");
    HostCloseRequest query{};
    query.query_only = true;
    require(session.dispatch({2, 0, query}).accepted() && fresh.current(*field, *part), "query");
    require(session.dispatch({3, 0, HostCloseRequest{}}).accepted() && !fresh.current(*field, *part), "close");
    window.reset();
    require(!fresh.current(*field, *part) && part.use_count() == before, "surviving controls");
    part.reset();
    field.reset();
    root.reset();
    require(lives[2].probe.expired(), "ABI check retained edit part");
}

double tree() {
    std::vector<Life> lives(4161);
    Owner root = node(lives[0], 0);
    unsigned id = 1;
    for (unsigned i = 0; i < 64; ++i) {
        Owner group = node(lives[id], id);
        ++id;
        for (unsigned j = 0; j < 64; ++j) {
            (*group).add_child(node(lives[id], id));
            ++id;
        }
        (*root).add_child(group);
    }
    std::unique_ptr<Window> window = std::make_unique<Window>(root, Size{80, 60});
    root.reset();
    const Stamp begin = Clock::now();
    window.reset();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    for (std::size_t i = 0; i < lives.size(); ++i) {
        Life& record = lives[i];
        if (!record.probe.expired() || record.destroyed != 1) {
            std::fprintf(stderr, "unexpected survivor proof.%zu at window release\n", i);
            std::abort();
        }
        record.probe.reset();
    }
    return ms;
}
}
int main() {
    std::printf("sizes Control=%zu root-record=%zu dispatcher=%zu Window=%zu\n",
                sizeof(Control), sizeof(detail::tracker::RootRecords), sizeof(detail::DispatcherState), sizeof(Window));
    survivors();
    stopping_subscription();
    registry_boundaries();
    focus_call(false);
    focus_call(true);
    focus_attachment();
    stopped_domain();
    overlay_boundary(false, false);
    overlay_boundary(true, false);
    overlay_boundary(true, true);
    const unsigned checked = schedules("");
    require(checked == 138, "reclamation coverage");
    std::printf("reclamation schedules %u\n", checked);
    full_queue(true);
    full_queue(false);
    std::array<double, 5> times{};
    for (double& ms : times) { ms = tree(); }
    std::sort(times.begin(), times.end());
    std::printf("4161 release ms %.3f %.3f %.3f %.3f %.3f\n", times[0], times[1], times[2], times[3], times[4]);
}
