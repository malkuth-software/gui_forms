# Make and build an app

A GUI.Forms application starts from the devkit's app template and builds against a
prebuilt GUI.Forms SDK. GUI.Forms itself is never compiled for it, on a developer's
machine or in CI. The devkit's
[Using it with a product](https://github.com/malkuth-software/gui_forms_devkit/blob/main/docs/using-with-a-product.md)
is the full reference; this page is the shortest path, with what each step leaves behind.

## Make it

From the directory that will hold the app:

```sh
git clone https://github.com/malkuth-software/gui_forms_devkit
sh gui_forms_devkit/harness/bootstrap.sh new-app taskboard --license proprietary --licensor "Example Org"
```

On Windows, run `powershell -File gui_forms_devkit\harness\bootstrap.ps1` with the same arguments.

`new-app` renders the template into `taskboard/`, makes the first commit on `main`, and
adds no remote. The app holds:

| File | What it is |
|---|---|
| `src/`, `tests/`, `CMakeLists.txt` | a small form and its tests, named after the app |
| `devkit.toml` | the GUI.Forms pin: a major version and a floor |
| `harness.lock` | the devkit commit the app builds with |
| `build.py` | the one build command, locally and in CI |
| `LICENSE`, `THIRD_PARTY_NOTICES.md` | the app's license, and what any distribution of it carries for GUI.Forms |

Make the app from a devkit commit that is on GitHub. `harness.lock` names it, and a
clone of the app elsewhere fetches that commit.

## Build it

`build.py` reads GitHub's release list. With `gh` on `PATH` it asks through `gh`, which
must be signed in (`gh auth login`, or `GH_TOKEN` set); with no `gh` it uses GitHub's
public API directly.

```sh
cd taskboard
python3 build.py --jobs 4
```

`build.py` resolves the pin to one green GUI.Forms build, downloads that build's SDK,
checks its SHA-256, sets up the toolchain and runtime, configures with CMake and Ninja
into `.build/native-<platform>/`, builds, and runs the tests (under `xvfb-run` on a Linux
machine with no display). The resolved build is recorded in
`.ci/gui_forms-resolved.json`, and the build environment in `.ci/local-build-env.sh` and
`.ps1`.

The first build on a machine also builds the C++ runtime once, on macOS and Linux, in a few
minutes. Later builds compile only what changed: the build uses ccache with the same
settings CI uses ([Fast, reproducible builds](../building/fast-builds.md)).

## Push it

```sh
gh repo create example-org/taskboard --private --source . --push
```

The repository is ready for CI: [Add CI to an app](ci-for-an-app.md).

## The pin

`devkit.toml` pins GUI.Forms by major version with a floor (`minimum`). A build uses
the GUI.Forms build it resolved, recorded in `.ci/gui_forms-resolved.json`, and moves only
with one of these:

```sh
python3 build.py --resolve          # the newest green build in the pin's range
python3 build.py --floor            # the build at the pin's minimum
python3 build.py --revision <sha>   # that GUI.Forms commit's build exactly
```

GUI.Forms does its best not to make breaking changes, it is moving toward a stable ABI,
and there have been few changes since 1.0. Raise `minimum` in the commit that first uses
newer API; `--floor` then proves the app builds at the floor.

## See also

- [Consume the SDK](../user/consume-the-sdk.md): the CMake package an app links.
- [GUI.Forms atomic cached CI](atomic-cached-ci.md): why the second build is fast.
- The devkit's [Troubleshooting](https://github.com/malkuth-software/gui_forms_devkit/blob/main/docs/troubleshooting.md).
