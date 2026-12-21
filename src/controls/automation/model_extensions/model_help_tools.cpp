#include "model_help_tools.hpp"

#include "../core/automation_internal.hpp"

#include "gui_forms/controls/help_book_system.hpp"
#include "gui_forms/help/help_index/help_index.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms::automation {

namespace {

constexpr std::string_view open_name = "helpbook_open";
constexpr std::string_view show_name = "helpbook_show";
constexpr std::string_view search_name = "helpbook_search";
// The most hits a search reply gives per group.
constexpr double maximum_search_limit = 50.0;

struct Arguments final {
    detail::JsonValue object{};
    std::string error{};
};

[[nodiscard]] bool read(const ModelToolCall& call, Arguments& arguments) {
    const std::string_view json(call.arguments_json, call.arguments_bytes);
    const bool read = detail::read_arguments(json, arguments.object, arguments.error);
    return read;
}

[[nodiscard]] std::string text_or_empty(const Arguments& arguments, std::string_view name) {
    const std::optional<std::string> text = detail::text_member(arguments.object, name);
    std::string value = text ? *text : std::string();
    return value;
}

[[nodiscard]] ToolReply bad_arguments(std::string message) {
    return ToolReply::failure(ToolError::invalid_arguments, std::move(message));
}

// A row reply: "ok <tool>" and the rows after it, or "error <message>".
[[nodiscard]] ToolReply rows_ok(std::string_view tool, std::string rows) {
    std::string text = "ok\t";
    text.append(tool);
    text.push_back('\n');
    text += rows;
    return ToolReply::success(std::move(text));
}

[[nodiscard]] ToolReply rows_error(std::string message) {
    std::string text = "error\t" + message + "\n";
    return ToolReply::success(std::move(text));
}

// `text` with every control byte a space, so a stable ID or a title cannot
// begin a row of the reply.
[[nodiscard]] std::string field(std::string_view text) {
    std::string clean(text);
    for (char& c : clean) {
        if (static_cast<unsigned char>(c) < 0x20U || c == 0x7F) {
            c = ' ';
        }
    }
    return clean;
}

ToolReply open_tool(void* context, const ModelToolCall& call) {
    HelpBookSystem& system = *static_cast<HelpBookSystem*>(context);
    Arguments arguments{};
    if (!read(call, arguments)) {
        return bad_arguments(arguments.error);
    }
    const std::string id = text_or_empty(arguments, "id");
    if (id.empty()) {
        return bad_arguments("helpbook_open needs id, a page's stable ID");
    }
    const std::string presentation = text_or_empty(arguments, "presentation");
    if (presentation == "docked") {
        if (!system.set_presentation(HelpViewerPresentation::docked)) {
            return rows_error("no docked help in this program");
        }
    } else if (presentation == "window") {
        static_cast<void>(system.set_presentation(HelpViewerPresentation::window));
    } else if (!presentation.empty()) {
        return bad_arguments("presentation is window or docked");
    }
    const bool shown = system.show(id, text_or_empty(arguments, "anchor"));
    if (!shown) {
        return rows_error("no page " + field(id));
    }
    return rows_ok(open_name, "page\t" + field(id) + "\n");
}

ToolReply show_tool(void* context, const ModelToolCall& call) {
    HelpBookSystem& system = *static_cast<HelpBookSystem*>(context);
    Arguments arguments{};
    if (!read(call, arguments)) {
        return bad_arguments(arguments.error);
    }
    const std::string id = text_or_empty(arguments, "id");
    if (id.empty()) {
        return bad_arguments("helpbook_show needs id, a control's stable ID");
    }
    const HelpShowResult result = system.show_control(id);
    if (!result.found) {
        return rows_error("no control " + field(id));
    }
    std::string rows = "control\t" + field(result.stable_id) + "\t" + field(result.title) + "\n";
    rows += "where\t" + field(result.where) + "\n";
    rows += "window\t" + field(result.window_id) + "\n";
    return rows_ok(show_name, std::move(rows));
}

ToolReply search_tool(void* context, const ModelToolCall& call) {
    HelpBookSystem& system = *static_cast<HelpBookSystem*>(context);
    Arguments arguments{};
    if (!read(call, arguments)) {
        return bad_arguments(arguments.error);
    }
    HelpSearchRequest request{};
    request.query = text_or_empty(arguments, "query");
    request.scope = text_or_empty(arguments, "scope");
    request.group = text_or_empty(arguments, "group");
    request.cursor = text_or_empty(arguments, "cursor");
    const std::optional<double> limit = detail::number_member(arguments.object, "limit");
    if (limit.has_value()) {
        if (!std::isfinite(*limit) || *limit < 1.0 || *limit > maximum_search_limit || std::floor(*limit) != *limit) {
            return bad_arguments("limit is a whole number from 1 to 50");
        }
        request.limit = static_cast<std::size_t>(*limit);
    }
    const std::shared_ptr<const HelpBookSection> section = system.section();
    if (!section || !(*section).index) {
        return rows_error("no help book in this program");
    }
    const HelpReply reply = (*(*section).index).search(request);
    return ToolReply::success(help_reply_text(reply));
}

// Calls a handler written against a ToolReply and gives its reply through
// the public ModelToolReply (as the forms tools do).
template <ToolReply (*Body)(void* context, const ModelToolCall& call)>
void reply_tool(void* context, const ModelToolCall& call, ModelToolReply& reply) {
    const ToolReply made = Body(context, call);
    const ToolFailure* const failure = made.failure_value();
    if (failure != nullptr) {
        reply.fail((*failure).error, (*failure).message.c_str(), (*failure).hint.c_str());
        static_cast<void>(reply.text((*failure).text.data(), (*failure).text.size()));
        return;
    }
    const ToolSuccess* const success = made.success_value();
    if (success == nullptr) {
        return;
    }
    static_cast<void>(reply.text((*success).text.data(), (*success).text.size()));
}

[[nodiscard]] ToolSpec spec_of(std::string_view name, std::string title, std::string description,
                               std::string schema, ToolAccess access) {
    ToolSpec spec{};
    spec.name = std::string(name);
    spec.title = std::move(title);
    spec.description = std::move(description);
    spec.input_schema = std::move(schema);
    spec.access = access;
    spec.destructive = false;
    // The help system lives on the UI thread.
    spec.thread = ToolThread::ui;
    spec.settles = access == ToolAccess::acting;
    return spec;
}

[[nodiscard]] std::size_t add(ToolRegistry& tools, ToolSpec spec, ToolHandler handler, HelpBookSystem& system) {
    const bool added = tools.add(std::move(spec), handler, &system) == ToolRegistration::added;
    return added ? 1U : 0U;
}

} // namespace

