#!/usr/bin/env bash
# Decides which CI jobs a pull request needs, from the paths it changes.
#
#   git diff --no-renames --name-only HEAD^1 HEAD | .github/scripts/ci_filter.sh
#   .github/scripts/ci_filter.sh --all
#
# Reads one path per line on stdin and prints key=true|false for each job, the
# format of $GITHUB_OUTPUT. --all prints every key true without reading stdin.
# Fails open: a path no list knows, or no paths at all, runs every job.
set -euo pipefail

firmware=false
host_tests=false
simulation=false
exporter=false
companion=false

all() {
    firmware=true
    host_tests=true
    simulation=true
    exporter=true
    companion=true
}

if [ "${1:-}" = --all ]; then
    all
else
    seen=false
    while IFS= read -r path || [ -n "$path" ]; do
        [ -n "$path" ] || continue
        seen=true
        case "$path" in
            .github/workflows/* | .github/scripts/* | libs/*)
                all ;;
            # tests/ builds the preflight's verdict and line (preflight_core).
            fw/preflight/*)
                firmware=true; host_tests=true; simulation=true ;;
            # Compiled into the exporter, whose libraries tests/ builds. No firmware
            # build reads it.
            fw/release_key.pub.pem)
                host_tests=true; simulation=true; exporter=true; companion=true ;;
            fw/*)
                firmware=true ;;
            CMakeLists.txt | CMakePresets.json | cmake/* | telemetry_exporter/*)
                host_tests=true; simulation=true; exporter=true; companion=true ;;
            tests/* | tools/*)
                host_tests=true; simulation=true ;;
            # Its job packs the exporter of the same commit, from that job's artifact; so
            # wherever companion is true, exporter is too.
            companion/*)
                exporter=true; companion=true ;;
            simulation/*)
                simulation=true ;;
            # Inert: nothing any job builds or runs reads these.
            docs/* | .claude/* | .github/ISSUE_TEMPLATE/* | README.md | CLAUDE.md | Makefile | \
                CONTRIBUTING.md | SECURITY.md | CODE_OF_CONDUCT.md | THIRD_PARTY_NOTICES.md | \
                LICENSE | LICENSING.md | \
                .clang-format | .clangd | .gitignore | .worktreeinclude | simracing-dash.code-workspace)
                ;;
            *)
                all ;;
        esac
    done
    [ "$seen" = true ] || all
fi

echo "firmware=$firmware"
echo "host_tests=$host_tests"
echo "simulation=$simulation"
echo "exporter=$exporter"
echo "companion=$companion"
