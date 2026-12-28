---
name: pr-description
description: Write the title and description of a pull request for deltasim from what the branch actually commits - the commits, the diff against main and the linked issue - and create or update the PR with `gh`. Use when the user says "completá la descripción del PR", "escribí la description de la PR", "abrí la PR", "write the PR description", "fill PR #N", "refresh the PR body", or after pushing a branch that has no PR yet. The pre-push git hook (`.githooks/pre-push`) also runs it headless with `--stdout`, so a pushed branch gets its PR opened against main automatically.
model: sonnet
---

# PR description

Write a pull request's title and body from the committed changes of a branch, never from the
working tree, and in the repo's language (English).

## Modes

| Invocation                                         | What it does                                                                                                                                  |
| -------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------- |
| `/pr-description`                                  | The current branch against `main`. Draft, show, wait for "yes", then create the PR (none open) or `gh pr edit` it (one open).                 |
| `/pr-description <N>`                              | PR #N: its head branch and base. Draft, show, wait for "yes", then `gh pr edit N`.                                                            |
| `/pr-description --stdout <branch> <sha> [<base>]` | Headless, from `scripts/auto-pr.sh`. Print the result in the output contract below and nothing else. Never create or edit anything on GitHub. |

In the two interactive modes, talk to the user in Spanish; the PR text stays in English. Nothing is
created or edited on GitHub without an explicit "yes" in the conversation.

`<base>` is a git ref, `origin/main` by default; the PR itself targets the branch name (`main`).
Compare against the remote-tracking ref, never a local `main` that may be behind: a stale base
puts other people's commits in the diff. In the interactive modes, run `git fetch -q origin main`
first; in `--stdout` mode the script has already fetched.

## 1. Gather

Work from the commit (`<sha>`, or the branch tip), not from files on disk: the checkout may be on
another branch or hold uncommitted work. Run each command on its own, with no pipes, and limit
output with git's own flags.

```bash
git merge-base <base> <sha>                       # call it MB
git log --format='%h %s%n%b' MB..<sha>            # what the commits say
git diff --stat MB <sha>                          # what moved
git diff MB <sha> -- <path>                       # one area at a time on a large diff
git show <sha>:<path>                             # a file's surrounding code, at the commit
```

- **Linked issue.** Take the first number in the branch name (`feat/110-telemetry-...`,
  `fix/95-...`, `worktree-110-fuel-used`), then `gh issue view <N> -R emaforlin/deltasim`.
  If the branch has no number, look for `#N` in the commit messages. No issue found is fine: say
  nothing about one.
- **Existing PR** (interactive modes): `gh pr list --head <branch> --state open`. When one exists,
  read its body first; keep any section a human wrote that the diff does not contradict.

## 2. Title

The squash merge uses the PR title as the commit subject on `main`, so it follows the repo's commit
style (`git log origin/main --format=%s`):

`<type>(<scope>): <summary>`

- `type`: `feat`, `fix`, `refactor`, `perf`, `docs`, `test`, `build`, `ci`, `chore`.
- `scope`: the component that owns the change, as the repo names it: `telemetry`, `protocol`,
  `render_engine`, `skin_engine`, `dash_app`, `exporter`, `fw`, `simulation`, `tools`, `build`,
  `ci`, `docs`. Leave it out (`refactor: ...`) only when no single component owns the change.
- `summary`: lowercase imperative, no period, no issue number (GitHub appends `(#PR)`), at most
  72 characters for the whole title.

Examples from `main`: `fix(exporter): clear DTR and RTS when opening the serial port`,
`perf(build): disable lvgl demos and examples build`.

## 3. Body

```markdown
<One to three short paragraphs: what was wrong or missing, and what the branch does about it,
down to the mechanism. Plain prose, like PR #112. No "This PR ...".>

## Changes

- **<component>**: <what changed, with the path>.
- **<component>**: <...>

## Testing

- <Tests added or changed, by file and test name.>
- <The preset or command that runs them: `cmake --workflow --preset host-tests`, `idf.py build`.>
- <What only the board can show, and how to check it there.>

## Compatibility

- <Only the items that apply; drop the section when none do.>

Closes #<N>

🤖 Generated with [Claude Code](https://claude.com/claude-code)
```

