#pragma once
// A program's own model tools (notes:planning/studies/MCP_AUTOMATION_STUDY.md,
// sections 6.1 and 7): tools and inspect sections a GUI.Forms program
// declares for a model, served beside the library's built-in ones when the
// program runs with --mcp-shared or --mcp-fcfs and run by --mcp-script.
// The library's own extensions register through these same calls.
//
//     ModelToolSpec spec{};
//     spec.name = "convert_form";
//     spec.description = "Converts a Windows Forms designer file.";
//     spec.input_schema = "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}}}";
//     register_model_tool(spec, &convert_form, &converter);
//
// A tool is a spec and a named handler: a function taking its context, the
// call and the reply it fills (house style: no lambdas, no std::function).
// Registrations are process-wide and may be made before Application::run;
// the tool list a connected client sees changes with them.
//
// The safety rules hold for every tool (study 9 and 10):
// - a tool marked destructive asks the user's one question of the launch
//   before its first call, and is refused once the user said Don't Allow;
// - an acting tool runs on the UI thread and is refused while a dialog the
//   program did not instrument is open; one that settles runs as an act,
//   posted, waited on until the window is idle and answered with what
//   changed;
// - a handler reads the program through its own C++ objects and is
//   responsible for its reply: it must not put a password field's text, or
//   anything the program would not show the user, in it.
//
// Threads: a ModelToolThread::ui handler runs on the UI thread of the
// program's first window; a ModelToolThread::any handler runs on the
// transport's thread and must not touch controls. Registration may be made
// from any thread. A handler runs after the registry's lock is released, so
// it may register and unregister tools. unregister_model_tool cancels the
// tool's running calls and waits for those on other threads, so the
// context may go once it returns, unless the calling thread is itself
// running a call of the tool (a handler withdrawing its own tool): then
// the context must last until that handler returns. A handler must never
// wait for the thread that withdraws its tool.

#include "gui_forms/export/application_export.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms {
class Window;
class Control;
struct SemanticNode;

