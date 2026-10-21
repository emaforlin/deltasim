"""The deterministic half of the ticket-analysis graph.

The skill (SKILL.md) is a loop: it asks this script what to do next, does it (run a subagent,
ask the human, publish), and records the result here. Every routing rule, budget and gate lives
in this file, so the graph behaves the same however the conversation around it goes. The LLM
agents only ever see a brief and write one JSON payload.

    ta.py init --proposal-file F [--title T] [--ref REF] [--requester R]
    ta.py init --ticket 88 [--ref REF]         # refine an existing issue: proposal = its body
    ta.py next                                 # the next action, as JSON
    ta.py record <slot> <file>                 # validate an agent's payload and store it
    ta.py answer <file>                        # ClarificationResponse from the human
    ta.py approve | reject --reason R | edit --notes N
    ta.py published --issue N [--url U]
    ta.py status | cleanup
    ta.py validate <slot> <file>               # schema + semantic check, no state change
    ta.py check-evidence <file>                # verify an ImpactAssessment's quotes, no state change

Slots: requirements, scope, impact, triage, analysis, review. Every command takes --run <id>;
without it the run named in .ticket-analysis/current is used. Runs live under
.ticket-analysis/runs/<id>/ (gitignored): state.json, briefs/, out/, the issue draft and a
detached worktree at the pinned commit for the Code Architect.
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import schema  # noqa: E402

SKILL_DIR = Path(__file__).resolve().parent.parent
REPO_PROFILE = SKILL_DIR / "references" / "repo-profile.md"
HOUSE_STYLE = SKILL_DIR.parent / "issue-writer" / "references" / "house-style.md"
ESTIMATING = SKILL_DIR.parent / "issue-writer" / "references" / "estimating.md"

SLOTS = ["requirements", "scope", "impact", "triage", "analysis", "review"]
SLOT_SCHEMA = {
    "requirements": "RequirementsSpec",
    "scope": "ScopeDefinition",
    "impact": "ImpactAssessment",
    "triage": "RoutingDecision",
    "analysis": "FunctionalAnalysis",
    "review": "QualityReview",
}
SLOT_AGENT = {
    "requirements": ("ticket-requirements", None),
    "scope": ("ticket-analyst", None),
    "impact": ("ticket-code-architect", None),
    "triage": ("ticket-orchestrator", "TRIAGE_IMPACT"),
    "analysis": ("ticket-orchestrator", "CONSOLIDATE"),
    "review": ("ticket-orchestrator", "QUALITY_REVIEW"),
}
REWORK_SLOT = {"requirements": "requirements", "analyst": "scope",
               "code_architect": "impact", "consolidate": "analysis"}

REWORK_TOTAL = 3          # agent-requested and gate-requested reworks per run
REWORK_PER_TARGET = 2
SCHEMA_RETRIES = 1        # an agent gets one more try after an invalid payload
TOOL_BUDGET = 60
TOOL_BUDGET_CONTRACTS = 90
SIZE_FOR_POINTS = {1: "XS", 2: "S", 3: "M", 5: "L", 8: "XL", 13: "XL"}
TERMINAL = ("published", "escalated", "rejected")


class TaError(Exception):
    pass


# ── Small helpers ────────────────────────────────────────────────────────────

def git(args, cwd, check=True):
    proc = subprocess.run(["git"] + args, cwd=str(cwd), capture_output=True)
    if check and proc.returncode != 0:
        raise TaError("git %s failed: %s" % (" ".join(args), proc.stderr.decode("utf-8", "replace").strip()))
    return proc


def git_text(args, cwd):
    return git(args, cwd).stdout.decode("utf-8", "replace").strip()


def gh_json(args):
    if os.environ.get("TA_NO_GH"):
        return None
    try:
        proc = subprocess.run(["gh"] + args, capture_output=True, text=True, encoding="utf-8")
    except FileNotFoundError:
        return None
    if proc.returncode != 0:
        return None
    return json.loads(proc.stdout or "null")


def now():
    return datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat()


def digest(obj):
    data = json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    return hashlib.sha256(data.encode("utf-8")).hexdigest()[:16]


def read_json(path):
    with open(path, encoding="utf-8-sig") as f:
        return json.load(f)


def write_json(path, obj):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        json.dump(obj, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, path)


def emit(obj):
    sys.stdout.write(json.dumps(obj, indent=2, ensure_ascii=False) + "\n")


def repo_root():
    return Path(git_text(["rev-parse", "--show-toplevel"], Path.cwd()))


def slugify(text, limit=40):
    slug = re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")
    return slug[:limit].rstrip("-") or "ticket"


# ── Run state ────────────────────────────────────────────────────────────────

class Run:
    def __init__(self, root, run_id):
        self.root = Path(root)
        self.id = run_id
        self.dir = self.root / ".ticket-analysis" / "runs" / run_id
        self.state_path = self.dir / "state.json"
        if not self.state_path.exists():
            raise TaError("no run %r under %s" % (run_id, self.dir.parent))
        self.state = read_json(self.state_path)

    @property
    def worktree(self):
        return self.dir / "wt"

    @property
    def sha(self):
        return self.state["intake"]["repo"]["commit_sha"]

    def save(self):
        write_json(self.state_path, self.state)

    def event(self, kind, detail):
        self.state["events"].append({"at": now(), "kind": kind, "detail": detail})

    def payload(self, slot):
        entry = self.state["slots"].get(slot)
        return entry["payload"] if entry else None

    def issues(self):
        path = self.dir / "issues.json"
        return read_json(path) if path.exists() else []


def open_run(args):
    root = repo_root()
    run_id = getattr(args, "run", None)
    if not run_id:
        current = root / ".ticket-analysis" / "current"
        if not current.exists():
            raise TaError("no current run; pass --run or start one with init")
        run_id = current.read_text(encoding="utf-8").strip()
    return Run(root, run_id)


# ── Questions, answers and rework ────────────────────────────────────────────

def all_questions(run):
    """Every question the human could be asked, keyed by id, with where it came from."""
    out = {}
    req = run.payload("requirements")
    for q in (req or {}).get("ambiguities", []):
        out[q["id"]] = dict(q, origin="requirements")
    for q in run.state["questions"]:
        out[q["id"]] = dict(q, origin="triage")
    return out


def answered_ids(run):
    return {a["id"] for a in run.state["answers"]}


def open_questions(run):
    done = answered_ids(run)
    return [q for q in all_questions(run).values() if q["blocking"] and q["id"] not in done]


def answers_with_questions(run, origin=None):
    questions = all_questions(run)
    out = []
    for a in run.state["answers"]:
        q = questions.get(a["id"], {})
        if origin and q.get("origin", "triage" if a["id"].startswith("Q-T") else "requirements") != origin:
            continue
        out.append(dict(a, question=q.get("question")))
    return out


def pending_rework(run, slot):
    return [r for r in run.state["rework"] if not r["consumed"] and REWORK_SLOT[r["target"]] == slot]


def add_rework(run, request, created_by, counted=True):
    """Queue a rework; False when the budget refuses it."""
    budgets = run.state["budgets"]
    target = request["target"]
    if counted:
        used_target = budgets["rework_per_target"].get(target, 0)
        if budgets["rework_total"] >= REWORK_TOTAL or used_target >= REWORK_PER_TARGET:
            return False
        budgets["rework_total"] += 1
        budgets["rework_per_target"][target] = used_target + 1
    run.state["rework"].append(dict(request, created_by=created_by, created_at=now(),
                                    iteration=len(run.state["rework"]) + 1, consumed=False))
    run.event("rework", "%s -> %s (%s): %s" % (created_by, target, request["reason"], ", ".join(request["refs"])))
    return True


def escalate(run, reason):
    run.state["status"] = "escalated"
    impact = run.payload("impact") or {}
    blockers = [{"id": f["id"], "severity": f["severity"], "statement": f["statement"]}
                for f in impact.get("findings", []) if f["severity"] in ("blocker", "major")]
    run.state["escalation"] = {"reason": reason, "open_blockers": blockers, "at": now()}
    run.event("escalated", reason)
    if run.payload("analysis"):
        render_documents(run)


# ── Staleness: a slot is redone when what it was built from changed ──────────

def slot_inputs(run, slot):
    p = run.payload
    if slot == "requirements":
        # Answers only, never the question text: a re-run may reword or drop the question it
        # answered, and that must not make the requirements stale again.
        own = [a for a in run.state["answers"] if not a["id"].startswith("Q-T")]
        return {"intake": run.state["intake"], "answers": own}
    if slot == "scope":
        return {"requirements": p("requirements"), "answers": run.state["answers"]}
    if slot == "impact":
        return {"requirements": p("requirements"), "scope": p("scope"), "sha": run.sha}
    if slot == "triage":
        return {"requirements": p("requirements"), "scope": p("scope"), "impact": p("impact"),
                "evidence": (run.state.get("evidence_report") or {}).get("mismatches")}
    if slot == "analysis":
        return {"requirements": p("requirements"), "scope": p("scope"), "impact": p("impact"),
                "triage": p("triage"), "answers": run.state["answers"]}
    if slot == "review":
        return {"analysis": p("analysis")}
    raise TaError("unknown slot %r" % slot)


def needs(run, slot):
    entry = run.state["slots"].get(slot)
    if entry is None or pending_rework(run, slot):
        return True
    return entry["input_digest"] != digest(slot_inputs(run, slot))


# ── Traceability ─────────────────────────────────────────────────────────────

def traceability(run, with_components):
    req = run.payload("requirements") or {}
    scope = run.payload("scope") or {}
    impact = run.payload("impact") or {}
    in_scope = scope.get("in_scope", [])
    criteria = scope.get("acceptance_criteria", [])
    rows, orphans = [], []

    for r in req.get("functional", []) + req.get("non_functional", []):
        s_ids = [s["id"] for s in in_scope if r["id"] in s["traces_to"]]
        ac_ids = [a["id"] for a in criteria if r["id"] in a["traces_to"]]
        comps = [c["path"] for c in impact.get("components", []) if set(c["serves"]) & set(s_ids)]
        related = {r["id"]} | set(s_ids) | set(ac_ids)
        finds = [f["id"] for f in impact.get("findings", []) if set(f["affects"]) & related]
        rows.append({"requirement": r["id"], "scope": s_ids, "criteria": ac_ids,
                     "components": comps, "findings": finds})
        needs_ac = r["priority"] in ("must", "should") or bool(s_ids)
        if r["id"].startswith("NFR-") and r.get("target") is None:
            needs_ac = False
        if needs_ac and not ac_ids:
            orphans.append({"kind": "requirement_without_ac", "id": r["id"]})

    for s in in_scope:
        if not any(set(s["traces_to"]) & set(a["traces_to"]) for a in criteria):
            orphans.append({"kind": "scope_without_ac", "id": s["id"]})
    if with_components:
        for c in impact.get("components", []):
            if not c["serves"]:
                orphans.append({"kind": "component_without_scope", "id": c["path"]})
    return rows, orphans


# ── Evidence verifier ────────────────────────────────────────────────────────

_LINE_NO = re.compile(r"^\s*\d+(\t|→)")


def _norm_line(line):
    return " ".join(line.split())


def normalize_quote(quote):
    lines = quote.replace("\r\n", "\n").split("\n")
    # A quote pasted with Read's line-number gutter still counts, if every line has it.
    if all(_LINE_NO.match(l) for l in lines if l.strip()):
        lines = [_LINE_NO.sub("", l, count=1) for l in lines]
    lines = [_norm_line(l) for l in lines]
    while lines and not lines[0]:
        lines.pop(0)
    while lines and not lines[-1]:
        lines.pop()
    return "\n".join(lines)


def normalize_path(path):
    path = path.replace("\\", "/").strip()
    path = re.sub(r"^.*?/\.ticket-analysis/runs/[^/]+/wt/", "", path)
    return path[2:] if path.startswith("./") else path


def file_at(root, sha, path):
    proc = git(["show", "%s:%s" % (sha, path)], root, check=False)
    if proc.returncode != 0:
        return None
    return proc.stdout.decode("utf-8", "replace").splitlines()


def check_evidence(root, sha, ev, issues):
    """(ok, reason, found_at) for one Evidence item at the pinned commit."""
    quote = normalize_quote(ev["quote"])
    if not quote:
        return False, "empty_quote", None

    if ev["kind"] == "issue":
        m = re.search(r"(\d+)", ev["path"])
        issue = next((i for i in issues if m and int(i["number"]) == int(m.group(1))), None)
        if issue is None:
            return False, "issue_not_found", None
        text = "\n".join(_norm_line(l) for l in ("%s\n%s" % (issue.get("title", ""), issue.get("body") or "")).splitlines())
        return (quote in text), (None if quote in text else "quote_differs"), None

    if ev["kind"] == "git_history":
        commit = ev["path"].split(":", 1)[-1].strip()
        proc = git(["show", "-s", "--format=%H%n%an%n%ad%n%s%n%n%b", commit], root, check=False)
        if proc.returncode != 0:
            return False, "commit_not_found", None
        text = "\n".join(_norm_line(l) for l in proc.stdout.decode("utf-8", "replace").splitlines())
        return (quote in text), (None if quote in text else "quote_differs"), None

    lines = file_at(root, sha, normalize_path(ev["path"]))
    if lines is None:
        return False, "missing_file", None
    norm = [_norm_line(l) for l in lines]
    start, end = ev["line_start"], ev["line_end"]
    if 1 <= start <= end <= len(lines) and quote in "\n".join(norm[start - 1:end]):
        return True, None, None
    whole = "\n".join(norm)
    idx = whole.find(quote)
    found_at = whole.count("\n", 0, idx) + 1 if idx >= 0 else None
    if not (1 <= start <= end <= len(lines)):
        return False, "line_out_of_range", found_at
    return False, "quote_differs", found_at


def evidence_items(impact):
    """(owner, owner_id, severity, index, evidence) for every Evidence item in an assessment."""
    for f in impact.get("findings", []):
        for i, ev in enumerate(f.get("evidence", [])):
            yield "finding", f.get("id"), f.get("severity"), i, ev
    for h in impact.get("hypotheses", []):
        for i, ev in enumerate(h.get("evidence", [])):
            yield "hypothesis", h.get("id"), "major", i, ev
    for n, c in enumerate(impact.get("contract_changes", [])):
        for i, ev in enumerate(c.get("evidence", [])):
            yield "contract", "contract[%d]" % n, "major", i, ev


def verify_impact(root, sha, impact, issues):
    mismatches, checked = [], 0
    for owner, owner_id, severity, index, ev in evidence_items(impact):
        checked += 1
        ok, reason, found_at = check_evidence(root, sha, ev, issues)
        if not ok:
            mismatches.append({"owner": owner, "id": owner_id, "severity": severity, "index": index,
                               "path": ev["path"], "lines": [ev["line_start"], ev["line_end"]],
                               "reason": reason, "found_at": found_at})
    return {"checked": checked, "matched": checked - len(mismatches), "mismatches": mismatches}


def sanitize_impact(impact, mismatches):
    """Drop every unproven quote; a claim left with no proof is demoted to unverified."""
    bad = {(m["owner"], m["id"], m["index"]) for m in mismatches}
    notes = []
    for f in impact["findings"]:
        f["evidence"] = [e for i, e in enumerate(f["evidence"]) if ("finding", f["id"], i) not in bad]
        if f["severity"] in ("blocker", "major") and not f["evidence"]:
            notes.append("%s demoted from %s to info: no quote matched the code" % (f["id"], f["severity"]))
            impact["unverified"].append({"claim": "%s: %s" % (f["id"], f["statement"]),
                                         "why": "its evidence did not match the code at the pinned commit"})
            f["severity"] = "info"
    for h in impact["hypotheses"]:
        h["evidence"] = [e for i, e in enumerate(h["evidence"]) if ("hypothesis", h["id"], i) not in bad]
        if not h["evidence"]:
            notes.append("%s verdict unproven" % h["id"])
            impact["unverified"].append({"claim": "%s is %s" % (h["id"], h["verdict"]),
                                         "why": "its evidence did not match the code at the pinned commit"})
    for n, c in enumerate(impact["contract_changes"]):
        c["evidence"] = [e for i, e in enumerate(c["evidence"]) if ("contract", "contract[%d]" % n, i) not in bad]
        if not c["evidence"]:
            notes.append("contract change %d unproven" % n)
            impact["unverified"].append({"claim": c["change"], "why": "its evidence did not match the code"})
    return notes


def evidence_gate(run):
    """Verify the assessment. Returns True when the Code Architect has to run again."""
    impact = run.payload("impact")
    report = verify_impact(run.root, run.sha, impact, run.issues())
    serious = [m for m in report["mismatches"] if m["severity"] in ("blocker", "major")]
    budgets = run.state["budgets"]
    if serious and not budgets["evidence_retry_used"]:
        budgets["evidence_retry_used"] = True
        lines = ["%s %s evidence[%d] %s L%d-%d: %s%s" % (
            m["owner"], m["id"], m["index"], m["path"], m["lines"][0], m["lines"][1], m["reason"],
            " (the quote is at L%d)" % m["found_at"] if m["found_at"] else "") for m in serious]
        ok = add_rework(run, {
            "target": "code_architect", "reason": "evidence_mismatch",
            "refs": sorted({m["id"] for m in serious if m["owner"] != "contract"}) or ["evidence"],
            "instructions": "These quotes do not match the code at the pinned commit. Re-read each "
                            "cited range, then fix the line numbers or the quote, or move the claim "
                            "to unverified:\n" + "\n".join(lines)}, "evidence_verifier")
        if ok:
            run.state["evidence_report"] = dict(report, input_digest=None)
            return True
    notes = sanitize_impact(impact, report["mismatches"]) if report["mismatches"] else []
    for note in notes:
        run.event("evidence", note)
    final = verify_impact(run.root, run.sha, impact, run.issues())
    run.state["evidence_report"] = dict(final, input_digest=digest(impact), dropped=report["mismatches"],
                                        sanitized=notes)
    return False


# ── Semantic checks (what a schema cannot say) ───────────────────────────────

def _dupes(ids):
    seen, dupes = set(), set()
    for i in ids:
        (dupes if i in seen else seen).add(i)
    return sorted(dupes)


def known_ids(run):
    req = run.payload("requirements") or {}
    scope = run.payload("scope") or {}
    ids = {r["id"] for r in req.get("functional", []) + req.get("non_functional", [])}
    ids |= {s["id"] for s in scope.get("in_scope", [])}
    ids |= {a["id"] for a in scope.get("acceptance_criteria", [])}
    ids |= {h["id"] for h in scope.get("component_hypotheses", [])}
    ids |= {d["id"] for d in scope.get("dependencies", [])}
    return ids


def check_requirements(run, p):
    errors = []
    ids = [x["id"] for k in ("functional", "non_functional", "assumptions", "ambiguities") for x in p[k]]
    errors += ["duplicate id %s" % d for d in _dupes(ids)]
    reqs = {x["id"] for x in p["functional"] + p["non_functional"]}
    for q in p["ambiguities"]:
        if not q["blocking"] and not q["default_if_unanswered"]:
            errors.append("%s is not blocking, so it needs default_if_unanswered" % q["id"])
        if q["id"].startswith("Q-T"):
            errors.append("%s: Q-T ids are reserved for the Orchestrator" % q["id"])
        errors += ["%s affects unknown id %s" % (q["id"], a) for a in q["affects"] if a not in reqs]
    if sum(q["blocking"] for q in p["ambiguities"]) > 5:
        errors.append("more than 5 blocking ambiguities: propose a split instead")
    return errors


def check_scope(run, p):
    errors = []
    req = run.payload("requirements")
    reqs = {x["id"] for x in req["functional"] + req["non_functional"]}
    ids = [x["id"] for k in ("in_scope", "acceptance_criteria", "dependencies", "component_hypotheses") for x in p[k]]
    errors += ["duplicate id %s" % d for d in _dupes(ids)]
    for x in p["in_scope"] + p["acceptance_criteria"]:
        errors += ["%s traces to unknown requirement %s" % (x["id"], t) for t in x["traces_to"] if t not in reqs]
    s_ids = {s["id"] for s in p["in_scope"]}
    errors += ["sequencing names unknown scope item %s" % s for s in p["sequencing"] if s not in s_ids]
    for q in p["open_questions"]:
        if q["blocking"]:
            errors.append("%s: the Analyst cannot raise blocking questions; make it non-blocking "
                          "with a default, or leave it to the Orchestrator" % q["id"])
    return errors


def check_impact(run, p):
    errors = []
    scope = run.payload("scope")
    if p["commit_sha"] != run.sha:
        errors.append("commit_sha %s is not the pinned commit %s" % (p["commit_sha"], run.sha))
    wanted = {h["id"] for h in scope["component_hypotheses"]}
    given = [h["id"] for h in p["hypotheses"]]
    errors += ["duplicate verdict for %s" % d for d in _dupes(given)]
    errors += ["no verdict for hypothesis %s" % h for h in sorted(wanted - set(given))]
    errors += ["verdict for unknown hypothesis %s" % h for h in sorted(set(given) - wanted)]
    errors += ["duplicate id %s" % d for d in _dupes([f["id"] for f in p["findings"]])]
    ids = known_ids(run)
    s_ids = {s["id"] for s in scope["in_scope"]}
    ac_ids = {a["id"] for a in scope["acceptance_criteria"]}
    for f in p["findings"]:
        if f["severity"] in ("blocker", "major") and not f["evidence"]:
            errors.append("%s is %s, so it needs at least one evidence item" % (f["id"], f["severity"]))
        errors += ["%s affects unknown id %s" % (f["id"], a) for a in f["affects"] if a not in ids]
    for c in p["components"]:
        errors += ["component %s serves unknown scope item %s" % (c["path"], s) for s in c["serves"] if s not in s_ids]
    for t in p["test_impact"]:
        errors += ["test suite %s covers unknown criterion %s" % (t["suite"], a) for a in t["covers"] if a not in ac_ids]
    for _, owner_id, _, i, ev in evidence_items(p):
        if ev["kind"] not in ("issue", "git_history") and not (1 <= ev["line_start"] <= ev["line_end"]):
            errors.append("%s evidence[%d]: line range %d-%d is invalid" % (owner_id, i, ev["line_start"], ev["line_end"]))
    if p["estimate"]["size"] != SIZE_FOR_POINTS[p["estimate"]["points"]]:
        errors.append("estimate: %d points is size %s" % (p["estimate"]["points"], SIZE_FOR_POINTS[p["estimate"]["points"]]))
    return errors


def check_triage(run, p):
    errors = []
    if p["decision"] == "rework" and "rework" not in p:
        errors.append("decision rework needs a rework request")
    if p["decision"] != "rework" and "rework" in p:
        errors.append("a rework request only goes with decision rework")
    if p["decision"] == "clarify":
        existing = set(all_questions(run))
        for q in p.get("questions", []):
            if not q["id"].startswith("Q-T"):
                errors.append("%s: Orchestrator questions use Q-T ids" % q["id"])
            if q["id"] in existing:
                errors.append("%s already exists; use the next free Q-T number" % q["id"])
            if not q["blocking"]:
                errors.append("%s: a clarify decision only carries blocking questions" % q["id"])
        if not p.get("questions"):
            errors.append("decision clarify needs questions")
    if p.get("rework", {}).get("target") == "consolidate":
        errors.append("triage cannot target consolidate; it has not run yet")
    return errors


_POINTER = re.compile(r"`([^`\s]+?\.[A-Za-z0-9]+)`\s*L(\d+)(?:\s*[-–]\s*L?(\d+))?")
_POINTER_COLON = re.compile(r"`([^`\s:]+?\.[A-Za-z0-9]+):(\d+)(?:-(\d+))?`")


def section(body, heading):
    m = re.search(r"^##\s+%s\s*$(.*?)(?=^##\s|\Z)" % re.escape(heading), body, re.M | re.S | re.I)
    return m.group(1) if m else None


def check_analysis(run, p):
    errors = []
    body = p["body_markdown"]
    for heading in ("Context", "Proposal", "Acceptance criteria"):
        if section(body, heading) is None:
            errors.append("body_markdown has no '## %s' section" % heading)
    if p["estimate"]["size"] != SIZE_FOR_POINTS[p["estimate"]["points"]]:
        errors.append("estimate: %d points is size %s" % (p["estimate"]["points"], SIZE_FOR_POINTS[p["estimate"]["points"]]))

    scope_ac = {a["id"] for a in run.payload("scope")["acceptance_criteria"]}
    given = {c["id"] for c in p["criteria"]}
    errors += ["criterion %s from the scope is missing from criteria" % a for a in sorted(scope_ac - given)]
    errors += ["criteria names unknown %s" % a for a in sorted(given - scope_ac)]
    ac_section = section(body, "Acceptance criteria") or ""
    boxes = {_norm_line(m.group(1)) for m in re.finditer(r"^\s*-\s*\[ \]\s*(.+)$", ac_section, re.M)}
    for c in p["criteria"]:
        if _norm_line(c["text"]) not in boxes:
            errors.append("%s: its text is not an unchecked '- [ ]' line in '## Acceptance criteria'" % c["id"])

    ranges = {}
    for _, _, _, _, ev in evidence_items(run.payload("impact")):
        if ev["kind"] not in ("issue", "git_history"):
            ranges.setdefault(normalize_path(ev["path"]), []).append((ev["line_start"], ev["line_end"]))
    for m in list(_POINTER.finditer(body)) + list(_POINTER_COLON.finditer(body)):
        path, start = normalize_path(m.group(1)), int(m.group(2))
        end = int(m.group(3) or start)
        if not any(s <= end and start <= e for s, e in ranges.get(path, [])):
            errors.append("pointer `%s` L%d-%d is not backed by verified evidence" % (path, start, end))

    _, orphans = traceability(run, with_components=True)
    explained = {r for d in p["decision_log"] for r in d["refs"]}
    errors += ["orphan %s (%s) is not explained in decision_log" % (o["id"], o["kind"])
               for o in orphans if o["id"] not in explained]
    return errors


def check_review(run, p):
    if p["verdict"] == "rework" and "rework" not in p:
        return ["verdict rework needs a rework request"]
    if p["verdict"] == "pass" and "rework" in p:
        return ["verdict pass carries no rework request"]
    return []


CHECKS = {"requirements": check_requirements, "scope": check_scope, "impact": check_impact,
          "triage": check_triage, "analysis": check_analysis, "review": check_review}
PREREQ = {"requirements": [], "scope": ["requirements"], "impact": ["requirements", "scope"],
          "triage": ["impact"], "analysis": ["requirements", "scope", "impact"], "review": ["analysis"]}


def validate_payload(run, slot, payload):
    missing = [s for s in PREREQ[slot] if run.payload(s) is None]
    if missing:
        return ["cannot record %s before %s" % (slot, ", ".join(missing))]
    errors = schema.validate(payload, SLOT_SCHEMA[slot])
    if errors:
        return errors
    if slot == "impact":
        for _, _, _, _, ev in evidence_items(payload):
            ev["path"] = normalize_path(ev["path"])
    return CHECKS[slot](run, payload)


# ── Briefs: exactly what each agent reads ────────────────────────────────────

def brief_for(run, slot):
    agent, mode = SLOT_AGENT[slot]
    iteration = run.state["slots"].get(slot, {}).get("iteration", 0) + 1
    out = run.dir / "out" / ("%s-%d.json" % (slot, iteration))
    p = run.payload
    brief = {
        "run_id": run.id, "agent": agent, "mode": mode, "iteration": iteration,
        "contract": SLOT_SCHEMA[slot], "contracts_file": str(schema.SCHEMA_PATH),
        "output_path": str(out), "repo_profile": str(REPO_PROFILE),
        "rework": pending_rework(run, slot), "previous": p(slot),
    }
    if slot == "requirements":
        brief.update(intake=run.state["intake"], answers=answers_with_questions(run, "requirements"))
    elif slot == "scope":
        brief.update(requirements=p("requirements"), answers=answers_with_questions(run),
                     issues_file=str(run.dir / "issues.json"))
    elif slot == "impact":
        syncs = any(d["relation"] == "must_stay_in_sync" for d in p("scope")["dependencies"])
        brief.update(requirements=p("requirements"), scope=p("scope"), commit_sha=run.sha,
                     worktree=str(run.worktree), issues_file=str(run.dir / "issues.json"),
                     tool_budget=TOOL_BUDGET_CONTRACTS if syncs else TOOL_BUDGET,
                     self_check='"%s" "%s" check-evidence "%s" --run %s' % (
                         Path(sys.executable).as_posix(), Path(__file__).resolve().as_posix(), out.as_posix(), run.id))
    else:
        rows, orphans = traceability(run, with_components=True)
        brief.update(intake=run.state["intake"], requirements=p("requirements"), scope=p("scope"),
                     impact=p("impact"), evidence_report=run.state.get("evidence_report"),
                     answers=answers_with_questions(run), traceability=rows, orphans=orphans,
                     rework_log=run.state["rework"], budgets=budget_view(run))
        if slot in ("analysis", "review"):
            brief.update(triage=p("triage"), house_style=str(HOUSE_STYLE), estimating=str(ESTIMATING))
        if slot == "analysis":
            brief.update(last_review=p("review"))
        if slot == "review":
            brief.update(analysis=p("analysis"))
    path = run.dir / "briefs" / ("%s-%d.json" % (slot, iteration))
    write_json(path, brief)
    return {"action": "agent", "slot": slot, "agent": agent, "mode": mode, "iteration": iteration,
            "brief": str(path), "output": str(out)}


def budget_view(run):
    b = run.state["budgets"]
    return {"rework_total_left": REWORK_TOTAL - b["rework_total"],
            "rework_left_per_target": {t: REWORK_PER_TARGET - b["rework_per_target"].get(t, 0) for t in REWORK_SLOT},
            "evidence_retry_used": b["evidence_retry_used"]}


# ── Rendering the issue draft ────────────────────────────────────────────────

def render_documents(run):
    analysis = run.payload("analysis")
    impact = run.payload("impact") or {}
    report = run.state.get("evidence_report") or {}
    rows, orphans = traceability(run, with_components=True)
    (run.dir / "issue.md").write_text(analysis["body_markdown"].rstrip() + "\n", encoding="utf-8", newline="\n")

    lines = ["# Appendix: %s" % analysis["title"], "",
             "Run `%s` at commit `%s`. Evidence: %d quotes checked, %d matched." % (
                 run.id, run.sha[:12], report.get("checked", 0), report.get("matched", 0)), "",
             "## Traceability", "", "| Requirement | Scope | Criteria | Components | Findings |",
             "| --- | --- | --- | --- | --- |"]
    for r in rows:
        lines.append("| %s | %s | %s | %s | %s |" % (r["requirement"], ", ".join(r["scope"]) or "-",
                     ", ".join(r["criteria"]) or "-", ", ".join(r["components"]) or "-", ", ".join(r["findings"]) or "-"))
    if orphans:
        lines += ["", "Orphans: " + ", ".join("%s (%s)" % (o["id"], o["kind"]) for o in orphans)]
    lines += ["", "## Findings", ""]
    for f in impact.get("findings", []):
        lines.append("- **%s %s %s** (%s, scope: %s) %s" % (f["id"], f["severity"], f["type"], ", ".join(f["affects"]),
                                                            f["affects_scope"], f["statement"]))
        for ev in f["evidence"]:
            lines.append("    - `%s` L%d-%d" % (ev["path"], ev["line_start"], ev["line_end"]))
    for title, items, fmt in (
            ("Contract changes", impact.get("contract_changes", []),
             lambda c: "%s: %s (backward compatible: %s; sync: %s)" % (c["surface"], c["change"], c["backward_compatible"], ", ".join(c["must_sync_with"]) or "-")),
            ("Resource impact", impact.get("resource_impact", []), lambda r: "%s: %s (%s)" % (r["area"], r["estimate"], r["method"])),
            ("Test impact", impact.get("test_impact", []), lambda t: "%s: add %s (covers %s)" % (t["suite"], "; ".join(t["to_add"]) or "-", ", ".join(t["covers"]))),
            ("Unverified", impact.get("unverified", []), lambda u: "%s (%s)" % (u["claim"], u["why"])),
            ("Decision log", analysis["decision_log"], lambda d: "%s (by %s: %s)" % (d["decision"], d["by"], d["why"])),
            ("Residual risks", [{"r": r} for r in analysis["residual_risks"]], lambda r: r["r"])):
        if items:
            lines += ["", "## " + title, ""] + ["- " + fmt(i) for i in items]
    (run.dir / "appendix.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def draft_view(run):
    a = run.payload("analysis")
    ticket = run.state["intake"].get("ticket_ref")
    return {"title": a["title"], "labels": a["labels"], "estimate": a["estimate"],
            "body": str(run.dir / "issue.md"), "appendix": str(run.dir / "appendix.md"),
            "mode": "edit" if ticket else "create", "issue": ticket,
            "board": {"status": "Ready for pick up", "points": a["estimate"]["points"], "size": a["estimate"]["size"]}}


# ── Commands ─────────────────────────────────────────────────────────────────

def cmd_init(args):
    root = repo_root()
    proposal, title = None, args.title
    if args.proposal_file:
        proposal = Path(args.proposal_file).read_text(encoding="utf-8-sig")
    elif args.ticket:
        issue = gh_json(["issue", "view", str(args.ticket), "--json", "title,body"])
        if issue is None:
            raise TaError("could not read issue #%s with gh" % args.ticket)
        proposal, title = issue["body"], title or issue["title"]
    if not proposal or not proposal.strip():
        raise TaError("the proposal is empty: pass --proposal-file or --ticket")

    sha = git_text(["rev-parse", "%s^{commit}" % args.ref], root)
    branch = git_text(["rev-parse", "--abbrev-ref", "HEAD"], root)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    run_id = "%s-%s" % (stamp, slugify(title or proposal.strip().splitlines()[0]))
    run_dir = root / ".ticket-analysis" / "runs" / run_id
    run_dir.mkdir(parents=True)
    git(["worktree", "add", "--detach", str(run_dir / "wt"), sha], root)

    issues = gh_json(["issue", "list", "--state", "all", "--limit", "200",
                      "--json", "number,title,state,labels,body"])
    write_json(run_dir / "issues.json", issues or [])
    remote = git(["remote", "get-url", "origin"], root, check=False).stdout.decode().strip()
    state = {
        "run_id": run_id, "created_at": now(), "status": "running",
        "intake": {"ticket_ref": args.ticket, "title_hint": title, "proposal": proposal,
                   "requester": args.requester or git(["config", "user.name"], root, check=False)
                   .stdout.decode("utf-8", "replace").strip() or "unknown",
                   "repo": {"url": remote, "path": str(root), "commit_sha": sha, "branch": branch},
                   "constraints": args.constraint or []},
        "slots": {}, "questions": [], "answers": [], "rework": [],
        "budgets": {"rework_total": 0, "rework_per_target": {}, "schema_failures": {},
                    "evidence_retry_used": False, "trace_retry_used": False},
        "evidence_report": None, "escalation": None, "publication": None, "events": [],
    }
    write_json(run_dir / "state.json", state)
    (root / ".ticket-analysis" / "current").write_text(run_id + "\n", encoding="utf-8")
    run = Run(root, run_id)
    run.event("init", "pinned %s on %s; %d issues cached%s" % (
        sha[:12], branch, len(issues or []), "" if issues is not None else " (gh unavailable)"))
    run.save()
    emit({"run_id": run_id, "run_dir": str(run_dir), "commit_sha": sha, "worktree": str(run_dir / "wt"),
          "issues_cached": len(issues or []), "next": "ta.py next"})


def cmd_next(args):
    run = open_run(args)
    action = route(run)
    run.save()
    emit(action)


def route(run):
    st = run.state
    if st["status"] in TERMINAL:
        return {"action": "done", "status": st["status"], "escalation": st["escalation"],
                "publication": st["publication"]}
    if st["status"] == "approved":
        return dict(draft_view(run), action="publish")

    if needs(run, "requirements"):
        return brief_for(run, "requirements")

    questions = open_questions(run)
    if questions:
        st["status"] = "awaiting_clarification"
        return {"action": "clarify", "answer_file": str(run.dir / "answers.json"),
                "questions": [{k: q[k] for k in ("id", "question", "why_it_matters", "options", "origin")}
                              for q in questions]}
    st["status"] = "running"

    if needs(run, "scope"):
        return brief_for(run, "scope")

    _, orphans = traceability(run, with_components=False)
    if orphans and not st["budgets"]["trace_retry_used"]:
        st["budgets"]["trace_retry_used"] = True
        if add_rework(run, {"target": "analyst", "reason": "untraced_item", "refs": [o["id"] for o in orphans],
                            "instructions": "Every must/should requirement, every NFR with a target and every "
                                            "scope item needs an acceptance criterion that traces to it. Missing: "
                                            + ", ".join("%s (%s)" % (o["id"], o["kind"]) for o in orphans)},
                      "traceability_check"):
            return brief_for(run, "scope")
    elif orphans and st["budgets"].get("trace_logged_for") != digest(run.payload("scope")):
        st["budgets"]["trace_logged_for"] = digest(run.payload("scope"))
        run.event("traceability", "orphans kept for consolidation to explain: " + ", ".join(o["id"] for o in orphans))

    if needs(run, "impact"):
        return brief_for(run, "impact")

    report = st.get("evidence_report") or {}
    if report.get("input_digest") != digest(run.payload("impact")):
        if evidence_gate(run):
            return brief_for(run, "impact")

    if needs(run, "triage"):
        return brief_for(run, "triage")
    if st["status"] == "escalated":
        return route(run)

    if needs(run, "analysis"):
        return brief_for(run, "analysis")
    if needs(run, "review"):
        return brief_for(run, "review")
    if run.payload("review")["verdict"] != "pass":
        escalate(run, "the quality review asked for rework and the budget is spent")
        return route(run)

    st["status"] = "awaiting_approval"
    render_documents(run)
    return dict(draft_view(run), action="approve")


def apply_decision(run, slot, payload):
    """Side effects of a recorded triage or review decision."""
    if slot == "triage":
        d = payload["decision"]
        if d == "rework" and not add_rework(run, payload["rework"], "orchestrator"):
            escalate(run, "triage asked for rework (%s) but the budget is spent" % payload["rework"]["reason"])
        elif d == "clarify":
            run.state["questions"] += payload["questions"]
        elif d == "escalate":
            escalate(run, payload["summary"])
    elif slot == "review" and payload["verdict"] == "rework":
        if not add_rework(run, payload["rework"], "quality_review"):
            escalate(run, "the quality review asked for rework but the budget is spent")


def cmd_record(args):
    run = open_run(args)
    slot = args.slot
    payload = read_json(args.file)
    errors = validate_payload(run, slot, payload)
    failures = run.state["budgets"]["schema_failures"]
    if errors:
        failures[slot] = failures.get(slot, 0) + 1
        escalated = failures[slot] > SCHEMA_RETRIES
        if escalated:
            escalate(run, "%s produced an invalid payload twice" % SLOT_AGENT[slot][0])
        run.save()
        emit({"ok": False, "slot": slot, "errors": errors, "escalated": escalated,
              "retry": None if escalated else "re-run %s with these errors; one retry left" % SLOT_AGENT[slot][0]})
        sys.exit(2)

    notes = []
    if slot == "impact" and run.worktree.exists():
        dirty = git_text(["status", "--porcelain"], run.worktree)
        head = git_text(["rev-parse", "HEAD"], run.worktree)
        if dirty or head != run.sha:
            git(["reset", "-q", "--hard", run.sha], run.worktree)
            git(["clean", "-qfdx"], run.worktree)
            notes.append("the worktree was modified during the Code Architect run; restored to the pinned commit")
            run.event("guard", notes[-1])

    failures[slot] = 0
    for r in pending_rework(run, slot):
        r["consumed"] = True
    previous = run.state["slots"].get(slot, {})
    run.state["slots"][slot] = {"payload": payload, "iteration": previous.get("iteration", 0) + 1,
                                "input_digest": digest(slot_inputs(run, slot)), "produced_at": now(),
                                "producer": SLOT_AGENT[slot][0]}
    apply_decision(run, slot, payload)
    run.event("record", "%s iteration %d" % (slot, run.state["slots"][slot]["iteration"]))
    run.save()
    emit({"ok": True, "slot": slot, "iteration": run.state["slots"][slot]["iteration"],
          "status": run.state["status"], "notes": notes})


def cmd_validate(args):
    run = open_run(args)
    errors = validate_payload(run, args.slot, read_json(args.file))
    emit({"ok": not errors, "errors": errors})
    sys.exit(0 if not errors else 2)


def cmd_check_evidence(args):
    run = open_run(args)
    impact = read_json(args.file)
    errors = schema.validate(impact, "ImpactAssessment")
    if errors:
        emit({"ok": False, "errors": errors})
        sys.exit(2)
    for _, _, _, _, ev in evidence_items(impact):
        ev["path"] = normalize_path(ev["path"])
    report = verify_impact(run.root, run.sha, impact, run.issues())
    emit(report)
    sys.exit(0 if not report["mismatches"] else 2)


def cmd_answer(args):
    run = open_run(args)
    response = read_json(args.file)
    errors = schema.validate(response, "ClarificationResponse")
    known = all_questions(run)
    errors += ["unknown question %s" % a["id"] for a in response.get("answers", []) if a["id"] not in known]
    if errors:
        emit({"ok": False, "errors": errors})
        sys.exit(2)
    answered = {a["id"] for a in response["answers"]}
    run.state["answers"] = [a for a in run.state["answers"] if a["id"] not in answered]
    for a in response["answers"]:
        run.state["answers"].append(dict(a, answered_by=response["answered_by"], answered_at=now()))
    run.state["status"] = "running"
    run.event("answers", ", ".join(sorted(answered)))
    run.save()
    emit({"ok": True, "answered": sorted(answered), "still_open": [q["id"] for q in open_questions(run)]})


def _human_gate(args, status_needed):
    run = open_run(args)
    if run.state["status"] != status_needed:
        raise TaError("the run is %s, not %s" % (run.state["status"], status_needed))
    return run


def cmd_approve(args):
    run = _human_gate(args, "awaiting_approval")
    run.state["status"] = "approved"
    run.event("approved", "by the human")
    run.save()
    emit(dict(draft_view(run), action="publish"))


def cmd_reject(args):
    run = _human_gate(args, "awaiting_approval")
    run.state["status"] = "rejected"
    run.event("rejected", args.reason)
    run.save()
    emit({"ok": True, "status": "rejected"})


def cmd_edit(args):
    run = _human_gate(args, "awaiting_approval")
    notes = Path(args.notes_file).read_text(encoding="utf-8-sig") if args.notes_file else args.notes
    if not notes or not notes.strip():
        raise TaError("edit needs --notes or --notes-file")
    add_rework(run, {"target": "consolidate", "reason": "human_edit", "refs": ["draft"], "instructions": notes},
               "human", counted=False)
    run.state["status"] = "running"
    run.save()
    emit({"ok": True, "next": "ta.py next"})


def cmd_published(args):
    run = _human_gate(args, "approved")
    run.state["status"] = "published"
    run.state["publication"] = {"issue": args.issue, "url": args.url, "at": now()}
    run.event("published", "#%s" % args.issue)
    run.save()
    emit({"ok": True, "status": "published", "issue": args.issue})


def cmd_status(args):
    run = open_run(args)
    st = run.state
    emit({"run_id": run.id, "status": st["status"], "commit_sha": run.sha,
          "slots": {s: {"iteration": e["iteration"], "stale": needs(run, s)} for s, e in st["slots"].items()},
          "open_questions": [q["id"] for q in open_questions(run)],
          "pending_rework": [r for r in st["rework"] if not r["consumed"]],
          "budgets": budget_view(run), "escalation": st["escalation"], "events": st["events"][-12:]})


def cmd_cleanup(args):
    run = open_run(args)
    # Only this run's worktree: a repo-wide `git worktree prune` would also drop other
    # people's stale entries.
    if run.worktree.exists():
        git(["worktree", "remove", "--force", str(run.worktree)], run.root)
    emit({"ok": True, "removed": str(run.worktree)})


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)

    def add(name, func, **kw):
        p = sub.add_parser(name, **kw)
        p.add_argument("--run", help="run id (default: .ticket-analysis/current)")
        p.set_defaults(func=func)
        return p

    p = add("init", cmd_init)
    p.add_argument("--proposal-file")
    p.add_argument("--ticket", type=int)
    p.add_argument("--title")
    p.add_argument("--ref", default="HEAD")
    p.add_argument("--requester")
    p.add_argument("--constraint", action="append")
    add("next", cmd_next)
    for name, func in (("record", cmd_record), ("validate", cmd_validate)):
        p = add(name, func)
        p.add_argument("slot", choices=SLOTS)
        p.add_argument("file")
    add("check-evidence", cmd_check_evidence).add_argument("file")
    add("answer", cmd_answer).add_argument("file")
    add("approve", cmd_approve)
    add("reject", cmd_reject).add_argument("--reason", required=True)
    p = add("edit", cmd_edit)
    p.add_argument("--notes")
    p.add_argument("--notes-file")
    p = add("published", cmd_published)
    p.add_argument("--issue", type=int, required=True)
    p.add_argument("--url")
    add("status", cmd_status)
    add("cleanup", cmd_cleanup)

    args = parser.parse_args(argv)
    try:
        args.func(args)
    except TaError as e:
        emit({"ok": False, "error": str(e)})
        sys.exit(1)


if __name__ == "__main__":
    main()
