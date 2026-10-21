"""Tests for the deterministic half of the ticket-analysis graph.

    python -m unittest discover -s .claude/skills/ticket-analysis/scripts -v

Each test builds a throwaway git repository, starts a run in it and plays the agents' part
with fixed payloads, so routing, gates and the evidence verifier run exactly as they do in a
real analysis. No network: TA_NO_GH keeps gh out of it.
"""

import contextlib
import copy
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import schema  # noqa: E402
import ta  # noqa: E402

DASH_APP_C = """\
#include "dash_app.h"

static const char *TAG = "dash_app";

esp_err_t dash_app_dispatch(const system_cmd_t *cmd)
{
    switch (cmd->opcode) {
    case CMD_SET_SKIN:
        return dash_app_set_skin(cmd);
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}
"""


def opt(label):
    return {"label": label, "consequence": "consequence of " + label}


def requirements(blocking=True):
    return {
        "goal": "The driver can switch skins from the wheel without the exporter console.",
        "functional": [{"id": "FR-1", "statement": "The dash shall switch skin on a wheel button.",
                        "rationale": "No keyboard in the rig.", "source": {"kind": "quote", "text": "from the wheel"},
                        "priority": "must"}],
        "non_functional": [{"id": "NFR-1", "statement": "The switch shall complete quickly.",
                            "rationale": "Mid-session use.", "source": {"kind": "inferred", "text": "racing"},
                            "priority": "should", "category": "latency", "target": "< 500 ms"}],
        "assumptions": [],
        "ambiguities": [{"id": "Q-1", "question": "Next skin or a fixed one?", "why_it_matters": "Changes the opcode.",
                         "blocking": blocking, "options": [opt("next"), opt("fixed")],
                         "default_if_unanswered": None if blocking else "next", "affects": ["FR-1"]}],
        "out_of_scope_hints": [],
    }


def scope(with_nfr_ac=True):
    criteria = [{"id": "AC-1", "statement": "tests/dash_app covers CMD_NEXT_SKIN.", "verification": "host_test",
                 "traces_to": ["FR-1"]}]
    if with_nfr_ac:
        criteria.append({"id": "AC-2", "statement": "The switch log shows < 500 ms on the board.",
                         "verification": "hil", "traces_to": ["NFR-1"]})
    return {
        "summary": "A NEXT_SKIN opcode in dash_app.",
        "in_scope": [{"id": "S-1", "item": "NEXT_SKIN opcode", "traces_to": ["FR-1", "NFR-1"]}],
        "out_of_scope": [],
        "acceptance_criteria": criteria,
        "dependencies": [],
        "component_hypotheses": [{"id": "H-1", "component": "libs/dash_app", "expected_change": "new opcode",
                                  "reason": "dispatch lives there"}],
        "sequencing": ["S-1"],
        "open_questions": [],
    }


def evidence(quote="switch (cmd->opcode) {", start=7, end=7, path="libs/dash_app/dash_app.c"):
    return {"path": path, "line_start": start, "line_end": end, "quote": quote, "kind": "code"}


def impact(sha, finding_quote="switch (cmd->opcode) {"):
    return {
        "commit_sha": sha,
        "hypotheses": [{"id": "H-1", "verdict": "confirmed", "note": "", "evidence": [evidence()]}],
        "components": [{"path": "libs/dash_app", "change": "modify", "build_systems": ["root_cmake", "esp_idf"],
                        "platforms": ["firmware", "simulation", "host_tests"], "serves": ["S-1"]}],
        "findings": [{"id": "F-1", "type": "risk", "severity": "major",
                      "statement": "dispatch has no default for new opcodes", "evidence": [evidence(finding_quote)],
                      "affects": ["S-1"], "affects_scope": "amends", "recommendation": "add the case"}],
        "contract_changes": [],
        "resource_impact": [],
        "test_impact": [{"suite": "tests/dash_app", "existing": [], "to_add": ["next skin"], "covers": ["AC-1"]}],
        "unverified": [],
        "estimate": {"points": 3, "size": "M", "reasoning": "one component plus tests"},
    }


