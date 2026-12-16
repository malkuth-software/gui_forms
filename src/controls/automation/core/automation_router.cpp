// The router in the frame (automation_router.hpp).
#include "automation_router.hpp"

#include "../../../core/json/json_reader/json_reader.hpp"
#include "../control/automation_control.hpp"
#include "gui_forms/automation/paths/frame_paths.hpp"
#include "gui_forms/controls/hosted_document.hpp"
#include "gui_forms/window.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::automation::detail {

namespace {

// The members a path may be in.
constexpr std::array<std::string_view, 4U> routing_members{"window", "target", "dialog", "document"};

// A routing member that named a document, and what lies below it.
struct RoutedMember final {
    std::size_t member{};
    std::size_t document{no_path_match};
    std::string rest{};
};

bool routing_member(std::string_view name) noexcept {
    for (const std::string_view member : routing_members) {
        if (member == name) {
            return true;
        }
    }
    return false;
}

// The arguments for the document: every member but the routing members
// that named it, then those members with the path below
// the document (left out when empty).
std::string document_arguments(const JsonValue& arguments, const std::vector<RoutedMember>& routed) {
    std::string text = "{";
    bool first = true;
    for (std::size_t index = 0U; index < arguments.names.size(); ++index) {
        const std::string& name = arguments.names[index];
        bool skipped = false;
        for (const RoutedMember& member : routed) {
            skipped = skipped || member.member == index;
        }
        if (skipped) {
            continue;
        }
        if (!first) {
            text += ',';
        }
        first = false;
        append_json_string(name, text);
        text += ':';
        append_json(arguments.items[index], text);
    }
    for (const RoutedMember& member : routed) {
        if (member.rest.empty()) {
            continue;
        }
        if (!first) {
            text += ',';
        }
        first = false;
        append_json_string(arguments.names[member.member], text);
        text += ':';
        append_json_string(member.rest, text);
    }
    text += '}';
    return text;
}

// The reply the program sent, as the frame's reply; its first line names
// the document, since the program's IDs are its own (a path to one is the
// document's name, its window and the ID).
ToolReply frame_reply(const ForwardedCall& forwarded, HostedAutomationReplyRecord& record) {
    const std::string heading = "document " + forwarded.name + ":\n";
    if (record.succeeded) {
        ToolSuccess success{};
        success.text = heading + record.text;
        success.structured_json = std::move(record.structured_json);
        for (HostedReplyImage& image : record.images) {
            success.images.push_back(ToolImage{std::move(image.mime_type), std::move(image.bytes)});
        }
        ToolReply reply = ToolReply::success(std::move(success));
        return reply;
    }
    // The decoder kept the error within ModelToolError.
    const ToolError error = static_cast<ToolError>(record.error);
    ToolReply reply = ToolReply::failure(error, forwarded.name + ": " + record.message, record.hint);
    ToolFailure& failure = *reply.failure_value();
    failure.detail_json = std::move(record.detail_json);
    failure.text = std::move(record.text);
    return reply;
}

} // namespace

