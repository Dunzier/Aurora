# Aurora Roadmap

> From an empty repository to a public v1.0. The M1–M5 milestones are complete, and v1.0.0 is tagged. Architecture decisions live in [`docs/adr/`](./adr); project vocabulary lives in [`GLOSSARY.md`](../GLOSSARY.md).

## Product

- A real-time rendering engine shipped as a C++ library plus a reference viewer.
- Vulkan only; Windows and Linux (X11) are the v1.0 platforms.
- MIT licensed. The repository goes public at the first end-to-end demo.
- v1.0 baseline: glTF 2.0 core, metallic-roughness PBR, IBL, CSM shadows, HDR tone mapping, bloom, anti-aliasing, GPU timing, forward rendering with an internal frame graph.
- No third-party libraries beyond the OS and toolchain (see [ADR-0001](./adr/0001-no-third-party-dependencies.md)).

## Milestones

| # | Milestone | Outcome | Definition of done |
|---|-----------|---------|--------------------|
| M1 | Foundation | Window, swapchain, clear, CI | Window opens, clears, and resizes on Windows and Linux; CI builds both and runs unit tests |
| M2 | Scene + assets | glTF scenes displayed | Viewer loads a glTF 2.0 scene with PNG/JPEG textures and displays it with base color |
| M3 | Lighting | PBR + CSM + frame graph | Lit, shadowed scene renders at 1080p; the frame graph orders passes and inserts barriers; GPU time is reported |
| M4 | IBL + tone mapping | Public-demo bar | glTF scene with PBR, IBL, CSM, and tone mapping at 1080p/60 on GTX 1060-class hardware |
| M5 | Launch + v1.0 | Public repo and v1.0.0 | Repository public; bloom, AA, auto-orbit, the handbook, robustness, and the frozen API close v1.0 and its changelog and release |

## Public-demo bar

The repository becomes public when a single showcase scene renders with:

- metallic-roughness PBR from glTF,
- image-based lighting from an HDR environment,
- cascaded shadow maps from a directional light,
- HDR tone mapping,
- 1920×1080 at 60 fps on GTX 1060-class hardware.

Bloom and anti-aliasing shipped in v1.0; they were not launch blockers.

## Revisit triggers

- **Transient aliasing / async compute / multi-queue** — only when profiling shows idle queues or memory pressure ([ADR-0006](./adr/0006-frame-graph-ordering-and-barriers.md)).
- **Clustered lighting** — only when light counts and measurements demand it ([ADR-0004](./adr/0004-forward-rendering-for-v1.md)).
- **Native Wayland** — if Linux users need it after launch ([ADR-0002](./adr/0002-windows-and-linux-vulkan-only.md)).
- **Public frame graph** — if users need custom passes ([ADR-0006](./adr/0006-frame-graph-ordering-and-barriers.md)).
