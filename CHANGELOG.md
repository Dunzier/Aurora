# Changelog

All notable changes to Aurora are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and from 1.0.0 the
public headers follow semantic versioning for source compatibility
([ADR-0012](docs/adr/0012-source-compatibility-at-v1-0.md)). There is no ABI
promise: rebuild against the version you use.

## [1.0.0] - 2026-11-29

The first stable release: a real-time Vulkan 1.3 rendering engine shipped as a
C++20 library with a reference Viewer. It imports glTF 2.0.1, shades with
metallic-roughness PBR under cascaded shadows and image-based lighting, and
renders through an HDR target with ACES tone mapping, bloom, and 4x MSAA.

### Added

- Vulkan 1.3 renderer for Windows and Linux/X11, with a platform window helper
  (Win32 and X11) and an engine facade whose failures are statuses with
  descriptive errors.
- glTF 2.0.1 importer for GLB and `.gltf` with sidecar or base64 resources,
  sparse accessors, metallic-roughness materials and textures, alpha masking,
  double-sided materials, and perspective or orthographic cameras.
- Hand-written PNG, baseline JPEG, Radiance HDR, JSON, and DEFLATE decoders;
  no third-party libraries ([ADR-0001](docs/adr/0001-no-third-party-dependencies.md)).
- Forward renderer with an internal frame graph that derives pass order and
  synchronization2 barriers from per-pass resource declarations
  ([ADR-0006](docs/adr/0006-frame-graph-ordering-and-barriers.md)).
- Metallic-roughness PBR with directional lights, four-cascade shadow maps,
  and a synthesized key light for assets that define none
  ([ADR-0004](docs/adr/0004-forward-rendering-for-v1.md),
  [ADR-0007](docs/adr/0007-synthesized-key-light.md)).
- Image-based lighting from runtime-prefiltered Radiance RGBE Environments: a
  Skybox, irradiance and prefiltered specular maps, an engine-wide BRDF LUT,
  and material occlusion scaling the indirect terms
  ([ADR-0008](docs/adr/0008-runtime-prefiltered-ibl.md)).
- HDR `R16G16B16A16_SFLOAT` rendering with manual Exposure and ACES tone
  mapping ([ADR-0009](docs/adr/0009-hdr-target-and-aces-tone-mapping.md)),
  thresholded bloom from a half-resolution mip chain
  ([ADR-0010](docs/adr/0010-bloom-before-tone-mapping.md)), and 4x MSAA with a
  resolve pass ([ADR-0011](docs/adr/0011-msaa-for-v1-anti-aliasing.md)).
- Per-pass GPU timing over a rolling 60-frame window.
- Public API: opaque Scene/Node/Mesh/Environment handles, CPU-side scene
  building, per-Scene Exposure/Bloom/Environment settings, the engine-wide
  MSAA sample count, and window resize and minimize handling.
- Reference Viewer: the bundled IBL Showcase with auto-orbit, `--environment`,
  `--msaa`, `--orbit`/`--no-orbit`, `--version`, and the selected device in
  the window title.
- `aurora-smoke` acceptance run with a resize burst and a minimize/restore
  cycle, and fail-well handling for device loss, out-of-memory, surface loss,
  unsupported Vulkan versions, and a missing loader
  ([ADR-0014](docs/adr/0014-fail-well-without-device-lost-recovery.md)).
- In-repo handbook under `docs/guide/`: getting started, the public API,
  architecture, asset support, and status.
- MIT licence, CONTRIBUTING, SECURITY, issue templates, and CI on Windows and
  Linux.

### Changed

- The public headers are frozen at this release under source-compatible
  SemVer ([ADR-0012](docs/adr/0012-source-compatibility-at-v1-0.md)). No ABI
  stability is promised.
- The stable scene pass order is `shadow`, `skybox`, `opaque`, `resolve`,
  `bloom`, `tonemap`, with `resolve` only while multisampling.

### Known limitations

- No FXAA, SMAA, TAA, or motion vectors; MSAA does not remove shading
  aliasing inside primitives.
- Bloom threshold and radius are fixed; there is no lens dirt, anamorphic
  blur, or exposure-linked threshold.
- No automatic exposure, HDR display output, or tonemap operator choice.
- One runtime-prefiltered Environment per Scene; loading is blocking.
- Forward rendering with one graphics/present queue; the frame graph is
  internal rather than a public pass API.
- glTF support is the documented core 2.0 scope: no animations, skins, morph
  targets, BLEND alpha, Draco/meshopt, or KTX2.
- Windows and Linux/X11 only; no native Wayland. Integrated GPUs are
  best-effort, and Linux is validated under WSLg/lavapipe.
- The Viewer is non-interactive: auto-orbit is its only motion.
- Device-lost recovery is out of scope; a failed frame stops rendering until
  shutdown and initialize.
- Distribution is source-only, with no prebuilt binaries.

[1.0.0]: https://github.com/Dunzier/Aurora/releases/tag/v1.0.0
