# M5 — Launch + v1.0

**Status:** shipped as v1.0.0 on 2026-11-29.

**Goal:** Aurora becomes a public, MIT-licensed repository behind a launch-readiness gate, then reaches v1.0: HDR bloom, MSAA anti-aliasing, an in-repo handbook, fail-well robustness, a reviewed and frozen public API under source-compatible SemVer, and a tagged `v1.0.0` release. The Viewer's default Showcase gains a slow auto-orbit so the image-based lighting is visibly live.

## Definition of done

- **Launch readiness:** an MIT `LICENSE`, `CONTRIBUTING.md`, `SECURITY.md`, issue templates, and a code of conduct; a public README front page with a `docs/images/showcase.png` hero render; repository description and topics; full-history audit; README build-and-test verified from a clean clone on Windows and WSL; CI green on both platforms; branch protection; version 0.2.0. The repository then flips public. Launch means the visibility flip, with no coordinated external announcement.
- **Bloom:** a `bloom` pass between the resolved scene image and `tonemap`, thresholding HDR radiance with a soft knee at a fixed internal threshold, downsampling 13-tap through a mip chain, upsampling 9-tap, and adding the result scaled by a Scene bloom intensity before Exposure and ACES. `Engine::set_scene_bloom_intensity` is finite and non-negative, defaults to 0 (user content renders unchanged), and is legal before `initialize`; invalid, stale, and foreign scene handles return `InvalidArgument`. The bundled Showcase uses a tuned value. The stable pass order is `shadow`, `skybox`, `opaque`, `resolve`, `bloom`, `tonemap`, with `resolve` only while multisampling ([ADR-0010](../adr/0010-bloom-before-tone-mapping.md)).
- **Anti-aliasing:** the Skybox and opaque geometry render into a multisampled `R16G16B16A16_SFLOAT` colour image and multisampled depth, resolved to the single-sample HDR image before Bloom. `Engine::set_msaa_samples` accepts 1, 2, 4, or 8, clamps to the device limit, defaults to 4, and recreates the HDR target before the next frame when changed. The Viewer exposes `--msaa N`. No FXAA, TAA, or SMAA ([ADR-0011](../adr/0011-msaa-for-v1-anti-aliasing.md)).
- **Auto-orbit:** the no-argument Viewer launch (the bundled Showcase) orbits the authored camera about +Y once per minute at its authored elevation and distance, centred on the point it looks at; `--orbit` enables it for a supplied scene and `--no-orbit` disables it. Pixel acceptance runs pass `--no-orbit`. The Viewer stays non-interactive ([ADR-0013](../adr/0013-viewer-auto-orbit.md)).
- **Documentation:** `docs/guide/` covers getting started, the public API, architecture, asset support, and status/limitations — tested hardware, the source-compatibility policy, and deliberate limitations; the README links to it; the README, attribution, glossary, and ADRs describe the shipped state. No docs site and no generated API reference.
- **Robustness:** every reachable Vulkan failure — device lost, out of memory, surface loss, unsupported Vulkan below 1.3, missing loader — returns a descriptive error and the Viewer exits non-zero without hanging or crashing; every shipped path is validation-clean; `aurora-smoke` gains a resize burst and a minimize/restore cycle; automatic device-lost recovery is out of scope and documented.
- **API:** the public headers are reviewed before the tag and may change while the version is still 0.x; v1.0.0 promises source compatibility under SemVer and explicitly no ABI stability ([ADR-0012](../adr/0012-source-compatibility-at-v1-0.md)). The public-header test stays green.
- **Acceptance:** real-window checks prove Bloom, the MSAA sample count, auto-orbit determinism, and the robustness paths; the generated fixtures and committed assets stay glTF-validator clean; CI stays GPU-less and display-less.
- **Performance:** the bundled Showcase with Bloom and 4× MSAA renders at 1920×1080 within the 16.6 ms frame budget on GTX 1060-class hardware (record below).
- **Release:** `CHANGELOG.md` starts with a 1.0.0 entry; the project version is 1.0.0; the release commit is tagged `v1.0.0` and published as a GitHub Release; source-only, with no prebuilt binaries.

## Deliberate limitations

No FXAA, TAA, or SMAA, and no motion vectors; MSAA does not remove shading aliasing inside primitives. Bloom's threshold and radius are fixed; no lens dirt, anamorphic blur, or exposure-linked threshold. The Viewer has no pointer or keyboard camera, no pause, and no fullscreen toggle; auto-orbit is its only motion. Device-lost recovery, automatic exposure, HDR display output, and tonemap operator choice remain out. Environments stay runtime-prefiltered Radiance RGBE, one per Scene. Linux/X11 is supported and tested under WSLg/lavapipe; integrated GPUs and other drivers are best-effort, and real-GPU reports are invited. The API promises source compatibility, not ABI stability. Distribution is source-only. Documentation is in-repo.

## Assets

- `docs/images/showcase.png` — the 1920×1080 hero render of the bundled Showcase, reused by the README and the handbook.
- The existing Showcase, Environment, and fixtures serve the acceptance checks; no new generated fixtures are planned.

## Performance record

Recorded on 2026-11-29 at the v1.0.0 release on Windows with the
`windows-msvc-release` preset. Device: NVIDIA GeForce GTX 1060 3GB, NVIDIA
driver 582.78 (Vulkan 1.4.312). The bundled Showcase ran with its tuned Bloom
intensity and the default 4x MSAA at a 1920×1080 client area; `gpu_timing()`
averaged the last 60 completed frames.

| Pass | ms |
|---|---|
| `shadow` | 0.314 |
| `skybox` | 0.167 |
| `opaque` | 0.821 |
| `resolve` | 0.101 |
| `bloom` | 0.201 |
| `tonemap` | 0.078 |
| **total** | **1.687** |

A repeated run measured 1.68–1.82 ms total; both sit far below the 16.6 ms
frame budget. The Viewer logs the same snapshot every five seconds.

## Release record

- **Version:** 1.0.0
- **Tag:** `v1.0.0`
- **Date:** 2026-11-29
- **Acceptance:** Windows debug CTest 8/8 (Viewer, loader, and smoke acceptance runs included) and WSLg/X11 7/7, validation-clean; the glTF Validator and CI are green on the release commit.
- **Distribution:** source-only, with no prebuilt binaries.
