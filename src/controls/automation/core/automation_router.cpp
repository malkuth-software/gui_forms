// The router in the frame (automation_router.hpp).
#include "automation_router.hpp"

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
        arguments.names.erase(arguments.names.begin() + static_cast<std::ptrdiff_t>(index));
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
            ToolError::window_gone, document.name() + " is not running: " + document.failure(),
            "documents shows its state; it can be reopened"));
        return RouteOutcome::refused;
    }
    HostedAutomationCallRecord record{};
    record.model_cause = true;
    record.tool = call.tool;
    record.path = routed.front().rest;
    record.arguments_json = document_arguments(call.arguments, routed);
    HostedProgramLink link = document.link();
    const std::uint64_t number = link.send_automation_call(std::move(record));
    if (number == 0U) {
        outcome = StepOutcome::finished(ToolReply::failure(ToolError::window_gone,
                                                           document.name() + " could not take the call",
                                                           "it is starting or ending; documents shows its state"));
        return RouteOutcome::refused;
    }
    call.phase = CallPhase::forwarded;
    call.forwarded.document = documents[chosen];
    call.forwarded.link = std::move(link);
    call.forwarded.call = number;
    call.forwarded.name = document.name();
    outcome = StepOutcome::resume_at(now + core.settings().poll_interval);
    return RouteOutcome::forwarded;
}

StepOutcome forwarded_step(AutomationCore& core, AutomationCore::RunningCall& call, FrameTime now) {
    ForwardedCall& forwarded = call.forwarded;
    HostedAutomationReplyRecord record{};
    if (forwarded.link.take_automation_reply(forwarded.call, record)) {
        forwarded.call = 0U;
        return StepOutcome::finished(frame_reply(forwarded, record));
    }
    const std::shared_ptr<HostedDocument> document = forwarded.document.lock();
    if (!document || !forwarded.link.connected()) {
        forwarded.call = 0U;
        // The program ended with the call in it: whether it acted is not
        // known (the study's document_failed).
        return StepOutcome::finished(ToolReply::failure(
            ToolError::window_gone, forwarded.name + " stopped during the call; whether it acted is not known",
            "documents shows its state; take a new snapshot after it is reopened"));
    }
    // A hung program keeps the call until the model cancels it.
    return StepOutcome::resume_at(now + core.settings().poll_interval);
}

void forget_forwarded(AutomationCore::RunningCall& call) noexcept {
    if (call.phase != CallPhase::forwarded || call.forwarded.call == 0U) {
        return;
    }
    call.forwarded.link.forget_automation_call(call.forwarded.call);
    call.forwarded.call = 0U;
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
