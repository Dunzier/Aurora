# Parallel work: one agent per worktree

When more than one agent works on Aurora at the same time, give each agent its
own git worktree and its own build tree. Two agents in one checkout corrupt
each other's work: half-written test files break the shared build, edits to
shared files land in the wrong commit, and two Ninja builds race in the same
`build/` directory.

## Freeze the checkout for a review

A review sub-agent is a reader. Commit or stash the finished work before the
review starts, and do not edit until it returns. A reviewer that sees files
change mid-read either excludes them or reviews a state no commit ever had;
address its findings in a follow-up commit.

## Start a worktree

```sh
bash scripts/agent-worktree.sh <ticket>-<slug>
```

For example `bash scripts/agent-worktree.sh 5-x11-window` creates
`../Aurora-5-x11-window` on a new branch of the same name and prints the path.
Work there with the normal presets; each worktree gets its own `build/` tree
because the presets use `${sourceDir}/build/<preset>`.

## Finish

Commit on the worktree branch, then bring the commit back to `main` from the
primary checkout:

```sh
git -C ../Aurora-5-x11-window log --oneline
git merge --ff-only 5-x11-window     # or: git cherry-pick <commit>
git worktree remove ../Aurora-5-x11-window
```

## If a worktree is not possible

One writer per checkout. If you must share, stage only your own paths, never
run `git add -A`, and tell the other session before each commit so it can
stage a HEAD-consistent version of the shared files.
