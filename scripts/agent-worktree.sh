#!/usr/bin/env bash
# Creates a sibling git worktree so one agent can work without touching the
# primary checkout. See docs/agents/parallel-work.md.
set -euo pipefail

if [ "$#" -ne 1 ] || [ -z "$1" ]; then
    echo "usage: $0 <branch-name>" >&2
    echo "example: $0 5-x11-window" >&2
    exit 2
fi

branch=$1
if [[ "$branch" == */* ]]; then
    echo "use a flat branch name without '/': $branch" >&2
    exit 2
fi

repo_root=$(git rev-parse --show-toplevel)
repo_name=$(basename "$repo_root")
worktree_path="$(dirname "$repo_root")/${repo_name}-${branch}"

git -C "$repo_root" worktree add "$worktree_path" -b "$branch"
echo "Worktree ready: $worktree_path"
echo "Build there with the normal presets; its build/ tree is independent."