def analysis(pointer="`libs/dash_app/dash_app.c` L7-12"):
    body = "\n".join([
        "## Context", "", "Dispatch lives in %s." % pointer, "",
        "## Proposal", "", "Add `CMD_NEXT_SKIN`.", "",
        "## Acceptance criteria", "",
        "- [ ] tests/dash_app covers CMD_NEXT_SKIN.",
        "- [ ] The switch log shows < 500 ms on the board.", "",
        "## Related", "", "None.",
    ])
    return {
        "title": "dash_app: add a next-skin command",
        "labels": ["enhancement"],
        "estimate": {"points": 3, "size": "M", "reasoning": "like #37"},
        "body_markdown": body,
        "criteria": [{"id": "AC-1", "text": "tests/dash_app covers CMD_NEXT_SKIN."},
                     {"id": "AC-2", "text": "The switch log shows < 500 ms on the board."}],
        "decision_log": [],
        "residual_risks": [],
    }


PROCEED = {"decision": "proceed", "summary": "Only amends findings."}
PASS = {"verdict": "pass", "problems": []}


class RunTestCase(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="ta-test-"))
        self.repo = self.tmp / "repo"
        (self.repo / "libs" / "dash_app").mkdir(parents=True)
        (self.repo / "libs" / "dash_app" / "dash_app.c").write_text(DASH_APP_C, encoding="utf-8", newline="\n")
        (self.repo / ".gitignore").write_text(".ticket-analysis/\n", encoding="utf-8")
        for cmd in (["init", "-q"], ["add", "."],
                    ["-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "init"]):
            subprocess.run(["git"] + cmd, cwd=self.repo, check=True, capture_output=True)
        self.sha = subprocess.run(["git", "rev-parse", "HEAD"], cwd=self.repo, check=True,
                                  capture_output=True, text=True).stdout.strip()
        self.old_cwd = os.getcwd()
        os.chdir(self.repo)
        os.environ["TA_NO_GH"] = "1"
        proposal = self.tmp / "proposal.md"
        proposal.write_text("Switch skins from the wheel.", encoding="utf-8")
        code, out = self.ta("init", "--proposal-file", str(proposal), "--title", "Next skin", "--requester", "t")
        self.assertEqual(code, 0, out)
        self.run_dir = Path(out["run_dir"])

    def tearDown(self):
        os.chdir(self.old_cwd)
        subprocess.run(["git", "worktree", "remove", "--force", str(self.run_dir / "wt")], cwd=self.repo,
                       capture_output=True)
        shutil.rmtree(self.tmp, ignore_errors=True)

    def ta(self, *argv):
        buf = io.StringIO()
        code = 0
        with contextlib.redirect_stdout(buf):
            try:
                ta.main(list(argv))
            except SystemExit as e:
                code = e.code or 0
        return code, json.loads(buf.getvalue())

    def record(self, slot, payload, expect_ok=True):
        path = self.tmp / ("%s.json" % slot)
        path.write_text(json.dumps(payload), encoding="utf-8")
        code, out = self.ta("record", slot, str(path))
        if expect_ok:
            self.assertEqual(code, 0, out)
        return code, out

    def answer(self, *ids):
        path = self.tmp / "answers.json"
        path.write_text(json.dumps({"answers": [{"id": i, "choice": "next"} for i in ids], "answered_by": "t"}),
                        encoding="utf-8")
        code, out = self.ta("answer", str(path))
        self.assertEqual(code, 0, out)

    def next(self):
        code, out = self.ta("next")
        self.assertEqual(code, 0, out)
        return out

    def assert_agent(self, action, slot):
        self.assertEqual(action["action"], "agent", action)
        self.assertEqual(action["slot"], slot, action)
        self.assertTrue(Path(action["brief"]).exists())

    def state(self):
        return json.loads((self.run_dir / "state.json").read_text(encoding="utf-8"))

    def through_impact(self, impact_payload=None):
        self.record("requirements", requirements(blocking=False))
        self.record("scope", scope())
        self.assert_agent(self.next(), "impact")
        self.record("impact", impact_payload or impact(self.sha))


class SchemaTests(unittest.TestCase):
    def test_reports_missing_unknown_enum_and_pattern(self):
        bad = requirements()
        del bad["goal"]
        bad["extra"] = 1
        bad["functional"][0]["priority"] = "maybe"
        bad["functional"][0]["id"] = "R1"
        errors = "\n".join(schema.validate(bad, "RequirementsSpec"))
        for fragment in ("'goal'", "'extra'", "'maybe'", "'R1'"):
            self.assertIn(fragment, errors)

    def test_booleans_are_not_integers(self):
        ev = evidence()
        ev["line_start"] = True
        self.assertTrue(schema.validate(ev, "Evidence"))

    def test_fixtures_are_valid(self):
        for payload, name in ((requirements(), "RequirementsSpec"), (scope(), "ScopeDefinition"),
                              (impact("0" * 40), "ImpactAssessment"), (analysis(), "FunctionalAnalysis"),
                              (PROCEED, "RoutingDecision"), (PASS, "QualityReview")):
            self.assertEqual(schema.validate(payload, name), [], name)


class QuoteTests(unittest.TestCase):
    def test_read_gutter_and_whitespace_are_ignored(self):
        self.assertEqual(ta.normalize_quote("     7\t    switch (cmd->opcode) {\n     8\t    case X:"),
                         "switch (cmd->opcode) {\ncase X:")

    def test_worktree_prefix_is_stripped(self):
        self.assertEqual(ta.normalize_path("C:\\r\\.ticket-analysis\\runs\\20261020-x\\wt\\libs\\a.c"), "libs/a.c")


class HappyPathTest(RunTestCase):
    def test_full_graph_to_publication(self):
        self.assert_agent(self.next(), "requirements")
        self.record("requirements", requirements())

        action = self.next()
        self.assertEqual(action["action"], "clarify")
        self.assertEqual([q["id"] for q in action["questions"]], ["Q-1"])
        self.answer("Q-1")

        # The answer makes the requirements stale: they run again with it.
        self.assert_agent(self.next(), "requirements")
        self.record("requirements", requirements(blocking=False))
        self.assert_agent(self.next(), "scope")
        self.record("scope", scope())
        self.assert_agent(self.next(), "impact")
        self.record("impact", impact(self.sha))
        self.assert_agent(self.next(), "triage")
        self.assertEqual(self.state()["evidence_report"]["mismatches"], [])
        self.record("triage", PROCEED)
        self.assert_agent(self.next(), "analysis")
        self.record("analysis", analysis())
        self.assert_agent(self.next(), "review")
        self.record("review", PASS)

        action = self.next()
        self.assertEqual(action["action"], "approve")
        self.assertEqual(action["mode"], "create")
        self.assertIn("## Context", Path(action["body"]).read_text(encoding="utf-8"))
        self.assertIn("| FR-1 | S-1 | AC-1 |", Path(action["appendix"]).read_text(encoding="utf-8"))

        code, out = self.ta("approve")
        self.assertEqual(out["action"], "publish")
        self.assertEqual(self.next()["action"], "publish")
        self.ta("published", "--issue", "99")
        self.assertEqual(self.next(), {"action": "done", "status": "published", "escalation": None,
                                       "publication": self.state()["publication"]})

    def test_human_edit_reruns_consolidation_only(self):
        self.through_impact()
        self.next()
        self.record("triage", PROCEED)
        self.next()
        self.record("analysis", analysis())
        self.next()
        self.record("review", PASS)
        self.assertEqual(self.next()["action"], "approve")
        code, _ = self.ta("edit", "--notes", "Shorter Context.")
        self.assertEqual(code, 0)
        action = self.next()
        self.assert_agent(action, "analysis")
        brief = json.loads(Path(action["brief"]).read_text(encoding="utf-8"))
        self.assertEqual(brief["rework"][0]["instructions"], "Shorter Context.")


class GateTests(RunTestCase):
    def test_traceability_gate_sends_the_analyst_back_once(self):
        self.record("requirements", requirements(blocking=False))
        self.record("scope", scope(with_nfr_ac=False))
        action = self.next()
        self.assert_agent(action, "scope")
        brief = json.loads(Path(action["brief"]).read_text(encoding="utf-8"))
        self.assertEqual(brief["rework"][0]["refs"], ["NFR-1"])
        # Still orphaned after the retry: the run moves on and consolidation must explain it.
        self.record("scope", scope(with_nfr_ac=False))
        self.assert_agent(self.next(), "impact")

    def test_evidence_mismatch_gets_one_retry_then_demotes(self):
        self.through_impact(impact(self.sha, finding_quote="this line is not in the file"))
        action = self.next()
        self.assert_agent(action, "impact")
        brief = json.loads(Path(action["brief"]).read_text(encoding="utf-8"))
        self.assertEqual(brief["rework"][0]["reason"], "evidence_mismatch")

        self.record("impact", impact(self.sha, finding_quote="this line is not in the file"))
        self.assert_agent(self.next(), "triage")
        stored = self.state()["slots"]["impact"]["payload"]
        self.assertEqual(stored["findings"][0]["severity"], "info")
        self.assertEqual(stored["findings"][0]["evidence"], [])
        self.assertIn("F-1", stored["unverified"][0]["claim"])

    def test_wrong_line_numbers_say_where_the_quote_is(self):
        bad = impact(self.sha)
        bad["findings"][0]["evidence"] = [evidence(start=2, end=3)]
        report = ta.verify_impact(self.repo, self.sha, bad, [])
        self.assertEqual(report["mismatches"][0]["reason"], "quote_differs")
        self.assertEqual(report["mismatches"][0]["found_at"], 7)

    def test_unbacked_pointer_fails_twice_then_escalates(self):
        self.through_impact()
        self.next()
        self.record("triage", PROCEED)
        self.next()
        bad = analysis(pointer="`libs/dash_app/dash_app.c` L1-2")
        code, out = self.record("analysis", bad, expect_ok=False)
        self.assertEqual(code, 2)
        self.assertIn("not backed by verified evidence", "\n".join(out["errors"]))
        self.assertFalse(out["escalated"])
        code, out = self.record("analysis", bad, expect_ok=False)
        self.assertTrue(out["escalated"])
        self.assertEqual(self.next()["status"], "escalated")

    def test_criteria_must_appear_as_checkboxes(self):
        self.through_impact()
        self.next()
        self.record("triage", PROCEED)
        self.next()
        bad = analysis()
        bad["criteria"][1]["text"] = "Something the body never says."
        code, out = self.record("analysis", bad, expect_ok=False)
        self.assertIn("AC-2", "\n".join(out["errors"]))

    def test_triage_clarify_reruns_the_analyst_with_the_answer(self):
        self.through_impact()
        self.next()
        question = {"id": "Q-T1", "question": "Break wire compatibility?", "why_it_matters": "Exporter sync.",
                    "blocking": True, "options": [opt("yes"), opt("no")], "default_if_unanswered": None,
                    "affects": ["FR-1"]}
        self.record("triage", {"decision": "clarify", "summary": "needs a product call", "questions": [question]})
        action = self.next()
        self.assertEqual(action["action"], "clarify")
        self.assertEqual(action["questions"][0]["origin"], "triage")
        self.answer("Q-T1")
        self.assert_agent(self.next(), "scope")

    def test_rework_budget_escalates(self):
        self.through_impact()
        rework = {"decision": "rework", "summary": "scope contradicts the code",
                  "rework": {"target": "analyst", "reason": "finding_invalidates_scope", "refs": ["F-1"],
                             "instructions": "Drop S-1."}}
        for _ in range(ta.REWORK_PER_TARGET):
            self.assert_agent(self.next(), "triage")
            self.record("triage", rework)
            self.assert_agent(self.next(), "scope")
            changed = scope()
            changed["summary"] += " (revised %d)" % len(self.state()["rework"])
            self.record("scope", changed)
            self.assert_agent(self.next(), "impact")
            self.record("impact", impact(self.sha))
        self.assert_agent(self.next(), "triage")
        self.record("triage", rework)
        done = self.next()
        self.assertEqual(done["status"], "escalated")
        self.assertIn("budget", done["escalation"]["reason"])

    def test_worktree_writes_are_reverted(self):
        self.record("requirements", requirements(blocking=False))
        self.record("scope", scope())
        self.next()
        (self.run_dir / "wt" / "stray.txt").write_text("x", encoding="utf-8")
        _, out = self.record("impact", impact(self.sha))
        self.assertTrue(out["notes"])
        self.assertFalse((self.run_dir / "wt" / "stray.txt").exists())

    def test_semantic_errors_name_the_ids(self):
        self.record("requirements", requirements(blocking=False))
        bad = scope()
        bad["acceptance_criteria"][0]["traces_to"] = ["FR-9"]
        code, out = self.record("scope", bad, expect_ok=False)
        self.assertIn("FR-9", "\n".join(out["errors"]))
        self.record("scope", scope())
        wrong = impact(self.sha)
        wrong["hypotheses"] = []
        code, out = self.record("impact", wrong, expect_ok=False)
        self.assertIn("no verdict for hypothesis H-1", out["errors"])


if __name__ == "__main__":
    unittest.main()
