#pragma once

// The router in the frame (docs/user/frame-programs.md, stage 3): a call
// whose dotted path names one of the frame's documents (HostedDocument)
// goes to that document's program over its hosted channel, and its reply
// comes back as the call's. The frame keeps every decision: control,
// consent and the call order are the frame's, taken before a call is
// routed (one chained sequence across documents, F11 (a)); the program
// acts as the frame's model (AI-led, no door of its own).
//
// The routing members are `window`, `target`, `dialog` and `document` (a
// kind tool's, F5): each is resolved by resolve_frame_route over the
// running documents' names and the frame's windows. A member that names a
// document is replaced by the path below the document (left out when
// empty); one that names the frame loses the frame segment (F4). A call
// naming two documents, or a path two names resolve, is refused; a call
// naming a document's `generation` other than its current one is refused
// as restarted.
//
// Routed calls are sent in one order across the documents (F11 (a)): each
// waits its turn behind the calls routed before it, so the documents see
// the frame's order and the frame's record (AutomationCore::routed_record)
// is that order, each entry naming the client that called. The order is
// the effects', not the blocking's: a `wait` takes its place when it is
// sent, then parks, and holds no later call; its resolution is recorded
// when it comes. Writes keep one total order across the documents; reads
// go in order and never queue behind a parked wait.
//
// The dialogs tool lists the frame's dialogs and every running document's,
// a document's by dotted path (`doc2.<id>`, its window `doc2.<window>`), so
// a model sees one program and every dialog open in it; dialog_answer
// with such a path goes to the document.
//
// Thread: the frame's UI thread (the core's).

#include "automation_calls.hpp"

namespace gui_forms::automation::detail {

enum class RouteOutcome : std::uint8_t {
    // The frame's own call: nothing changed but the frame segment.
    frame,
    // Sent: the call is `forwarded`, resumed to read its reply.
    forwarded,
    // Refused: `outcome` holds the reply.
    refused,
};

// Takes the router's own `generation` member off the call's arguments
// (before its tool's schema is checked), keeping it for route_call.
void take_generation(AutomationCore::RunningCall& call);

// Routes `call` when its path names a document.
[[nodiscard]] RouteOutcome route_call(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now,
                                      StepOutcome& outcome);

// A forwarded call's next step: its reply, the document's failure, or a
// later look.
[[nodiscard]] StepOutcome forwarded_step(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now);

// The dialogs tool: the frame's own list (`own`, finished), merged with
// every running document's once they replied.
[[nodiscard]] StepOutcome gather_dialogs(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now,
                                         StepOutcome own);

// A cancelled call's forwarded part: its reply, if it comes, is dropped.
void forget_forwarded(AutomationCore::RunningCall& call) noexcept;

// The windows tool's lines for the documents: one per running document,
// with how to address it.
void append_document_lines(std::string& text);

} // namespace gui_forms::automation::detail
