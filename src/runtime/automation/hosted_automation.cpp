// A frame's routed calls in a program that runs as one of its documents
// (AutomationRun::hosted_call, hosted_automation_hook.hpp).
#include "automation_run_internal.hpp"
#include "../../controls/automation/core/automation_internal.hpp"
#include "../../core/content/hosted/hosted_automation_hook.hpp"

#include "gui_forms/automation/paths/frame_paths.hpp"

#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::automation {

namespace {

// The joined windows' stable IDs, on the UI thread.
struct WindowIdsWork final {
    AutomationCore* core{};
    std::vector<std::string>* ids{};
    void operator()() const {
        std::vector<Window*> windows{};
        (*core).fill_windows(windows);
        for (Window* const window : windows) {
            (*ids).push_back((*core).window_stable_id(*window));
        }
    }
};

// `schema` (a tool's arguments, one object; empty takes any) with the
// required `document` the frame's copy of the tool takes (F5: a kind's
// tools are registered once in the frame, naming the document per call).
std::string with_document(const std::string& schema) {
    detail::JsonValue object{};
    std::string error{};
    const bool read = !schema.empty() && detail::read_arguments(schema, object, error);
    std::string text = "{\"type\":\"object\",\"properties\":{\"document\":{\"type\":\"string\",\"description\":"
                       "\"the document, as documents lists it (its dotted path)\"}";
    const detail::JsonValue* const properties = read ? object.find("properties") : nullptr;
    if (properties != nullptr && (*properties).kind == detail::JsonKind::object) {
        for (std::size_t index = 0U; index < (*properties).names.size(); ++index) {
            if ((*properties).names[index] == "document") {
                continue;
            }
            text += ',';
            detail::append_json_string((*properties).names[index], text);
            text += ':';
            detail::append_json((*properties).items[index], text);
        }
    }
    text += "},\"required\":[\"document\"";
    const detail::JsonValue* const required = read ? object.find("required") : nullptr;
    if (required != nullptr && (*required).kind == detail::JsonKind::array) {
        for (const detail::JsonValue& name : (*required).items) {
            if (name.kind == detail::JsonKind::string && name.text != "document") {
                text += ',';
                detail::append_json_string(name.text, text);
            }
        }
    }
    text += ']';
    if (read) {
        for (std::size_t index = 0U; index < object.names.size(); ++index) {
            const std::string& name = object.names[index];
            if (name == "type" || name == "properties" || name == "required") {
                continue;
            }
            text += ',';
            detail::append_json_string(name, text);
            text += ':';
            detail::append_json(object.items[index], text);
        }
    }
    text += '}';
    return text;
}

// The program's own tools (the registry's: not built-in, not commands), as
// the frame's tool-list call answers them, on the UI thread.
struct ToolSpecsWork final {
    AutomationCore* core{};
    std::string* json{};
    void operator()() const {
        std::vector<ToolSpec> specs{};
        (*core).fill_tool_specs(specs);
        std::string& text = *json;
        text = "{\"tools\":[";
        bool first = true;
        for (const ToolSpec& spec : specs) {
            ToolEntry entry{};
            if (!AutomationCore::tools().find(spec.name, entry)) {
                continue;
            }
            if (!first) {
                text += ',';
            }
            first = false;
            text += "{\"name\":";
            detail::append_json_string(spec.name, text);
            text += ",\"title\":";
            detail::append_json_string(spec.title, text);
            text += ",\"description\":";
            detail::append_json_string(spec.description, text);
            text += ",\"input_schema\":";
            detail::append_json_string(with_document(spec.input_schema), text);
            text += spec.access == ToolAccess::acting ? ",\"acting\":true" : ",\"acting\":false";
            text += spec.destructive ? ",\"destructive\":true" : ",\"destructive\":false";
            text += spec.settles ? ",\"settles\":true}" : ",\"settles\":false}";
        }
        text += "]}";
    }
};

// `arguments` with its window and target placed by the window step of the
// path grammar: a window member, or a target, that begins with one of
// `windows` (the longest) names that window, and the rest is the node.
// Unchanged when neither does (the call refuses or reads the default
// window as any call).
std::string place_window(const std::string& arguments, const std::vector<std::string>& windows) {
    detail::JsonValue object{};
    std::string error{};
    if (!detail::read_arguments(arguments, object, error)) {
        return arguments;
    }
    std::optional<std::string> window = detail::text_member(object, "window");
    std::optional<std::string> target = detail::text_member(object, "target");
    std::string matched{};
    std::string node{};
    if (window.has_value()) {
        if (split_window_path(*window, windows, matched, node) && !node.empty()) {
            window = matched;
            if (!target.has_value()) {
                target = node;
            }
        }
    } else if (target.has_value() && split_window_path(*target, windows, matched, node) && !node.empty()) {
        window = matched;
        target = node;
    }
    std::string text = "{";
    bool first = true;
    for (std::size_t index = 0U; index < object.names.size(); ++index) {
        const std::string& name = object.names[index];
        if (name == "window" || name == "target") {
            continue;
        }
        if (!first) {
            text += ',';
        }
        first = false;
        detail::append_json_string(name, text);
        text += ':';
        detail::append_json(object.items[index], text);
    }
    const std::pair<std::string_view, const std::optional<std::string>*> placed[] = {{"window", &window},
                                                                                    {"target", &target}};
    for (const std::pair<std::string_view, const std::optional<std::string>*>& member : placed) {
        if (!(*member.second).has_value()) {
            continue;
        }
        if (!first) {
            text += ',';
        }
        first = false;
        detail::append_json_string(member.first, text);
        text += ':';
        detail::append_json_string(*(*member.second), text);
    }
    text += '}';
    return text;
}

void reply_record(const ToolReply& reply, HostedAutomationReplyRecord& record) {
    if (const ToolSuccess* const success = reply.success_value()) {
        record.succeeded = true;
        record.text = (*success).text;
        record.structured_json = (*success).structured_json;
        for (const ToolImage& image : (*success).images) {
            if (record.images.size() == maximum_hosted_reply_images) {
                break;
            }
            record.images.push_back(HostedReplyImage{image.mime_type, image.bytes});
        }
        return;
    }
    const ToolFailure& failure = *reply.failure_value();
    record.succeeded = false;
    record.error = static_cast<std::uint32_t>(failure.error);
    record.message = failure.message;
    record.hint = failure.hint;
    record.detail_json = failure.detail_json;
    record.text = failure.text;
}

} // namespace