void take_generation(AutomationCore::RunningCall& call) {
    JsonValue& arguments = call.arguments;
    if (arguments.kind != JsonKind::object) {
        return;
    }
    for (std::size_t index = 0U; index < arguments.names.size(); ++index) {
        if (arguments.names[index] != "generation") {
            continue;
        }
        double value = 0.0;
        // A generation that is not a number is kept and refused by the
        // tool's schema check.
        if (!number_value(arguments.items[index], value)) {
            return;
        }
        call.forwarded.generation = value;
        // index: index < names.size(), the loop's test; an object's names and items are parallel, one per member.
        arguments.names.erase(arguments.names.begin() + static_cast<std::ptrdiff_t>(index));
        // index: as the line above: items holds one entry per name.
        arguments.items.erase(arguments.items.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
}

RouteOutcome route_call(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now,
                        StepOutcome& outcome) {
    const std::vector<std::shared_ptr<HostedDocument>> documents = HostedDocument::running();
    if (documents.empty() || call.arguments.kind != JsonKind::object) {
        return RouteOutcome::frame;
    }
    std::vector<std::string> names{};
    for (const std::shared_ptr<HostedDocument>& document : documents) {
        names.push_back((*document).name());
    }
    std::vector<std::string> windows{};
    std::vector<Window*> frame_windows{};
    core.fill_windows(frame_windows);
    for (Window* const window : frame_windows) {
        windows.push_back(core.window_stable_id(*window));
    }
    std::vector<RoutedMember> routed{};
    for (std::size_t index = 0U; index < call.arguments.names.size(); ++index) {
        JsonValue& value = call.arguments.items[index];
        if (!routing_member(call.arguments.names[index]) || value.kind != JsonKind::string) {
            continue;
        }
        const FrameRoute route = resolve_frame_route(value.text, core.settings().frame_name, names, windows);
        if (route.kind == FrameRouteKind::ambiguous) {
            outcome = StepOutcome::finished(ToolReply::failure(
                ToolError::ambiguous, "the path " + value.text + " names more than one document or window",
                "documents and windows list the names; rename the document or the window"));
            return RouteOutcome::refused;
        }
        if (route.kind == FrameRouteKind::document) {
            routed.push_back(RoutedMember{index, route.document, route.rest});
        } else {
            // The frame's own: without the frame segment, if it had one.
            value.text = route.local;
        }
    }
    if (routed.empty()) {
        return RouteOutcome::frame;
    }
    const std::size_t chosen = routed.front().document;
    for (const RoutedMember& member : routed) {
        if (member.document != chosen) {
            outcome = StepOutcome::finished(ToolReply::failure(ToolError::invalid_arguments,
                                                               "one call addresses one document",
                                                               "call each document on its own"));
            return RouteOutcome::refused;
        }
    }
    // A session's presentation layer lives in the frame's core, which ends
    // it with the session; a document's process has no part in that
    // session's end, so a layer set there could outlive it. Refused, plainly.
    if (call.tool == "presentation") {
        outcome = StepOutcome::finished(ToolReply::failure(
            ToolError::unsupported_action,
            "presentation sets a frame window's overrides for this session; a document's process is not reached",
            "presentation reaches the frame's own windows; a document keeps the settings its program has"));
        return RouteOutcome::refused;
    }
    HostedDocument& document = *documents[chosen];
    const std::optional<double>& generation = call.forwarded.generation;
    // A generation below zero or past the count is not the current one.
    const bool current = !generation.has_value() ||
                         (*generation >= 0.0 && *generation < 1.0e19 &&
                          static_cast<std::uint64_t>(*generation) == document.generation());
    if (!current) {
        outcome = StepOutcome::finished(ToolReply::failure(
            ToolError::stale_identity,
            document.name() + " restarted: it is at generation " + std::to_string(document.generation()),
            "take a new snapshot of it; its earlier IDs may name other things"));
        return RouteOutcome::refused;
    }
    const ContentSurfaceStatus status = document.status();
    if (status == ContentSurfaceStatus::failed || status == ContentSurfaceStatus::ended ||
        status == ContentSurfaceStatus::abandoned || status == ContentSurfaceStatus::terminating) {
        outcome = StepOutcome::finished(ToolReply::failure(
            ToolError::window_gone, document.name() + " is not running: " + std::string(document.failure()),
            "documents shows its state; it can be reopened"));
        return RouteOutcome::refused;
    }
    HostedAutomationCallRecord record{};
    record.model_cause = true;
    record.tool = call.tool;
    record.path = routed.front().rest;
    record.arguments_json = document_arguments(call.arguments, routed);
    call.phase = CallPhase::forwarded;
    call.forwarded.document = documents[chosen];
    call.forwarded.link = document.link();
    call.forwarded.name = document.name();
    call.forwarded.pending = std::move(record);
    call.forwarded.ticket = core.take_route_ticket();
    // The client calling now: a call waiting for its turn is sent during
    // another client's call, and its record names its own client.
    call.forwarded.client = client_label(core.control().client());
    call.forwarded.parks = call.tool == "wait";
    // Sent now, or once the calls routed before it are answered.
    outcome = forwarded_step(core, call, now);
    return RouteOutcome::forwarded;
}

namespace {

// Ends a forwarded call: it no longer holds its place in the order.
StepOutcome finish_forwarded(ForwardedCall& forwarded, ToolReply reply) {
    forwarded.ticket = 0U;
    forwarded.call = 0U;
    return StepOutcome::finished(std::move(reply));
}

// Records a routed call as sent, by `client`, the client that called it
// (taken when it was routed, not when its turn came).
void note_sent(AutomationCore& core, const std::string& client, const std::string& name, std::uint64_t generation,
               const std::string& tool) {
    AutomationCore::RoutedEntry entry{};
    entry.client = client;
    entry.document = name;
    entry.generation = generation;
    entry.tool = tool;
    core.note_routed(std::move(entry));
}

// Records a parked wait's resolution, as the client that sent it.
void note_resolved(AutomationCore& core, const ForwardedCall& forwarded, std::uint64_t generation,
                   const std::string& tool) {
    AutomationCore::RoutedEntry entry{};
    entry.client = forwarded.client;
    entry.document = forwarded.name;
    entry.generation = generation;
    entry.tool = tool;
    entry.completion = true;
    core.note_routed(std::move(entry));
}

// Sends a single routed call, at its turn.
bool send_single(AutomationCore& core, ForwardedCall& forwarded, StepOutcome& outcome) {
    const std::shared_ptr<HostedDocument> document = forwarded.document.lock();
    if (!document || !forwarded.link.connected()) {
        outcome = finish_forwarded(
            forwarded, ToolReply::failure(ToolError::window_gone,
                                          forwarded.name + " stopped before the call was sent; it did not act",
                                          "documents shows its state; it can be reopened"));
        return false;
    }
    const std::string tool = forwarded.pending.tool;
    const std::uint64_t number = forwarded.link.send_automation_call(std::move(forwarded.pending));
    if (number == 0U) {
        outcome = finish_forwarded(
            forwarded, ToolReply::failure(ToolError::window_gone, forwarded.name + " could not take the call",
                                          "it is starting or ending; documents shows its state"));
        return false;
    }
    forwarded.call = number;
    forwarded.sent = true;
    note_sent(core, forwarded.client, forwarded.name, (*document).generation(), tool);
    return true;
}

// Sends the dialogs call to every part, at its turn; a part that cannot
// take it is done, unread.
void send_parts(AutomationCore& core, ForwardedCall& forwarded) {
    for (ForwardedPart& part : forwarded.parts) {
        const std::shared_ptr<HostedDocument> document = part.document.lock();
        if (!document || !part.link.connected()) {
            part.done = true;
            continue;
        }
        HostedAutomationCallRecord record{};
        record.model_cause = true;
        record.tool = "dialogs";
        record.arguments_json = "{}";
        part.call = part.link.send_automation_call(std::move(record));
        if (part.call == 0U) {
            part.done = true;
            continue;
        }
        note_sent(core, forwarded.client, part.name, (*document).generation(), "dialogs");
    }
    forwarded.sent = true;
}

// A document's dialog, with its ID and window as paths through the
// document and the document named.
void append_document_dialog(const JsonValue& dialog, const std::string& name, std::string& json) {
    json += '{';
    for (std::size_t index = 0U; index < dialog.names.size(); ++index) {
        const std::string& member = dialog.names[index];
        const JsonValue& value = dialog.items[index];
        append_json_string(member, json);
        json += ':';
        if ((member == "id" || member == "window") && value.kind == JsonKind::string) {
            append_json_string(name + "." + value.text, json);
        } else {
            append_json(value, json);
        }
        json += ',';
    }
    json += "\"document\":";
    append_json_string(name, json);
    json += '}';
}

// The frame's list, then each document's, in the documents' order; the
// documents that did not answer are named under `unread`.
ToolReply merged_dialogs(const ForwardedCall& forwarded) {
    std::string json = "{\"dialogs\":[";
    bool first = true;
    const gui_forms::detail::JsonReadResult own = gui_forms::detail::read_json(forwarded.own_json);
    const JsonValue* const own_list = own ? own.root.find("dialogs") : nullptr;
    if (own_list != nullptr && (*own_list).kind == JsonKind::array) {
        for (const JsonValue& dialog : (*own_list).items) {
            if (!first) {
                json += ',';
            }
            first = false;
            append_json(dialog, json);
        }
    }
    std::vector<std::string> unread{};
    for (const ForwardedPart& part : forwarded.parts) {
        const gui_forms::detail::JsonReadResult read =
            part.succeeded ? gui_forms::detail::read_json(part.text) : gui_forms::detail::JsonReadResult{};
        const JsonValue* const list = part.succeeded && read ? read.root.find("dialogs") : nullptr;
        if (list == nullptr || (*list).kind != JsonKind::array) {
            unread.push_back(part.name);
            continue;
        }
        for (const JsonValue& dialog : (*list).items) {
            if (dialog.kind != JsonKind::object) {
                continue;
            }
            if (!first) {
                json += ',';
            }
            first = false;
            append_document_dialog(dialog, part.name, json);
        }
    }
    json += ']';
    if (!unread.empty()) {
        json += ",\"unread\":[";
        for (std::size_t index = 0U; index < unread.size(); ++index) {
            if (index != 0U) {
                json += ',';
            }
            append_json_string(unread[index], json);
        }
        json += ']';
    }
    json += '}';
    ToolReply reply = ToolReply::success(std::move(json));
    return reply;
}

StepOutcome gather_step(AutomationCore& core, ForwardedCall& forwarded, FrameTime now) {
    bool all = true;
    for (ForwardedPart& part : forwarded.parts) {
        if (part.done) {
            continue;
        }
        HostedAutomationReplyRecord record{};
        if (part.link.take_automation_reply(part.call, record)) {
            part.done = true;
            part.call = 0U;
            part.succeeded = record.succeeded;
            part.text = std::move(record.text);
            continue;
        }
        const std::shared_ptr<HostedDocument> document = part.document.lock();
        if (!document || !part.link.connected()) {
            part.done = true;
            part.call = 0U;
            continue;
        }
        all = false;
    }
    if (!all) {
        return StepOutcome::resume_at(now + core.settings().poll_interval);
    }
    return finish_forwarded(forwarded, merged_dialogs(forwarded));
}

} // namespace

StepOutcome gather_dialogs(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now, StepOutcome own) {
    const ToolReply* const reply = own.reply();
    const ToolSuccess* const success = reply != nullptr ? (*reply).success_value() : nullptr;
    if (success == nullptr) {
        return own;
    }
    ForwardedCall& forwarded = call.forwarded;
    for (const std::shared_ptr<HostedDocument>& document : HostedDocument::running()) {
        const ContentSurfaceStatus status = (*document).status();
        if (status != ContentSurfaceStatus::live && status != ContentSurfaceStatus::stale) {
            continue;
        }
        ForwardedPart part{};
        part.document = document;
        part.link = (*document).link();
        part.name = (*document).name();
        forwarded.parts.push_back(std::move(part));
    }
    if (forwarded.parts.empty()) {
        return own;
    }
    forwarded.gathering = true;
    forwarded.own_json = (*success).text;
    forwarded.ticket = core.take_route_ticket();
    forwarded.client = client_label(core.control().client());
    call.phase = CallPhase::forwarded;
    return forwarded_step(core, call, now);
}

StepOutcome forwarded_step(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now) {
    ForwardedCall& forwarded = call.forwarded;
    if (!forwarded.sent) {
        // One order across the documents: its turn comes when the calls
        // routed before it are answered.
        if (core.routed_ahead(forwarded.ticket)) {
            return StepOutcome::resume_at(now + core.settings().poll_interval);
        }
        if (forwarded.gathering) {
            send_parts(core, forwarded);
        } else {
            StepOutcome refused = StepOutcome::resume_at(now);
            if (!send_single(core, forwarded, refused)) {
                return refused;
            }
        }
    }
    if (forwarded.gathering) {
        return gather_step(core, forwarded, now);
    }
    HostedAutomationReplyRecord record{};
    const std::shared_ptr<HostedDocument> document = forwarded.document.lock();
    if (forwarded.link.take_automation_reply(forwarded.call, record)) {
        if (forwarded.parks) {
            // A parked wait's resolution, recorded as it comes.
            note_resolved(core, forwarded, document ? (*document).generation() : 0U, call.tool);
        }
        return finish_forwarded(forwarded, frame_reply(forwarded, record));
    }
    if (!document || !forwarded.link.connected()) {
        if (forwarded.parks) {
            note_resolved(core, forwarded, document ? (*document).generation() : 0U, call.tool);
        }
        // The program ended with the call in it: whether it acted is not
        // known (the study's document_failed).
        return finish_forwarded(
            forwarded,
            ToolReply::failure(ToolError::window_gone,
                               forwarded.name + " stopped during the call; whether it acted is not known",
                               "documents shows its state; take a new snapshot after it is reopened"));
    }
    // A hung program keeps the call until the model cancels it.
    return StepOutcome::resume_at(now + core.settings().poll_interval);
}

void forget_forwarded(AutomationCore::RunningCall& call) noexcept {
    if (call.phase != CallPhase::forwarded) {
        return;
    }
    ForwardedCall& forwarded = call.forwarded;
    forwarded.ticket = 0U;
    if (forwarded.call != 0U) {
        forwarded.link.forget_automation_call(forwarded.call);
        forwarded.call = 0U;
    }
    for (ForwardedPart& part : forwarded.parts) {
        if (part.call != 0U) {
            part.link.forget_automation_call(part.call);
            part.call = 0U;
        }
    }
}

void append_document_lines(std::string& text) {
    const std::vector<std::shared_ptr<HostedDocument>> documents = HostedDocument::running();
    for (const std::shared_ptr<HostedDocument>& document : documents) {
        const HostedDocument& shown = *document;
        text += "document [" + shown.name() + "]";
        if (!shown.title().empty()) {
            text += " \"" + shown.title() + "\"";
        }
        text += ": its windows are " + shown.name() + ".<window> (windows on it: snapshot window=" + shown.name() +
                "); documents lists every document\n";
    }
}

} // namespace gui_forms::automation::detail
