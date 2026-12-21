(mcp-skills)=
# GUI.Forms MCP skills

A GUI.Forms program serves **skills** to an MCP client: directories of Markdown, each with a
`SKILL.md` at its root, that tell a model how to use GUI.Forms and how to use this
program. They follow the MCP skills extension, `io.modelcontextprotocol/skills`
(SEP-2640). The program only offers them; the host, meaning the agent application that holds
the MCP connection, decides which skills load into the model's context, when, and whether
it trusts them. Agent skills are normally installed as folders on the host's disk and
written by hand. A GUI.Forms program generates its own, from what it already declares,
and serves them over the same connection as its tools.

## What a program serves

| Skill | Files | Made from |
|---|---|---|
| `skill://gui-forms/gui-forms-interface` | `SKILL.md`, `tools.md`, `inspect.md`, `controls/<family>.md` | the built-in tools' specs and help, the registered inspect sections, the control registry |
| `skill://<identity>/<name>` | `SKILL.md`, `commands.md`, `tools.md`, `tasks/<topic>.md` | the program's note, its commands, its own tools, its declared help topics |

- **The interface skill.** `SKILL.md` says how to find, read and operate controls, and lists
  the [built-in tools](mcp-tools.md) by access. `tools.md` holds each tool's help,
  `inspect.md` the inspect sections, and `controls/` one file per control family.
- **The program's skill.** `<identity>` is the program's MCP identity (`set_mcp_identity`,
  or one made from the program identity), and `<name>` its last segment.
  - `SKILL.md`: the frontmatter comes from the identity and display name, and the body is
    the note from `set_model_app_note`, which is also the server's instructions and the
    `gui://app/note` resource.
  - `commands.md`: every live command by stable ID, as its `command_<id>` tool, marked
    destructive, opens a dialog, or needs the user.
  - `tools.md`: each tool from `register_model_tool` ([Add a program's own MCP
    tools](mcp-program-tools.md)), with its help.
  - `tasks/<stable-id>.md`: one file per declared `HelpTopic`, holding the topic's prose
    and the commands and controls behind the stable IDs it links.
- **Static skills.** Content that belongs to no command, tool or topic goes in a skill the
  program registers (below).

## Static content and digests

| Rule | What it causes | What enforces it |
|---|---|---|
| Every skill is generated from declarations; none is read from disk at run time | a skill cannot drift from the program it describes, and nothing on disk can change what a program serves | `model_skills.cpp` builds every file in memory |
| The same inputs give the same bytes: no dates, build stamps or paths | a host that approves a skill by its digests keeps that approval from run to run | the generators; GUI.Forms' skill tests compare bytes across runs |
| Each `skills/list` entry is a complete manifest: every file's URI, SHA-256 digest and size | a host verifies what it loads before it loads it | `stxlib::mcp`'s `bind_skill` computes each digest once, at bind |
| A bound skill never changes in place; a change unbinds it and binds the new content whole | no client reads half of an old skill and half of a new one | `bind_skills` swaps each changed skill at the settle |
| An unchanged skill is left bound | its digests stay the same while other skills change | the swap compares content |
| A program serves only under its own prefix | no program can claim `gui-forms/` or another program's skills | the prefix comes from the MCP identity, never from a caller string |

The skills follow the program. When a tool, a command's mark, the note, a help topic or a
registered skill changes, the next settle makes the affected skills again, and the next
`skills/list` shows them.

## A static skill

`register_model_skill` declares a skill whose body and files the program embeds at
build time. The server writes `SKILL.md`'s frontmatter from `name` and `description`, and
`body` follows it:

```cpp
#include <gui_forms/automation/tools/model_tools.hpp>

namespace automation = gui_forms::automation;

constexpr unsigned char palette_guide[] = "# Palettes\n\nA palette holds 2 to 256 colors.\n";

bool register_palette_skill() {
    const automation::ModelSkillFile files[] = {
        {"examples/palettes.md", palette_guide, sizeof palette_guide - 1},
    };
    automation::ModelSkillSpec spec{};
    spec.name = "palettes";
    spec.description = "Make, edit and apply color palettes in this program.";
    spec.body = "Open the palette editor with command_palette_edit before changing colors.\n";
    spec.files = files;
    spec.file_count = 1;
    return automation::register_model_skill(spec) == automation::ModelToolRegistration::added;
}
```

| Field | Rule |
|---|---|
| `name` | 1 to 64 bytes of `a`–`z`, `0`–`9` and `-`; the skill's last path segment. The program's own skill name is skipped |
| `description` | 1 to 1024 characters, for the host's list |
| `body` | Markdown after the frontmatter |
| `files` | Paths of `A`–`Z`, `a`–`z`, `0`–`9`, `-`, `.`, `_` and `~` segments joined by `/`; the bytes are copied |

`register_model_skill` answers `added`, `invalid_name`, `duplicate`, `full` (16 skills
are registered already) or `invalid_spec`. The limits of SEP-2640 are checked when the
skill is bound: at most 512 files, `SKILL.md` included, and 16 MiB. A refusal there is
reported on standard error. `unregister_model_skill` withdraws the skill.

## On the wire

- The server declares `io.modelcontextprotocol/skills` under `capabilities.extensions`, with
  `directoryRead` true.
- `skills/list` returns the entries, paged by a cursor; `skills/get` returns one by URI.
- `resources/read` reads a file at `skill://<skill path>/<file path>`, and
  `resources/directory/read` lists one directory level at a time.
- Each `SKILL.md` is also listed in `resources/list`.

## See also

- [Designing an app for models](https://github.com/malkuth-software/gui_forms_devkit/blob/main/docs/designing-an-app-for-models.md),
  in the devkit: the five rules that make these files worth loading.
- [GUI.Forms MCP server](mcp.md) and [Talk to a running program](talk-to-a-program.md).
