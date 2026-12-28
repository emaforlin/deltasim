# House style for deltasim issues

Read this before drafting. The conventions below are extracted from the repo's own issues:
see #64, #68, #69, #70 and #76 for features and refactors, #47 and #48 for defect work.

The same three shapes live in `.github/ISSUE_TEMPLATE/` (`feature.md`, `defect.md`, `stub.md`)
for whoever files an issue by hand in the web form. Creating with `--body-file` bypasses them, so
this file stays the source of truth - but when a rule here changes, change the template comment
too, or the manual path quietly drifts from what the audit expects.

## Contents

- [Title](#title)
- [Labels](#labels)
- [Body: feature, refactor or chore](#body-feature-refactor-or-chore)
- [Body: defect](#body-defect)
- [Writing acceptance criteria](#writing-acceptance-criteria)
- [Code sketches](#code-sketches)
- [Multi-item issues](#multi-item-issues)
- [Length](#length)

## Title

`<scope>: <summary in lowercase imperative>`

The scope is the thing that changes, named as the repo names it: a library (`dash_app`,
`skin_engine`, `render_engine`, `telemetry`, `telemetry_exporter`, `protocol`, `libs`), or a
cross-cutting area (`build`, `ci`, `docs`, `repo`, `cleanup`). Pick the component that owns the
change, not the one that reports the symptom.

The summary says what the issue does, concretely enough to be recognizable in a list of thirty:

- `dash_app: share system-command dispatch between firmware and simulation`
- `telemetry_exporter: CLI reads exporter.json (car -> skin map and saved settings)`
- `skin_engine: fix skin teardown - stale binding table, leaked widget user_data, inverted unload order`
- `libs: move portable libraries out of fw/components, single esp_compat, inject the LVGL lock`

A parenthetical or an em-dash clause is the house way to carry the specifics. Avoid Conventional
Commit prefixes (`feat:`, `fix:`) - those belong on commits; the older issues that use them are
the exception, not the pattern. No trailing period, no `[WIP]`, no owner names.

## Labels

Only the labels that exist are used; do not invent new ones without asking.

| Label           | When                                                     |
| --------------- | -------------------------------------------------------- |
| `enhancement`   | new behavior, refactors, build and CI work - the default |
| `bug`           | something behaves wrong today                            |
| `documentation` | docs are a deliverable of the issue, not a side effect   |

Combining is normal: #65 is `bug, documentation`, #70 is `documentation, enhancement`. Do not set
milestones, assignees or projects unless the user asks.

## Body: feature, refactor or chore

```markdown
## Context

<Where the problem lives, with `path/file.c` L120-148 pointers, and what the code does today.
Quote the code's own comments when they explain a past decision this issue revisits.>

<Then why it matters, as consequences rather than adjectives. One bullet per consequence:>

- **<The consequence, in bold.>** <The mechanism behind it, specifically.>
- **<Another one.>** <...>

## Proposal

<The design, decided. Prose plus a code sketch of the structs, signatures or JSON involved.>

- <What moves where, and what each side keeps.>
- <The consequence for the other platform / the other build system.>
- <How it becomes testable - name the test directory.>

<Dependencies, if any: "Depends on #68 (for `libs/` and the injected LVGL lock)."

## To decide

- [ ] <A real open question, phrased so an answer is actionable, with the thing to check named.>
- [ ] <Another. Zero is fine if nothing is genuinely open - do not pad this section.>

## Acceptance criteria

- [ ] <Checkable statement.>
- [ ] <...>

## Related

<Dependency order among issues, or what this is part of: "Part of the repository
reorganization. Suggested order: #65 -> #66 -> #67 -> #68 -> #69.">
```

`Context` earns the reader's trust, `Proposal` spends it. Resist the urge to hedge the proposal
with alternatives - if two designs are genuinely in play, pick one, implement the argument for it,
and put the other under `To decide` as a question with a named tiebreaker.

## Body: defect

For a defect, the diagnosis _is_ the content, so the shape differs (see #48):

```markdown
## Summary

<One paragraph: what breaks, under what conditions.>

## Why it matters

<The user-visible failure: frozen screen, torn panel, watchdog reset, desynced serial stream,
leaked memory over a session. Name the symptom someone would report.>

## Current behaviour

### 1. <First concrete defect>

<The code path, with `file.c` L31-57, and what goes wrong in it.>

### 2. <Second>

...

## Proposed fix

<Helpers to add, utilities already in the repo that cover part of it, and the call-site changes.
Being explicit about what needs no new code keeps the fix from growing.>

## Acceptance criteria

- [ ] <...>

## Out of scope (follow-ups)

<What you found and deliberately left - a candidate for a stub issue.>
```

Reproduction steps belong in `Current behaviour` when the defect is reachable from the
simulation or a host test; say so explicitly, because a reproducible defect is one somebody can
fix without hardware.

## Writing acceptance criteria

`issue-conformance` later walks **the branch** against this list, one criterion at a time, and
reports each as met, unverifiable or missing. That reader has the code and nothing else. Write for
it: each line should name something it can look at in the repo.

A criterion is good when it names an artifact (a file, a symbol, a test, a message on the wire) or
an observable behavior, and it is false in a recognizable way.

Three ways a criterion quietly becomes unauditable, all of which passed review in earlier drafts:

- **It asks a human to do something to the issue.** "Attach the 20 switch log lines to the issue"
  is a step in the Proposal, not a criterion - no branch can satisfy it, so the audit returns
  _unverifiable_ forever. Turn it into what the logs are _for_: "`fw/main/main.c` logs the PSRAM
  and internal free delta on every switch, and the fix is justified in the issue by those numbers."
- **It defers to an open question.** A criterion ending "whatever the decision above settles on"
  cannot be closed until that `To decide` box is ticked. Either decide it now, or leave the
  criterion out until it is decided.
- **It names a platform it is not true on.** "Committed under the LVGL lock" is vacuous for the
  simulation, which passes `NULL` lock ops; "no tearing" cannot be shown by a host test; anything
  reading a clock is frozen in `tests/` by `ESP_COMPAT_FROZEN_CLOCK`. Say which platform each
  criterion is about when they differ, and give the firmware-only ones a way to be checked - a log
  line, a serial command, a number someone reads off the device.

| Weak                       | Why it fails                      | Rewritten                                                                                                                                                                             |
| -------------------------- | --------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Dispatch is cleaner        | No artifact, no falsifiable claim | `dispatch_system_command()` exists once, in `dash_app`. Neither `fw/main/main.c` nor `simulation/src/main.c` has a `switch` over `system_cmd_ops_t`.                                  |
| Tests added                | Any test satisfies it             | Host tests cover every opcode, including a malformed (too short) frame and an unknown opcode.                                                                                         |
| No regressions on hardware | Unbounded                         | Firmware behavior is unchanged on hardware: backlight off during a switch, restored to the host's last `SET_BACKLIGHT` afterwards, no tearing, and `.active` written on success only. |
| Docs updated               | Which docs, saying what           | The comment at `simulation/src/main.c` L78-79 is removed, and CLAUDE.md's data-flow section mentions `dash_app`.                                                                      |

Keep the set small and complete: five to eight lines that together mean _finished_. Include the
boring ones that are easy to skip and expensive to miss - the protocol structs still matching the
exporter, both build systems still configuring, the docs line that describes the old behavior.

Use `- [ ]` checkboxes. Never pre-check them; the implementer does that.

## Code sketches

A sketch in `Proposal` is what turns a wish into a spec, so include one whenever the change
introduces or alters a struct, a function signature, a JSON shape or a packet layout. Keep it to
the shape and the contract - types, fields, and a short comment where the meaning is not obvious
(`/* NULL: command ignored (simulation) */`). It is not the implementation; no bodies, no error
handling, no filler.

C for firmware and libraries, JSON for skins and exporter config, and a `[0xAA 0x55] [TYPE] ...`
byte layout for protocol changes.

## Multi-item issues

When several small, related chores travel together (#70), keep one `Context`, then number the
items under `Proposal` as `### 1. ...`, `### 2. ...`, and group the acceptance criteria in the same
order so each item can be ticked independently. This only works for chores whose combined review
is cheaper than six separate tickets; anything with its own design argument deserves its own issue.

## Length

Thirty to eighty lines of markdown for most issues; a defect with several distinct findings earns
more (#48 runs 226). Count the lines before showing the draft, and when it runs long, cut rather
than reorganize.

This is not an aesthetic rule. The issue is read twice by people deciding things: once by whoever
picks it up off `Ready`, who needs the load-bearing facts to be findable, and once by
the audit, which walks the criteria. Padding buries the first and dilutes nothing for the second -
it is pure cost, and it reads as thoroughness, which is why it survives self-review.

The padding that actually shows up, in order of how often:

- **A "Consequences" or "Why it matters" block that restates the bullets above it.** The
  consequences belong _in_ the Context bullets - one bold clause each, as the template shows. If
  you wrote them twice, the second copy goes.
- **A `To decide` item followed by its own answer** (_"Assumed: 500 ms"_). That is a decision, not
  a question. Move it into the Proposal as a decided thing, and keep the ledger line.
- **A criterion that re-argues the Proposal.** The criterion states the end state; the reasoning
  already happened twenty lines up.
- **A section that is a corollary of the one before it.** Two findings with the same cause and the
  same fix are one finding with two pointers.
- **Code sketches with bodies.** The contract is the types and the signature; an implementation in
  the ticket is a claim the implementer has to argue with.

A useful test before publishing: for each paragraph, name the decision it changes for the person
who picks this up. If there is none, it is context you gathered rather than context they need.
