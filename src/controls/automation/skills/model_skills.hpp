#pragma once

// The MCP skills a GUI.Forms program serves (SEP-2640, stxlib::mcp's
// bind_skill): every skill generated at the session's start from what the
// program and GUI.Forms have declared already, never kept by hand and never
// read from a folder at run time. Same inputs, same bytes: no dates, build
// stamps or paths, so a host's approval of a skill (bound to its digests)
// holds from run to run.
//
// - skill://gui-forms/gui-forms-interface: how to find, read and operate
//   controls through the built-in tools. SKILL.md lists the built-in tools
//   by what they need (reads or acts), from their specs; tools.md is each
//   built-in tool's help (automation_help, the one source); inspect.md the
//   inspect sections registered now; controls/<family>.md one file per
//   by-function family of the control registry (manifests/controls.json
//   through form_catalog::registry_catalog), each type with its purpose.
// - skill://<identity>/<name>: the program's own. SKILL.md's frontmatter
//   from the program's identity (never a caller's string), its body the
//   program's note (set_model_app_note); commands.md from the live
//   commands' declarations (CommandDeclaration, never the live state, so a
//   live retitle leaves the digests alone) with their marks (destructive,
//   opens a dialog, needs the user); tools.md the program's registered tools' help; tasks/<id>.md one
//   per declared help topic, its prose and the commands and controls of the
//   stable IDs its links name.
// - each skill the program registered (register_model_skill), under the
//   same prefix.

#include "../tools/automation_tools.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::automation {

struct SkillFileText final {
    std::string path{};
    std::string bytes{};
};

struct SkillMetadataText final {
    std::string key{};
    std::string value{};
};

// A skill as stxlib::mcp::SkillSpec takes it, owned.
struct StaticSkill final {
    // "gui-forms/gui-forms-interface"; the last segment is `name`.
    std::string path{};
    std::string name{};
    std::string description{};
    std::vector<SkillMetadataText> metadata{};
    std::string body{};
    std::vector<SkillFileText> files{};
};

// A live command as the program's skill describes it.
struct SkillCommand final {
    std::string stable_id{};
    std::string tool{};
    std::string title{};
    std::string description{};
    std::string shortcut{};
    bool destructive{};
    bool opens_dialog{};
    bool needs_user{};
};

// A declared help topic (HelpTopic), in its built-in language.
struct SkillTopic final {
    std::string stable_id{};
    std::string title{};
    std::string body{};
};

// A control or record a task file's links name, as the built-in section
// gives it: its title, help line and where it is ("Home tab, Tools").
struct SkillReference final {
    std::string stable_id{};
    std::string title{};
    std::string help_line{};
    std::string where{};
};

// A page of the help book's built-in section with a body: a task file.
struct SkillPage final {
    std::string stable_id{};
    std::string title{};
    // The body as the task file gives it (skill_task_body).
    std::string body{};
    std::vector<SkillReference> references{};
};

// What the skills are made from.
struct SkillInputs final {
    // The tool specs the session binds, in their order.
    std::vector<ToolSpec> tools{};
    std::vector<InspectSectionEntry> sections{};
    // By stable ID.
    std::vector<SkillCommand> commands{};
    // In declaration order. Empty when the program has a help book: its
    // pages (which hold the declared topics) are the task files then.
    std::vector<SkillTopic> topics{};
    // The help book's built-in pages, in contents order.
    std::vector<SkillPage> pages{};
    std::vector<RegisteredSkill> registered{};
    // The program's MCP identity (automation_identity) and display name.
    std::string identity{};
    std::string product{};
    std::string note{};
};

// Counts every change the skills derive from apart from the help topics:
// `tool_generation` (AutomationCore::tool_generation: tools, sections and
// commands), the marks and note, and the registered skills. Each part only
// grows, so an unchanged sum means unchanged inputs. UI thread.
[[nodiscard]] std::uint64_t skill_inputs_generation(std::uint64_t tool_generation);

// Fills `topics` (cleared first) from the declared help topics, in
// declaration order, the first of a stable ID only. UI thread, like the
// declarations.
void gather_skill_topics(std::vector<SkillTopic>& topics);
// Whether gather_skill_topics would fill `known` now: the reader that keeps
// the topics it made its skills from asks this at the settle, so no count
// of declarations is kept for it. Compares without copying. UI thread.
[[nodiscard]] bool skill_topics_current(const std::vector<SkillTopic>& known);

// Gathers the commands, topics, sections and registered skills into
// `inputs` (tools, identity, product and note are the caller's). UI thread.
void gather_skill_inputs(SkillInputs& inputs);

// The skills of `inputs`: the interface skill, the program's skill (when
// the identity gives a name), then the registered ones.
void make_model_skills(const SkillInputs& inputs, std::vector<StaticSkill>& skills);

// The skill name an MCP identity gives: its last dotted segment, lowercase,
// every run of other characters as one '-', trimmed of '-' and cut to 64
// bytes ("app.malkuthsoft.planpaint" gives "planpaint"); empty when nothing
// is left.
[[nodiscard]] std::string skill_name_of(std::string_view identity);

// Every stable ID a help body's links name ("[Pencil](home.pencil)",
// "[Pencil](tool-2 \"show\")", "[Pencil](help.first#pencil)" names
// help.first), once each, in order of first appearance; links to anything
// else are skipped.
[[nodiscard]] std::vector<std::string> help_references(std::string_view body);

// A help body as a task file gives it: the links kept as written,
// `{collapsible}` lines dropped, and a `{callout=<kind>}` line made the
// next paragraph's lead ("Tip: ...").
[[nodiscard]] std::string skill_task_body(std::string_view body);

} // namespace gui_forms::automation
