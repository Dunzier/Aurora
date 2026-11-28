# M3 — Lighting

**Goal:** Aurora renders imported glTF scenes with metallic-roughness PBR lit
by directional lights, cascaded shadow maps for one shadow-casting directional
light, an internal frame graph that orders passes and inserts barriers, and
public per-pass GPU timing. Output stays LDR in the sRGB swapchain;
image-based lighting and tone mapping remain M4.

## Definition of done

- **Frame graph:** an internal pure CPU planner derives pass order and a
  barrier plan from image-resource read/write declarations; a thin Vulkan 1.3
  synchronization2 executor emits the plan and the dynamic-rendering scopes.
  Both the clear-only and scene frames are graph-built, the acquired swapchain
  image is imported, and depth and shadow-map images come from a graph resource
  pool. No aliasing, async compute, multi-queue overlap, or buffer resources.
  Headless tests assert order, hazards, and layout transitions.
- **Scene API and lights:** `DirectionalLight` is a Node component with linear
  RGB colour, illuminance in lux, and a shadow flag. `set_node_light`,
  `clear_node_light`, and `lights(scene)` are public and legal before
  `initialize`; invalid, stale, and foreign handles return descriptive
  `InvalidArgument` errors. Direction is the Node's local -Z. A view carries at
  most eight directional lights; extra lights warn and are ignored. At most one
  light casts shadows — the first flagged in scene order — and other flagged
  lights warn and render unshadowed.
- **Synthesized key light:** an imported Asset with no lights receives one
  directional key light on an appended Node, fixed above and in front of the
  Scene's active camera (synthesized when the Asset defines none), calibrated
  so a white surface facing it reads about 0.8 linear, with shadows enabled. It is an ordinary Light component, so
  `lights(scene)` finds it and hosts can replace it ([ADR-0007](../adr/0007-synthesized-key-light.md)).
- **Material import:** glTF core metallic-roughness channels: base colour,
  metallic/roughness factors and texture, normal texture with scale, occlusion
  texture with strength on TEXCOORD_1, and emissive factor/texture. Base-colour
  and emissive textures upload as sRGB; metallic-roughness, normal, and
  occlusion upload as linear. Malformed references are rejected with
  descriptive errors; a failing non-base-colour texture degrades that channel
  with a warning, consistent with M2 base-colour degradation.
- **Vertex data:** the vertex carries position, normal, tangent with handedness,
  TEXCOORD_0, TEXCOORD_1, and COLOR_0. `NORMAL` and `TANGENT` are imported when
  present; a missing normal uses the flat geometric normal, and a missing
  tangent the derivative TBN basis, through sentinel values that need no extra
  per-draw flags.
- **PBR shading:** the glTF Appendix B metallic-roughness BRDF — GGX
  distribution, height-correlated Smith visibility, Schlick Fresnel, Lambertian
  diffuse scaled by `(1 - F)(1 - metallic)`, and emissive added unlit — lit only
  by the frame's directional lights. Normal mapping, MASK alpha, double-sided
  normal flipping, and a per-material uniform buffer plus five textures are
  supported. Occlusion is imported and uploaded but not sampled until M4's
  indirect light exists.
- **Cascaded shadow maps:** one shadow-casting directional light uses four
  2048×2048 cascades in one depth array, practical splits (`lambda = 0.95`)
  over `[camera near, min(camera far, 100)]`, bounding-sphere fitting with
  texel snapping, hard cascade selection, and 3×3 PCF through a comparison
  sampler. The shadow pass renders front faces with slope-scaled bias plus
  normal offset, tests MASK alpha, and draws every mesh node with no CPU
  culling.
- **GPU timing:** `Engine::gpu_timing()` reports total frame GPU time and
  per-pass entries averaged over the last 60 frames, with stable pass names
  (`clear`, `shadow`, `opaque`), and `available = false` when the queue exposes
  no timestamp support. Timestamps never stall the frame. The Viewer logs the
  snapshot every five seconds.
- **Viewer:** passive as in M2; it loads the optional path or bundled sample,
  renders, logs GPU timings, and exits non-zero on failure. No camera or light
  interaction.
- **Acceptance:** `solid.glb` keeps the resize/minimize/exit checks with a
  red-dominance probe. A generated `lit-shadow.glb` (floor, raised occluder,
  authored camera, no lights) drives a real-window check that a lit floor pixel
  is red-dominant and a shadowed floor pixel is significantly darker, with no
  validation output on either stream. Planner, cascade, light, material, and
  timing-smoothing tests run headlessly.
- **CI:** Windows MSVC and Linux GCC build the viewer, smoke executable,
  shaders, and tests; headless CTest runs on both; the glTF Validator covers
  every committed asset and fixture. CI remains GPU-less and display-less.
- **Documentation:** README and asset attribution describe the shipped state;
  this brief records the milestone.

## Deliberate limitations

No image-based lighting, environment maps, HDR render target, tone mapping,
exposure control, bloom, anti-aliasing, or MSAA. Directional lights only; no
point or spot lights, no `KHR_lights_punctual` import, no multiple shadow
casters, no shadow blend zone, no public shadow-quality settings, no per-node
shadow-caster flag, and no CPU culling. Occlusion is inert until M4. BLEND
alpha, transmission, clearcoat, and other extensions remain out. The Viewer
stays non-interactive. No golden-image suite; CI stays GPU-less.

## Assets

The generated `assets/fixtures/lit-shadow.glb` and its generator script join
the committed fixtures with attribution; the existing `solid.glb` remains the
lifecycle fixture. Provenance is recorded in `assets/ATTRIBUTION.md` and
`assets/fixtures/README.md`.
