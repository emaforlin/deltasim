---
name: ticket-analysis
description: Run the multi-agent functional analysis of a ticket against this repository - a Requirements agent, an Analyst, a Code Architect that inspects the code at a pinned commit, and an Orchestrator that triages, consolidates and reviews - with routing, budgets, traceability and quote verification done by a script, and the result published as a GitHub issue in the house format after explicit approval. Use when the user asks for a "functional analysis", "full analysis of this ticket", "analiza este ticket", "análisis funcional", "run the agents on this proposal", or to analyse or re-analyse issue #N end to end. For a quick issue from a short request, use issue-writer instead.
---

# Ticket analysis

A graph of four subagents and a script. The script (`scripts/ta.py`) owns the state, every
routing rule, every budget and every gate; the subagents each read one brief and write one JSON
payload; you are the runner between them and the human. Design and contracts:
`schemas/contracts.json` (payloads), `references/repo-profile.md` (what every agent knows about
this repo), `.claude/agents/ticket-*.md` (the four prompts).

```
intake -> requirements -> [blocking question? -> human] -> analyst -> traceability check
       -> code architect -> evidence verifier -> orchestrator: triage
       -> orchestrator: consolidate -> orchestrator: review -> human approval -> GitHub
```

Backward edges (rework, clarification, escalation) are decided by `ta.py next`, never by you.

## Running the script

`TA` below means the Python interpreter plus the script path:
`py -3 .claude/skills/ticket-analysis/scripts/ta.py` on Windows,
`python3 .claude/skills/ticket-analysis/scripts/ta.py` elsewhere. Run it from the repo root.
Every command prints JSON. Add `--run <id>` to work on a run other than the current one.

## 1. Start the run

Write the user's proposal, verbatim, to a file in the scratchpad directory, then:

```bash
TA init --proposal-file <file> --title "<short title>"     # a new proposal
TA init --ticket 88                                        # re-analyse issue #88 (its body is the proposal)
TA init ... --ref origin/main                              # analyse another commit than HEAD
```

`init` pins the commit, creates a detached worktree of it under
`.ticket-analysis/runs/<id>/wt` for the Code Architect, and caches the repo's issues. Tell the
user the run id and the pinned commit in one line.

## 2. The loop

Call `TA next` and do exactly what its `action` says. Repeat until it says `done`.

### `action: "agent"`

Launch the subagent named in `agent` with the Agent tool (`subagent_type` = that name). The
prompt is only:

```
Brief: <brief>
Mode: <mode>              (only when mode is not null)
Write your payload to: <output>
```

Wait for it to finish, then record its file:

```bash
TA record <slot> <output>
```

- `ok: true` -> back to `TA next`.
- `ok: false` with `retry` -> launch the same subagent again with the same three lines plus
  `The previous payload was rejected. Fix exactly these errors:` and the `errors` list. Then
  record again.
- `ok: false` with `escalated: true` -> go to `TA next`; it reports the escalation.

One line to the user per phase, e.g. "Requirements: 4 FR, 2 NFR, 1 blocking question." Keep the
payloads out of the chat.

### `action: "clarify"`

Ask the human the `questions` with AskUserQuestion: one question per entry (at most four per
call; make a second call for a fifth), the `question` as the text, each `options[].label` as an
option with its `consequence` as the description, and `why_it_matters` in the header or the
question when it helps. Then write `answer_file`:

```json
{"answers": [{"id": "Q-1", "choice": "<label or the user's own text>", "note": "<optional>"}], "answered_by": "<user>"}
```

and run `TA answer <answer_file>`, then `TA next`.

### `action: "approve"`

Read `body` (the issue draft) and show the user, in this order: the title, the labels, the board
placement (`Ready for pick up`, points, size and the estimate's reasoning), then the full body.
Mention `appendix` (traceability, findings, evidence count) by path; do not paste it. When
`mode` is `edit`, say the draft replaces the body of issue `#<issue>`.

Publishing notifies people, so wait for an explicit answer:

- approve -> `TA approve`, then continue with `publish`;
- changes -> `TA edit --notes "<their words>"` (or `--notes-file`), then `TA next`: only the
  consolidation and the review run again;
- reject -> `TA reject --reason "<why>"`.

### `action: "publish"`

Create or update the issue from the files, never from retyped text:

```bash
gh issue create --title "<title>" --body-file <body> --label <label> [--label <label>...]
gh issue edit <issue> --body-file <body>                                   # mode: edit
py -3 .claude/skills/issue-writer/scripts/project_board.py place \
    --issue <number> --status "Ready for pick up" --points <points> --size <size>
TA published --issue <number> --url <url>
```

If `project_board.py` reports the missing `project` scope, relay its one-line fix and tell the
user which column, points and size to set by hand; the issue exists either way.

### `action: "done"`

- `published`: give the issue URL. Offer to remove the worktree with `TA cleanup`.
- `escalated`: tell the user why (`escalation.reason`) and list `escalation.open_blockers`. If
  an `issue.md` exists in the run directory, point at it as the latest draft. The human decides
  what happens next; do not restart the run on your own.
- `rejected`: confirm, and offer `TA cleanup`.

## Rules

- Never write, edit or "fix" an agent's payload yourself, and never record a file you produced.
  The point of the graph is that each claim comes from the agent whose job it is and passed the
  script's gates.
- Never skip `TA next` or reorder phases. If something looks wrong, `TA status` shows the state,
  the pending reworks, the budgets and the last events.
- Run one subagent at a time; each phase depends on the previous one.
- A run survives the conversation: `TA next --run <id>` resumes it, from any session.
- `.ticket-analysis/` is gitignored; nothing in it is committed.
