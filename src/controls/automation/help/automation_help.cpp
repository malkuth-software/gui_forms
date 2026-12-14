#include "../../../core/collections/vector.hpp"
#include "automation_help.hpp"

#include "../../../core/failure/proven_calls.hpp"
#include "../../../core/json/json_reader/json_reader.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <stxlib/casts.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::automation {
namespace {

// docs/user/talk-to-a-program.md, embedded at build time
// (cmake/embed_text_file.cmake).
namespace talk_document {
#include "talk_to_a_program.inc"
} // namespace talk_document

// docs/user/index.md, the user guide's table of contents.
namespace guide_index {
#include "user_guide_index.inc"
} // namespace guide_index

// Where the user guide is published; a page `name` is at
// <published_guide><name>.html.
constexpr std::string_view published_guide = "https://gui-forms.readthedocs.io/en/latest/user/";

std::string_view embedded_text(const unsigned char* bytes, std::size_t size) noexcept {
    // The array ends with a zero the text does not include.
    const std::string_view text(stxlib::byte_view<const char>(bytes), size - 1U);
    return text;
}

std::string_view talk_text() noexcept {
    return embedded_text(talk_document::embedded_source_bytes, sizeof(talk_document::embedded_source_bytes));
}

std::string_view index_text() noexcept {
    return embedded_text(guide_index::embedded_source_bytes, sizeof(guide_index::embedded_source_bytes));
}

// A topic answered by one section of talk-to-a-program.md, by its heading.
struct SectionTopic final {
    std::string_view topic;
    std::string_view heading;
};

constexpr SectionTopic section_topics[] = {
    {"launch", "Launch"},
    {"socket", "Find the socket"},
    {"console", "The console"},
    {"folder", "The command folder"},
    {"json", "MCP"},
    {"stdio", "A client that wants a stdio server"},
    {"connections", "Connections"},
    {"control", "Control"},
    {"disconnect", "Disconnect"},
    {"help", "Help"},
};

std::string_view trimmed(std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    std::size_t first = 0U;
    while (first < text.size() && (text[first] == ' ' || text[first] == '\t' || text[first] == '\r')) {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && (text[last - 1U] == ' ' || text[last - 1U] == '\t' || text[last - 1U] == '\r')) {
        --last;
    }
    return text_slice(text, first, last - first);
}

std::string lowered(std::string_view text) {
    std::string result(text);
    for (char& character : result) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return result;
}

// A link's address as the help shows it: a page of the guide by its
// published address, anything else as written.
std::string link_address(std::string_view target) {
    const std::size_t hash = target.find('#');
    const std::string_view page = target.substr(0U, hash);
    const bool guide_page = page.size() > 3U && page.substr(page.size() - 3U) == ".md" &&
                            page.find('/') == std::string_view::npos;
    if (!guide_page) {
        return std::string(target);
    }
    std::string address(published_guide);
    address += page.substr(0U, page.size() - 3U);
    address += ".html";
    if (hash != std::string_view::npos) {
        address += target.substr(hash);
    }
    return address;
}

// One line of Markdown as plain text: a link [text](target) becomes
// "text <address>".
std::string plain_line(std::string_view line) {
    std::string result{};
    std::size_t index = 0U;
    while (index < line.size()) {
        if (line[index] == '[') {
            const std::size_t close = line.find("](", index);
            const std::size_t end = close == std::string_view::npos ? close : line.find(')', close);
            if (close != std::string_view::npos && end != std::string_view::npos) {
                result += line.substr(index + 1U, close - index - 1U);
                result += " <" + link_address(line.substr(close + 2U, end - close - 2U)) + ">";
                index = end + 1U;
                continue;
            }
        }
        result += line[index];
        ++index;
    }
    return result;
}

// Markdown as plain text for a console: headings stand on their own line,
// code blocks are indented and table rules dropped.
std::string plain_text(std::string_view markdown) {
    std::string result{};
    bool in_code = false;
    std::size_t start = 0U;
    while (start <= markdown.size()) {
        std::size_t end = markdown.find('\n', start);
        if (end == std::string_view::npos) {
            end = markdown.size();
        }
        const std::string_view line = markdown.substr(start, end - start);
        if (line.substr(0U, 3U) == "```") {
            in_code = !in_code;
        } else if (in_code) {
            result += "    ";
            result += line;
            result += '\n';
        } else if (line.substr(0U, 3U) == "|--" || line.substr(0U, 4U) == "|---") {
            // A table's rule.
        } else if (line.substr(0U, 3U) == "## ") {
            result += "-- " + plain_line(line.substr(3U)) + " --\n";
        } else if (line.substr(0U, 2U) == "# ") {
            result += plain_line(line.substr(2U)) + '\n';
        } else {
            result += plain_line(line);
            result += '\n';
        }
        if (end == markdown.size()) {
            break;
        }
        start = end + 1U;
    }
    while (!result.empty() && result.back() == '\n') {
        result.pop_back();
    }
    return result;
}

// The section of `markdown` under the level-two heading `heading`, the
// heading included; empty when there is none.
std::string_view section_of(std::string_view markdown GUI_FORMS_LIFETIMEBOUND, std::string_view heading) {
    const std::string wanted = "\n## " + std::string(heading) + "\n";
    const std::size_t found = markdown.find(wanted);
    if (found == std::string_view::npos) {
        return std::string_view{};
    }
    const std::size_t begin = found + 1U;
    std::size_t next = markdown.find("\n## ", begin + 3U);
    if (next == std::string_view::npos) {
        next = markdown.size();
    }
    return markdown.substr(begin, next - begin);
}

// The guide's pages, from the index's table-of-contents blocks.
std::string guide_pages() {
    const std::string_view index = index_text();
    std::string result = "GUI.Forms, the user guide: " + std::string(published_guide) + "index.html\n";
    bool in_toc = false;
    std::size_t start = 0U;
    while (start <= index.size()) {
        std::size_t end = index.find('\n', start);
        if (end == std::string_view::npos) {
            end = index.size();
        }
        const std::string_view line = trimmed(index.substr(start, end - start));
        if (line.substr(0U, 3U) == "```") {
            in_toc = line.find("toctree") != std::string_view::npos;
        } else if (in_toc && line.substr(0U, 10U) == ":caption: ") {
            result += "\n" + std::string(line.substr(10U)) + ":\n";
        } else if (in_toc && !line.empty() && line[0] != ':') {
            result += "  " + std::string(line) + "  " + std::string(published_guide) + std::string(line) + ".html\n";
        }
        if (end == index.size()) {
            break;
        }
        start = end + 1U;
    }
    result += "\nThis program's own use of GUI.Forms: `help mcp`.";
    return result;
}

// A schema property's type as the help names it.
// recursion-bound: json_depth_ceiling; stack 96 bytes per level
std::string type_name(const detail::JsonValue& property) {
    const detail::JsonValue* const options = property.find("enum");
    if (options != nullptr && (*options).kind == detail::JsonKind::array) {
        std::string names = "one of ";
        for (std::size_t index = 0U; index < (*options).items.size(); ++index) {
            if (index != 0U) {
                names += ", ";
            }
            names += (*options).items[index].text;
        }
        return names;
    }
    const detail::JsonValue* const type = property.find("type");
    if (type == nullptr) {
        return std::string("any");
    }
    if ((*type).kind == detail::JsonKind::string) {
        if ((*type).text != "array") {
            return (*type).text;
        }
        const detail::JsonValue* const items = property.find("items");
        if (items == nullptr) {
            return std::string("array");
        }
        return "array of " + type_name(*items);
    }
    std::string names{};
    for (std::size_t index = 0U; index < (*type).items.size(); ++index) {
        if (index != 0U) {
            names += " or ";
        }
        names += (*type).items[index].text;
    }
    return names;
}

// A property's range ("1 to 100"), when its schema bounds it.
std::string range_of(const detail::JsonValue& property) {
    const detail::JsonValue* const low = property.find("minimum");
    const detail::JsonValue* const high = property.find("maximum");
    if (low != nullptr && high != nullptr) {
        return (*low).text + " to " + (*high).text;
    }
    if (low != nullptr) {
        return "at least " + (*low).text;
    }
    if (high != nullptr) {
        return "at most " + (*high).text;
    }
    return std::string{};
}

bool has_point_members(const detail::JsonValue& property) {
    const detail::JsonValue* const members = property.find("properties");
    const bool point = members != nullptr && (*members).find("x") != nullptr && (*members).find("y") != nullptr;
    return point;
}

// A value as JSON text, for a schema's `examples` or `default`.
// recursion-bound: json_depth_ceiling; stack 176 bytes per level
void append_json_value(const detail::JsonValue& value, std::string& text) {
    switch (value.kind) {
    case detail::JsonKind::null:
        text += "null";
        return;
    case detail::JsonKind::boolean:
        text += value.boolean ? "true" : "false";
        return;
    case detail::JsonKind::number:
        text += value.text;
        return;
    case detail::JsonKind::string:
        text += '"';
        for (const char letter : value.text) {
            if (letter == '"' || letter == '\\') {
                text += '\\';
                text += letter;
            } else if (static_cast<unsigned char>(letter) < 0x20U) {
                constexpr std::string_view digits = "0123456789abcdef";
                text += "\\u00";
                text += digits[(static_cast<unsigned char>(letter) >> 4U) & 0x0fU];
                text += digits[static_cast<unsigned char>(letter) & 0x0fU];
            } else {
                text += letter;
            }
        }
        text += '"';
        return;
    case detail::JsonKind::array:
        text += '[';
        for (std::size_t index = 0U; index < value.items.size(); ++index) {
            if (index != 0U) {
                text += ',';
            }
            append_json_value(value.items[index], text);
        }
        text += ']';
        return;
    case detail::JsonKind::object:
        text += '{';
        for (std::size_t index = 0U; index < value.items.size(); ++index) {
            if (index != 0U) {
                text += ',';
            }
            detail::JsonValue name{};
            name.kind = detail::JsonKind::string;
            name.text = value.names[index];
            append_json_value(name, text);
            text += ':';
            append_json_value(value.items[index], text);
        }
        text += '}';
        return;
    }
    text += "null";
}

// What the values of one example share (an example is a call the tool
// accepts): its points, so a box, line or polygon never repeats a
// point, and whether the value is the last item of an array, so numbered
// items (a gradient's stops) run from a property's minimum to its maximum.
struct SampleState final {
    std::size_t points{};
    bool last_item{};
};

constexpr std::string_view sample_points[] = {"{\"x\":10,\"y\":10}", "{\"x\":120,\"y\":40}", "{\"x\":40,\"y\":110}",
                                              "{\"x\":150,\"y\":90}"};

std::string next_point(SampleState& state) {
    const std::string_view point = sample_points[state.points % std::size(sample_points)];
    ++state.points;
    return std::string(point);
}

bool is_required(const detail::JsonValue* required, std::string_view name) {
    if (required == nullptr) {
        return false;
    }
    for (const detail::JsonValue& item : (*required).items) {
        if (item.text == name) {
            return true;
        }
    }
    return false;
}

std::string sample_value(const detail::JsonValue& property, std::string_view name, SampleState& state);

// An object's required members, each with its sample, as JSON.
// recursion-bound: json_depth_ceiling; stack 272 bytes per level
std::string sample_object(const detail::JsonValue& property, SampleState& state) {
    const detail::JsonValue* const members = property.find("properties");
    const detail::JsonValue* const required = property.find("required");
    std::string text = "{";
    if (members != nullptr) {
        bool first = true;
        for (std::size_t index = 0U; index < (*members).items.size(); ++index) {
            const std::string& member = (*members).names[index];
            if (!is_required(required, member)) {
                continue;
            }
            if (!first) {
                text += ',';
            }
            first = false;
            text += "\"" + member + "\":" + sample_value((*members).items[index], member, state);
        }
    }
    text += "}";
    return text;
}

// A sample value for an example call, from the property's schema: its
// first `examples` entry, its `default`, its first `enum` value, else one
// made from its type and bounds; `name` is the property's name, which says
// a color.
// recursion-bound: json_depth_ceiling; stack 176 bytes per level
std::string sample_value(const detail::JsonValue& property, std::string_view name, SampleState& state) {
    const detail::JsonValue* const examples = property.find("examples");
    if (examples != nullptr && (*examples).kind == detail::JsonKind::array && !(*examples).items.empty()) {
        std::string text{};
        append_json_value((*examples).items.front(), text);
        return text;
    }
    const detail::JsonValue* const fallback = property.find("default");
    if (fallback != nullptr) {
        std::string text{};
        append_json_value(*fallback, text);
        return text;
    }
    const detail::JsonValue* const options = property.find("enum");
    if (options != nullptr && (*options).kind == detail::JsonKind::array && !(*options).items.empty()) {
        std::string text{};
        append_json_value((*options).items.front(), text);
        return text;
    }
    const detail::JsonValue* const type = property.find("type");
    std::string kind = "string";
    if (type != nullptr && (*type).kind == detail::JsonKind::string) {
        kind = (*type).text;
    }
    if (type != nullptr && (*type).kind == detail::JsonKind::array && !(*type).items.empty()) {
        kind = (*type).items.front().text;
    }
    if (kind == "integer" || kind == "number") {
        const detail::JsonValue* const low = property.find("minimum");
        const detail::JsonValue* const high = property.find("maximum");
        if (state.last_item && high != nullptr) {
            return (*high).text;
        }
        return low != nullptr ? (*low).text : std::string("0");
    }
    if (kind == "boolean") {
        return std::string("true");
    }
    if (kind == "object") {
        return has_point_members(property) ? next_point(state) : sample_object(property, state);
    }
    if (kind == "array") {
        const detail::JsonValue* const items = property.find("items");
        if (items == nullptr) {
            return std::string("[]");
        }
        const detail::JsonValue* const fewest = property.find("minItems");
        // As many items as the schema needs, and at least one.
        std::size_t count = 1U;
        if (fewest != nullptr) {
            std::size_t needed = 0U;
            for (const char digit : (*fewest).text) {
                if (digit < '0' || digit > '9' || needed > 64U) {
                    break;
                }
                needed = needed * 10U + static_cast<std::size_t>(digit - '0');
            }
            if (needed > count) {
                count = needed;
            }
        }
        // Points make a real shape, never one point twice: a triangle, or a
        // line where two points do.
        const detail::JsonValue* const most = property.find("maxItems");
        if (has_point_members(*items) && count == 2U && (most == nullptr || (*most).text != "2")) {
            count = 3U;
        }
        std::string text = "[";
        for (std::size_t index = 0U; index < count; ++index) {
            if (index != 0U) {
                text += ',';
            }
            SampleState item = state;
            item.last_item = count > 1U && index + 1U == count;
            text += sample_value(*items, name, item);
            state.points = item.points;
        }
        text += "]";
        return text;
    }
    if (kind == "null") {
        return std::string("null");
    }
    if (name == "colour" || name == "color" || name == "fill" || name == "hex") {
        return std::string("\"#3366CC\"");
    }
    return std::string("\"text\"");
}

// A value as a key=value pair writes it: bare when the console reads the
// bare text back as the same string or JSON value, else as JSON.
std::string pair_value(const std::string& json) {
    if (json.size() < 2U || json.front() != '"' || json.back() != '"') {
        return json;
    }
    const std::string inner = json.substr(1U, json.size() - 2U);
    if (inner.empty() || inner == "true" || inner == "false" || inner == "null") {
        return json;
    }
    const char first = inner.front();
    if ((first >= '0' && first <= '9') || first == '-' || first == '{' || first == '[') {
        return json;
    }
    for (const char letter : inner) {
        const bool plain = (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
                           (letter >= '0' && letter <= '9') || letter == '_' || letter == '-' || letter == '.' ||
                           letter == '#';
        if (!plain) {
            return json;
        }
    }
    return inner;
}

// The required arguments of a tool's example, by name, as JSON values.
std::vector<std::pair<std::string, std::string>> example_arguments(const ToolSpec& spec) {
    std::vector<std::pair<std::string, std::string>> arguments{};
    const detail::JsonReadResult read = detail::read_json(spec.input_schema.empty() ? "{}" : spec.input_schema);
    if (!read) {
        return arguments;
    }
    const detail::JsonValue* const properties = read.root.find("properties");
    const detail::JsonValue* const required = read.root.find("required");
    if (properties == nullptr) {
        return arguments;
    }
    SampleState state{};
    for (std::size_t index = 0U; index < (*properties).items.size(); ++index) {
        const std::string& name = (*properties).names[index];
        if (!is_required(required, name)) {
            continue;
        }
        arguments.emplace_back(name, sample_value((*properties).items[index], name, state));
    }
    return arguments;
}

// `help <tool>`: the description, the arguments and an example call.
std::string tool_help(const ToolSpec& spec, std::string_view path) {
    std::string text = spec.name;
    if (!spec.title.empty()) {
        text += " (" + spec.title + ")";
    }
    text += "\n";
    if (spec.description.empty()) {
        text += "This tool is not documented: its program declared no description.\n";
    } else {
        text += spec.description + "\n";
    }
    text += spec.access == ToolAccess::acting ? "An act: it needs control.\n" : "A read: it needs no control.\n";
    if (spec.destructive) {
        text += "Destructive: the first such act of a launch asks the user.\n";
    }
    const detail::JsonReadResult read = detail::read_json(spec.input_schema.empty() ? "{}" : spec.input_schema);
    const detail::JsonValue* const properties = read ? read.root.find("properties") : nullptr;
    const detail::JsonValue* const required = read ? read.root.find("required") : nullptr;
    if (properties == nullptr || (*properties).items.empty()) {
        text += "No arguments.\n";
    } else {
        text += "Arguments:\n";
        for (std::size_t index = 0U; index < (*properties).items.size(); ++index) {
            const std::string& name = (*properties).names[index];
            const detail::JsonValue& property = (*properties).items[index];
            bool needed = false;
            if (required != nullptr) {
                for (const detail::JsonValue& item : (*required).items) {
                    needed = needed || item.text == name;
                }
            }
            text += "  " + name + "  " + type_name(property);
            const std::string range = range_of(property);
            if (!range.empty()) {
                text += ", " + range;
            }
            text += needed ? ", required" : ", optional";
            const detail::JsonValue* const description = property.find("description");
            if (description != nullptr && !(*description).text.empty()) {
                text += ": " + (*description).text;
            }
            text += "\n";
        }
    }
    text += "Example:\n  " + tool_example(spec, path);
    return text;
}

// The first sentence of a description, for a one-line list.
std::string first_sentence(std::string_view text) {
    std::size_t end = text.find(". ");
    if (end == std::string_view::npos) {
        end = text.find('\n');
    }
    if (end == std::string_view::npos) {
        return std::string(text);
    }
    std::string sentence(text.substr(0U, end));
    if (sentence.empty()) {
        return std::string(text);
    }
    if (sentence.back() != '.') {
        sentence += '.';
    }
    return sentence;
}

std::string tool_list(const std::vector<ToolSpec>& tools) {
    std::size_t width = 0U;
    for (const ToolSpec& spec : tools) {
        width = std::max(width, spec.name.size());
    }
    std::string text{};
    for (const ToolSpec& spec : tools) {
        text += spec.name + std::string(width - spec.name.size() + 2U, ' ');
        text += spec.description.empty() ? std::string("(not documented)") : first_sentence(spec.description);
        text += "\n";
    }
    text += std::to_string(tools.size()) + " tools; `help <tool>` explains one.";
    return text;
}

// A tool's group: the shortest prefix ending before a '_' that another tool
// shares, extended segment by segment while every tool with it shares the
// next; empty when the tool shares none (a built-in such as act).
std::string tool_group(std::string_view name, const std::vector<ToolSpec>& tools) {
    std::size_t cut = name.find('_');
    while (cut != std::string_view::npos) {
        const std::string_view prefix = name.substr(0U, cut + 1U);
        std::size_t sharing = 0U;
        for (const ToolSpec& spec : tools) {
            if (spec.name.size() > prefix.size() && std::string_view(spec.name).substr(0U, prefix.size()) == prefix) {
                ++sharing;
            }
        }
        if (sharing >= 2U) {
            break;
        }
        cut = name.find('_', cut + 1U);
    }
    if (cut == std::string_view::npos) {
        return std::string{};
    }
    // Extended while every tool of the group shares the next segment
    // (plan_ becomes plan_paint_).
    for (;;) {
        const std::size_t next = name.find('_', cut + 1U);
        if (next == std::string_view::npos) {
            break;
        }
        const std::string_view longer = name.substr(0U, next + 1U);
        const std::string_view shorter = name.substr(0U, cut + 1U);
        bool all = true;
        for (const ToolSpec& spec : tools) {
            const std::string_view other(spec.name);
            if (other.size() <= shorter.size() || other.substr(0U, shorter.size()) != shorter) {
                continue;
            }
            all = all && other.size() > longer.size() && other.substr(0U, longer.size()) == longer;
        }
        if (!all) {
            break;
        }
        cut = next;
    }
    return std::string(name.substr(0U, cut));
}

// A tool's dotted path: group.leaf, or the name alone.
std::string tool_path(const ToolSpec& spec, const std::vector<ToolSpec>& tools) {
    const std::string group = tool_group(spec.name, tools);
    if (group.empty()) {
        return spec.name;
    }
    return group + "." + spec.name.substr(group.size() + 1U);
}

// The groups, in the tools' order.
std::vector<std::string> tool_groups(const std::vector<ToolSpec>& tools) {
    std::vector<std::string> groups{};
    for (const ToolSpec& spec : tools) {
        const std::string group = tool_group(spec.name, tools);
        if (group.empty() || std::find(groups.begin(), groups.end(), group) != groups.end()) {
            continue;
        }
        groups.push_back(group);
    }
    return groups;
}

// `help <group>`: its tools as dotted paths, one line each.
std::string group_list(std::string_view group, const std::vector<ToolSpec>& tools) {
    stx::Vector<const ToolSpec*> members{};
    std::size_t width = 0U;
    for (const ToolSpec& spec : tools) {
        if (tool_group(spec.name, tools) != group) {
            continue;
        }
        members.append_or_throw(&spec);
        width = std::max(width, tool_path(spec, tools).size());
    }
    std::string text{};
    for (const ToolSpec* const spec : members.view()) {
        const std::string path = tool_path(*spec, tools);
        text += path + std::string(width - path.size() + 2U, ' ');
        text += (*spec).description.empty() ? std::string("(not documented)") : first_sentence((*spec).description);
        text += "\n";
    }
    text += std::to_string(members.size()) + " tools; `help " + std::string(group) + ".<name>` explains one.";
    return text;
}

std::string overview(const std::vector<ToolSpec>& tools, const HelpContext& context) {
    std::string text{};
    if (!context.access.empty()) {
        text += context.access + "\n";
    }
    text += "Modes: --mcp-shared (permission-led: the user keeps control until the first act, which shows a 10 s "
            "countdown) or --mcp-fcfs (first come, first served: the first act takes control at once; the user asks "
            "to get it back). Without either the program has no MCP at all.\n";
    text += "Doors, served at once, each a backup for the others: MCP on standard input and output, the command "
            "folder /tmp/<id> named in the start-up text, and the socket (--mcp-socket names both).\n";
    text += "Send: echo '<command>' > /tmp/<id>/in; cat /tmp/<id>/out\n";
    text += "Chain commands with && (stop on error) or ; (continue): one line, one reply, each part numbered.\n";
    text += "release_control hands control back; disconnect mode=soft|hard ends your session (soft closes when "
            "nothing is unsaved, hard closes regardless); close quits the program (on_unsaved=save|discard answers "
            "its save question). disconnect and close are acts: they take control first.\n\n";
    if (context.console) {
        text += "Commands, one a line (on one connection or many: each acts on the program as the last did):\n"
                "  help [path]           this tree, a group, one tool or a topic, by dotted path\n"
                "  call <tool> [<json object> | key=value ...]\n"
                "                        calls a tool; the reply is the tool's text, as MCP gives it\n"
                "  transcript            this program's console record\n"
                "  quit                  closes this connection\n"
                "A first line that is a JSON object makes the connection MCP instead.\n\n";
    }
    const std::vector<std::string> groups = tool_groups(tools);
    if (!groups.empty()) {
        text += "Groups:\n";
        for (const std::string& group : groups) {
            std::size_t count = 0U;
            for (const ToolSpec& spec : tools) {
                count += tool_group(spec.name, tools) == group ? 1U : 0U;
            }
            text += "  " + group + "  (" + std::to_string(count) + " tools: `help " + group + "`)\n";
        }
    }
    std::size_t width = 0U;
    for (const ToolSpec& spec : tools) {
        if (tool_group(spec.name, tools).empty()) {
            width = std::max(width, spec.name.size());
        }
    }
    text += "Tools:\n";
    for (const ToolSpec& spec : tools) {
        if (!tool_group(spec.name, tools).empty()) {
            continue;
        }
        text += "  " + spec.name + std::string(width - spec.name.size() + 2U, ' ');
        text += spec.description.empty() ? std::string("(not documented)") : first_sentence(spec.description);
        text += "\n";
    }
    text += "Topics: `help mcp`";
    for (const SectionTopic& entry : section_topics) {
        if (!section_of(talk_text(), entry.heading).empty()) {
            text += ", `help mcp." + std::string(entry.topic) + "`";
        }
    }
    text += ", `help gui.forms`; `help tools` lists every tool.\n";
    text += std::to_string(tools.size()) + " tools serve this program.";
    if (!context.note.empty()) {
        text += "\n\nHow this program works (its own note, also gui://app/note):\n" + context.note;
    }
    return text;
}

} // namespace

std::string tool_example(const ToolSpec& spec, std::string_view path) {
    std::string text(path.empty() ? std::string_view(spec.name) : path);
    for (const std::pair<std::string, std::string>& argument : example_arguments(spec)) {
        text += " " + argument.first + "=" + pair_value(argument.second);
    }
    return text;
}

std::string session_instructions(std::string_view base, const HelpContext& context) {
    std::string text(base);
    if (!context.access.empty()) {
        text += "\n" + context.access;
    }
    text += "\n" + std::string(mcp_help_pointer);
    if (!context.note.empty()) {
        text += "\n\nHow this program works (its own note, also the resource gui://app/note):\n" + context.note;
    }
    return text;
}

std::string help_tree_text(const std::vector<ToolSpec>& tools, const HelpContext& context) {
    std::string text = overview(tools, context);
    for (const std::string& group : tool_groups(tools)) {
        text += "\n\n== help " + group + "\n" + group_list(group, tools);
    }
    for (const ToolSpec& spec : tools) {
        text += "\n\n== help " + tool_path(spec, tools) + "\n" + tool_help(spec, tool_path(spec, tools));
    }
    text += "\n";
    return text;
}

std::string help_example_path(const std::vector<ToolSpec>& tools) {
    std::string fallback{};
    for (const ToolSpec& spec : tools) {
        const std::string group = tool_group(spec.name, tools);
        if (group.empty()) {
            continue;
        }
        if (group != "command") {
            return tool_path(spec, tools);
        }
        if (fallback.empty()) {
            fallback = tool_path(spec, tools);
        }
    }
    return fallback;
}

std::string tool_command_summary(const std::vector<ToolSpec>& tools) {
    std::string text{};
    for (const ToolSpec& spec : tools) {
        if (!tool_group(spec.name, tools).empty()) {
            continue;
        }
        if (!text.empty()) {
            text += ", ";
        }
        text += spec.name;
        if (spec.name == "release_control") {
            text += " (or release)";
        }
    }
    for (const std::string& group : tool_groups(tools)) {
        std::size_t count = 0U;
        for (const ToolSpec& spec : tools) {
            count += tool_group(spec.name, tools) == group ? 1U : 0U;
        }
        if (!text.empty()) {
            text += ", ";
        }
        text += group + ".<name> (" + std::to_string(count) + " tools: help " + group + ")";
    }
    return text;
}

std::string tool_for_path(std::string_view path, const std::vector<ToolSpec>& tools) {
    const std::string wanted = lowered(trimmed(path));
    if (wanted.empty()) {
        return std::string{};
    }
    for (const ToolSpec& spec : tools) {
        if (lowered(spec.name) == wanted || lowered(tool_path(spec, tools)) == wanted) {
            return spec.name;
        }
    }
    if (wanted == "release") {
        for (const ToolSpec& spec : tools) {
            if (spec.name == "release_control") {
                return spec.name;
            }
        }
    }
    return std::string{};
}

std::vector<std::string> help_topics() {
    std::vector<std::string> topics{"mcp"};
    for (const SectionTopic& entry : section_topics) {
        if (!section_of(talk_text(), entry.heading).empty()) {
            topics.emplace_back(entry.topic);
        }
    }
    return topics;
}

std::vector<std::string> undocumented_tools(const std::vector<ToolSpec>& tools) {
    std::vector<std::string> names{};
    for (const ToolSpec& spec : tools) {
        if (spec.description.empty()) {
            names.push_back(spec.name);
        }
    }
    return names;
}

std::size_t help_distance(std::string_view left, std::string_view right) {
    if (right.size() == SIZE_MAX || left.size() == SIZE_MAX) {
        throw std::bad_array_new_length();
    }
    stx::Vector<std::size_t> row(right.size() + 1U);
    const stx::Vector<std::size_t>::Write cells = row.mutable_view();
    std::size_t initial = 0;
    for (std::size_t& cell : cells) {
        cell = initial;
        ++initial;
    }
    std::size_t line = 0;
    std::size_t distance = right.size();
    for (const char source : left) {
        ++line;
        stx::Vector<std::size_t>::Write::Iterator current = cells.begin();
        std::size_t diagonal = *current;
        *current = line;
        distance = line;
        // There is exactly one remaining cell per character of right.
        for (const char target : right) {
            ++current;
            const std::size_t above = *current;
            const std::size_t substitution = diagonal + (source == target ? 0U : 1U);
            distance = std::min({above + 1U, distance + 1U, substitution});
            *current = distance;
            diagonal = above;
        }
    }
    return distance;
}

std::string help_text(std::string_view topic, const std::vector<ToolSpec>& tools, const HelpContext& context) {
    const std::string wanted = lowered(trimmed(topic));
    if (wanted.empty()) {
        return overview(tools, context);
    }
    if (wanted == "tools") {
        return tool_list(tools);
    }
    if (wanted == "mcp") {
        return plain_text(talk_text());
    }
    if (wanted == "gui.forms" || wanted == "guiforms" || wanted == "docs") {
        return guide_pages();
    }
    const std::string section_name = wanted.rfind("mcp.", 0U) == 0U ? wanted.substr(4U) : wanted;
    for (const SectionTopic& entry : section_topics) {
        if (section_name != entry.topic) {
            continue;
        }
        const std::string_view section = section_of(talk_text(), entry.heading);
        if (!section.empty()) {
            return plain_text(section);
        }
    }
    for (const std::string& group : tool_groups(tools)) {
        if (lowered(group) == wanted) {
            return group_list(group, tools);
        }
    }
    for (const ToolSpec& spec : tools) {
        if (lowered(spec.name) == wanted || lowered(tool_path(spec, tools)) == wanted) {
            const std::string path = tool_path(spec, tools);
            std::string text = tool_help(spec, path);
            if (path != spec.name) {
                text = path + " = " + text;
            }
            return text;
        }
    }
    // The nearest path the help knows.
    // Consider candidates in display order. Strict improvement preserves
    // the first match on ties without retaining every spelling.
    struct Nearest final {
        std::string_view target;
        std::string name{};
        std::size_t best{};
        void consider(std::string_view candidate) {
            const std::size_t distance = help_distance(target, lowered(candidate));
            if (name.empty() || distance < best) {
                name = candidate;
                best = distance;
            }
        }
    };
    Nearest match{wanted};
    match.consider("mcp");
    match.consider("tools");
    match.consider("gui.forms");
    for (const SectionTopic& entry : section_topics) {
        match.consider("mcp." + std::string(entry.topic));
    }
    for (const std::string& group : tool_groups(tools)) {
        match.consider(group);
    }
    for (const ToolSpec& spec : tools) {
        match.consider(tool_path(spec, tools));
        match.consider(spec.name);
    }
    const std::string& nearest = match.name;
    std::string text = "no help on \"" + std::string(trimmed(topic)) + "\"";
    if (!nearest.empty()) {
        text += "; the nearest is `help " + nearest + "`";
    }
    text += ". `help` lists the tree, `help tools` every tool.";
    return text;
}

} // namespace gui_forms::automation
