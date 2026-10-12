"""Put an issue on the GitHub Project board and set its Status, points and Size.

The board's field and option IDs are discovered at runtime, so nothing here breaks when
a column is renamed or an option is added.

    python project_board.py fields [--owner OWNER] [--project N]
    python project_board.py place --issue 81 --status "Ready for pick up" --points 5 --size L
    python project_board.py place --issue 81 --status Backlog          # a stub: no estimate

Projects v2 needs a token scope the repo scope does not cover. Without it every call here
fails with a message telling you to run `gh auth refresh -s project`, and the caller is
expected to fall back to reporting what a human should set by hand - an issue that exists
with the wrong column beats no issue at all.
"""

import argparse
import json
import subprocess
import sys

SCOPE_HINT = (
    "GitHub Projects needs a token scope you do not have yet. Run:\n"
    "    gh auth refresh -s project\n"
    "(that opens a browser once). Until then the issue can still be created; say which "
    "column, points and size a human should set."
)


def gh(args, allow_fail=False):
    proc = subprocess.run(["gh"] + args, capture_output=True, text=True, encoding="utf-8")
    if proc.returncode != 0:
        err = (proc.stderr or proc.stdout or "").strip()
        if "scope" in err.lower():
            raise SystemExit("%s\n\ngh said: %s" % (SCOPE_HINT, err))
        if allow_fail:
            return None
        raise SystemExit("gh %s failed:\n%s" % (" ".join(args), err))
    return proc.stdout


def pick_project(owner, number=None):
    out = gh(["project", "list", "--owner", owner, "--format", "json", "--limit", "50"])
    projects = json.loads(out).get("projects", [])
    if not projects:
        raise SystemExit("No project boards found for owner %s." % owner)
    if number is not None:
        for p in projects:
            if int(p["number"]) == int(number):
                return p
        raise SystemExit("Owner %s has no project number %s." % (owner, number))
    if len(projects) > 1:
        listing = "\n".join("  %s - %s" % (p["number"], p["title"]) for p in projects)
        raise SystemExit("Several boards exist; pass --project N:\n%s" % listing)
    return projects[0]


def load_fields(owner, project_number):
    out = gh(["project", "field-list", str(project_number), "--owner", owner,
              "--format", "json", "--limit", "50"])
    return json.loads(out).get("fields", [])


def find_field(fields, *names):
    """Match a field by name, case-insensitively, trying each candidate in order."""
    by_name = {f["name"].strip().lower(): f for f in fields}
    for name in names:
        hit = by_name.get(name.lower())
        if hit:
            return hit
    for name in names:  # then a loose contains-match, so "Story Points" finds "Points"
        for key, field in by_name.items():
            if name.lower() in key:
                return field
    return None


def find_option(field, wanted):
    options = field.get("options") or []
    for opt in options:
        if opt["name"].strip().lower() == wanted.strip().lower():
            return opt
    for opt in options:
        if wanted.strip().lower() in opt["name"].strip().lower():
            return opt
    names = ", ".join(o["name"] for o in options) or "(none)"
    raise SystemExit("Field %r has no option %r. Options are: %s"
                     % (field["name"], wanted, names))


def cmd_fields(args):
    project = pick_project(args.owner, args.project)
    fields = load_fields(args.owner, project["number"])
    print("Project %s - %s (%s)" % (project["number"], project["title"], project["id"]))
    for f in fields:
        opts = ", ".join(o["name"] for o in (f.get("options") or []))
        print("  %-22s %-14s %s" % (f["name"], f.get("type", ""), opts))


def cmd_place(args):
    project = pick_project(args.owner, args.project)
    pid = project["id"]
    number = project["number"]
    fields = load_fields(args.owner, number)

    url = args.issue
    if not url.startswith("http"):
        repo = gh(["repo", "view", "--json", "url", "-q", ".url"]).strip()
        url = "%s/issues/%s" % (repo, url.lstrip("#"))

    added = json.loads(gh(["project", "item-add", str(number), "--owner", args.owner,
                           "--url", url, "--format", "json"]))
    item_id = added["id"]
    print("added %s to project %s as item %s" % (url, number, item_id))

    def set_option(field_names, value, label):
        field = find_field(fields, *field_names)
        if not field:
            print("! no %s field on this board - set it by hand" % label)
            return
        opt = find_option(field, value)
        gh(["project", "item-edit", "--id", item_id, "--project-id", pid,
            "--field-id", field["id"], "--single-select-option-id", opt["id"]])
        print("%s = %s" % (field["name"], opt["name"]))

    def set_number(field_names, value, label):
        field = find_field(fields, *field_names)
        if not field:
            print("! no %s field on this board - set it by hand" % label)
            return
        gh(["project", "item-edit", "--id", item_id, "--project-id", pid,
            "--field-id", field["id"], "--number", str(value)])
        print("%s = %s" % (field["name"], value))

    if args.status:
        set_option(["Status"], args.status, "Status")
    if args.points is not None:
        set_number(["Story Points", "Points", "Estimate"], args.points, "story points")
    if args.size:
        set_option(["Size", "T-Shirt Size"], args.size, "Size")


def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except AttributeError:
        pass
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--owner", default="emaforlin")
    ap.add_argument("--project", type=int, default=None, help="board number, if several exist")
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("fields", help="show the board's fields and their options")

    place = sub.add_parser("place", help="add an issue and set its fields")
    place.add_argument("--issue", required=True, help="issue number or URL")
    place.add_argument("--status", help='e.g. "Ready for pick up" or Backlog')
    place.add_argument("--points", type=float, default=None)
    place.add_argument("--size")

    args = ap.parse_args()
    {"fields": cmd_fields, "place": cmd_place}[args.cmd](args)


if __name__ == "__main__":
    main()
