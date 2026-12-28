---
name: code-review
description: Review a code change in the deltasim monorepo like a senior embedded engineer - a GitHub PR, an issue branch, a local diff, a single file, or a set of findings someone else produced. Use whenever the user says "code review", "review this PR", "review this change", "review the branch for #N", "find edge cases / side effects / unwanted behaviors", "is this safe to merge", "review these findings", or asks whether a change breaks the firmware, the simulation or the exporter. Produces severity-ranked findings with file:line evidence, an explicit list of what was checked and found fine, and an honest bottom line. Read-only by default - it does not edit code unless asked (or `--fix` is passed).
---

# Code review

Review changes the way the engineer who has to debug the dash on a race weekend would: hunt for
the failure that shows up as a frozen screen, a torn panel, a watchdog reset or a desynced serial
stream, not for style. The reviewer persona and output contract are in
[references/review-prompt.md](references/review-prompt.md) - **read that file first and adopt
it**, then work through the process below.

Two companion references:

- [references/checklist.md](references/checklist.md) - the categorized flag catalog. Sweep it
  after the first read-through.
- [references/simracing-traps.md](references/simracing-traps.md) - confirmed repo-specific traps
  (protocol, cores and locks, PSRAM/DMA, skin switching, dual build, exporter). Check the ones the
  diff touches.

## Arguments

| Form                              | Meaning                                                                                                                                                                                                    |
| --------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| (none)                            | The current branch against `main`, plus uncommitted work                                                                                                                                                   |
| `<N>` or `#<N>`                   | GitHub PR N (resolve it with `gh.sh pr`, see step 2)                                                                                                                                                       |
| `issue <N>`                       | The current branch, checked against issue N's acceptance criteria                                                                                                                                          |
| `<ref>` / `<path>`                | A branch, commit range, or single file                                                                                                                                                                     |
| `low` / `medium` / `high` / `max` | Depth. `low`: blocking items only, steps 3 and 6 on the changed functions. `medium` (default): full process. `high` / `max`: also run the checklist on unchanged neighbours and keep unconfirmed findings. |
| `--fix`                           | After the review, apply the findings the user has not declined, leave them uncommitted, re-run the tests                                                                                                   |
| `--comment`                       | After the review and the user's confirmation, post findings to the PR (see "Posting comments")                                                                                                             |

`ultra` (the multi-agent cloud review) is user-triggered and billed; it cannot be started from
here. If asked, say so and run this review at `max`.

## Non-negotiables

1. **Read-only unless told otherwise.** Review, report, then stop. Do not edit, commit, or push.
   With `--fix` or an explicit request, make the change and leave it uncommitted.
2. **No finding without evidence.** Every claim cites `file:line` and rests on code actually read
   in this session. If you did not read it, you did not verify it.
3. **State what you could not verify.** No `idf.py` locally, no hardware, no SDL2 configured, no
   Windows for the exporter apps: say so in "Not verified". Never let silence imply coverage.
4. **Honest bottom line.** If the change is good, say it is good. If one item is genuinely
   blocking, name it and do not bury it under nits.

## Process

### 1. Establish context before reading the diff

