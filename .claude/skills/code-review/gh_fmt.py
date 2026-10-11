"""JSON helpers for gh.sh: format GitHub API responses, merge pages, build request bodies.

Usage: python gh_fmt.py <mode> [args...]   (JSON input on stdin unless noted)
"""

import json
import os
import sys


def load():
    return json.load(sys.stdin)


def pr(d):
    flags = (" (merged)" if d.get("merged") else "") + (" (draft)" if d.get("draft") else "")
    print(f"PR #{d['number']}: {d['title']}")
    print(f"state:   {d['state']}{flags}")
    print(f"author:  {d['user']['login']}")
    print(f"branch:  {d['head']['ref']} -> {d['base']['ref']}")
    print(f"head:    {d['head']['sha']}")
    print(f"url:     {d['html_url']}")
    print()
    print(d.get("body") or "(no description)")


def files(rows):
    for f in rows:
        prev = f" (from {f['previous_filename']})" if f.get("previous_filename") else ""
        print(f"{f['status']:<9} +{f['additions']:<5} -{f['deletions']:<5} {f['filename']}{prev}")


def issue(d):
    i = d["issue"]
    labels = ", ".join(lbl["name"] for lbl in i.get("labels", [])) or "-"
    print(f"#{i['number']}: {i['title']}")
    print(f"state:   {i['state']}   labels: {labels}")
    print(f"url:     {i['html_url']}")
    print()
    print(i.get("body") or "(no description)")
    for c in d["comments"]:
        print(f"\n--- comment by {c['user']['login']} at {c['created_at']}")
        print(c.get("body") or "")


def comments(d):
    rows = []
    for c in d["review"]:
        loc = f"{c['path']}:{c.get('line') or c.get('original_line') or '?'}"
        rep = f"  [reply to #{c['in_reply_to_id']}]" if c.get("in_reply_to_id") else ""
        rows.append((c["created_at"], f"--- #{c['id']}  {c['user']['login']}  {loc}{rep}\n{c['body']}\n"))
    for c in d["convo"]:
        rows.append((c["created_at"], f"--- #{c['id']}  {c['user']['login']}  (conversation)\n{c['body']}\n"))
    for _, text in sorted(rows):
        print(text)


def pr_list(rows):
    for p in rows:
        print(f"#{p['number']}  {p['state']}  {p['user']['login']}  {p['head']['ref']}  {p['title']}")


def posted(c):
    loc = f"  {c['path']}:{c.get('line')}" if c.get("path") else ""
    print(f"posted #{c['id']}{loc}  {c['html_url']}")


def merge(directory):
    out = []
    for name in sorted(os.listdir(directory)):
        with open(os.path.join(directory, name), encoding="utf-8") as f:
            out.extend(json.load(f))
    print(json.dumps(out))


def body(path, pairs):
    with open(path, encoding="utf-8") as f:
        obj = {"body": f.read()}
    for kv in pairs:
        k, v = kv.split("=", 1)
        obj[k] = int(v) if v.isdigit() else v
    print(json.dumps(obj))


def main():
    mode, args = sys.argv[1], sys.argv[2:]
    if mode == "merge":
        merge(args[0])
    elif mode == "body":
        body(args[0], args[1:])
    elif mode == "count":
        print(len(load()))
    elif mode == "head_sha":
        print(load()["head"]["sha"])
    elif mode == "raw":
        print(json.dumps(load(), indent=2))
    else:
        {"pr": pr, "files": files, "issue": issue, "comments": comments, "list": pr_list, "posted": posted}[mode](load())


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
