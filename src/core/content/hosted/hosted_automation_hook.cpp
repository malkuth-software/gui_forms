// The routed calls' handler (hosted_automation_hook.hpp).
#include "hosted_automation_hook.hpp"

#include "gui_forms/automation/tools/model_tools.hpp"

#include <stxlib/threads.hpp>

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

HostedAutomationSlot& slot() noexcept {
    static HostedAutomationSlot instance{};
    return instance;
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
        reply.error = static_cast<std::uint32_t>(ModelToolError::unknown_tool);
        reply.message = "this document's program serves no automation";
        return;
    }
    (*handler)(context, call, reply);
    reply.call = call.call;
}

} // namespace gui_forms::detail