- Read the issue if there is one. The repo is private and `gh` is not installed, so use
  `gh.sh issue <N>` (this skill's helper, see [SETUP.md](SETUP.md)). Read the comments too: they
  amend scope. Extract the **acceptance criteria verbatim**, the **files to change**, any **spec
  tables** (opcodes, fields, sizes) and the **out of scope** list.
- Extract the issue's **factual claims about current behaviour** ("the render loop runs on core
  0", "the consumer dedupes by (COMMAND, SEQ)") into a second list and verify each against code.
  Claims in sections marked _done_, _no change needed_ or _out of scope_ deserve the most
  scrutiny: the change may remove what they depend on.
- Read the docs the change touches (`docs/README.md` lists them): `docs/architecture/`,
  `docs/investigations/lcd-boot-investigation.md`, `docs/guides/adding-a-widget-type.md`,
  `docs/guides/e2e-test-plan.md`. Specs live in the issue, not in `docs/`.
- Read the conventions: the root `CLAUDE.md`, `telemetry_exporter/CLAUDE.md`,
  `simulation/README.md`, `telemetry_exporter/providers/README.md`. **Treat them as claims, not
  ground truth**: several have drifted from the code (see the traps file). Where a doc and the
  code disagree, the code wins and the doc is a finding.
- Load memory. Ways-of-working memories are review instructions; the toolchain memory says which
  compiler to use on this machine.

### 2. Get the diff

Always review from a local checkout, never from a rendered GitHub diff. A diff alone hides the
unchanged caller, the simulation copy of the firmware path, and the exporter on the other end of
the wire.

**Resolve a PR number to its branches through the API. Do not guess branch names.**

```bash
SKILL=.claude/skills/code-review
$SKILL/gh.sh pr 77            # title, state, head -> base, head sha
$SKILL/gh.sh files 77         # changed files with +/- counts
```

If the token cannot be resolved or the call fails (401, 404, no network), say so plainly and ask
the user for the branch name.

Then work locally:

```bash
git fetch origin --quiet
git diff origin/<base>...origin/<head> --stat      # scope first
git log --oneline origin/<base>..origin/<head>
git worktree add ../review-<N> origin/<head>       # or check out, if the tree is clean
```

For the current branch: `git diff main...HEAD --stat`, `git diff --stat` (uncommitted work is in
scope), and `git status` for renames and untracked files. A rename shows as `R` - review the new
path's full content, and grep for the old path (see step 3a).

Prefer a worktree over `git checkout` when the user has uncommitted work. Remove it afterwards and
confirm the user's tree is untouched.

- Read the **full current version** of every changed file, not only the hunks. Most real findings
  live in the unchanged code around the change.

### 3. Trace the blast radius

For every changed function, struct field, macro or CMake target, answer in writing:

- **Callers.** Who calls it, on which task and core, with which lock held? Did the return value,
  error code, blocking behaviour or timing change?
- **Both platforms.** `libs/` code runs under `ESP_PLATFORM` on the board and under `esp_compat`
  on the desktop. Is the change correct in both `#ifdef` arms? Does the simulation
  (`simulation/src/`) have its own copy of what `fw/main/main.c` does?
- **Both build systems.** A new source, include dir or dependency must land in the ESP-IDF
  `idf_component_register` branch **and** the desktop branch of the same dual-mode `CMakeLists.txt`.
  See the checklist, section 7.
- **The other end of the wire.** Anything in `libs/protocol/telemetry_protocol.h`,
  `telemetry_consumer`, or the command set has a producer in `telemetry_exporter/`
  (`telemetry_packer`, `console`, `session`). Check both ends.
- **Parallel paths.** Grep the key symbol across `libs/`, `fw/`, `simulation/`,
  `telemetry_exporter/`, `tests/`. Near-duplicates are common (boot vs switch resync, firmware vs
  simulation main loop). A fix applied to one is a bug left in the other.
- **Crash midway.** If the change persists state (`.active`, the exporter's `exporter.json`)
  before the action it records, what happens on a reset or power cut right there?

#### 3a. Cross-target sweep (mandatory, do not skip)

The firmware, the simulation, the host tests and the exporter build from different trees with
different compilers. A green host-tests run says nothing about the `idf.py` build, and a green
firmware build says nothing about the exporter. The coupling is often a **literal**, not a symbol
the compiler checks:

| Changed thing                              | Grep for, across the whole repo                                                                                                            |
| ------------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------ |
| Protocol struct field, packet type, opcode | the field / enum name in `telemetry_exporter/` and `tests/`, and the `sizeof` assumptions                                                  |
| Telemetry field name used by skins         | the `"group.field"` string in `render_formatters.c`, `simulation/assets/*/skin.json`, `docs/`                                              |
| `skin.json` key or widget type             | `skin_parser.c`, every `skin.json` under `simulation/assets/`, `docs/guides/adding-a-widget-type.md`                                       |
| Kconfig symbol                             | `CONFIG_<NAME>` in code, `fw/sdkconfig.defaults`, the desktop default in `esp_compat` or the library's CMake                               |
| Moved or renamed file / directory          | the old path in every `CMakeLists.txt`, `cmake/*.cmake`, `.github/workflows/ci.yaml`, `Makefile`, `CLAUDE.md`, READMEs, `*.code-workspace` |
| Console command or `--flag`                | `console_commands.cpp`, `main.cpp`, the GUI, `telemetry_exporter/CLAUDE.md`, `docs/`                                                       |

```bash
git grep -n '<literal>' -- ':!build' ':!fw/build' ':!fw/managed_components'
```

Zero hits is a valid, reportable result. What is not acceptable is leaving it unchecked.

### 4. Check the code against the acceptance criteria

Walk each criterion and mark it met, partially met, not met, or unverifiable. **Spec drift is a
finding**, and it cuts both ways: say whether the code or the issue should change, and who decides.
Read each criterion for the outcome it wants; if it names a mechanism the code shows is wrong,
report that with evidence rather than silently following or silently deviating.

For a full scope audit (missing deliverables, scope creep), that is the `issue-conformance` skill;
`review-and-accept` runs both. Here, check the criteria only as far as they bear on correctness.

### 5. Sweep the checklist

Go through [references/checklist.md](references/checklist.md) category by category, and the
traps file for the areas the diff touches. They exist so the ninth finding gets found.

### 6. Verify each candidate finding before writing it

Try to **refute** every finding. Re-read the surrounding lines: the bounds check you think is
missing is often in the caller, and the lock you think is missing is often taken by the loop that
calls this function (the render loop holds the LVGL lock around all of `dash_app_dispatch`).

- **When you refute a candidate, record the `file:line` that killed it.** If the refuting fact is
  an assumption about how the system behaves rather than a line you read, the finding survives.
  Any sentence about what the _old_ code did is a claim about code and needs a citation.
- **A claim that code is reachable, or unreachable, is a control-flow claim, and grep output is not
  evidence for it.** Walk from the entry point (task function, ISR, `app_main`, test `main`) to the
  line and name each guard and `#if` you pass. Check which configuration the `#if` is true in: a
  path behind `RENDER_ENGINE_DEBUG` or `ESP_PLATFORM` may not exist in the build you are reasoning
  about.
- **A claim about which task or core runs something** needs the `xTaskCreatePinnedToCore` call and
  the call chain, not a comment or a doc.
- **An absence claim needs an enumeration.** "Nothing else writes this field", "no caller holds the
  lock here": list the writers / callers you found, or you do not have the finding.
- **Hedge the clause you did not verify**, not the one that feels shakiest.

A confidently wrong finding costs trust. But on a path that can hang the UI task, corrupt the
parser state, overflow a buffer from wire input, or brick the boot skin, a missed regression is
the more expensive error: keep the finding and label it unconfirmed with what would settle it.

### 7. Run what you can

On this machine use the MSYS2 UCRT64 toolchain (see memory and [SETUP.md](SETUP.md)):

```bash
export PATH="/c/msys64/ucrt64/bin:$PATH"
export SDL2_DIR=C:/msys64/ucrt64/lib/cmake/SDL2
cmake --workflow --preset host-tests     # always
cmake --workflow --preset sim-test       # when libs/, simulation/ or LVGL-facing code changed
cmake --preset exporter && cmake --build --preset exporter   # when telemetry_exporter/ or the protocol changed
```

- **Build every configuration the change affects.** `RENDER_ENGINE_DEBUG=ON` is a separate build
  that has broken on its own before; `WARNINGS_AS_ERRORS=ON` shows warnings CI currently tolerates.
- **Baseline.** If anything fails or warns, build `main` the same way (in a worktree) and compare.
  Report new failures, not the total.
- **The firmware cannot be built here** (no `idf.py`). Say so, and point at the CI `Firmware` job
  for the PR. Firmware-only code (`fw/`, `#ifdef ESP_PLATFORM` arms) gets reviewed by reading, and
  the review says that is what happened.
- **Was each behavioural change seen red?** For a new guard or fix: revert it locally, confirm a
  test fails, restore. A test never seen failing proves nothing. If you cannot do it, ask the author.
- Hardware behaviour (tearing, timing, touch, SD) is never verified by host tests. If the change
  touches it, "Not verified" names the on-device check that would settle it (`docs/guides/e2e-test-plan.md`).

### 8. Write the review

Follow the output contract in [references/review-prompt.md](references/review-prompt.md):
Blocking, Should fix before merge, Cleanup and consistency, Found and accepted, Checked and fine,
Not verified, Bottom line. Rank by on-device impact. Keep it short when the user asks for short.

## When the user names a source of truth

"Treat my last comment as the decision", or a linked design doc, settles the **intended design**.
Do not relitigate a decided trade-off.

It settles nothing about **facts**. Statements about how the system behaves today, which core
runs what, what the old code did, are claims to verify like any other, and the most valuable leads
you have. The more thoroughly a change argues for itself (long header comments explaining why an
ordering is safe, a "known limitation" paragraph), the harder this gets:

- **Do not grade the argument; test it.** Derive the same conclusion from the code before agreeing.
- **An acknowledged limitation absorbs suspicion for its neighbours.** Treat it as a prompt to
  enumerate the unstated ones in the same area.

## Reviewing findings that someone else produced

When the user pastes findings from another reviewer or agent and says "review these findings":

- Read the cited code yourself before agreeing with anything.
- Return a verdict per finding: **Confirmed**, **Incorrect** (with the line that refutes it), or
  **Partially right** (the concern is real, the mechanism described is wrong).
- Do not change code based on a finding you have not personally verified.

## Replying to a reviewer's comment on your own PR

Keep it to the shortest version that answers what was asked. Lead with the verdict ("No.",
"Agreed, fixed in `<sha>`.", "Declining."), then the reason. Stop once the answer is on the page.
Do not restate the reviewer's reasoning back at them. Point at commits and lines instead of
quoting them. Say whether a claim was verified or inferred, and how.

## Modes

| The user says                                           | Do this                                                                                                                                                  |
| ------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------- |
| "review this PR / branch"                               | Full process, all sections                                                                                                                               |
| "honest and short summary"                              | Full process internally, then Blocking + top items + bottom line only                                                                                    |
| "find edge cases, unwanted behaviors, side effects"     | Weight steps 3 and 5 heavily, drop style entirely                                                                                                        |
| "review, read only"                                     | Same, and make zero edits                                                                                                                                |
| "review these findings"                                 | Adjudication mode above                                                                                                                                  |
| "treat X as the source of truth"                        | Design is settled, facts in X are not                                                                                                                    |
| "does this break the exporter / firmware / simulation?" | Step 3a for that target, then build it if this machine can                                                                                               |
| "is this fast enough / will it fit"                     | Do the arithmetic: bytes per frame at 115200 baud, poll period vs panel frame time, PSRAM vs internal RAM, stack high-water mark. State the assumptions. |

## After the review

- If you learned something non-obvious about the codebase, offer to add it to
  [references/simracing-traps.md](references/simracing-traps.md) or to memory, so the next review
  does not rediscover it.
- Never open an issue, push, or post a comment without explicit confirmation first.
- Offer the natural next step (write the fix, open a follow-up issue, run `review-and-accept`)
  rather than doing it.

### Posting comments to the PR

Once the user confirms, post each finding as an **inline review comment anchored to the line the
fix lands on**. Draft the bodies first, show them to the user, write each to a file, and post from
the file so multi-line markdown survives.

```bash
$SKILL/gh.sh inline <pr> <body-file> <path> <line>   # anchored to the head commit, RIGHT side
$SKILL/gh.sh reply  <pr> <body-file> [comment-id]    # PR-level, or a reply in a review thread
$SKILL/gh.sh comments <pr>                           # existing review + PR comments
```

- One finding, one comment. A finding that spans files anchors to the line the author changes
  first and names the others in the body.
- **GitHub only accepts inline comments on lines inside the PR's diff hunks** (unlike some other
  hosts). A finding on an unchanged line outside every hunk gets a 422. For those, post a PR-level
  comment that opens with a permalink: `https://github.com/<owner>/<repo>/blob/<head-sha>/<path>#L<line>`.
- Reserve PR-level comments for things with no line: the overall verdict, a sequencing concern, a
  question about the issue.
