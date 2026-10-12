---
name: Feature, refactor or chore
about: New behavior, a refactor, build or CI work - anything that is not a defect
title: '<scope>: '
labels: enhancement
---

<!-- Title: `<scope>: <summary in lowercase imperative>`. The scope is the component that owns
     the change as the repo names it (dash_app, skin_engine, render_engine, telemetry,
     telemetry_exporter, protocol, libs) or a cross-cutting area (build, ci, docs, repo, cleanup).
     No `feat:` / `fix:` prefixes - those belong on commits.

     Aim for 30-80 lines. Padding reads as thoroughness, which is why it survives self-review:
     for each paragraph, name the decision it changes for whoever picks this up. If there is
     none, it is context you gathered rather than context they need. -->

## Context

<!-- Where the problem lives, with `path/file.c` L120-148 pointers, and what the code does today.
     Quote the code's own comments when they explain a decision this issue revisits. -->

<!-- Then why it matters, as consequences rather than adjectives - one bullet each, and do not
     restate them in a second block further down: -->

- **<The consequence, in bold.>** <The mechanism behind it, specifically.>
- **<Another one.>** <...>

## Proposal

<!-- The design, decided. Prose plus a sketch of the structs, signatures or JSON involved -
     contracts only, no implementation bodies. If two designs are genuinely in play, pick one,
     argue for it, and put the other under "To decide" with a named tiebreaker. -->

```c
/* the shape and the contract, with a comment where the meaning is not obvious */
```

- <What moves where, and what each side keeps.>
- <The consequence for the other platform / the other build system.>
- <How it becomes testable - name the test directory.>

<!-- Dependencies, if any: "Depends on #68 (for `libs/` and the injected LVGL lock)." -->

## To decide

<!-- Real open questions only, phrased so an answer is actionable, with the thing to check named.
     Zero is fine. An item followed by its own answer ("Assumed: 500 ms") is a decision, not a
     question - move it into the Proposal. -->

- [ ] <...>

## Acceptance criteria

<!-- `issue-conformance` later walks a BRANCH against this list. Each line must be closeable by
     reading the branch or running a command in it. Three ways a criterion goes unauditable:
       - it asks a human to do something to the issue ("attach the logs here") - that is a step
         in the Proposal, not a criterion;
       - it defers to a "To decide" box that is still open;
       - it names a platform it is not true on - the simulation passes NULL LVGL lock ops, host
         tests freeze the clock via ESP_COMPAT_FROZEN_CLOCK, and no host test can show tearing.
     Five to eight lines that together mean "finished". Leave the boxes unchecked. -->

- [ ] <Names a file, symbol, test or observable behavior, and is false in a recognizable way.>
- [ ] <Include the boring ones: protocol structs still matching the exporter, both build systems
      still configuring, the docs line that still describes the old behavior.>

## Related

<!-- Dependency order among issues, or what this is part of. Check `gh issue list --state all`
     first - a real pass, not memory. -->

<!-- Before submitting: this goes on the board. A refined issue belongs in "Ready for pick up"
     with story points and a size; see .claude/skills/issue-writer/references/estimating.md for
     the scale anchored on this repo's merged work. -->
