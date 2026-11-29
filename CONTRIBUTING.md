# Contributing to Aurora

Thanks for your interest in Aurora. It is a small, dependency-free Vulkan rendering engine, and contributions should keep it that way.

Please read [README.md](README.md), [GLOSSARY.md](GLOSSARY.md), and the [architecture decision records](docs/adr/) that touch the area you want to change. Open an issue before undertaking a large change so the approach can be agreed first. All participation is covered by the [Code of Conduct](CODE_OF_CONDUCT.md), and security reports follow [SECURITY.md](SECURITY.md) rather than the public issue tracker.

## Build and test

The [Prerequisites](README.md#prerequisites) section lists the toolchains and the Vulkan SDK. From an MSVC developer command prompt on Windows:

```sh
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

On Linux/X11:

```sh
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

`ctest` runs the binaries already on disk, so build before testing. Warnings in Aurora's own code are errors by default; leave `AURORA_WARNINGS_AS_ERRORS` on for submitted work. Real-window tests are opt-in with `-DAURORA_WINDOW_TESTS=ON` and need a desktop; CI leaves them off but builds and runs the headless suite.

Format the C++ before submitting:

```sh
bash scripts/check-format.sh
```

The check uses clang-format **19.1.5**; set `CLANG_FORMAT` if the binary is not on `PATH`. CI runs the same check.

## Change guidelines

- **No third-party dependencies.** The engine links only the OS, the Vulkan loader, and the toolchain ([ADR-0001](docs/adr/0001-no-third-party-dependencies.md)).
- **Keep the public surface clean.** Public headers live in `engine/include/aurora/` and must not include Vulkan or platform headers; the public-header test enforces this. Vulkan and platform types stay behind the facade.
- **Test at the seams.** Add headless tests for the public engine facade, the window helper, and the internal importer/decoder seam. Behaviour that needs a real display gets an opt-in real-window test.
- **Describe HEAD, not the future.** Documentation states what the code does now. Ticket status and work-in-progress notes belong in the issue tracker.
- **Record decisions.** A change to rendering architecture, platform support, or a public contract needs an ADR in `docs/adr/`, and vocabulary changes belong in `GLOSSARY.md`.
- **Update what you change.** README, attribution files, and ADRs that the change makes stale should be updated in the same change.
- **Keep the diff focused.** Unrelated cleanups and extra hardening should be called out in the pull request rather than slipped in.

## Issues and pull requests

Issues live in GitHub Issues. Every new issue starts with `needs-triage` and is moved through the five-role vocabulary documented in [docs/agents/triage-labels.md](docs/agents/triage-labels.md):

| Label | Meaning |
| --- | --- |
| `needs-triage` | A maintainer needs to evaluate the issue |
| `needs-info` | Waiting on the reporter for more information |
| `ready-for-agent` | Fully specified and ready for an autonomous agent |
| `ready-for-human` | Requires a human to implement |
| `wontfix` | Will not be actioned |

Pull requests should be focused, link the issue they implement, and pass the full CI matrix: formatting, Windows MSVC debug and release, Linux GCC debug and release, and the glTF Validator over committed assets. Use an imperative subject and reference the issue in the title or body, matching the existing history (`Add the Skybox pass for scene Environments (#36)`).

## Working with agents

This repository is developed with AI agents as well as people. Two conventions keep that work safe:

- **One ticket per run.** A milestone, epic, or other issue with sub-issues is a **map**, not an implementation ticket. Pick one child issue, claim it by assigning it to yourself, and implement, verify, commit, and close only that child. Leave the map open until every child is closed. The full protocol, including claim and close commands, is in [docs/agents/issue-tracker.md](docs/agents/issue-tracker.md).
- **One agent per worktree.** Never run two agents in one checkout; `scripts/agent-worktree.sh` creates a sibling worktree. See [docs/agents/parallel-work.md](docs/agents/parallel-work.md).