namespace automation {

// What a tool may do, as MCP's annotations tell the client: read_only
// (readOnlyHint) or acting (it changes the program).
enum class ModelToolAccess : std::uint8_t {
    read_only,
    acting,
};

// Where the handler runs.
enum class ModelToolThread : std::uint8_t {
    ui,
    any,
};

// The named failures a tool answers (study 7.5), then the dispatcher's own.
// A failure reaches the model as a tool result marked as an error, with the
// code's name, a message and a hint saying what to do next.
enum class ModelToolError : std::uint8_t {
    // No node with that stable ID; the hint names the closest IDs by name.
    not_found,
    // The control is gone; take a new snapshot.
    stale_identity,
    // The ID names more than one node; name the parent.
    ambiguous,
    disabled,
    not_visible,
    // Not among the node's actions; the hint lists the actions it has.
    unsupported_action,
    // A dialog is open and not instrumented for a model (study 9.2).
    dialog_open,
    // A security approval waits for the user (study 9.3).
    needs_user,
    // The user took control back (study 8.3).
    user_took_control,
    // The user refused destructive acts for this launch (study 10).
    declined,
    // A password field (study 9.1).
    protected_content,
    // A wait ran out; the hint says what was still busy.
    timeout,
    // A control this build does not have (study 17.2).
    not_in_this_build,
    // The arguments do not match the tool's schema.
    invalid_arguments,
    unknown_tool,
    // The tool's window closed, or no window is attached.
    window_gone,
    // The client cancelled the call, or the program is shutting down.
    cancelled,
    // The program's limit on concurrent calls is reached.
    busy,
    // The program failed (an exception at the tool boundary).
    internal,
    // A batch's expect step found another value or state than it named; the
    // message gives what it observed.
    expectation_failed,
};

// The code's name as the model sees it ("not_found", "protected", ...).
// Static storage.
[[nodiscard]] GUI_FORMS_API const char* model_tool_error_name(ModelToolError error) noexcept;

// A tool's declaration. The texts are UTF-8, NUL-terminated and copied by
// register_model_tool.
struct GUI_FORMS_API ModelToolSpec final {
    // 1 to 64 bytes of ASCII letters, digits, '_' and '-', starting with a
    // letter (no '.': clients rename dotted names); unique among
    // the program's tools and the built-in ones, and not starting
    // `command_` (the commands' own tools).
    const char* name{};
    // A short title for a client's list; may be null.
    const char* title{};
    // What the tool does, for the model: at most 4096 bytes.
    const char* description{};
    // The arguments' JSON Schema, one object of at most 16384 bytes; null
    // or empty takes any object.
    const char* input_schema{};
    ModelToolAccess access{ModelToolAccess::read_only};
    // Every call changes something the user cannot take back: the first
    // call of the launch asks the user (study 10).
    bool destructive{};
    // Must be ui for an acting tool.
    ModelToolThread thread{ModelToolThread::ui};
    // An acting UI tool that settles runs as an act (posted, then waited on
    // until the window is idle, with a diff in its reply).
    bool settles{};
};

// One call of a tool, borrowed for the handler's run.
struct GUI_FORMS_API ModelToolCall final {
    // The arguments: one JSON object, UTF-8, not NUL-terminated. A program
    // reads them with stx_json, which the SDK installs (find_package(stx_json),
    // target stx_json::stx_json): stx_json::read(std::string_view(
    // arguments_json, arguments_bytes)) gives a document to walk by name, and
    // stx_json::Writer writes a structured reply's JSON.
    const char* arguments_json{};
    std::size_t arguments_bytes{};
    // Who is calling, as the client states it (not verified); NUL-terminated
    // and possibly empty.
    const char* client_name{};
    const char* model_name{};
    // The window the call names (its "window" argument, else the active
    // one) for a UI tool; null for a ModelToolThread::any tool.
    Window* window{};
};

struct ModelToolReplyState;

// The reply a handler fills, borrowed for its run: text, structured
// content and images, or one failure with text. A reply left empty
// succeeds with no text. MCP sends the structured content as the result's
// structuredContent, with the text in content beside it (the object as
// text when the reply has none) for clients that read only content. A
// failed reply keeps the text given before or after fail, after the
// error's own text; its structured content and images are dropped.
class GUI_FORMS_API ModelToolReply final {
public:
    explicit ModelToolReply(ModelToolReplyState& state) noexcept : state_(&state) {}
    ModelToolReply(const ModelToolReply&) = delete;
    ModelToolReply& operator=(const ModelToolReply&) = delete;

