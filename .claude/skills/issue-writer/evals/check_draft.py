"""Mechanical checks for an issue draft produced by the issue-writer skill.

Usage:
    python check_draft.py <draft.md> [--repo <repo-root>] [--mode refined|stub]

Prints a JSON report. Covers only what a script can decide: title shape, label set,
sections present, checkbox hygiene, body length, and whether every `path:line`
reference points at a file that exists and is long enough to contain the line.
Judgement calls (is the criterion falsifiable, is the question blocking) stay with a
human or a grading agent.
"""

import argparse
import json
import os
import re
import sys

KNOWN_LABELS = {"bug", "enhancement", "documentation", "duplicate", "good first issue",
                "help wanted", "invalid", "question", "wontfix"}
HOUSE_LABELS = {"bug", "enhancement", "documentation"}
COMMIT_PREFIXES = ("feat:", "fix:", "chore:", "refactor:", "docs:", "test:", "bugfix:")

REF_RE = re.compile(
    r"(?P<path>[A-Za-z0-9_][A-Za-z0-9_./\-]*\.(?:cpp|hpp|cmake|defaults|json|yaml|cc|yml|txt|md|py|c|h))"
    r"(?:[`\s]*(?::|\bL|\bline\s+|#L)\s*(?P<l1>\d+)(?:\s*[-–]\s*L?(?P<l2>\d+))?)?",
    re.IGNORECASE,
)


def parse_draft(text):
    lines = text.splitlines()
    title = labels = None
    body_start = 0
    for i, line in enumerate(lines[:6]):
        stripped = line.strip()
        if stripped.lower().startswith("title:"):
            title = stripped.split(":", 1)[1].strip()
            body_start = max(body_start, i + 1)
        elif stripped.lower().startswith("labels:"):
            labels = [l.strip() for l in stripped.split(":", 1)[1].split(",") if l.strip()]
            body_start = max(body_start, i + 1)
    body = "\n".join(lines[body_start:]).strip()
    return title, labels, body


def check_title(title):
    out = {"title": title}
    if not title:
        out["ok"] = False
        out["why"] = "no `Title:` line found"
        return out
    m = re.match(r"^(?P<scope>[A-Za-z0-9_.\-/]+):\s+(?P<summary>.+)$", title)
    out["scope"] = m.group("scope") if m else None
    problems = []
    if not m:
        problems.append("missing `<scope>: ` prefix")
    else:
        summary = m.group("summary")
        if summary[:1].isupper() and not re.match(r"^[A-Z_]{2,}\b", summary):
            problems.append("summary starts with a capital letter")
        if summary.endswith("."):
            problems.append("summary ends with a period")
        if title.lower().startswith(COMMIT_PREFIXES):
            problems.append("uses a conventional-commit prefix")
    out["length"] = len(title)
    out["ok"] = not problems
    out["why"] = "; ".join(problems)
    return out


def check_labels(labels):
    labels = labels or []
    unknown = [l for l in labels if l.lower() not in KNOWN_LABELS]
    off_house = [l for l in labels if l.lower() in KNOWN_LABELS and l.lower() not in HOUSE_LABELS]
    return {
        "labels": labels,
        "ok": bool(labels) and not unknown,
        "invented_labels": unknown,
        "outside_usual_three": off_house,
    }


SKIP_DIRS = {".git", "build", "_deps", "node_modules", "managed_components", ".vscode"}


def index_basenames(repo_root):
    """basename -> [relative paths], so a draft may cite `skin_builder.c` without its directory."""
    index = {}
    for dirpath, dirnames, filenames in os.walk(repo_root):
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
        for name in filenames:
            index.setdefault(name, []).append(os.path.join(dirpath, name))
    return index


