(mcp-project-knowledge)=
# gf project knowledge server

`gf` is an MCP server in Pocket Reference's
[`tools/gf/`](https://github.com/malkuth-software/pocket_reference/tree/main/tools/gf): a
Python program over stdio that indexes a project's documentation, working files, Claude
memory, past Claude Code conversations and source checkouts into one local index, and
keeps a log of short findings beside them. It has one tool, `cli`, whose one string
argument, `command`, is a line of nested verbs (`search ...`, `notes add ...`,
`edit replace ...`); Claude Code shows it as `mcp__gf__cli`. Where an MCP server lists one
tool per operation, gf lists one tool, and its grammar lives in its skill and in the
`explain` command. The server name is unrelated to the `gf` alias for `gui_forms` in code
samples.

The server serves a skill, `gf-knowledge`, under the MCP skills extension
(`io.modelcontextprotocol/skills`, SEP-2640), at `skill://gf/gf-knowledge`: `SKILL.md`,
`tools.md` (the grammar) and `tasks/` (record a finding, promote notes into a page,
demote a memory entry). Those files are the usage reference; read them in
[`tools/gf/skill/`](https://github.com/malkuth-software/pocket_reference/tree/main/tools/gf/skill).
This page covers the model behind them, the setup and the effects.

## Records and ids

Every record has one id, and the `in:` filter names its source.

| `in:` | Id | What it holds |
|---|---|---|
| `docs` | `D/<page>#<section>` | Each section of the `.md` and `.rst` pages under `[docs] paths`; the anchor is a slug of the heading, with `-2`, `-3` for repeats. `D/<page>` retrieves the whole page |
| `desk` | `H/<file>#<section>` | Each section of the Markdown files under `[desk] paths` that match its `include` globs |
| `memory` | `M/<slug>` | Each `*.md` in a Claude memory folder except `MEMORY.md`; the title is the frontmatter `description`, and `[[slug]]` links become tags |
| `notes` | `N<number>` | Findings in the notes log, each with its source, scope, tags and mark |
| `archive` | `A<number>` | Demoted notes; a note keeps its number (`N12` becomes `A12`) |
| `talk` | `T/<session>.<n>` | The user's and the assistant's own words in Claude Code transcripts, in records of up to 2,000 characters; `<session>` is the first 8 characters of the transcript's file name |
| `code` | `C/<repo>/<path>:<line>` | 60-line chunks of each checkout's tracked files that match `include`, and their C++ declarations for `resolve`; `<repo>` is the checkout's folder name |

`<page>` and `<file>` are the file's stem when no other file of that source has it, else its
path without the extension. Pages, `desk` files, memory and code are read in place. A page,
`desk` file or source file over 4 MiB is skipped.

## Tiers and the two moves

Claude memory, notes and the archive are tiers, top to bottom; a note can also leave the
tiers for a docs page.

- **Demote** moves a record one tier down: a memory entry becomes a note, a note becomes an
  archive record. `demote` refuses an archive record and every `D/`, `H/`, `T/` and `C/` id.
- **Promote** is one way. `notes promote N12 N13 D/<page>#<section>` records that the notes
  became that page section. The page is written by hand first: promote refuses a page id
  that is not in the docs tier. Afterwards the notes leave the notes tier, `resolve N12`
  answers the page, each note's tags resolve to the page, and the page's record carries the
  notes' ids and tags, so a search for them finds it. A promoted or archived note cannot be
  marked, promoted or demoted again.

Notes are marked `keep` (stays a note) or `upgrade` (marked to become a page). `notes upgrades`
and `roadmap` list the upgrade notes, oldest first.

## The result layout

A search answers up to 8 results (16 with `more`), unnumbered, each in three parts:

```text
N12 <title>                                                        note · 83%
<the content, about 320 characters, wrapped at 80 columns> …
from job <id> · scope <scope> · [<tag>] · upgrade
```

- **Line one** is the id, the title, and the kind with the match percentage, right-aligned
  to 80 columns. The percentage is the result's score over the best hit's score. It says
  how well the text matches the query against the other hits, not whether the record is
  true or current. An exact id lookup shows 100%.
- **The content** is the part of the text around the matches; a code result shows numbered
  lines.
- **The last line** is the record's source, scope, tags, the notes a page was promoted from
  (`derived from ...`) and its mark. A record with none of them has no last line. When
  several transcripts hold the same message, as forked sessions do, the search answers it
  once and the line lists the transcripts (`in <session>, <session>, +5`).

The cut-off decides how many results a search answers. When 8 or more hits score at least
1/e of the best, the answer is the first 8 of them; otherwise it stops before the first
score below 1/e of the one before it, and at 8 at most. `more` raises both 8s to 16. A cut
answer ends with `<k> of <total> by the cut-off · more: up to 16 · full: all, to a file`.
Every command takes `more` (more results and more text per result) and `full` (everything,
at most 500 search results, written to `<cache>/out/gf-<stamp>.txt`; the answer is that
path with its size). An answer is cut at 24,000 characters, or 60,000 with `more`.

## Writing conventions

Each note holds one claim, names its source with `from` and what it holds for with `scope`,
and carries a `keep` or `upgrade` mark; a note taken from another session's report says so
in `from`, since it records what was said, not what was checked. The list is in `SKILL.md`,
[Writing a note](https://github.com/malkuth-software/pocket_reference/blob/main/tools/gf/skill/SKILL.md#writing-a-note),
and in `tasks/record-a-finding.md`. Nothing enforces it: `from` and `scope` are free text.

## Set it up

1. Use Python 3.10 or later. gf uses the standard library only; it reads TOML with
   `tomllib` on Python 3.11 and later, and with a reader of the subset it uses on 3.10.
2. Copy `tools/gf/sources.example.toml` to `~/.config/gf/sources.toml`, or set `GF_CONFIG`
   to a copy, and fill in its tables: `[index]` (`cache`, `by` as `owner` or `agent`,
   `plurals`), `[docs] paths`, `[desk] paths` and `include`, `[memory] paths`,
   `[talk] paths` (globs of `*.jsonl`), `[code] checkouts` and `include`, `[notes] log`
   and `archive`, and `[roadmap] pages`. Paths take `~` and `$VARS`. A source table left
   out indexes nothing; without `[notes]`, the note commands answer an error. Without
   `include`, `[code]` reads `*.hpp`, `*.h`, `*.cpp` and `*.py`.
3. Keep the index cache outside every repository. It defaults to `~/.cache/gf`, and gf
   refuses a cache inside a git work tree. The notes logs belong in a private repository of
   your own; gf appends to them and never commits.
4. Register the server for every project:

   ```sh
   claude mcp add --transport stdio --scope user gf -- python3 <path>/tools/gf/server.py
   ```

5. Add the ask rules below.

The same lines run from a shell, `python3 <path>/tools/gf/gf.py 'index'`, which reports
what the index holds. The exit status is 1 on an `error:` answer, and 2 when the sources
file is missing or refused (a table that is not a table, an invalid `by`, a cache inside a
repository). A TOML syntax error gives 2 on Python 3.10, where the subset reader refuses
it, and ends with a Python traceback on 3.11 and later.

### Ask rules

`cli` both reads and writes, so the server does not mark it read-only, and Claude Code
cannot tell a search from a note by the tool's name. A Claude Code ask rule on the
`command` parameter prompts for a write, or for a read outside the index, while other reads
run. Add these to `~/.claude/settings.json`, or to a project's `.claude/settings.json`,
beside an allow rule for the tool:

```json
{
  "permissions": {
    "allow": ["mcp__gf__cli"],
    "ask": [
      "mcp__gf__cli(command:notes add*)",
      "mcp__gf__cli(command:note *)",
      "mcp__gf__cli(command:notes mark*)",
      "mcp__gf__cli(command:mark *)",
      "mcp__gf__cli(command:notes promote*)",
      "mcp__gf__cli(command:promote *)",
      "mcp__gf__cli(command:notes demote*)",
      "mcp__gf__cli(command:demote *)",
      "mcp__gf__cli(command:edit replace*)",
      "mcp__gf__cli(command:edit commit*)",
      "mcp__gf__cli(command:edit save*)",
      "mcp__gf__cli(command:csv set*)",
      "mcp__gf__cli(command:edit open*)",
      "mcp__gf__cli(command:resolve /*)",
      "mcp__gf__cli(command:resolve ~*)"
    ]
  }
}
```

- `note`, `mark`, `promote` and `demote` run without `notes`, so each has two rules.
- The `edit` and `csv` rules gate the steps that choose new text (`edit replace`,
  `edit commit`, `csv set`, all in the editing session's working copy under the cache) and
  the one step that writes a file, `edit save`: over the opened file once it checks the file
  on disk is the one opened, or, given a path, to a file it creates and never replaces.
  `edit undo`, `edit redo` and `edit discard` only move within the working copy or drop it.
- gf reads files outside the indexed sources. `edit open <path>` opens any file the user can
  read and copies one under 16 MiB to `<cache>/edit/working.bin`; `edit page` and
  `edit find` then read it. `resolve <path>:<line>` prints the lines around that line of any
  absolute path, or of a path relative to a configured checkout or docs folder, `..`
  included. With the allow rule these run without Claude Code's Read rules or its
  working-directory limit. The `edit open` rule and the two `resolve` rules ask for them; a
  relative path that climbs out with `..` still runs without a prompt.
- Claude Code evaluates ask rules before allow rules and ignores letter case in an MCP
  parameter rule, as gf ignores it in the first word. Parameter rules on MCP tools in
  settings files need Claude Code v2.1.352 or later; see
  [Match a parameter on an MCP tool](https://code.claude.com/docs/en/permissions#match-a-parameter-on-an-mcp-tool).
  Check that `claude doctor` lists none of these rules as skipped: a skipped rule leaves
  its command to the allow rule.
- The rules match the command's literal text. gf skips leading whitespace, splits words on
  any run of whitespace and reads a quoted action word (`notes "add"`) as the word, so a
  write spelled that way runs without a prompt. To be asked on every call, reads
  included, put `mcp__gf__cli` in `ask` instead.

## Effects to know

- **Talk tier.** gf reads every transcript the `[talk]` globs match and copies the user's
  and the assistant's own words into `<cache>/index.sqlite`. It skips tool input and
  output, user turns a person did not type, meta and compaction messages, and strips
  injected reminder and command tags. The index is local; deleting the cache folder
  removes it.
- **Memory demotion.** `notes demote M/<slug>` writes the memory folder. It adds a note
  from the entry, moves the entry's file to `demoted-memory/<slug>.md` beside the notes log
  (never deleted; `-2`, `-3` on a clash), and rewrites `MEMORY.md` without the lines that
  link `(<slug>.md)`.
- **Notes lock.** Each change is one appended line, flushed and synced, under an `flock` on
  `.gf-notes.lock`. Windows has no `fcntl`, so there the lock does nothing and two writers
  are not serialized.
- **Refresh.** The index refreshes before every command except `explain`, `help`, `edit`
  and `csv`: it checks every source file's size and time and runs `git ls-files` in each
  checkout. `index rebuild` deletes the index and builds it again.

## For your own application

gf is not tied to GUI.Forms or to Pocket Reference's sources. Run the same server with a
sources file of your own: your application's documentation trees under `[docs]`, its
checkouts under `[code]`, your Claude memory folder and transcripts, and notes logs in your
own private repository. The notes are then about your application, and the tool, the
grammar and the skill are the same.

## GUI.Forms programs and gf

A GUI.Forms program serves its own tools with `register_model_tool`
([Add a program's own MCP tools](mcp-program-tools.md)) and skills generated from its
declarations ([GUI.Forms MCP skills](mcp-skills.md)). gf is not one of those programs: it
is a separate Python process, and it serves its skill from files on disk over the same
`skills/list`, `skills/get`, `resources/read` and `resources/directory/read` methods.

## See also

- [`tools/gf/skill/`](https://github.com/malkuth-software/pocket_reference/tree/main/tools/gf/skill):
  the skill, with the full grammar in `tools.md`.
- [GUI.Forms MCP server](mcp.md)
- [GUI.Forms MCP skills](mcp-skills.md)
