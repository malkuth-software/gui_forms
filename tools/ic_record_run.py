#!/usr/bin/env python3
"""Moved to template_harness: harness/ic_record_run.py (harness.lock pins the commit).

Records the model-checker runs tools/ic/model_checks.toml lists into
proofs/ic/model_checks.json, which tools/ic_declarations.py merges into the
obligations (IC; docs/ic_declarations.md section 9 in template_harness):

    python3 -B tools/ic_record_run.py --config tools/ic/project.toml record [--only ID]

A forwarding shim, as tools/ic_declarations.py is.
"""
import harness_link

if __name__ == '__main__':
    harness_link.run_tool('ic_record_run')
else:
    harness_link.forward_import('ic_record_run')
