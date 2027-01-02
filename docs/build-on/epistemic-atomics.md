# Epistemic atomics

The devtools (`peek`, `sedit` and `slerpd`) are at version 0.x. This page describes how
the project works with them today. Their commands may change before 1.0, and each tool's
own documentation is the reference.

**Epistemic atomics** treats each action an agent or a person takes on the project as one
whole, checkable step, just as [GUI.Forms atomic cached CI](atomic-cached-ci.md) treats
each CI job as one atom. There are three kinds of step:

- **a look that names its source:** what was read, and from where: the working tree, a
  commit, or plain files;
- **an edit that applies only to the revision that was seen:** if the file changed since it
  was read, the edit is refused and nothing is written;
- **a finding recorded once, with its source:** the next person or agent finds it by asking,
  not by remembering.

A step that cannot say where its answer came from, or that writes over text it never saw,
is not one of these steps.

## The three actions

| Action | Tool | It edits | Reference |
|---|---|---|---|
| Seeing: folders as trees, files whole or as cards, functions, declarations, callers and setters, git state | `peek` | nothing | [peek](https://github.com/malkuth-software/devtools/tree/main/peek) ([docs](https://github.com/malkuth-software/devtools/tree/main/peek/docs)) |
| Editing: a preview with line tokens, then a commit at a revision; exact-count pattern replace; function, class and section replace | `sedit` | files | [sedit](https://github.com/malkuth-software/devtools/tree/main/sedit) ([docs](https://github.com/malkuth-software/devtools/tree/main/sedit/docs)) |
| Knowing: the project's docs, enrolled reports, notes, memory, desk and code, over MCP and as a command line | `slerpd` | only its own registered notes | [slerpd](https://github.com/malkuth-software/devtools/tree/main/slerpd) ([docs](https://github.com/malkuth-software/devtools/tree/main/slerpd/docs)) |

## The loop

![The loop of epistemic atomics in five steps. 1, ask slerpd what was decided, found or measured, with its source. 2, peek from far to near: a folder, a file's card, a function, each answer naming its source. 3, preview the edit with sedit: the lines removed and added, and a commit token. 4, commit it with sedit: it is written only if the file is still the one previewed. 5, enrol the report with slerpd in one call: the finding is recorded once, with its source, and the next question finds it.](diagrams/epistemic-atomics-loop.svg)

1. **Ask slerpd** what was decided, found or measured before reading files. One search
   answers a few ranked paragraphs with their ids and sources; `retrieve` opens a record
   whole, and `resolve` looks up an id, a path and line, a symbol or exact text.

   ```sh
   slerpd 'search "frame shown" in:docs,reports'
   ```

2. **Peek from far to near:** a folder as a tree, then a file, whole if it fits or as a
   card, then the one function.

   ```sh
   peek 'where; src/core; find present_frame in src -> card'
   peek 'show src/core/window/window.cpp at origin/main'
   ```

3. **Preview the edit with sedit.** The preview shows the lines it removes and adds, each
   with a token, and prints a commit token. Nothing is written.

   ```sh
   sedit open app.py --lines 10-13
   sedit replace app.py 'then' 'now' --count 2
   ```

4. **Commit it** by running the same command with the token from the preview. sedit writes
   it only if the file is still the one it previewed.

   ```sh
   sedit replace app.py 'then' 'now' --count 2 --commit <token>
   ```

5. **Enrol the report** when a study, a research job or a design is finished, with one call
   to slerpd. A short finding is a note instead.

   ```sh
   slerpd 'enroll <path.md> [tags] from <session or role>'
   slerpd 'notes add "<text>" from <source> scope <what it holds for>'
   ```

   Over MCP, the same line goes to the tool `mcp__<name>__cli`.

## What each tool guards against

### peek

- The call is one string that peek parses itself. No shell reads its words, so no glob,
  `$` or `!` in it is expanded by zsh or bash.
- `;` and newlines divide statements. Each statement answers under its own header, and a
  wrong statement does not stop the others. `->` passes what one step found to the next,
  so a chain never depends on text scraped from a shell pipe.
- Every answer's header names where it was read from: the working tree (with its branch,
  HEAD and changed paths), a commit (`at origin/main`), or plain files. `where` shows the
  checkout, the branch, HEAD, upstream, main and the changed paths. Main, HEAD and the
  working tree are never confused.
- Caps count what they cut, and a search that misses says where the name does occur.

[peek's usage page](https://github.com/malkuth-software/devtools/blob/main/peek/docs/usage.md)
has the grammar and the verbs.

### sedit

- A pattern replace names its exact count. Zero matches, or any other number, is an error
  that says how many there were and on which lines; `--all` accepts any number from one.
- Every edit is a preview first. The commit token names the file's revision before the
  edit and its content after it, so a write over a file nobody read, or over one that
  changed since the preview, is refused (exit code 3) and nothing is written.
- Line tokens name a line's number and its text, so an edit by line is refused once that
  line changes.
- The encoding, the BOM, the line endings and the final newline are kept as found; new
  lines take the ending of the lines beside them.

[sedit's usage page](https://github.com/malkuth-software/devtools/blob/main/sedit/docs/usage.md)
and [its common reference](https://github.com/malkuth-software/devtools/blob/main/sedit/docs/reference/common.md)
have the commands, the tokens and the exit codes.

### slerpd

- A decision, a measurement or a finding is written down once, with its source, as a page,
  an enrolled report or a note. One kept only in memory is lost with the conversation that
  held it.
- Conversations are never a source. slerpd never indexes conversations or transcripts.
- A result's percentage is how well its text matches the query, not whether it is true or
  current; every result names where it came from.
- slerpd edits only its own registered notes: never pages, reports or code.

[slerpd's documentation](https://github.com/malkuth-software/devtools/tree/main/slerpd/docs)
has the tiers, the commands and the notes.

## Setting up

From a checkout of [devtools](https://github.com/malkuth-software/devtools):

```sh
python3 -m pip install ./peek
python3 -m pip install ./sedit
python3 -m venv <folder>
<folder>/bin/pip install ./slerpd
```

peek and sedit need Python 3.9 or later, and slerpd Python 3.10 or later; all three use only
the standard library, and peek and slerpd read checkouts through `git` on the `PATH`. slerpd then needs a sources file, started
from the example in its package
([Install](https://github.com/malkuth-software/devtools/blob/main/slerpd/docs/install.md),
[Sources](https://github.com/malkuth-software/devtools/blob/main/slerpd/docs/sources.md)),
and an index:

```sh
<folder>/bin/slerpd index
```

Each project registers slerpd under its own short name, set as `[server] name` in the
sources file or with `slerpd serve --name <name>`; an agent then calls the tool
`mcp__<name>__cli`
([Register under a project's name](https://github.com/malkuth-software/devtools/blob/main/slerpd/docs/register.md)).

## What they are not

The devtools are not a harness. They orchestrate no agents and carry no messages between
agents. Each is a tool that explains its answers, and a person at a shell uses it the same
way an agent does.

## With Claude Code

Register slerpd as an MCP server under the project's name
([Register under a project's name](https://github.com/malkuth-software/devtools/blob/main/slerpd/docs/register.md#claude-code)):

```sh
claude mcp add --transport stdio --scope user <name> -- <folder>/bin/slerpd serve --name <name> --config <sources file>
```

peek and sedit are shell commands. Allow rules for them in Claude Code's settings
(`permissions.allow`, for example `Bash(peek *)` and `Bash(sedit *)`) let an agent call them without a prompt
each time. peek edits nothing. sedit writes a file only with `--commit`, and a project
decides whether that write is allowed without asking.
