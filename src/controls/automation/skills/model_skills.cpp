// The MCP skills a GUI.Forms program serves (model_skills.hpp).

#include "model_skills.hpp"

#include "../../commands/command_directory/command_directory.hpp"
#include "../../form_catalog/form_catalog.hpp"
#include "../core/automation_calls.hpp"
#include "../help/automation_help.hpp"
#include "../marks/automation_marks_internal.hpp"
#include "../model_extensions/model_help_tools.hpp"

#include "gui_forms/commands/command/command.hpp"
#include "gui_forms/control/stable_id/stable_id.hpp"
#include "gui_forms/controls/help_book_system.hpp"
#include "gui_forms/help/help_contents/help_contents.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::automation {

namespace {

constexpr std::string_view interface_path = "gui-forms/gui-forms-interface";
constexpr std::string_view interface_name = "gui-forms-interface";
constexpr std::string_view interface_description =
    "How to find, read and operate the controls of a GUI.Forms program through its MCP tools: the outline and "
    "stable IDs, semantic actions, input, waiting, dialogs and inspection. Load it before acting on a GUI.Forms "
    "program.";

// The first sentence of `text`, as the help's tool list gives it.
std::string first_sentence(const std::string_view text) {
    std::size_t end = text.find(". ");
    if (end == std::string_view::npos) {
        end = text.find('\n');
    }
    if (end == std::string_view::npos || end == 0U) {
        return std::string(text);
    }
    std::string sentence(text.substr(0U, end));
    if (sentence.back() != '.') {
        sentence += '.';
    }
    return sentence;
}

// A family's file name: the category in lowercase words joined by '-'
// ("Selection from a list" is "selection-from-a-list").
std::string family_slug(const std::string_view category) {
    std::string slug{};
    bool gap = false;
    for (const char character : category) {
        const bool letter = character >= 'a' && character <= 'z';
        const bool upper = character >= 'A' && character <= 'Z';
        const bool digit = character >= '0' && character <= '9';
        if (letter || upper || digit) {
            if (gap && !slug.empty()) {
                slug += '-';
            }
            gap = false;
            slug += upper ? static_cast<char>(character - 'A' + 'a') : character;
        } else {
            gap = true;
        }
    }
    return slug;
}

// The tools the interface skill lists as every program's: the built-in
// tools and the help book's (model_help_tools.hpp).
bool interface_tool(const ToolSpec& spec) {
    return detail::model_built_in_tool(spec.name) || model_help_tool(spec.name);
}

bool is_command_tool(const ToolSpec& spec) {
    const bool command = spec.name.compare(0U, 8U, "command_") == 0;
    return command;
}

void append_tool_line(std::string& text, const ToolSpec& spec) {
    text += "- `" + spec.name + "`";
    if (!spec.title.empty()) {
        text += " (" + spec.title + ")";
    }
    text += ": ";
    text += spec.description.empty() ? std::string("(not documented)") : first_sentence(spec.description);
    text += "\n";
}

// Each tool's help, as `help <tool>` gives it, under its own heading.
void append_tool_help(std::string& text, const ToolSpec& spec, const std::vector<ToolSpec>& tools) {
    text += "\n## " + spec.name + "\n\n";
    text += help_text(spec.name, tools, HelpContext{});
    if (text.empty() || text.back() != '\n') {
        text += "\n";
    }
}

StaticSkill interface_skill(const SkillInputs& inputs, const std::span<const form_catalog::FormCatalogEntry> catalog) {
    StaticSkill skill{};
    skill.path = std::string(interface_path);
    skill.name = std::string(interface_name);
    skill.description = std::string(interface_description);

    // The families, in the registry's order of first appearance.
    std::vector<std::string> families{};
    for (const form_catalog::FormCatalogEntry& entry : catalog) {
        bool known = false;
        for (const std::string& family : families) {
            known = known || family == entry.category;
        }
        if (!known && !entry.category.empty()) {
            families.push_back(std::string(entry.category));
        }
    }

    std::string body = "# Operating a GUI.Forms program\n\n";
    body += "Every GUI.Forms program serves the same built-in tools over MCP. A window is a tree of nodes; each "
            "node has a role (button, text_box, list_item, ...), a name, states, a value, the actions it takes "
            "and, for most, a stable ID in square brackets. Stable IDs do not change from run to run: find a "
            "node once, then name it by its stable ID in every later call.\n\n";
    body += "1. Find: list the windows, then read a window's outline, or find nodes by role, name or state.\n";
    body += "2. Read: a node's whole text, a picture of a window or control, or the program's state beyond the "
            "outline (inspect.md).\n";
    body += "3. Operate: perform a node's semantic action by its stable ID (press, select, set_value, expand, "
            "...); use pointer and keyboard input only where no action does it. A press that opens a dialog "
            "is marked opens_dialog: read the dialog's form and answer it with the dialog tools.\n";
    body += "4. Settle: an act replies with what changed; wait for a node's state or for the window to be idle "
            "before reading again. Several steps with expect guards go in one batch.\n\n";
    body += "## Tools that only read (no control needed)\n\n";
    for (const ToolSpec& spec : inputs.tools) {
        if (interface_tool(spec) && spec.access == ToolAccess::read_only) {
            append_tool_line(body, spec);
        }
    }
    body += "\n## Tools that act (they take control first)\n\n";
    for (const ToolSpec& spec : inputs.tools) {
        if (interface_tool(spec) && spec.access != ToolAccess::read_only) {
            append_tool_line(body, spec);
        }
    }
    body += "\n## Files\n\n";
    body += "- [tools.md](tools.md): each built-in tool's arguments and an example call.\n";
    body += "- [inspect.md](inspect.md): the sections inspect reads.\n";
    for (const std::string& family : families) {
        body += "- [controls/" + family_slug(family) + ".md](controls/" + family_slug(family) + ".md): " + family +
                ".\n";
    }
    skill.body = std::move(body);

    std::string tools = "# The built-in tools\n";
    for (const ToolSpec& spec : inputs.tools) {
        if (interface_tool(spec)) {
            append_tool_help(tools, spec, inputs.tools);
        }
    }
    skill.files.push_back(SkillFileText{"tools.md", std::move(tools)});

    std::string inspect = "# Inspect sections\n\n";
    inspect += "inspect reads the program's state beyond the outline, one section per name given in its "
               "`what`; a section with a target reads that node's control.\n\n";
    for (const InspectSectionEntry& section : inputs.sections) {
        inspect += "- `" + section.name + "`: " + section.description + "\n";
    }
    skill.files.push_back(SkillFileText{"inspect.md", std::move(inspect)});

    for (const std::string& family : families) {
        std::string text = "# " + family + "\n\n";
        text += "The registry's " + family +
                " controls. In the outline each appears by its semantic role, not its type: find it by role or "
                "name, then act on it by its stable ID. A program's own controls report the stock type they "
                "derive from, and so its family.\n\n";
        for (const form_catalog::FormCatalogEntry& entry : catalog) {
            if (entry.category != family) {
                continue;
            }
            text += "- `" + std::string(entry.id) + "` (gui_forms::" + std::string(entry.cpp_type) +
                    "): " + std::string(entry.purpose) + "\n";
        }
        skill.files.push_back(SkillFileText{"controls/" + family_slug(family) + ".md", std::move(text)});
    }
    return skill;
}

void append_command_line(std::string& text, const SkillCommand& command) {
    text += "- `" + command.tool + "` [" + command.stable_id + "] " + command.title;
    if (!command.shortcut.empty()) {
        text += " (" + command.shortcut + ")";
    }
    if (!command.description.empty()) {
        text += ": " + command.description;
    }
    text += "\n";
    if (command.destructive) {
        text += "  - destructive: its first call asks the user the launch's one question.\n";
    }
    if (command.needs_user) {
        text += "  - needs the user: a step in it is the user's (a reply names it needs_user); wait for it.\n";
    }
    if (command.opens_dialog) {
        text += "  - opens a dialog: read it with `dialogs` and answer it with `dialog_answer`, or ahead with "
                "the call's on_dialog.\n";
    }
}

const SkillCommand* command_of(const SkillInputs& inputs, const std::string_view stable_id) {
    for (const SkillCommand& command : inputs.commands) {
        if (command.stable_id == stable_id) {
            return &command;
        }
    }
    return nullptr;
}

bool program_skill(const SkillInputs& inputs, StaticSkill& skill) {
    const std::string name = skill_name_of(inputs.identity);
    if (name.empty()) {
        return false;
    }
    const std::string title = inputs.product.empty() ? inputs.identity : inputs.product;
    skill.path = inputs.identity + "/" + name;
    skill.name = name;
    skill.description = "How to work in " + title +
                        " through its MCP tools: its own note on how it works, its commands, its tools and a "
                        "task file for each of its help topics.";
    std::string body = "# " + title + "\n\n";
    body += inputs.note.empty() ? std::string("This program gives no note of its own.") : inputs.note;
    if (body.back() != '\n') {
        body += "\n";
    }
    body += "\nIts controls are operated as every GUI.Forms program's are: see the gui-forms-interface skill "
            "(skill://gui-forms/gui-forms-interface/SKILL.md).\n\n## Files\n\n";
    body += "- [commands.md](commands.md): the program's commands, each a tool, with its marks.\n";
    body += "- [tools.md](tools.md): the program's own tools, their arguments and an example call.\n";
    for (const SkillTopic& topic : inputs.topics) {
        body += "- [tasks/" + topic.stable_id + ".md](tasks/" + topic.stable_id + ".md): " + topic.title + "\n";
    }
    for (const SkillPage& page : inputs.pages) {
        body += "- [tasks/" + page.stable_id + ".md](tasks/" + page.stable_id + ".md): " + page.title + "\n";
    }
    skill.body = std::move(body);

    std::string commands = "# Commands of " + title + "\n\n";
    commands += "Each command is a tool named `command_` and its stable ID; whether it is enabled is its call's "
                "answer.\n\n";
    for (const SkillCommand& command : inputs.commands) {
        append_command_line(commands, command);
    }
    skill.files.push_back(SkillFileText{"commands.md", std::move(commands)});

    std::string tools = "# Tools of " + title + "\n";
    bool any = false;
    for (const ToolSpec& spec : inputs.tools) {
        if (interface_tool(spec) || is_command_tool(spec)) {
            continue;
        }
        append_tool_help(tools, spec, inputs.tools);
        any = true;
    }
    if (!any) {
        tools += "\nThis program registers no tools of its own; its commands are its tools.\n";
    }
    skill.files.push_back(SkillFileText{"tools.md", std::move(tools)});

    for (const SkillTopic& topic : inputs.topics) {
        std::string text = "# " + topic.title + "\n\n" + topic.body;
        if (text.back() != '\n') {
            text += "\n";
        }
        const std::vector<std::string> references = help_references(topic.body);
        if (!references.empty()) {
            text += "\n## Commands and controls\n\n";
        }
        for (const std::string& reference : references) {
            const SkillCommand* const command = command_of(inputs, reference);
            if (command != nullptr) {
                append_command_line(text, *command);
            } else {
                text += "- [" + reference + "]: a control; find it by this stable ID and act on it.\n";
            }
        }
        skill.files.push_back(SkillFileText{"tasks/" + topic.stable_id + ".md", std::move(text)});
    }
    for (const SkillPage& page : inputs.pages) {
        std::string text = "# " + page.title + "\n\n" + page.body;
        if (text.back() != '\n') {
            text += "\n";
        }
        if (!page.references.empty()) {
            text += "\n## Commands and controls\n\n";
        }
        for (const SkillReference& reference : page.references) {
            const SkillCommand* const command = command_of(inputs, reference.stable_id);
            if (command != nullptr) {
                append_command_line(text, *command);
                continue;
            }
            text += "- [" + reference.stable_id + "]";
            if (!reference.title.empty()) {
                text += " " + reference.title;
            }
            if (!reference.help_line.empty()) {
                text += ": " + reference.help_line;
            }
            if (!reference.where.empty()) {
                text += " (" + reference.where + ")";
            }
            text += "\n";
        }
        skill.files.push_back(SkillFileText{"tasks/" + page.stable_id + ".md", std::move(text)});
    }
    return true;
}

// The contents' path above `node`, the windows left out, outermost first
// ("Home tab, Tools").
std::string contents_path(const HelpBookSection& section, std::uint32_t node) {
    std::vector<std::string_view> titles{};
    const std::vector<HelpContentsNode>& nodes = section.contents.nodes;
    std::uint32_t at = node < nodes.size() ? nodes[node].parent : help_no_parent;
    std::size_t steps = 0U;
    while (at != help_no_parent && at < nodes.size() && steps < nodes.size()) {
        if (nodes[at].depth > 0U) {
            titles.push_back(nodes[at].title);
        }
        at = nodes[at].parent;
        ++steps;
    }
    std::string path{};
    for (std::size_t index = titles.size(); index > 0U; --index) {
        if (!path.empty()) {
            path += ", ";
        }
        path.append(titles[index - 1U]);
    }
    return path;
}

// The task files of the help book's built-in section: every contents page
// with a body, in contents order.
void gather_help_pages(const HelpBookSection& section, std::vector<SkillPage>& pages) {
    pages.clear();
    for (const HelpContentsNode& node : section.contents.nodes) {
        const stxlib::Optional<std::size_t> found = section.find(node.stable_id);
        if (found.absent()) {
            continue;
        }
        const HelpBookRecord& record = section.records[(*found.value())];
        if (record.help.empty()) {
            continue;
        }
        SkillPage page{};
        page.stable_id = record.stable_id;
        page.title = record.title.empty() ? record.stable_id : record.title;
        page.body = skill_task_body(record.help);
        for (const std::string& reference : help_references(record.help)) {
            SkillReference entry{};
            entry.stable_id = reference;
            const stxlib::Optional<std::size_t> named = section.find(reference);
            if (named.present()) {
                const HelpBookRecord& target = section.records[(*named.value())];
                entry.title = target.title;
                entry.help_line = target.help_line;
                entry.where = contents_path(section, target.contents_node);
            }
            page.references.push_back(std::move(entry));
        }
        pages.push_back(std::move(page));
    }
}

} // namespace