void AutomationRun::hosted_call(void* context, const HostedAutomationCallRecord& call,
                                HostedAutomationReplyRecord& reply) {
    AutomationRun& run = *static_cast<AutomationRun*>(context);
    const WindowDispatcher dispatcher = run.home_dispatcher();
    if (call.tool == gui_forms::detail::hosted_tool_specs_call) {
        std::string json{};
        if (!dispatcher.window_alive() ||
            dispatcher.invoke(ToolSpecsWork{&run.core_, &json}) != DispatchInvokeResult::completed) {
            reply_record(ToolReply::failure(ToolError::window_gone, "no window is open"), reply);
            return;
        }
        ToolSuccess listed{};
        listed.structured_json = std::move(json);
        listed.text = "the program's tools";
        reply_record(ToolReply::success(std::move(listed)), reply);
        return;
    }
    std::vector<std::string> windows{};
    if (dispatcher.window_alive()) {
        // A window that cannot be read leaves the path as it came.
        try {
            static_cast<void>(dispatcher.invoke(WindowIdsWork{&run.core_, &windows}));
        } catch (const std::exception&) {
            windows.clear();
        }
    }
    std::string arguments = place_window(call.arguments_json, windows);
    const ToolReply answered = run.drive(call.tool, std::move(arguments), nullptr);
    reply_record(answered, reply);
}

} // namespace gui_forms::automation
