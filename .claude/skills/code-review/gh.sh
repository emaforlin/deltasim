#!/bin/bash
# GitHub REST helper for the code-review skill, for machines without the `gh` CLI.
# Reads are unrestricted; the writes are `inline` and `reply` (post a comment).
#
# Needs: bash, curl, python 3 (gh_fmt.py, next to this script, does the JSON; no jq).
#
# Repo: owner/name parsed from `git remote get-url origin`; override with $GH_REPO.
# Token resolution order:
#   1. $GH_TOKEN or $GITHUB_TOKEN if exported
#   2. `git credential fill` for github.com (what Git Credential Manager already stores)
# The token goes to curl over stdin (--config -) so it never appears in argv/ps, and is
# never echoed.

set -euo pipefail

API=https://api.github.com
PY=${PYTHON:-python}
export PYTHONIOENCODING=utf-8

die() { echo "gh.sh: $*" >&2; exit 1; }

command -v curl >/dev/null || die "curl not found"
command -v "$PY" >/dev/null || die "python not found (set \$PYTHON)"

if [ -n "${GH_REPO:-}" ]; then
  REPO=$GH_REPO
else
  url=$(git remote get-url origin 2>/dev/null) || die "no origin remote; set \$GH_REPO=owner/name"
  REPO=$(printf '%s' "$url" | sed -E 's#^(https://github\.com/|git@github\.com:)##; s#\.git$##')
  case "$REPO" in */*) ;; *) die "cannot parse owner/name from origin '$url'; set \$GH_REPO" ;; esac
fi

TOKEN=${GH_TOKEN:-${GITHUB_TOKEN:-}}
if [ -z "$TOKEN" ]; then
  TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | GIT_TERMINAL_PROMPT=0 git credential fill 2>/dev/null \
    | sed -n 's/^password=//p') || true
fi
[ -n "$TOKEN" ] || die "no token: export \$GH_TOKEN, or store a github.com credential for git. See SETUP.md"

# _req <method> <url> [extra curl args...] -> prints "body\nSTATUS"
_req() {
  local method="$1" url="$2"; shift 2
  printf 'header = "Authorization: Bearer %s"\n' "$TOKEN" \
    | curl -sS --config - -X "$method" -w '\n%{http_code}' \
        -H 'Accept: application/vnd.github+json' -H 'X-GitHub-Api-Version: 2022-11-28' \
        "$@" "$url"
}

# api <method> <path> [extra curl args...] -> body on stdout, dies on non-2xx
api() {
  local method="$1" path="${2#/}"; shift 2
  local raw status body
  raw=$(_req "$method" "$API/$path" "$@")
  status=${raw##*$'\n'}
  body=${raw%$'\n'*}
  case "$status" in
    2*) printf '%s' "$body" ;;
    401) die "HTTP 401: token rejected (expired, or not a GitHub token)" ;;
    403|404) die "HTTP $status on $path: token lacks access to $REPO (private repo needs 'repo' scope / Contents+Issues+Pull requests read)" ;;
    422) die "HTTP 422 on $path: $(printf '%s' "$body" | head -c 400)
(for 'inline': the line must be inside one of the PR's diff hunks; post a PR-level comment with a permalink instead)" ;;
    *)   die "HTTP $status on $path: $(printf '%s' "$body" | head -c 400)" ;;
  esac
}

HERE=$(cd "$(dirname "$0")" && pwd)
# Native Windows python cannot open Git Bash paths like /tmp/...; convert when cygpath exists.
winpath() { if command -v cygpath >/dev/null; then cygpath -w "$1"; else printf '%s' "$1"; fi; }
fmt() { "$PY" "$(winpath "$HERE/gh_fmt.py")" "$@"; }

# api_all <path> -> every page concatenated into one JSON array
api_all() {
  local path="$1" sep page=1 chunk
  local tmp; tmp=$(mktemp -d) || die "could not create a temp dir"
  case "$path" in *\?*) sep='&' ;; *) sep='?' ;; esac
  while [ "$page" -le 20 ]; do
    chunk=$(api GET "$path${sep}per_page=100&page=$page")
    printf '%s' "$chunk" > "$tmp/$(printf '%03d' "$page").json"
    [ "$(printf '%s' "$chunk" | fmt count)" -lt 100 ] && break
    page=$((page + 1))
  done
  fmt merge "$(winpath "$tmp")"
  rm -rf "$tmp"
}

# body_json <file> [key=value...] -> JSON object with "body" read from the file
body_json() { local file="$1"; shift; fmt body "$(winpath "$file")" "$@"; }

check_num() { case "$1" in ''|*[!0-9]*) die "$2 must be a positive integer, got: $1" ;; esac; }

usage() {
  cat >&2 <<'USAGE'
usage: gh.sh <command> [args]          (repo from origin, or $GH_REPO)

  pr       <n> [--json]        title, state, head -> base, head sha, body
  files    <n>                 changed files with status and +/- counts
  diff     <n>                 unified diff
  issue    <n> [--json]        issue title, state, labels, body and all comments
  comments <n>                 review (inline) comments and PR conversation comments
  list     [state]             PRs (open|closed|all, default open)
  raw      <api-path>          any GET, e.g. raw repos/OWNER/REPO/actions/runs?per_page=5
  inline   <n> <file> <path> <line>
                               review comment anchored to path:line on the PR head,
                               RIGHT side. GitHub rejects lines outside the diff hunks
                               (422). Body read from <file>.
  reply    <n> <file> [comment-id]
                               PR conversation comment, or with <comment-id> a reply in
                               that review comment's thread. Body read from <file>.
USAGE
  exit 2
}

[ $# -ge 1 ] || usage
cmd="$1"; shift

case "$cmd" in
  pr)
    [ $# -ge 1 ] || usage; check_num "$1" "PR number"
    json=$(api GET "repos/$REPO/pulls/$1")
    if [ "${2:-}" = "--json" ]; then printf '%s\n' "$json"; else printf '%s' "$json" | fmt pr; fi
    ;;

  files)
    [ $# -ge 1 ] || usage; check_num "$1" "PR number"
    api_all "repos/$REPO/pulls/$1/files" | fmt files
    ;;

  diff)
    [ $# -ge 1 ] || usage; check_num "$1" "PR number"
    api GET "repos/$REPO/pulls/$1" -H 'Accept: application/vnd.github.v3.diff'
    ;;

  issue)
    [ $# -ge 1 ] || usage; check_num "$1" "issue number"
    issue=$(api GET "repos/$REPO/issues/$1")
    comments=$(api_all "repos/$REPO/issues/$1/comments")
    if [ "${2:-}" = "--json" ]; then
      printf '{"issue":%s,"comments":%s}\n' "$issue" "$comments"
    else
      printf '{"issue":%s,"comments":%s}' "$issue" "$comments" | fmt issue
    fi
    ;;

  comments)
    [ $# -ge 1 ] || usage; check_num "$1" "PR number"
    review=$(api_all "repos/$REPO/pulls/$1/comments")
    convo=$(api_all "repos/$REPO/issues/$1/comments")
    printf '{"review":%s,"convo":%s}' "$review" "$convo" | fmt comments
    ;;

  list)
    api_all "repos/$REPO/pulls?state=${1:-open}" | fmt list
    ;;

  raw)
    [ $# -ge 1 ] || usage
    api GET "$1" | fmt raw
    ;;

  inline)
    [ $# -ge 4 ] || usage
    n="$1"; file="$2"; path="$3"; line="$4"
    check_num "$n" "PR number"; check_num "$line" "line"
    [ -s "$file" ] || die "body file missing or empty: $file"
    sha=$(api GET "repos/$REPO/pulls/$n" | fmt head_sha)
    payload=$(mktemp) || die "could not create a temp file"
    trap 'rm -f "$payload"' EXIT
    body_json "$file" "commit_id=$sha" "path=$path" "line=$line" "side=RIGHT" > "$payload"
    api POST "repos/$REPO/pulls/$n/comments" -H 'Content-Type: application/json' --data-binary "@$payload" \
      | fmt posted
    ;;

  reply)
    [ $# -ge 2 ] || usage
    n="$1"; file="$2"; parent="${3:-}"
    check_num "$n" "PR number"
    [ -s "$file" ] || die "body file missing or empty: $file"
    payload=$(mktemp) || die "could not create a temp file"
    trap 'rm -f "$payload"' EXIT
    body_json "$file" > "$payload"
    if [ -n "$parent" ]; then
      check_num "$parent" "comment-id"
      path="repos/$REPO/pulls/$n/comments/$parent/replies"
    else
      path="repos/$REPO/issues/$n/comments"
    fi
    api POST "$path" -H 'Content-Type: application/json' --data-binary "@$payload" | fmt posted
    ;;

  *) usage ;;
esac