std::string skill_name_of(const std::string_view identity) {
    const std::size_t dot = identity.rfind('.');
    const std::string_view last = dot == std::string_view::npos ? identity : identity.substr(dot + 1U);
    std::string name{};
    bool gap = false;
    for (const char character : last) {
        const bool letter = character >= 'a' && character <= 'z';
        const bool upper = character >= 'A' && character <= 'Z';
        const bool digit = character >= '0' && character <= '9';
        if (letter || upper || digit) {
            if (gap && !name.empty()) {
                name += '-';
            }
            gap = false;
            name += upper ? static_cast<char>(character - 'A' + 'a') : character;
        } else {
            gap = true;
        }
    }
    if (name.size() > 64U) {
        name.resize(64U);
    }
    while (!name.empty() && name.back() == '-') {
        name.pop_back();
    }
    return name;
}

std::vector<std::string> help_references(const std::string_view body) {
    std::vector<std::string> references{};
    std::size_t at = body.find("](");
    while (at != std::string_view::npos) {
        const std::size_t start = at + 2U;
        const std::size_t end = body.find(')', start);
        if (end == std::string_view::npos) {
            break;
        }
        std::string_view target = body.substr(start, end - start);
        // A link's title ("show") and a fragment are not the ID.
        const std::size_t space = target.find(' ');
        if (space != std::string_view::npos) {
            target = target.substr(0U, space);
        }
        const std::size_t hash = target.find('#');
        if (hash != std::string_view::npos) {
            target = target.substr(0U, hash);
        }
        if (valid_stable_id(target)) {
            bool known = false;
            for (const std::string& reference : references) {
                known = known || reference == target;
            }
            if (!known) {
                references.push_back(std::string(target));
            }
        }
        at = body.find("](", end);
    }
    return references;
}

