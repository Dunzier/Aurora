## Agent skills

### Issue tracker

Issues live in GitHub Issues for `Dunzier/Aurora` via the `gh` CLI. See `docs/agents/issue-tracker.md`.

### Triage labels

Default five-role vocabulary: `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` + `docs/adr/` at the repo root. See `docs/agents/domain.md`.

### Code standards

Judgement calls live in `CODING_STANDARDS.md`; mechanical rules are enforced by the build, format check, CTest, and the public-header test.

## Agent operations

### Environment

Windows builds go through `scripts/with-msvc.cmd`. WSL toolchain paths, missing development headers, and the format check live in `docs/agents/environment.md`.

### Parallel work

Run one agent per git worktree, never two in one checkout. See `docs/agents/parallel-work.md`.