def check_refs(body, repo_root):
    index = index_basenames(repo_root)
    seen, results = set(), []
    for m in REF_RE.finditer(body):
        path = m.group("path").strip("`")
        l1, l2 = m.group("l1"), m.group("l2")
        key = (path, l1, l2)
        if key in seen:
            continue
        seen.add(key)
        entry = {"ref": m.group(0).strip(), "path": path, "line": l1, "line_end": l2}
        candidates = []
        full = os.path.join(repo_root, path)
        if os.path.isfile(full):
            candidates = [full]
        else:
            # a bare or partial path: match any indexed file whose tail is this path
            tail = path.replace("\\", "/")
            candidates = [p for p in index.get(os.path.basename(tail), [])
                          if p.replace("\\", "/").endswith(tail)]
            if candidates:
                entry["resolved_to"] = [os.path.relpath(p, repo_root).replace("\\", "/")
                                        for p in candidates]
        if not candidates:
            entry["status"] = "file_not_found" if l1 else "path_unverified"
        else:
            entry["status"] = "ok"
            if len(candidates) > 1:
                entry["status"] = "ok_ambiguous_basename"
            if l1:
                lengths = []
                for cand in candidates:
                    try:
                        with open(cand, "rb") as fh:
                            lengths.append(sum(1 for _ in fh))
                    except OSError as exc:  # unreadable file is a finding, not a crash
                        entry["status"] = "unreadable: %s" % exc
                if lengths:
                    entry["file_lines"] = max(lengths)
                    if int(l2 or l1) > max(lengths):
                        entry["status"] = "line_out_of_range"
        results.append(entry)
    # only a reference carrying a line number asserts that the file exists today
    bad = [r for r in results if r["line"] and not r["status"].startswith("ok")]
    with_lines = [r for r in results if r["line"]]
    return {
        "total": len(results),
        "with_line_numbers": len(with_lines),
        "broken": bad,
        "ok": bool(with_lines) and not bad,
        "refs": results,
    }


def main():
    try:  # the drafts contain em-dashes; the Windows console default would mangle them
        sys.stdout.reconfigure(encoding="utf-8")
    except AttributeError:
        pass
    ap = argparse.ArgumentParser()
    ap.add_argument("draft")
    ap.add_argument("--repo", default=os.getcwd())
    ap.add_argument("--mode", choices=["refined", "stub", "refine"], default="refined")
    args = ap.parse_args()

    with open(args.draft, encoding="utf-8") as fh:
        text = fh.read()

    title, labels, body = parse_draft(text)
    sections = re.findall(r"^#{2,3}\s+(.+)$", body, re.MULTILINE)
    lowered = [s.lower() for s in sections]
    unchecked = len(re.findall(r"^\s*[-*]\s*\[ \]", body, re.MULTILINE))
    prechecked = len(re.findall(r"^\s*[-*]\s*\[[xX]\]", body, re.MULTILINE))

    report = {
        "draft": args.draft,
        "mode": args.mode,
        "title": check_title(title),
        "labels": check_labels(labels),
        "sections": sections,
        "body_lines": len(body.splitlines()),
        "checkboxes": {"unchecked": unchecked, "prechecked": prechecked,
                       "ok": prechecked == 0},
        "references": check_refs(body, args.repo),
    }

    def has(name):
        return any(name in s for s in lowered)

    whole = text  # the board line may sit above the body, next to Title/Labels
    status = None
    for candidate in ("ready for pick up", "backlog"):
        if re.search(candidate, whole, re.IGNORECASE):
            status = candidate
            break
    points = re.search(r"(\d+(?:\.\d+)?)\s*(?:story )?points?|points?\s*[:=]\s*(\d+)",
                       whole, re.IGNORECASE)
    size = re.search(r"\bsize\s*[:=]?\s*(XS|S|M|L|XL)\b", whole)
    report["board"] = {
        "status": status,
        "points": next((g for g in (points.groups() if points else []) if g), None),
        "size": size.group(1) if size else None,
        "ok": bool(status) and (
            status == "backlog" if args.mode == "stub"
            else bool(points) and bool(size)),
    }
    report["word_count"] = len(body.split())

    if args.mode == "refined":
        feature = has("context") and has("proposal") and has("acceptance criteria")
        defect = (has("summary") or has("current behaviour") or has("current behavior")) \
            and has("acceptance criteria")
        report["shape"] = {
            "matches_feature_template": feature,
            "matches_defect_template": defect,
            "ok": feature or defect,
            "has_acceptance_criteria": has("acceptance criteria"),
            "criteria_count": unchecked,
            "in_length_band_30_100": 25 <= report["body_lines"] <= 110,
        }
    else:
        marked = bool(re.search(r"not refined|spec pending|sin refinar", body, re.IGNORECASE))
        report["shape"] = {
            "marked_not_refined": marked,
            "has_to_refine_section": has("to refine"),
            "no_proposal_section": not has("proposal"),
            "no_acceptance_criteria": not has("acceptance criteria"),
            "has_where_pointer": bool(re.search(r"\*\*where", body, re.IGNORECASE)),
            "has_origin_pointer": bool(re.search(r"came from|viene de|origin", body, re.IGNORECASE)),
            "is_short": report["body_lines"] <= 22,
            "ok": marked and not has("proposal") and not has("acceptance criteria"),
        }

    json.dump(report, sys.stdout, indent=2, ensure_ascii=False)
    print()


if __name__ == "__main__":
    main()
