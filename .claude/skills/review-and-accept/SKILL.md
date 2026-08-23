---
name: review-and-accept
description: Two-phase branch gate — run a code review for correctness and quality, then audit the result against its GitHub issue for spec conformance, and finish with one merge verdict. Use when asked to "review and check the issue", "is this branch ready to merge", "full review of #N", "check this PR against the ticket", or before opening or merging a PR for an issue-backed branch.
---

# Review and accept

A branch is ready to merge when two independent things hold: **the code is correct**, and **it is the code the issue asked for**. Either one alone passes branches that should not merge — a flawless implementation of the wrong scope, or the right feature with a race in it.

Run both, in order, then reconcile them into a single verdict.

## Phase order is not arbitrary

Code review first, conformance second:

1. Review can **change the tree** (`--fix`). Conformance must audit the final state, not a superseded one.
2. Review can invalidate a criterion that looked met. "Two commands in one window both execute" reads as satisfied until review finds the drain loop exits early. Conformance alone would have marked it met.
3. It resolves the boundary cleanly. `issue-conformance` deliberately refuses to report bugs and emits a pointer to `/code-review` instead. Here that pointer is already discharged — **drop it**, the review ran.

Run both phases inline, sequentially, in this session. Do not spawn subagents; the second phase depends on the first's outcome and both need the same change-set context.

## Step 0 — Resolve the target once

Establish the issue number and the change set before either phase, and reuse them for both.

```bash
git log --oneline main..HEAD
git diff main...HEAD --stat
git diff --stat                       # uncommitted work is in scope for both phases
gh issue view <N> --json title,body,labels,state,comments
```

Argument forms:

- `<N>` — issue number, current branch.
- `<N> --level <low|medium|high|max>` — review depth passed through to phase 1.
- No argument — infer the issue from the branch name (`feat/46-...` → 46) and confirm before spending a full run on a guess.

If the branch has no issue, say so and run phase 1 only. Do not invent a spec to audit against.

**`/code-review ultra` cannot be launched from here.** It is user-triggered and billed. If the branch warrants it, finish this workflow at the level requested and tell the user to run `/code-review ultra` themselves.

## Phase 1 — Code review

Invoke the `code-review` skill at the requested level (default `medium`). Follow its own instructions and reporting format.

Then, before moving on:

- If findings were applied (`--fix`), **re-run the test suite** and note the result. Phase 2 audits the fixed tree.
- Hold the finding list. Do not present the final verdict yet.

## Phase 2 — Issue conformance

Invoke the `issue-conformance` skill for issue `<N>`. Follow its instructions, with two adjustments from running inside this workflow:

- Reuse the change set and issue checklist from step 0 rather than re-deriving them.
- Skip its closing "run `/code-review` for correctness" pointer.

## Step 3 — Reconcile

The two phases can collide. Resolve before reporting:

- **Same defect, both phases.** Report once, in the phase that explains it better. A missing `BuildSystemCommandPacket()` is a conformance finding (a deliverable was skipped), not a review finding (nothing is wrong with the code that exists).
- **Review finding on out-of-scope code.** If phase 2 flags a change as scope creep and phase 1 found a bug in that same change, say so together — the cheapest fix is often deleting the unasked-for code, not repairing it.
- **A criterion met only by out-of-scope work.** Flag explicitly. It means the issue's stated boundary was wrong, and that is a decision for the user, not a defect.
- **Review finding inside deliberately inert code.** Deprioritize. A bug in a branch the issue specifies as "log unsupported and do nothing" is latent, not live.

## Step 4 — One verdict

Report in three sections. Do not emit two disconnected reports — the merged verdict is the deliverable.

1. **Verdict** — one of **ship** / **ship with follow-ups** / **do not merge**, with the one or two findings that drive it. Lead with this.
2. **Blocking** — merged and deduped across both phases, ordered by consequence. Tag each `[correctness]` or `[conformance]` so the user knows which lens caught it.
3. **Non-blocking** — follow-ups, scope-creep observations, and the verified list: acceptance criteria that hold, and the test result.

Verdict rules:

- Any unmet acceptance criterion → **do not merge**, unless the user has already accepted it as a follow-up.
- A correctness bug on a live path → **do not merge**.
- Scope creep alone → **ship with follow-ups**, unless it is work the issue explicitly deferred and left half-built, which is blocking: the issue deferred it for a stated reason, and a partial version silently voids that reason.
- Unverifiable criteria (right-looking code nothing can exercise) → **do not merge**. An untestable criterion is an unmet one.

Keep the report proportional. A clean branch gets a three-line verdict and the verified list.