- **Changes** goes one line per component, in data-flow order: `libs/protocol` → `libs/telemetry`
  → `libs/render_engine` / `skin_engine` / `dash_app` → `fw/` → `simulation/` →
  `telemetry_exporter/` → `tests/` → `docs/`. Work the diff did beyond the issue gets its own line,
  stated neutrally ("Also renames ...").
- **Compatibility** names what a reviewer must not miss:
  - `libs/protocol/telemetry_protocol.h` changed: the wire format moves, so the firmware and the
    exporter ship together. Say whether an older peer still parses the packets, as the header says.
  - A binding key, widget, field or color rule changed (`binding_table[]` in
    `render_formatters.c`, `skin_parser.c`, `skin_types.h`): the editor
    (`emaforlin/simracing-dash-editor`) follows. Name its companion issue if one references this
    issue (`gh issue list -R emaforlin/simracing-dash-editor --search "<N>"`).
  - Kconfig options or `fw/sdkconfig.defaults` changed.
- **Closes #N** only for the issue the branch is named after. A different issue the commits merely
  mention is `Related: #M`.
- Keep the footer line.

## Rules

- Every statement comes from the commits, the diff or the issue. If you did not see it, leave it
  out.
- Never write that tests or builds pass: this skill does not run them. Name the tests and the
  command that runs them.
- Name only paths the diff touches, plus at most a few it depends on that you read with `git show`.
- Do not paste the issue body or tick its acceptance criteria. Checking the branch against the
  issue is `/issue-conformance`.
- Length: 15 to 50 lines for most branches. Cut repetition between the summary and Changes before
  anything else.

## Output contract (`--stdout`)

Print exactly this, with nothing before or after it. `scripts/auto-pr.sh` parses the markers and
rejects anything else:

```
<<<TITLE
<the title, one line>
TITLE>>>
<<<BODY
<the body, as in section 3>
BODY>>>
```

## The pre-push hook

`.githooks/pre-push` runs on every `git push` to a GitHub remote. For each branch it pushes, other
than the base, it starts `scripts/auto-pr.sh` in the background and returns at once, so the push
never waits for it. The script:

1. waits for the `git push` process to exit, then checks with `git ls-remote` that the remote
   branch is at the pushed commit (a rejected push stops here);
2. stops if the branch already has an open PR (later pushes never touch its description), or if it
   has no commits ahead of `origin/main` after a `git fetch`;
3. runs `claude -p --model sonnet "/pr-description --stdout <branch> <sha> origin/main"` with
   read-only tools (`--permission-mode dontAsk`, git and `gh` read commands only, writes denied);
4. runs `gh pr create --draft --base <base> --head <branch>` with the title and body, and sends a
   desktop notification with the link when `notify-send` is available.

Install once per clone: `git config core.hooksPath .githooks`. Git resolves that path from the
root of each worktree, so a worktree on a branch without `.githooks/` runs no hook.

| Variable                | Effect                                                                                  |
| ----------------------- | --------------------------------------------------------------------------------------- |
| `PR_AUTOFILL=0`         | Skip for this push (`PR_AUTOFILL=0 git push`). `git push --no-verify` skips every hook. |
| `PR_AUTOFILL_BASE`      | Base branch (default `main`).                                                           |
| `PR_AUTOFILL_DRAFT=0`   | Open the PR ready for review; by default it opens as a draft.                           |
| `PR_AUTOFILL_DRY_RUN=1` | Generate and log the title and body; create nothing.                                    |

Logs: `$(git rev-parse --git-common-dir)/pr-autofill/<branch>.log`, one per branch, with `/` in
the branch name replaced by `_`; the raw skill output sits next to it as `<branch>.out`. To retry
by hand: `.claude/skills/pr-description/scripts/auto-pr.sh origin <branch> <sha>`.