std::string skill_task_body(const std::string_view body) {
    std::string text{};
    std::string lead{};
    std::size_t start = 0U;
    while (start < body.size()) {
        const std::size_t end = body.find('\n', start);
        const std::string_view line = body.substr(start, end == std::string_view::npos ? body.npos : end - start);
        start = end == std::string_view::npos ? body.size() : end + 1U;
        if (line == "{collapsible}") {
            continue;
        }
        constexpr std::string_view callout = "{callout=";
        if (line.starts_with(callout) && line.ends_with("}")) {
            const std::string_view kind = line.substr(callout.size(), line.size() - callout.size() - 1U);
            lead.assign(kind);
            if (!lead.empty() && lead.front() >= 'a' && lead.front() <= 'z') {
                lead.front() = static_cast<char>(lead.front() - 'a' + 'A');
            }
            lead += ": ";
            continue;
        }
        if (!lead.empty() && !line.empty()) {
            text += lead;
            lead.clear();
        }
        text.append(line);
        text.push_back('\n');
    }
    return text;
}

std::uint64_t skill_inputs_generation(const std::uint64_t tool_generation) {
    // The help book's built-in generation moves only when its built-in
    // text or the program's declarations change (HelpBookSystem::
    // built_in_generation); the language in force never reaches it.
    const HelpBookSystem* const help = model_help_system(model_tool_registry());
    const std::uint64_t help_generation = help != nullptr ? (*help).built_in_generation() : 0U;
    const std::uint64_t generation =
        tool_generation + detail::model_marks_generation() + registered_skill_generation() + help_generation;
    return generation;
}

