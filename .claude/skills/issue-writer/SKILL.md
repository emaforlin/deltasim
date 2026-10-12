---
name: issue-writer
description: Turn a short, informal request into a refined GitHub issue for this repo - investigate the code, ask only the blocking questions, write the functional spec in the house format (Context / Proposal / To decide / Acceptance criteria / Related), create it with `gh` and place it on the project board with an estimate. Use whenever the user describes something they want built, changed, fixed or tracked, in English or Spanish: "create an issue for...", "crea un issue", "abri un ticket", "arma el spec de esto", "anota esto como follow-up", "convierte esto en issue", "refina el issue #N", "pasalo a ready for pick up". Also use when a code review finding, a TODO, or out-of-scope work discovered mid-task should become a ticket. Always shows the draft and waits for explicit approval before anything is created or edited on GitHub.
---

# Issue writer

A ticket in this repo is a contract, not a reminder. Two sibling skills read it back later:
`issue-conformance` audits a branch against this issue's acceptance criteria, and
`review-and-accept` turns that audit into a merge verdict. Every criterion written here is
something a third party will later try to prove **from the branch** - so a criterion that cannot
be proven that way silently disarms that whole gate.

Hold this standard: **someone who was not in this conversation should be able to implement the
issue, and someone else should be able to prove from the code that it was implemented.**

## Pick the mode first

| The user... | Mode |
| --- | --- |
| describes work they want done and tracked | **Refined** (default) |
| says "follow-up", "anota esto", "para despues", or you hit out-of-scope work mid-task | **Stub** |
| points at an existing issue and asks to refine, expand, estimate or promote it | **Refine #N** |

The three modes map onto the board: a **stub** lands in `Backlog` with no estimate, a **refined**
issue goes to `Ready for pick up` with story points and a size, and **Refine #N** is exactly the
promotion from the first state to the second. If it is genuinely ambiguous, ask - a stub costs the
user a second pass later, a refined issue costs them a few questions right now.

---

## Mode: refined issue

### 1. Restate the goal in one sentence

Before reading any code, say what changes for whoever uses the dash once this ships. If you cannot
write that sentence from the request, the request names a solution without a problem - ask what
breaks or what is missing today, and work from that answer instead.

### 2. Investigate, then ask

The issues in this repo are strong because they argue from the code: real paths, real line ranges,
real quoted comments. That evidence is also what makes the proposal credible to the person who
implements it six weeks later. Gather, in parallel:

- The components the request touches - grep for the symbols, then read the actual call sites.
- `CLAUDE.md` for the architecture boundaries this work has to respect (`libs/` portability,
  `fw/` board code, the dual build system, `esp_compat`).
- `docs/` when design material for the area already exists, and `tests/` plus
  `simulation/tests/` for coverage that already proves or disproves the premise.
- Existing issues: `gh issue list --state all --limit 40`, plus `gh issue view N` on anything that
  looks adjacent. This catches duplicates before you write 60 lines, and it is where the `Related`
  section comes from.

Cite the line you actually read, and re-open the file to confirm the number before you publish -
pointers that land two lines off survive review but waste the next reader's time. Numbers get the
same treatment: check a claimed heap or bandwidth figure against `fw/sdkconfig.defaults` before
asserting it, because a quantity that cannot be true on this hardware discredits the rest of a
sound issue.

You are done investigating when you can cite a `file:line` for every factual claim you intend to
make, and can name the files an implementer would open first. **If the code contradicts the user's
premise, that contradiction is the issue** - say what the code actually does, and do not promote a
suspicion to a root cause to make the ticket look finished.

### 3. Ask only the blocking questions

Blocking means the answer changes the shape of the proposal, and the code and docs cannot settle
it. Ask at most five, in one batch, after investigating - questions asked before reading the code
are usually questions the code already answered.

Blocking, typically:
- Which component owns the new behavior (and whether it has to stay LVGL-free / board-free).
- Anything that crosses the wire: protocol structs, packet types and the exporter must stay in sync,
  so a format decision is expensive to reverse.
- Scope boundaries - whether an adjacent, costly item is in or out.
- Per-skin vs global, persisted vs runtime-only: user-visible semantics you cannot infer.

Not blocking: names, log levels, default values, test file placement, anything a reviewer can
change in one line. Decide those from the repo and keep a short ledger of what you decided and
why - *"Not asked, decided from the repo: timeout 1.5 s, matching the heartbeat interval."* A
question you ask and then answer yourself in the same breath was never blocking; the ledger is
what you want in its place. Only surface a decision under `To decide` if reversing it later would
be costly.

Use `AskUserQuestion` with concrete options and the consequence of each. Open prose questions hand
the design work back to the user, which is precisely the work they delegated.

### 4. Write the draft

Read [references/house-style.md](references/house-style.md) and follow it - it holds the title
convention, both body templates, the label rules, how to write criteria that survive an audit, and
what to cut.

