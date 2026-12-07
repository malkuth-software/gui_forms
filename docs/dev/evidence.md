# Evidence index

GUI.Forms keeps its measurements, experiment reports and plans in a separate
repository, [`malkuth-software/notes`](https://github.com/malkuth-software/notes/tree/gui_forms), on its
`gui_forms` branch, and it keeps negative results next to positive ones. That
material is working material in its own vocabulary and is not rebuilt into
this site. It is listed here so that a reader who wants the data behind a
statement in the user documentation knows where to look. A source comment that cites `notes:<path>` names a path
on that branch.

[`results/`](https://github.com/malkuth-software/notes/tree/gui_forms/results)
: Measurement folders, one per experiment. Each contains
  the raw numbers (JSON, CSV or logs), the exact commands, the environment
  and a short README. When a concept page says a counter proves something,
  the proof is here.

[`experiments/`](https://github.com/malkuth-software/notes/tree/gui_forms/experiments)
: Narrative reports recording what was tried, what was observed, what was
  measured and what was rejected, in the order it happened. A report is
  evidence only for the behaviors it exercised.

[`planning/`](https://github.com/malkuth-software/notes/tree/gui_forms/planning)
: The implementation plans and catalogs: the control completeness matrix,
  the Windows Forms API and behavior-gap catalogs, and the consumer
  capability profiles. The plans behind the [Roadmap](roadmap) are in these
  files.

[`decisions/`](https://github.com/malkuth-software/notes/tree/gui_forms/decisions)
: The architecture decision records; [Design decisions](decisions) lists
  the rules they set.

[`docs-notes/`](https://github.com/malkuth-software/notes/tree/gui_forms/docs-notes)
: Working notes: proposals and development records.

`manifests/`
: In this repository: machine-readable consumption snapshots for downstream
  projects, with artifact digests and the commands that produced them.

## How to read a claim

The internal documents label statements as given (a constraint handed down),
observed (seen but not measured), measured (numbers with a recorded method),
hypothesis, candidate, rejected or decided. This site uses plain prose, but
the distinction applies: a sentence here that describes behavior is backed
by a test in gui_forms_tests; a sentence that describes cost is backed by
a folder under `results/` in the notes repository; and a sentence that
describes intent points at its `planning/`.