void gather_skill_topics(std::vector<SkillTopic>& topics) {
    topics.clear();
    for (const HelpTopic* topic = HelpTopic::first(); topic != nullptr; topic = (*topic).next()) {
        const std::string_view stable_id = (*topic).stable_id().value();
        bool listed = false;
        for (const SkillTopic& known : topics) {
            listed = listed || known.stable_id == stable_id;
        }
        if (listed || stable_id.empty()) {
            continue;
        }
        SkillTopic entry{};
        entry.stable_id = std::string(stable_id);
        entry.title = std::string((*topic).title());
        entry.body = std::string((*topic).body());
        topics.push_back(std::move(entry));
    }
}

bool skill_topics_current(const std::vector<SkillTopic>& known) {
    // The walk gather_skill_topics makes, compared in place: `matched`
    // topics of `known` met so far, a stable ID met before is skipped.
    std::size_t matched = 0U;
    for (const HelpTopic* topic = HelpTopic::first(); topic != nullptr; topic = (*topic).next()) {
        const std::string_view stable_id = (*topic).stable_id().value();
        bool listed = false;
        std::size_t seen = 0U;
        for (const SkillTopic& entry : known) {
            if (seen == matched) {
                break;
            }
            listed = listed || entry.stable_id == stable_id;
            ++seen;
        }
        if (listed || stable_id.empty()) {
            continue;
        }
        if (matched == known.size()) {
            return false;
        }
        const SkillTopic& entry = known[matched];
        if (entry.stable_id != stable_id || entry.title != (*topic).title() || entry.body != (*topic).body()) {
            return false;
        }
        ++matched;
    }
    return matched == known.size();
}