If the investigation shows the request is several independent pieces of work, say so and propose
splitting it into N issues with a suggested order, rather than writing one ticket nobody can close.
Issues #65 through #70 are that pattern done well.

### 5. Estimate it

A refined issue carries story points and a size, because `Ready for pick up` means someone can
plan it, not merely read it. Read [references/estimating.md](references/estimating.md) - it
anchors the scale on this repo's own merged work, so estimates stay comparable across tickets
instead of drifting with each conversation. Put the number, the size and the one-line reason in
the draft you show the user; it is the part they are most likely to overrule, and the cheapest
thing for them to correct before the issue exists.

### 6. Show the draft and stop

Print the title, the labels, the board placement (status, points, size) and the full body in the
chat, then wait. Creating an issue is public and notifies people, so it needs an explicit yes -
not an inferred one. Count the body's lines before showing it, and if it runs past the house band
in `house-style.md`, cut first - padding is cheapest to remove before anyone has read it.

Offer the two cheap alternatives: adjust the draft, or save it to a file for hand-editing.

### 7. Create it, then place it on the board

Write the body to a file in the scratchpad directory and pass `--body-file`; shell quoting mangles
multi-line bodies, backticks and `$` on Windows.

```bash
gh issue create --title "<scope>: <summary>" --body-file <path> --label enhancement
python .claude/skills/issue-writer/scripts/project_board.py place \
    --issue <number> --status "Ready for pick up" --points 5 --size L
```

The helper discovers the board and its field and option IDs at runtime, so renamed columns do not
break it; run it with `fields` to see what the board actually offers. Projects v2 needs a token
scope the repo scope does not include - if it reports that, relay the one-line fix
(`gh auth refresh -s project`) and, since the issue itself already exists, tell the user plainly
which column, points and size to set by hand rather than leaving them to discover it.

Report the issue URL. Then, if the new issue depends on or unblocks an open one, offer to post a
cross-reference comment on that issue - the dependency chain is only useful if it is readable from
both ends.

---

## Mode: stub

The point of a stub is to capture work before it is lost, with enough evidence that refining it
later does not mean rediscovering everything. Ten to fifteen lines, no invented spec:

```markdown
**Status:** not refined - spec pending.

<One or two sentences: what is wrong or missing, and why it matters.>

**Where:** `path/file.c:120-148`, `path/other.h:31`
**Came from:** #69 (review of the skin-switch path) / PR #81 / conversation on 2026-10-12

## To refine
- <the open question that a refined version has to answer>
- <the thing that needs measuring or reading before a proposal exists>
```

Keep the same title convention and apply a label, so the stub is findable later. It goes on the
board in `Backlog` with **no points and no size** - an estimate on an unrefined ticket is a guess
that later reads as a commitment:

```bash
python .claude/skills/issue-writer/scripts/project_board.py place --issue <number> --status Backlog
```

Still show the draft before creating - it is fifteen lines, the approval costs nothing.

Do not fabricate acceptance criteria to make a stub look complete, and do not invent an opcode, a
struct or a packet type it might need. `issue-conformance` will later audit a branch against
whatever is written there as if it were meant, so an honest empty section beats a plausible
invented one. If you know only the symptom, write the symptom.

---

## Mode: refine #N

```bash
gh issue view N --json title,body,labels,comments
```

Keep the original problem statement's intent, and re-verify every `file:line` it cites - code moves,
and a stale pointer is worse than none. Then run the refined flow above and apply it:

```bash
gh issue edit N --body-file <path> --title "<scope>: <summary>"
python .claude/skills/issue-writer/scripts/project_board.py place \
    --issue N --status "Ready for pick up" --points 3 --size M
```

`place` is idempotent enough to re-run on an issue already on the board: adding an existing item
returns the same item id, and the field edits then move it out of `Backlog` and set the estimate.

Preserve what is still true, including the author's framing of the problem. If your investigation
contradicts the stub, say so explicitly in `Context` rather than quietly dropping it - the person
who wrote the stub saw something, and the refined issue should explain what it turned out to be.
Drop the `**Status:** not refined` line, and keep the `Came from` pointer as part of `Related`.

---

## Before you call it done

- Every claim in `Context` has a `file:line` behind it, you opened those lines, and the numbers
  are the ones you read.
- Every acceptance criterion can be closed by reading the branch or running a command in it -
  nothing that depends on a human attaching something to the issue, and nothing that depends on a
  `To decide` item still being open.
- A criterion that names a platform is true on that platform: the simulation holds no LVGL lock,
  the firmware has no SDL window, and host tests freeze the clock.
- The body is inside the house length band, and nothing in it restates a section above it.
- `Related` reflects a real `gh issue list` pass, not memory.
- Board placement matches the mode: refined to `Ready for pick up` with points and size, stub to
  `Backlog` with neither.
- Nothing was created or edited on GitHub without an explicit yes.
