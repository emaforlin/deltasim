#!/usr/bin/env bash
# Open a PR for a pushed branch, with the title and body written by the pr-description skill.
#
#   auto-pr.sh <remote> <branch> <sha> [<git_push_pid>]
#
# Started in the background by .githooks/pre-push; safe to run by hand to retry. It waits for the
# push to land, stops if the branch already has an open PR, asks `claude -p` (Sonnet, read-only
# tools) for the title and body, and runs `gh pr create`. Environment:
#   PR_AUTOFILL_BASE     base branch (main)
#   PR_AUTOFILL_DRAFT=0  open the PR ready for review (default: draft)
#   PR_AUTOFILL_DRY_RUN=1  log the title and body, create nothing
#   PR_AUTOFILL_WAIT     seconds to wait for git push to finish (900)
#   PR_AUTOFILL_TIMEOUT  seconds for claude -p (600)
set -uo pipefail

remote=${1:?usage: auto-pr.sh <remote> <branch> <sha> [<git_push_pid>]}
branch=${2:?branch} sha=${3:?sha} push_pid=${4:-}
base=${PR_AUTOFILL_BASE:-main}
dry_run=${PR_AUTOFILL_DRY_RUN:-0}

log() { printf '%s [%s] %s\n' "$(date '+%F %T')" "$branch" "$*"; }
notify() { command -v notify-send >/dev/null && notify-send -a git "pr-autofill" "$1" 2>/dev/null; true; }
fail() { log "error: $*"; notify "$branch: $*"; exit 1; }

top=$(git rev-parse --show-toplevel) || exit 1
cd "$top" || exit 1

state_dir=$(git rev-parse --path-format=absolute --git-common-dir)/pr-autofill
mkdir -p "$state_dir" || exit 1
safe=${branch//\//_}
lock="$state_dir/$safe.lock"

# One run per branch at a time; a lock older than 30 minutes is left over from a killed run.
find "$lock" -maxdepth 0 -mmin +30 -exec rmdir {} \; 2>/dev/null
mkdir "$lock" 2>/dev/null || { log "another run is in progress; skipping"; exit 0; }
trap 'rmdir "$lock" 2>/dev/null' EXIT

# owner/repo from the remote URL (https://, git@ or ssh://).
url=$(git remote get-url "$remote") || fail "no remote '$remote'"
repo=$(printf '%s' "$url" | sed -E 's#^(https?://|ssh://)?([^@/]+@)?github\.com[:/]##; s#\.git$##; s#/$##')
[[ $repo == */* ]] || fail "cannot read owner/repo from $url"

# 1. Wait for the push: first for the git process, then for the remote to show the commit.
if [[ -n $push_pid ]]; then
  waited=0
  while kill -0 "$push_pid" 2>/dev/null; do
    (( waited++ >= ${PR_AUTOFILL_WAIT:-900} )) && fail "git push still running; gave up"
    sleep 1
  done
fi
landed=0
for _ in $(seq 1 20); do
  [[ $(git ls-remote "$remote" "refs/heads/$branch" | cut -f1) == "$sha" ]] && { landed=1; break; }
  sleep 3
done
(( landed )) || { log "remote branch is not at $sha (push rejected or superseded); nothing to do"; exit 0; }

# 2. Only a branch without an open PR, and with commits the base does not have.
existing=$(gh pr list -R "$repo" --head "$branch" --state open --json url --jq '.[0].url // ""') \
  || fail "gh pr list failed"
if [[ -n $existing ]]; then
  log "open PR already exists: $existing; its description is left as is"
  [[ $dry_run == 1 ]] || exit 0
fi
git fetch -q "$remote" "$base" || fail "git fetch $remote $base failed"
base_ref="$remote/$base"
ahead=$(git rev-list --count "$base_ref..$sha") || fail "cannot compare $sha with $base_ref"
(( ahead > 0 )) || { log "no commits ahead of $base_ref; no PR"; exit 0; }

# 3. Title and body from the skill, with read-only tools only.
allowed=(Skill Read Grep Glob
  "Bash(git log:*)" "Bash(git diff:*)" "Bash(git show:*)" "Bash(git merge-base:*)"
  "Bash(git rev-parse:*)" "Bash(git ls-tree:*)" "Bash(git rev-list:*)"
  "Bash(gh issue view:*)" "Bash(gh issue list:*)" "Bash(gh pr list:*)" "Bash(gh pr view:*)")
denied=(Edit Write NotebookEdit
  "Bash(git push:*)" "Bash(git commit:*)" "Bash(git checkout:*)" "Bash(git switch:*)"
  "Bash(git reset:*)" "Bash(git stash:*)" "Bash(gh api:*)"
  "Bash(gh pr create:*)" "Bash(gh pr edit:*)" "Bash(gh pr merge:*)" "Bash(gh pr close:*)"
  "Bash(gh issue create:*)" "Bash(gh issue edit:*)" "Bash(gh issue close:*)")
timeout_cmd=()
command -v timeout >/dev/null && timeout_cmd=(timeout "${PR_AUTOFILL_TIMEOUT:-600}")

out_file="$state_dir/$safe.out"
body_file="$state_dir/$safe.body.md"
log "writing the description for $sha against $base_ref ($ahead commits)"
# CLAUDECODE is unset so a push made from inside a Claude Code session can start its own run.
env -u CLAUDECODE "${timeout_cmd[@]}" claude -p "/pr-description --stdout $branch $sha $base_ref" \
  --allowedTools "${allowed[@]}" --disallowedTools "${denied[@]}" \
  --model sonnet --permission-mode dontAsk --no-session-persistence --strict-mcp-config \
  --output-format text </dev/null >"$out_file" \
  || fail "claude -p failed (exit $?); output in $out_file"

tr -d '\r' <"$out_file" >"$out_file.tmp" && mv "$out_file.tmp" "$out_file"
title=$(awk '/^<<<TITLE$/{f=1; next} /^TITLE>>>$/{f=0} f && NF' "$out_file" | head -n1)
awk '/^<<<BODY$/{f=1; next} /^BODY>>>$/{f=0} f' "$out_file" >"$body_file"
[[ -n $title && ${#title} -le 100 ]] || fail "no valid title in the skill output; see $out_file"
(( $(grep -c . "$body_file") >= 3 )) || fail "no valid body in the skill output; see $out_file"

if [[ $dry_run == 1 ]]; then
  log "dry run; title: $title"
  log "dry run; body in $body_file:"
  cat "$body_file"
  exit 0
fi

# 4. Open the PR.
args=(-R "$repo" --base "$base" --head "$branch" --title "$title" --body-file "$body_file")
[[ ${PR_AUTOFILL_DRAFT:-1} == 0 ]] || args+=(--draft)
pr_url=$(gh pr create "${args[@]}") || fail "gh pr create failed"
log "opened $pr_url"
notify "PR opened: $pr_url"