namespace {

struct CommandIdOrder final {
    [[nodiscard]] bool operator()(const SkillCommand& left, const SkillCommand& right) const noexcept {
        return left.stable_id < right.stable_id;
    }
};

} // namespace

void gather_skill_inputs(SkillInputs& inputs) {
    inputs.sections.clear();
    model_tool_registry().fill_inspect_sections(inputs.sections);
    inputs.registered.clear();
    fill_registered_skills(inputs.registered);

    inputs.commands.clear();
    std::vector<Command*> live{};
    gui_forms::detail::fill_live_commands(live);
    for (Command* const command : live) {
        if ((*command).is_disposed() || (*command).stable_id().empty()) {
            continue;
        }
        const std::string_view stable_id = (*command).stable_id();
        if (detail::command_hidden_mark(stable_id)) {
            continue;
        }
        bool listed = false;
        for (const SkillCommand& known : inputs.commands) {
            listed = listed || known.stable_id == stable_id;
        }
        if (listed) {
            continue;
        }
        // The declaration, never the live state: a live retitle ("Undo
        // Draw") must not change the skill's digests.
        const CommandDeclaration& declared = (*command).declaration();
        SkillCommand entry{};
        entry.stable_id = std::string(stable_id);
        entry.tool = detail::model_command_tool_name(stable_id);
        entry.title = declared.text;
        entry.description = declared.description;
        entry.shortcut = declared.shortcut;
        entry.destructive = declared.destructive;
        const std::string_view text = declared.text;
        const bool ellipsis = (text.size() >= 3U && text.substr(text.size() - 3U) == "...") ||
                              (text.size() >= 3U && text.substr(text.size() - 3U) == "\xE2\x80\xA6");
        entry.opens_dialog = detail::opens_dialog_mark(stable_id) || ellipsis;
        entry.needs_user = detail::user_step_known(stable_id);
        inputs.commands.push_back(std::move(entry));
    }
    // By stable ID: the live list's order is the order commands were made,
    // which the skill's bytes must not depend on. The IDs are distinct.
    std::sort(inputs.commands.begin(), inputs.commands.end(), CommandIdOrder{});

    inputs.topics.clear();
    inputs.pages.clear();
    HelpBookSystem* const help = model_help_system(model_tool_registry());
    const std::shared_ptr<const HelpBookSection> book = help != nullptr ? (*help).built_in_section() : nullptr;
    if (book) {
        // The help book holds the declared topics among its pages.
        gather_help_pages(*book, inputs.pages);
        return;
    }
    gather_skill_topics(inputs.topics);
}

void make_model_skills(const SkillInputs& inputs, std::vector<StaticSkill>& skills) {
    skills.clear();
    skills.push_back(interface_skill(inputs, form_catalog::registry_catalog()));
    StaticSkill program{};
    const bool named = program_skill(inputs, program);
    if (named) {
        skills.push_back(std::move(program));
    }
    for (const RegisteredSkill& registered : inputs.registered) {
        if (named && registered.name == skill_name_of(inputs.identity)) {
            // The program's own generated skill holds that path.
            continue;
        }
        StaticSkill skill{};
        skill.path = inputs.identity + "/" + registered.name;
        skill.name = registered.name;
        skill.description = registered.description;
        skill.body = registered.body;
        for (const RegisteredSkillFile& file : registered.files) {
            skill.files.push_back(SkillFileText{file.path, file.bytes});
        }
        skills.push_back(std::move(skill));
    }
}

} // namespace gui_forms::automation
