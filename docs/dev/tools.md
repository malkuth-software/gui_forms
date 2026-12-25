# Repository tools

This page lists the scripts and programs under `tools/` that a contributor
runs. Commands run from the repository root. Each Python script prints its full options with
`--help`.

The shared CI tools and the checkers (`check_house_style.py`,
`check_lifetime_rules.py`, `check_state_machines.py`, `windows_toolchain.py`,
the `ci_*.py` tools and the rest that `tools/harness_link.py` lists) live in
template_harness, checked out beside this repository at the commit
`harness.lock` pins. Their `tools/` paths below are forwarding shims to it:
[GUI.Forms builds through template_harness](../building/template-harness.md).


- [Generate documentation and declarations](tools-generate.md). Refresh the reference, control registry and ABI declarations after a public API change.

- [Check source and ABI compatibility](tools-check.md). Check a change against the house style and source rules. Compare the ABI before you accept a change to a public declaration.

- [Build, package and distribute](tools-build.md). Configure a build, check the installation and inspect platform packages.

- [Run measurements and maintain CI](tools-measure.md). Choose a reproducible workload, record the environment and diagnose a CI run.

- [Query the documentation](tools-docs-query.md). Find the sections of the documentation that answer a question, and keep notes in the documentation.

```{toctree}
:hidden:

tools-generate
tools-check
tools-build
tools-measure
tools-docs-query
```
