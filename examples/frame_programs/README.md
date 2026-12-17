# Frame programs example

This example goes with [GUI.Forms frame programs](../../docs/user/frame-programs.md).
It drives its frame headless and runs as a test in the repository's own
build (`gui_forms_example_two_kinds_frame`).

- `notes_document.cpp` is an ordinary GUI.Forms program with one multiline
  text box. Run by a frame it is a document of kind `notes`: it marks
  itself unsaved as the text changes, gives the frame its text as the
  recovery copy, and takes a copy back when one is offered.
- `counter_document.cpp` is an ordinary GUI.Forms program with a counting
  button and its own model tool, `counter_add`. Run by a frame it is a
  document of kind `counter`; the frame registers `counter_add` once for
  the kind, with a required `document`.
- `two_kinds_frame.cpp` is the frame: both documents side by side, each in
  a process of its own. It waits for both, lists them as a model's
  `documents` tool would, and closes the frame the way a frame does, each
  document's own save question in turn.

Each document runs with the frame's rights: a document's crash ends that
document only, which is integrity, not security.
