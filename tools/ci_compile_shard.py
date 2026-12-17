#!/usr/bin/env python3
"""Compile one shard of a configured tree's toolkit objects, for a compiler cache another job links from.

  python tools/ci_compile_shard.py --build-dir <tree> --shard K/N [--jobs J] [--target NAME ...]

A cold Linux x64 native build is about 151 minutes of compile work, which
four cores spread over 38 minutes (gui_forms #501, job 143451295569); the
job's budget is 30. Two thirds of that work (core, controls, drawing and the
rest the build-time tools link) is the closure of the build-time tools, which
needs no generated header before it compiles: those tools generate them. So
N jobs each configure the same tree as the build job (tools/ci_build.py
--compile-shard, the same options and the same paths), compile every Nth
object of that closure through ccache, and hand their compiler caches to
the build job (native.yml's compile-shards job), which then hits for them and
compiles only the rest. ccache entries are content-addressed files, so the
union of the shards' caches is a valid cache; a shard that failed or never
ran costs the build job hits, never a wrong object.

The closure is read from ninja itself (`ninja -t commands <targets>`, every
command that builds the targets, in any ninja): each command's `-o` output
with an object suffix. The targets are the build-time tools (TOOL_TARGETS,
cmake/HostTools.cmake's list); one this tree does not define is left out.
The objects are sorted and dealt round-robin, so each shard gets an even
share of every library. An object's order-only inputs (a generated header
the library itself reads, such as the stock icon records) are built by
ninja in every shard that needs them: small next to the share.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import shlex
import subprocess
import sys

OBJECT_SUFFIXES: tuple[str, ...] = ('.o', '.obj')
# The build-time tools whose objects every later compile waits for
# (cmake/HostTools.cmake): the form compilers link gui_forms_controls and
# with it the core.
TOOL_TARGETS: tuple[str, ...] = ('gui_forms_stock_icon_generator', 'gui_forms_form_compiler',
                                 'gui_forms_form_compiler_lab', 'gui_forms_theme_check')


def parse_shard(text: str) -> tuple[int, int]:
    """(K, N) from "K/N", with 1 <= K <= N; ValueError otherwise."""
    parts: list[str] = text.split('/')
    if len(parts) != 2 or not parts[0].isdigit() or not parts[1].isdigit():
        raise ValueError(f'a shard is K/N, such as 1/2, not {text!r}')
    index: int = int(parts[0])
    count: int = int(parts[1])
    if count < 1 or index < 1 or index > count:
        raise ValueError(f'shard {text}: K must be 1 to N')
    shard: tuple[int, int] = (index, count)
    return shard


def defined_targets(listing: str) -> set[str]:
    """The target names of `ninja -t targets all` output ("name: rule" lines)."""
    names: set[str] = set()
    line: str
    for line in listing.splitlines():
        parts: list[str] = line.rsplit(': ', 1)
        if len(parts) == 2:
            names.add(parts[0].strip())
    return names


def command_objects(commands: str) -> list[str]:
    """The object outputs (`-o` values with an object suffix) of `ninja -t commands` output, sorted, once each."""
    objects: set[str] = set()
    line: str
    for line in commands.splitlines():
        words: list[str]
        try:
            words = shlex.split(line)
        except ValueError:
            # A command shlex cannot split (an unbalanced quote) is no compile.
            continue
        index: int
        for index in range(len(words) - 1):
            if words[index] == '-o' and words[index + 1].endswith(OBJECT_SUFFIXES):
                objects.add(words[index + 1])
    result: list[str] = sorted(objects)
    return result


def shard_objects(objects: list[str], index: int, count: int) -> list[str]:
    """Shard index of count (1-based): every count-th object of the sorted list, starting at the index-th."""
    ordered: list[str] = sorted(objects)
    chosen: list[str] = []
    position: int
    for position in range(index - 1, len(ordered), count):
        chosen.append(ordered[position])
    return chosen


def ninja_output(build_dir: Path, *arguments: str) -> str:
    text: str = subprocess.check_output(['ninja', '-C', str(build_dir), *arguments], text=True, encoding='utf-8',
                                        errors='replace')
    return text


# A Windows command line holds at most 32767 characters (CreateProcess), and a
# shard's objects can name more: they go to ninja in batches well below that.
COMMAND_CHARACTERS: int = 24000


def command_batches(objects: list[str], limit: int = COMMAND_CHARACTERS) -> list[list[str]]:
    """The objects in order, in batches whose names and separators stay within limit characters."""
    batches: list[list[str]] = []
    current: list[str] = []
    length: int = 0
    for name in objects:
        if current and length + len(name) + 1 > limit:
            batches.append(current)
            current = []
            length = 0
        current.append(name)
        length += len(name) + 1
    if current:
        batches.append(current)
    return batches


def compile_shard(build_dir: Path, index: int, count: int, jobs: int,
                  targets: tuple[str, ...] = TOOL_TARGETS) -> int:
    """Builds shard index of count of the targets' objects in build_dir; returns ninja's status.

    A tree that defines none of the targets, or whose closure holds no
    object, compiles nothing and passes: the shard only saves the build job
    work."""
    defined: set[str] = defined_targets(ninja_output(build_dir, '-t', 'targets', 'all'))
    present: list[str] = [target for target in targets if target in defined]
    if not present:
        print('ci_compile_shard: the tree defines none of ' + ', '.join(targets) + '; nothing to compile', flush=True)
        return 0
    objects: list[str] = command_objects(ninja_output(build_dir, '-t', 'commands', *present))
    chosen: list[str] = shard_objects(objects, index, count)
    print(f'ci_compile_shard: shard {index}/{count}: {len(chosen)} of the {len(objects)} objects of '
          + ', '.join(present), flush=True)
    if not chosen:
        return 0
    status: int = 0
    for batch in command_batches(chosen):
        completed: subprocess.CompletedProcess[bytes] = subprocess.run(
            ['ninja', '-C', str(build_dir), '-k', '0', '-j', str(jobs), *batch], check=False)
        if status == 0:
            status = completed.returncode
    return status


def main(argv: list[str] | None = None) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, required=True, help='a configured ninja tree')
    parser.add_argument('--shard', required=True, help='K/N: this shard and the number of shards')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--target', action='append', default=[],
                        help='a target whose objects are dealt (default: the build-time tools); repeatable')
    args: argparse.Namespace = parser.parse_args(argv)
    shard: tuple[int, int]
    try:
        shard = parse_shard(args.shard)
    except ValueError as error:
        parser.error(str(error))
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    targets: tuple[str, ...] = tuple(args.target) if args.target else TOOL_TARGETS
    status: int = compile_shard(args.build_dir, shard[0], shard[1], args.jobs, targets)
    return status


if __name__ == '__main__':
    sys.exit(main())
