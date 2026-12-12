#!/usr/bin/env python3
"""Replay compile flags from an existing M4 Ninja tree for selected sources."""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed


def cache_value(cache_path: Path, key: str) -> str:
    pattern: str = key + ":"
    for line in cache_path.read_text().splitlines():
        if line.startswith(pattern):
            return line.split("=", 1)[1]
    raise RuntimeError("missing CMake cache value " + key)


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("sources", nargs="+")
    arguments: argparse.Namespace = parser.parse_args()

    build_dir: Path = arguments.build.resolve()
    source_root: Path = Path.cwd().resolve()
    old_root: Path = Path(cache_value(build_dir / "CMakeCache.txt", "CMAKE_HOME_DIRECTORY"))
    ninja: Path = Path(cache_value(build_dir / "CMakeCache.txt", "CMAKE_MAKE_PROGRAM"))
    compiler: str = cache_value(build_dir / "CMakeCache.txt", "CMAKE_CXX_COMPILER")
    commands: subprocess.CompletedProcess[str] = subprocess.run(
        [str(ninja), "-C", str(build_dir), "-t", "commands"],
        check=True,
        capture_output=True,
        text=True,
    )

    selected: dict[str, list[str]] = {}
    for line in commands.stdout.splitlines():
        words: list[str] = shlex.split(line)
        if not words or "-c" not in words or compiler not in words:
            continue
        source_index: int = words.index("-c") + 1
        if source_index >= len(words):
            continue
        source_path: Path = Path(words[source_index])
        try:
            relative_source: str = source_path.relative_to(old_root).as_posix()
        except ValueError:
            continue
        if relative_source in arguments.sources:
            selected[relative_source] = words

    missing: list[str] = [item for item in arguments.sources if item not in selected]
    if missing:
        raise RuntimeError("Ninja has no compile command for: " + ", ".join(missing))

    log_path: Path = source_root / ".build" / "m4-compile-replay.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    failures: list[tuple[str, int]] = []

    def replay_source(relative_source: str) -> tuple[str, int, str]:
        words = selected[relative_source]
        replay: list[str] = []
        index: int = 0
        while index < len(words):
            word: str = words[index]
            if word in ("-o", "-MT", "-MF"):
                index += 2
                continue
            if word in ("-MD", "-MMD", "-c"):
                index += 1
                continue
            if word == "-include-pch" and index + 1 < len(words):
                pch_path: Path = Path(words[index + 1])
                pch_source: Path = pch_path.with_suffix(".hxx")
                if pch_source.exists():
                    replay.extend(("-include", str(pch_source)))
                else:
                    replay.extend((word, str(pch_path)))
                index += 2
                continue
            if str(old_root) in word:
                word = word.replace(str(old_root), str(source_root))
            if word.startswith("-fplugin-arg-gui_forms_casts-root="):
                word = "-fplugin-arg-gui_forms_casts-root=" + str(source_root)
            replay.append(word)
            index += 1
        replay.append("-fsyntax-only")
        command_text: str = shlex.join(replay)
        source_log: Path = log_path.with_name(log_path.stem + "-" + relative_source.replace("/", "_") + ".log")
        with source_log.open("w") as log_file:
            log_file.write("$ " + command_text + "\n")
            log_file.flush()
            result: subprocess.CompletedProcess[bytes] = subprocess.run(
                replay, cwd=build_dir, stdout=log_file, stderr=subprocess.STDOUT
            )
        return relative_source, result.returncode, str(source_log)
    results: list[tuple[str, int, str]] = []
    with ThreadPoolExecutor(max_workers=6) as executor:
        futures = [executor.submit(replay_source, source) for source in arguments.sources]
        for future in as_completed(futures):
            results.append(future.result())

    with log_path.open("w") as log_file:
        for relative_source, return_code, source_log in sorted(results):
            log_file.write(relative_source + " rc=" + str(return_code) + " log=" + source_log + "\n")
            if return_code != 0:
                failures.append((relative_source, return_code))
    for relative_source, return_code, source_log in sorted(results):
        if return_code != 0:
            print("failed:", relative_source, "log:", source_log, file=sys.stderr)
        else:
            print("syntax checked:", relative_source)
    if failures:
        print("failed:", len(failures), "of", len(results), "units; summary:", log_path, file=sys.stderr)
        return 1
    print("log:", log_path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
