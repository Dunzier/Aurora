# M4 — IBL + tone mapping

**Goal:** Aurora meets the public-demo bar: an imported glTF scene with
metallic-roughness PBR, image-based lighting from an HDR environment, cascaded
shadow maps, and HDR tone mapping, rendering at 1920×1080 at 60 fps on GTX
1060-class hardware. The Viewer opens on a bundled Showcase lit by a bundled
CC0 Environment.

## Definition of done

- **HDR scene path:** the scene pass renders into a swapchain-sized
  `R16G16B16A16_SFLOAT` target in the frame-graph resource pool, recreated with
  the swapchain. A fullscreen `tonemap` pass applies a manual exposure and the
  ACES fitted curve to the swapchain, applying the sRGB transfer itself when
  the swapchain format is not sRGB. `render_frame` keeps writing the swapchain
  directly. Initialization requires a 16-bit float RGBA colour attachment.
  `Engine::set_scene_exposure` is finite and positive, defaults to 1.0, and is
  legal before `initialize` ([ADR-0009](../adr/0009-hdr-target-and-aces-tone-mapping.md)).
- **Radiance HDR:** an internal float image type and `asset::decode_hdr` read
  `#?RADIANCE`/`#?RGBE` images with `FORMAT=32-bit_rle_rgbe`, flat and new-style
  RLE scanlines, honour `EXPOSURE`, ignore `COLORCORR`, and reject XYZE,
  old-style RLE, truncated, malformed, and oversized inputs with descriptive
  errors.
- **Environment API and precompute:** `EnvironmentHandle`,
  `load_environment`, `clear_scene_environment`, `environment`,
  `set_scene_environment_intensity`, and `set_scene_environment_rotation`.
  Loading resamples the equirectangular image into a 512×512 cubemap with mips,
  convolves a 32×32 irradiance cube, GGX-prefilters a 128×128 specular cube
  across roughness mips, and builds one engine-wide 128×128 `RG16F` BRDF LUT,
  as one-off submissions at load and outside the frame graph, logging the
  precompute duration ([ADR-0008](../adr/0008-runtime-prefiltered-ibl.md)). A
  second load replaces the Environment and releases the old maps; a failed load
  leaves the previous Environment attached; intensity and rotation persist
  across replacement and clear.
- **Skybox pass:** a `skybox` frame-graph pass paints the Environment behind
  the geometry into the HDR target, sampled by view ray, depth-tested with
  depth writes off, scaled by Environment intensity, and rotated about +Y. A
  Scene without an Environment keeps the clear colour. The stable pass order is
  `shadow`, `skybox`, `opaque`, `tonemap`.
- **IBL shading:** indirect diffuse is `irradiance × baseColor × (1 − metallic)
  × AO` and indirect specular is `prefiltered(R, roughness) × (F0 × brdf.x +
  brdf.y) × AO`, with the Environment rotation applied to the sampled
  directions and both terms scaled by Environment intensity. The occlusion
  channel imported in M3 is live and scales only the indirect terms. Direct
  lights, cascaded shadows, and the synthesized key light are unchanged and
  additive.
- **Showcase and Viewer:** the bundled `assets/showcase/ibl-showcase.glb` — a
  floor with chrome, gold, rough-metal, and red dielectric spheres, an authored
  camera, and a synthesized key light aligned with the Environment's sun — and
  a CC0 Poly Haven 2k Environment are the no-argument default, with tuned
  exposure (0.9), Environment intensity (0.6), and rotation (34.2°).
  `--environment <path>` overrides the Environment and `--environment none`
  renders without image-based lighting or the Skybox; user-supplied content
  gets neutral settings.
- **Acceptance:** the generated `ibl.glb` (floor; floating chrome, rough-metal,
  and red dielectric spheres; authored camera; no lights) joins `ibl-sky.hdr`.
  The Windows PowerShell and X11 checks run the Viewer twice on it, with
  `--environment none` and with the Environment: the skybox corner is
  blue-dominant only with it, the floor is significantly brighter with it, the
  sphere shadows stay darker than the lit floor in both runs, and the chrome
  sphere's brightest sample materially exceeds the rough metal's. The Viewer
  also launches with no arguments on the bundled Showcase and Environment and
  must exit 0, show a lit, non-clear Skybox pixel, title its window with the
  logged device, and print no validation output on either stream.
- **Performance:** the bundled Showcase renders at 1920×1080 within the
  16.6 ms frame budget on GTX 1060-class hardware (record below).
- **CI:** headless decoder, importer, scene, and timing tests on Windows and
  Linux; the pinned Khronos glTF Validator covers every committed asset and
  fixture, including the new Showcase and `ibl.glb`. CI stays GPU-less and
  display-less.
- **Documentation:** the README, attribution, glossary, ADRs, and fixture
  documentation describe the shipped state; this brief records the milestone
  and its performance.

## Deliberate limitations

No bloom, anti-aliasing, or MSAA (all v1.0 work), no automatic exposure, no
HDR display output, and no tonemap operator choice: the ACES fitted curve with
a manual Scene exposure is fixed. One Environment per Scene; the precompute is
a blocking call on the main queue with no async compute or streaming. Specular
occlusion is limited to the glTF occlusion channel's uniform scaling of both
indirect terms — no screen-space AO, ray-traced reflections, or parallax
correction. Environments are decoded and prefiltered at runtime, so only
Radiance RGBE equirectangular `.hdr` images are accepted; KTX2, OpenEXR, and
committed prefiltered cubemaps remain out. Environment intensity is a single
global scale and rotation is about +Y only. Directional lights remain the only
light type. The Viewer stays non-interactive, there is no golden-image suite,
and CI stays GPU-less.

## Assets

- `assets/fixtures/ibl-sky.hdr` — generated 64×32 equirectangular sky; the
  headless HDR decoder fixture, the real-window indirect-light Environment,
  and the IBL acceptance Environment.
- `assets/fixtures/ibl.glb` — generated IBL acceptance scene.
- `assets/fixtures/ibl-occlusion.glb` — generated occlusion fixture paired
  with `ibl-sky.hdr` by the real-window engine tests.
- `assets/showcase/ibl-showcase.glb` — the generated bundled Showcase.
- `assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr` — the
  unmodified CC0 Poly Haven Environment.

Every asset is deterministic generated data or carries its upstream licence;
provenance is recorded in [`assets/ATTRIBUTION.md`](../../assets/ATTRIBUTION.md)
and [`assets/fixtures/README.md`](../../assets/fixtures/README.md).

## Performance record

Measured on 2026-11-29 with the `windows-msvc-release` preset on the Windows
host, rendering the no-argument Showcase and bundled Environment at a
1920×1080 client area:

- **Device:** NVIDIA GeForce GTX 1060 3GB (discrete GPU).
- **Driver:** 582.78 (Vulkan 1.4.312).
- **GPU time:** the `Engine::gpu_timing()` snapshot averaged over the last 60
  frames reported **1.50 ms total** — `shadow` 0.36 ms, `skybox` 0.12 ms,
  `opaque` 0.88 ms, `tonemap` 0.14 ms. A repeated run reported 1.59–1.62 ms
  total.

Both measurements sit far below the 16.6 ms budget for 60 fps, leaving ample
headroom for v1.0's bloom and anti-aliasing.
