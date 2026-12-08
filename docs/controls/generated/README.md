# Generated control indexes

The files in this directory (`by-function.md`, `alphabetical.md`, `members.md` and `not-covered.md`) are rendered from `manifests/controls.json` by `python3 tools/control_registry.py render`; `tools/test_control_registry.py` fails when they are stale. Do not edit them by hand: change the registry and re-run the renderer.

`schema.md` is rendered from `manifests/control-schema.json` by `python3 tools/control_schema.py render`; `tools/test_control_schema.py` fails when it is stale. The manifest itself is written by `gui_forms_gallery_pages_tests` from the run-time registry (set `GUI_FORMS_CONTROL_SCHEMA_WRITE=1`).

`winforms-divergences.md` is rendered from `manifests/winforms-divergences.json` by `python3 tools/winforms_divergences.py render`; `tools/test_winforms_divergences.py` fails when it is stale or when an entry is incomplete. Record a new difference from Windows Forms by adding an entry to the manifest and re-running the renderer.

`members.md` and `not-covered.md` read `manifests/members.json`, the member manifest, which `python3 tools/control_registry.py members` writes from the registry, the schema, the public headers and stage W's Windows Forms catalogue; `members --check` fails when the manifest and the registry disagree.
