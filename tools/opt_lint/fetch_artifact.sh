#!/bin/sh
# Downloads this repository's newest unexpired Actions artifact named <name>
# into <directory>, for the optimisation lint's unwind pass (README.md, "CI").
# The macOS objects' evidence and the exception facts come from two workflows
# that run side by side; each uploads its half and then looks for the other's,
# so whichever finishes second runs the pass. An artifact is listed as soon as
# its upload step ends, also while its run is still going.
# Usage: sh tools/opt_lint/fetch_artifact.sh <name> <directory>
# Needs GH_TOKEN with actions: read and GITHUB_REPOSITORY.
# Exit status: 0 downloaded; 3 no such artifact yet (not an error); other
# values are failures of gh or unzip.
set -eu
name="$1"
out="$2"
id="$(gh api "repos/$GITHUB_REPOSITORY/actions/artifacts?name=$name&per_page=20" \
    --jq '[.artifacts[] | select(.expired | not)][0].id // empty')"
if [ -z "$id" ]; then
    echo "opt_lint: no artifact $name yet"
    exit 3
fi
mkdir -p "$out"
gh api "repos/$GITHUB_REPOSITORY/actions/artifacts/$id/zip" > "$out/artifact.zip"
unzip -q -o "$out/artifact.zip" -d "$out"
rm -f "$out/artifact.zip"
echo "opt_lint: artifact $name ($id) in $out"
