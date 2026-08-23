---
name: issue-conformance
description: Check implemented code against a specific GitHub issue — which deliverables and acceptance criteria are actually met, and what the branch does that the issue never asked for. Use when asked to "review the code against issue #N", "does this match the ticket", "did we implement everything in #N", "what did we add that wasn't in the issue", or to audit scope creep on a feature branch. This is a spec-conformance audit, NOT a code review — it does not hunt for bugs.
---

# Issue conformance audit

Compare what a branch actually implements against what a specific issue actually asked for. Three questions, in this order:

1. **Missing** — the issue asked for it, the code does not have it.
2. **Unverifiable** — the code has it, but no acceptance criterion can be demonstrated end-to-end because a dependency is absent.
3. **Unexpected** — the code has it, the issue never asked for it (especially work the issue explicitly deferred).

## Scope boundary — read this before starting

This skill audits **conformance to a spec**. It does not audit code quality.

| Report | Do not report |
|---|---|
| An acceptance criterion is not met | A logic bug in code that does meet its criterion |
| A file in "Files to change" was never touched | A race condition, off-by-one, leak, or UAF |
| A specified opcode/field/API is absent | Naming, formatting, comment density, missing EOF newline |
| Behavior the issue put out of scope was built anyway | A more efficient way to write the same thing |
| A new public API appears that no issue text implies | Test quality, coverage depth, assertion style |
| A constant contradicts the number the issue specified | A constant that is self-consistent but poorly chosen |

If a real bug is noticed in passing, do not investigate it and do not put it in the findings list. Add one line at the end: "Noticed but out of scope for this audit — run `/code-review` for correctness." That's it.

The line is: **"the issue says X, the code does Y"** is in scope. **"the code does Y, and Y is wrong"** is not.

## Step 1 — Load the issue, including comments

```bash
gh issue view <N> --json title,body,labels,state,comments
```

Comments amend scope. A comment may move something out of scope, split it into a follow-up ticket, or add a constraint that is not in the body. Read them.

Build an explicit checklist before looking at any code. Extract:

- **Acceptance criteria** — usually a bullet list; each bullet is one checklist row.
- **Files to change** — treat as a deliverables list. A listed file with no diff is a finding on its own.
- **Spec tables** — opcode/field/status tables. Each row with a "Status: implement" is a checklist row. Rows marked "spec only" or "partial" have a *different* expected behavior; check for that behavior, not for the feature.
- **Out of scope** — this becomes the search list for step 4.
- **Stated numbers** — sizes, depths, timeouts, ranges, byte offsets. Check each against the constant in the code.

## Step 2 — Establish the change set

```bash
git log --oneline main..HEAD
git diff main...HEAD --stat
git diff --stat            # uncommitted work counts too
```

Then read the actual diffs, per area. Include uncommitted changes — they are part of what is being audited.

## Step 3 — Verify each checklist row against code, not against the diff

Read the implementation. Do not conclude a criterion is met because a commit message, a comment, or a test name says so.

- A test named `test_x_works` passing proves the test passes. Read the test body to see whether it exercises the criterion as written.
- Build and run the test suite when one exists — a criterion backed by a passing test is stronger evidence than reading. Report the pass/fail count.
- Trace the full path a criterion describes. If the criterion says "a frame switches the screen," follow the frame from the wire to the screen switch and confirm every link exists.

Mark each row: **met** / **partially met** / **not met** / **unverifiable**.

"Unverifiable" is its own outcome and is worth reporting: the code looks right but a missing piece elsewhere means nothing can exercise it. A missing host-side sender, an absent config flag, a stub that no caller reaches.

## Step 4 — Hunt for the unexpected

This is the half that gets skipped. Walk the diff again asking only: *does the issue ask for this?*

Look for:

- **Deferred work done anyway.** Take the issue's "Out of scope" list and grep the diff for it. Work the issue explicitly deferred, appearing in the branch, is the highest-value finding in this class — it is usually half-done (the easy half), and it silently invalidates the reason the issue gave for deferring it.
- **New public API** — functions, structs, enum members, headers — that no checklist row implies.
- **Behavior changes in files the issue never listed.**
- **Constants and limits** the issue did not specify, especially where they interact with ones it did.
- **Stale claims.** A branch that changes X while comments and docs elsewhere still assert the old X. Check comments that quote the issue's own reasoning — if the branch changed the fact the reasoning rests on, the comment is now wrong.

Classify each as:

- **Scope creep** — new behavior/API the issue never asked for. Report it.
- **Necessary consequence** — not in the issue, but required to make a checklist row work. Report it briefly as an observation, not a problem.
- **Incidental** — reformatting, typo fixes, comment rewording, mechanical churn. **Do not report.** A diff full of reflowed lines is noise; say "the rest of the diff is reformatting" once and move on.

## Step 5 — Report

Order findings by how much they change what the user does next. For each:

- What the issue said, quoted or cited by section.
- What the code does, cited as `file.c:line`.
- The consequence, concretely — which acceptance criterion fails, which dependent ticket is blocked, what a user would observe.

Close with a short **Met, verified** list naming the criteria that hold, and the test result if a suite was run. This is not filler — it is the other half of the answer, and it tells the user what they do not need to revisit.

Keep the whole report proportional to what was found. A clean branch deserves a short report.

## Argument handling

- `<N>` alone — audit the current branch against issue N, diffed against the repo's main branch.
- `<N> <ref>` — audit `<ref>` (branch, tag, or commit range) instead of the current branch.
- No argument — infer the issue number from the branch name (e.g. `feat/46-...` → 46) and confirm the number with the user before spending a full audit on a guess.