bool model_help_tool(std::string_view name) noexcept {
    return name == open_name || name == show_name || name == search_name;
}

std::size_t register_model_help_tools(ToolRegistry& tools, HelpBookSystem& system) {
    std::size_t added = 0U;
    added += add(tools,
                 spec_of(open_name, "Open help at a page",
                         "Opens the program's help for the user at the page `id` (a record's stable ID; `anchor` a "
                         "heading or a control on it), in the language in force; `presentation` window or docked. "
                         "It shows the user a page: read help yourself from the skill's task files.",
                         R"({"type":"object","properties":{"id":{"type":"string"},"anchor":{"type":"string"},)"
                         R"("presentation":{"type":"string","enum":["window","docked"]}},"required":["id"],)"
                         R"("additionalProperties":false})",
                         ToolAccess::acting),
                 &reply_tool<&open_tool>, system);
    added += add(tools,
                 spec_of(show_name, "Show the user a control",
                         "Show me, for the user: reveals the control `id` (selects the tab it is on) and rings it "
                         "until the user's next input; it never invokes it. The reply says where it is.",
                         R"({"type":"object","properties":{"id":{"type":"string"}},"required":["id"],)"
                         R"("additionalProperties":false})",
                         ToolAccess::acting),
                 &reply_tool<&show_tool>, system);
    added += add(tools,
                 spec_of(search_name, "Search the help",
                         "Searches the program's help as its Search tab does, with the same engine and results: "
                         "groups (address, name, name-begins, name-near, title, phrase, paragraph, section, "
                         "phrasing) in order, each hit with its place and why. `scope` an address to search under, "
                         "`group` one group to page through with `cursor`, `limit` hits per group (1 to 50).",
                         R"({"type":"object","properties":{"query":{"type":"string"},"scope":{"type":"string"},)"
                         R"("group":{"type":"string"},"cursor":{"type":"string"},)"
                         R"("limit":{"type":"integer","minimum":1,"maximum":50}},"required":["query"],)"
                         R"("additionalProperties":false})",
                         ToolAccess::read_only),
                 &reply_tool<&search_tool>, system);
    return added;
}

HelpBookSystem* model_help_system(const ToolRegistry& tools) {
    ToolEntry entry{};
    if (!tools.find(open_name, entry) || entry.context == nullptr) {
        return nullptr;
    }
    return static_cast<HelpBookSystem*>(entry.context);
}

void withdraw_model_help_tools(ToolRegistry& tools, const HelpBookSystem& system) {
    // Matched in place: nothing is copied, so the system's destructor can
    // withdraw them.
    for (const std::string_view name : {open_name, show_name, search_name}) {
        static_cast<void>(tools.remove_with_context(name, static_cast<const void*>(&system)));
    }
}

} // namespace gui_forms::automation
