// The routed calls' handler (hosted_automation_hook.hpp).
#include "hosted_automation_hook.hpp"

#include "hosted_wire_codec.hpp"

#include "gui_forms/detail/process_static.hpp"

#include <stxlib/threads.hpp>

#include <type_traits>

namespace gui_forms::detail {

namespace {

// The handler and its context, guarded by `mutex`, which a call holds only
// to read them: the removal never waits on a call, since the installer
// removes it on the UI thread a running call may be waiting for. The
// installer outlives a call in flight its own way (AutomationRun waits for
// the calls it drives before it ends).
struct HostedAutomationSlot final {
    stxlib::Mutex mutex{};
    HostedAutomationHandler handler{};
    void* context{};
};

// Built once and never destroyed: a call still running at exit finds it.
using HeldSlot = ProcessStatic<HostedAutomationSlot>;
static_assert(std::is_trivially_destructible_v<HeldSlot>);

HostedAutomationSlot& slot() noexcept {
    static const HeldSlot instance{};
    return instance.get();
}

} // namespace

void install_hosted_automation(HostedAutomationHandler handler, void* context) noexcept {
    HostedAutomationSlot& installed = slot();
    const stxlib::ScopedLock lock(installed.mutex);
    installed.handler = handler;
    installed.context = context;
}

void run_hosted_automation(const HostedAutomationCallRecord& call, HostedAutomationReplyRecord& reply) {
    HostedAutomationSlot& installed = slot();
    HostedAutomationHandler handler{};
    void* context{};
    {
        const stxlib::ScopedLock lock(installed.mutex);
        handler = installed.handler;
        context = installed.context;
    }
    reply.call = call.call;
    if (handler == nullptr) {
        reply.succeeded = false;
        reply.error = hosted_wire::model_tool_error_unknown_tool;
        reply.message = "this document's program serves no automation";
        return;
    }
    (*handler)(context, call, reply);
    reply.call = call.call;
}

} // namespace gui_forms::detail