    // Appends UTF-8 text, to a failed reply too; false (appending nothing)
    // for text that is not UTF-8 or would pass 4 MiB.
    bool text(const char* utf8, std::size_t bytes);
    // Sets the structured content: one JSON object matching the tool's
    // declared output; false for anything else, or after fail.
    bool structured(const char* json, std::size_t bytes);
    // Adds an image (PNG unless mime_type names another image type); false
    // for no bytes, more than 16 MiB, a mime type outside the image types,
    // or after fail.
    bool image(const unsigned char* bytes, std::size_t count, const char* mime_type);
    // Whether the tool was withdrawn during the call (unregister_model_tool,
    // which waits for this call): the handler should stop and return.
    [[nodiscard]] bool cancelled() const noexcept;
    // Fails the call with error, a message and a hint (each NUL-terminated,
    // may be null).
    void fail(ModelToolError error, const char* message, const char* hint);

private:
    ModelToolReplyState* state_;
};

using ModelToolHandler = void (*)(void* context, const ModelToolCall& call, ModelToolReply& reply);

// [[nodiscard]] on the type: every call returning one must look at it (the
// MCP dialogs study found three of a program's tools refused and the
// refusal thrown away). A refusal is also recorded, below.
enum class [[nodiscard]] ModelToolRegistration : std::uint8_t {
    added,
    // The name is not 1 to 64 bytes of the allowed characters.
    invalid_name,
    // The name is taken, or is a built-in tool's or a command's
    // (command.<id>).
    duplicate,
    // 256 tools, or 64 inspect sections, are registered already.
    full,
    // No handler, a description too long, a schema that is not one object,
    // text that is not UTF-8, or an acting tool off the UI thread.
    invalid_spec,
};

// Static storage.
[[nodiscard]] GUI_FORMS_API const char* model_tool_registration_name(ModelToolRegistration registration) noexcept;

// Declares a tool. In a build without the automation (high-integrity, or
// GUI_FORMS_MCP off) the tool is recorded and never served.
[[nodiscard]] GUI_FORMS_API ModelToolRegistration register_model_tool(const ModelToolSpec& spec,
                                                                      ModelToolHandler handler, void* context);
// The registrations refused so far (register_model_tool and
// register_model_inspect_section), oldest first, the newest 64 kept: the
// name as given (cut to 64 bytes, empty for null) and why. The count is
// every refusal, kept or not; model_tool_refusal reads refusal `index`
// (numbered from 0 in the order refused) while it is kept. A refused tool
// is never served; the windows tool tells a connected model of each one, so
// a refusal cannot pass unseen. Any thread.
struct GUI_FORMS_API ModelToolRefusal final {
    std::array<char, 65> name{};
    ModelToolRegistration reason{ModelToolRegistration::invalid_name};
};
inline constexpr std::size_t maximum_model_tool_refusals = 64U;
[[nodiscard]] GUI_FORMS_API std::size_t model_tool_refusal_count() noexcept;
// Refusal number `index`, false when there is none or it is no longer kept.
[[nodiscard]] GUI_FORMS_API bool model_tool_refusal(std::size_t index, ModelToolRefusal& refusal) noexcept;

// Withdraws the tool `name`; false when none has it. No call of it starts
// after this begins; its running calls see ModelToolReply::cancelled turn
// true, and this waits until those on other threads returned.
GUI_FORMS_API bool unregister_model_tool(const char* name);

// One inspect section's request, borrowed for the handler's run: the
// window, and the node and control a target named (null for none).
struct GUI_FORMS_API ModelInspectRequest final {
    Window* window{};
    const SemanticNode* node{};
    Control* control{};
    const char* arguments_json{};
    std::size_t arguments_bytes{};
};

struct ModelInspectTextState;

// The text an inspect section appends to, borrowed for its run.
class GUI_FORMS_API ModelInspectText final {
public:
    explicit ModelInspectText(ModelInspectTextState& state) noexcept : state_(&state) {}
    ModelInspectText(const ModelInspectText&) = delete;
    ModelInspectText& operator=(const ModelInspectText&) = delete;

    // Appends UTF-8 text; false (appending nothing) for text that is not
    // UTF-8. inspect cuts a section at 64 KiB.
    bool append(const char* utf8, std::size_t bytes);

private:
    ModelInspectTextState* state_;
};

using ModelInspectHandler = void (*)(void* context, const ModelInspectRequest& request, ModelInspectText& text);

class ToolRegistry;

// A registered inspect section, owned. Only its handle withdraws it, so an
// owner holding a stale handle cannot remove a later section of the same
// name (state-machine audit G2). Move-only. Destroying a registered handle
// withdraws the section as withdraw() does; keep() gives the handle up and
// leaves the section registered for the process's life.
class GUI_FORMS_API ModelInspectSection final {
public:
    ModelInspectSection() noexcept = default;
    ModelInspectSection(ModelInspectSection&& other) noexcept : registry_(other.registry_), serial_(other.serial_) {
        other.registry_ = nullptr;
        other.serial_ = 0U;
    }
    // Withdraws the section this handle held, then takes `other`'s.
    ModelInspectSection& operator=(ModelInspectSection&& other) noexcept;
    ModelInspectSection(const ModelInspectSection&) = delete;
    ModelInspectSection& operator=(const ModelInspectSection&) = delete;
    ~ModelInspectSection();

    // Whether the handle holds a section (withdraw and keep end it).
    [[nodiscard]] bool registered() const noexcept { return serial_ != 0U; }
    // Withdraws the section; false when the handle holds none. No call of
    // it starts after this begins, and this waits until its calls on other
    // threads returned, so the owner may free the context afterwards.
    bool withdraw() noexcept;
    // Leaves the section registered for the process's life.
    void keep() noexcept {
        registry_ = nullptr;
        serial_ = 0U;
    }

