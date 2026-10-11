# Setup

The skill works without any of this for reviewing a local diff. The setup is what lets it read
issues, resolve a PR number to its branches, and post findings back to GitHub, and what lets it
build the presets on this Windows machine.

## 1. Location

The skill lives at `.claude/skills/code-review/` in the repo, so it is shared with everyone who
checks the repo out. `gh.sh` is called by its path:

```bash
.claude/skills/code-review/gh.sh pr 77
```

## 2. GitHub access

The repo (`emaforlin/simracing_dash`) is private and the `gh` CLI is not installed, so `gh.sh`
talks to the REST API with curl. It needs `bash`, `curl` and `python` (any 3.x; set `$PYTHON` if it
is not on `PATH` as `python`). `jq` is not needed.

Token, first match wins:

1. `$GH_TOKEN` or `$GITHUB_TOKEN`.
2. `git credential fill` for `github.com`, which returns whatever Git Credential Manager already
   stores from your normal `git push`. Usually nothing to do.

The token needs read access to contents, issues and pull requests (classic `repo` scope, or a
fine-grained token with Contents, Issues and Pull requests: read). Posting comments (`inline`,
`reply`) needs Pull requests: write as well. Read-only is enough if you only want the review in
the terminal.

`gh.sh` never prints the token; it is passed to curl over stdin.

## 3. Toolchain for running the checks

The `gcc` on the default `PATH` (`C:\mingw32`, GCC 7.3) is too old for the exporter's C++20. Use
MSYS2 UCRT64:

```bash
export PATH="/c/msys64/ucrt64/bin:$PATH"
export SDL2_DIR=C:/msys64/ucrt64/lib/cmake/SDL2
cmake --workflow --preset host-tests
cmake --workflow --preset sim-test
```

`idf.py` is not installed, so the firmware is built only by the CI `Firmware` job. The review says
so in "Not verified" whenever firmware-only code changed.

## 4. Check it

```bash
.claude/skills/code-review/gh.sh pr 77
```

A title, state and branch pair means you are done. 401: the token is wrong or expired. 403/404:
the token cannot see the private repo (missing scope).

## Name clash with the built-in `/code-review`

Claude Code ships a built-in `code-review` skill. This project skill has the same name, so inside
this repo it is the one `/code-review` runs, and the `review-and-accept` skill's phase 1 uses it.
The built-in's cloud `ultra` mode is user-triggered either way. Rename this folder (and the `name:`
in `SKILL.md`) if you want both available side by side.
