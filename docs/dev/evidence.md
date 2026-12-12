# Reproduce a measurement

Start with the operation you want to measure. Record its inputs, the host,
the compiler and the build options. Keep the same workload when comparing
two implementations.

## Find an experiment

A source comment such as `notes:results/…` points to the `gui_forms` branch
of the project’s notes repository.

| Location | What to look for |
|---|---|
| [Results](https://github.com/malkuth-software/notes/tree/gui_forms/results) | The run command, environment and raw JSON, CSV or log files |
| [Experiments](https://github.com/malkuth-software/notes/tree/gui_forms/experiments) | The question, workload and alternatives measured |
| {src}`manifests/` | Artifact identities and the inputs used by downstream projects |

## Compare two runs

1. Match the build configuration, processor architecture and input size.
2. Repeat the recorded command and keep its output alongside the baseline.
3. Check that the two runs produced equivalent output before comparing
   time or memory use. Report the units and the number of repetitions.

See the [roadmap](roadmap.md#validation-records) for validation records.
