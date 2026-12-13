"""Replay a sanitizer configuration in a separate workspace with read-only dependencies."""
import json
import os
from pathlib import Path
import subprocess
import sys

baseline, workspace = (Path(arg).resolve() for arg in sys.argv[1:])
config = json.loads((baseline / "ci_build-configure.json").read_text())
command = config["command"]
original = Path(command[command.index("-S") + 1])
source = workspace / "gui_forms"
build = workspace / "build"
workspace.mkdir(exist_ok=True)
if not (workspace / "template_harness").exists():
    (workspace / "template_harness").symlink_to(original.parent / "template_harness")
if not source.exists():
    source.symlink_to(Path.cwd())
if source.resolve() != Path.cwd().resolve() or baseline == build.resolve():
    raise RuntimeError("Expected an isolated build of the current mirror")
env = os.environ.copy()
env.update({k: v for k, v in config["environment"].items() if v})
compiler = next(line.split("=", 1)[1] for line in (baseline / "CMakeCache.txt").read_text().splitlines()
                if line.startswith("CMAKE_CXX_COMPILER:"))
env["PATH"] = str(Path(compiler).parent) + ":/opt/homebrew/bin:" + env["PATH"]
env["HARNESS_TOOLCHAIN_CACHE"] = str(original.parent / ".toolchain")
command = [arg.replace(str(original), str(source)) for arg in command]
command[command.index("-B") + 1] = str(build)
command = [arg for arg in command if not arg.startswith("-DCMAKE_INSTALL_PREFIX=")]
command.extend(["-DCMAKE_INSTALL_PREFIX=" + str(workspace / "sdk"),
                "-DGUI_FORMS_STX_PREFIX=" + str(baseline / "stx-package")])
for label, args in (("configure", command), ("build", ["cmake", "--build", str(build), "-j", "7", "--", "-k", "20"])):
    log = workspace / (label + ".log")
    print(label, log, flush=True)
    with log.open("w") as output:
        status = subprocess.run(args, env=env, stdout=output, stderr=subprocess.STDOUT)
    if status.returncode:
        print("\n".join(log.read_text().splitlines()[-24:]))
        sys.exit(status.returncode)
print("Build passed")
