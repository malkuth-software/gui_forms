(tools-docs-query)=
# Query the documentation

The documentation in `docs/` is the description of GUI.Forms. Two tools keep
it the one place to look: `tools/docs_query.py` finds the sections that answer
a question, and `tools/check_md_outside_docs.py` keeps notes from collecting
beside the code.

## Find what the documentation says

`tools/docs_query.py` takes words or a question and prints the matching
sections of `docs/`, best first: the file and line range, the page and the
heading, and the section's lines that hold the words.

```sh
python3 tools/docs_query.py scroll copy viewport
python3 tools/docs_query.py --limit 3 --full "first frame ceiling"
python3 tools/docs_query.py --json notify_presented
```

- It reads the sources Sphinx builds: the MyST pages and the generated API
  pages (`docs/api/`), without the paths `docs/conf.py` excludes
  (`exclude_patterns`). A section runs from one heading to the next; a
  heading inside a fenced block is not one.
- It ranks sections by how often they hold each word, weighing rarer words
  more and counting a word in the heading or the page title extra; a section
  that holds the words as one phrase ranks higher. Common words (the, what,
  how) are not ranked.
- `--limit` sets how many sections it prints (5), `--lines` how many
  matching lines each shows (6), `--full` prints each section whole, and
  `--json` prints the sections with their text for a program to read.
- It needs only Python's standard library and answers in under a second on
  the tree. It exits 1 when nothing matches.

An agent working in the repository runs it the same way: the answer is the
documentation's own text, with its file and line.

## Keep notes in the documentation

`tools/check_md_outside_docs.py` fails when a `.md` file outside `docs/` is
not on `tools/md_outside_docs.txt`. Each entry in that list names a path and,
after ` -- `, why it stays: a file GitHub or a licence requires, a tool's own
input or output, or the notes of an example or tool beside its sources. An
entry with no reason, or for a file that no longer exists, fails too.

```sh
python3 tools/check_md_outside_docs.py
```

Anything else a contributor writes about how GUI.Forms works goes into the
page of `docs/` it belongs to, where `docs_query.py` finds it.

The `docs-notes` workflow (`.github/workflows/docs-notes.yml`) runs the check
and both tools' tests on every pull request.

## Where it lives

- {src}`tools/docs_query.py`, tested by {src}`tools/test_docs_query.py`.
- {src}`tools/check_md_outside_docs.py` and {src}`tools/md_outside_docs.txt`,
  tested by {src}`tools/test_check_md_outside_docs.py`.