    // Made only by the registry.
    class GUI_FORMS_API Key final {
        friend class ToolRegistry;
        Key() noexcept = default;
    };
    ModelInspectSection(Key, ToolRegistry& registry, std::uint64_t serial) noexcept
        : registry_(&registry), serial_(serial) {}

private:
    // The registry the section is in, and its serial there; 0 for none.
    ToolRegistry* registry_{};
    std::uint64_t serial_{};
};

// What register_model_inspect_section did, and the section's handle when
// it was added.
struct GUI_FORMS_API ModelInspectSectionRegistration final {
    ModelToolRegistration registration{ModelToolRegistration::invalid_name};
    ModelInspectSection section{};
};

// Declares an inspect section `name` (inspect's `what`), described for the
// model. UI thread handlers only: inspect runs on the UI thread. The texts
// are NUL-terminated and copied. The section stays while the returned
// handle holds it.
[[nodiscard]] GUI_FORMS_API ModelInspectSectionRegistration register_model_inspect_section(const char* name,
                                                                                           const char* description,
                                                                                           ModelInspectHandler handler,
                                                                                           void* context);

// ---- skills (MCP SEP-2640) ----
//
// GUI.Forms serves MCP skills: skill://gui-forms/gui-forms-interface (how
// to find, read and operate controls) and one skill for the program,
// skill://<identity>/<name>/, generated from what the program has declared
// already: its note (set_model_app_note) as SKILL.md's body, its commands'
// declarations (CommandDeclaration), its own tools and its declared help
// topics (HelpTopic). When one of those changes, the skills are made again
// at the settle that records it and a changed skill is swapped whole. Same
// inputs, same bytes, so a host's approval of a skill holds from run to run
// and a live retitle changes nothing.
//
// A program adds a static skill of its own here: content it embeds at build
// time, registered in code, never read from a folder at run time. It is
// served under the program's own prefix, skill://<identity>/<name>/ (the
// identity is the program's MCP identity, set_mcp_identity or made from the
// program identity), so no program can claim gui-forms/ or another's
// prefix. The server writes SKILL.md's frontmatter from `name` and
// `description`; `body` follows it. A skill registered or withdrawn while
// a session runs is recorded at the next settle (after a call, or a window
// joining): the session's skills are made again and each changed one is
// swapped whole, so the next skills/list shows it; unchanged skills keep
// their digests.

// One supporting file: `path` within the skill ("examples/sprites.md"),
// segments of A-Z, a-z, 0-9, '-', '.', '_', '~', separated by '/'; the
// bytes are copied.
struct GUI_FORMS_API ModelSkillFile final {
    const char* path{};
    const unsigned char* bytes{};
    std::size_t byte_count{};
};

// `name`: the skill's name and last path segment, 1 to 64 of a-z, 0-9 and
// '-' (the Agent Skills rule). `description`: 1 to 1024 characters.
struct GUI_FORMS_API ModelSkillSpec final {
    const char* name{};
    const char* description{};
    const char* body{};
    const ModelSkillFile* files{};
    std::size_t file_count{};
};

// The most skills a program registers.
inline constexpr std::size_t maximum_model_skills = 16U;

// Declares a static skill; the spec is copied. invalid_name for a bad name,
// duplicate for a name registered already, full past maximum_model_skills,
// invalid_spec for a missing description, text that is not UTF-8 or a file
// without a path. The skill's paths and limits (512 files, 16 MiB) are
// checked when it is bound; a refusal there is said on standard error.
// Any thread.
[[nodiscard]] GUI_FORMS_API ModelToolRegistration register_model_skill(const ModelSkillSpec& spec);
// Withdraws the skill `name`: unbound from a running session at its next
// settle, and absent from later ones. False when none has it.
GUI_FORMS_API bool unregister_model_skill(const char* name);

} // namespace automation
} // namespace gui_forms
