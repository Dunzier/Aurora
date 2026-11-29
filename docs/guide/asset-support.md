# Asset support

Aurora imports glTF 2.0.1 scenes, decodes PNG, baseline JPEG, and Radiance HDR images with hand-written decoders, and turns Radiance `.hdr` images into Environments. This page records the accepted scope and the known gaps; the [M2 brief](../milestones/M2-scene-assets.md) and the [importer research note](../research/gltf-2.0-core-and-png-jpeg-decoding.md) record the specification basis.

## glTF 2.0.1

`Engine::load_scene` accepts a `.glb` container or a `.gltf` document whose buffers and images are sidecar files or base64 data URIs. Loading is synchronous and adopts the asset's default scene.

Supported:

- node hierarchies with TRS transforms or decomposable matrices, and the default-scene selection,
- indexed and non-indexed triangle primitives with `u8`, `u16`, or `u32` indices,
- sparse accessors,
- `POSITION`, `NORMAL`, `TANGENT`, `TEXCOORD_0`, `TEXCOORD_1`, and `COLOR_0` (float or normalized integer),
- the core metallic-roughness material: base-colour, metallic-roughness, normal, occlusion, and emissive factors and textures, including per-texture UV sets and colour spaces,
- `OPAQUE` and `MASK` alpha modes, double-sided materials, and sampler wrap and filter modes,
- perspective and orthographic cameras.

When an asset has no camera, the loader synthesizes a camera framed to the scene bounds. glTF core carries no lights and the importer does not read light extensions; the loader appends one key light above and in front of the active camera so the scene is visibly lit.

Unknown properties and unused extensions are ignored. An `extensionsRequired` entry is rejected with a descriptive error, which is why compressed-geometry extensions such as Draco or meshopt and compressed-texture extensions such as KTX2/Basis cannot be loaded. Network, absolute, and authority URIs are rejected, as are paths that escape the asset directory.

## Images and textures

PNG textures support 8-bit colour types 0, 2, 3, 4, and 6, non-interlaced scanlines, filter types 0-4, `PLTE`/`tRNS`, multiple `IDAT` chunks, and zlib/DEFLATE streams with CRC and Adler-32 checks.

Baseline JPEG textures support SOF0, Huffman coding, 8-bit precision, one or three components, 4:2:0, 4:2:2, and 4:4:4 sampling, restart markers, and YCbCr-to-RGB conversion.

A texture that cannot be loaded or decoded drops the material channel that references it and logs a warning rather than failing the asset. Structural asset failures return `AssetError` and filesystem failures return `IoError`.

## Environments

A Scene may attach one Environment: a Radiance RGBE `.hdr` image in equirectangular projection. `Engine::load_environment` decodes it and prepares the Skybox, irradiance, prefiltered specular, and BRDF maps on the GPU before returning; the [architecture page](architecture.md#environment-precompute) describes the precompute. The Environment intensity and rotation are Scene settings, and the maps are cached for the Environment's lifetime.

A second load replaces the Environment and makes the previous handle stale. A failed load leaves the previous Environment attached and the output handle invalid. `clear_scene_environment` detaches it, and a Scene without an Environment keeps the clear colour and receives no indirect light.

## Unsupported content

The following are deliberately out of scope and are rejected or ignored with a descriptive warning:

- animations, skins, morph targets, and BLEND alpha,
- 16-bit and Adam7 PNG,
- progressive, arithmetic-coded, 12-bit, and four-component JPEG,
- material variants and other optional extensions,
- network, absolute, and authority URIs,
- camera parameter mutation through the public API,
- glTF light extensions; Aurora's lights are the synthesized key light plus any `DirectionalLight` components the host adds.

The importer accepts the core metallic-roughness model only; other material models are outside the v1.0 scope. See the [M2 brief](../milestones/M2-scene-assets.md#deliberate-limitations) for the original boundary and the research note for the decoder rationale.

## Bundled assets and fixtures

The repository ships:

- `assets/showcase/ibl-showcase.glb` — the Viewer's default Showcase, generated for Aurora,
- `assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr` — a CC0 2k Poly Haven sky Environment,
- `assets/BoxTextured/glTF-Binary/BoxTextured.glb`, `assets/Triangle/`, `assets/SimpleTexture/`, and `assets/SimpleSparseAccessor/` — Khronos glTF sample assets,
- `assets/fixtures/` — deterministic generated acceptance fixtures: `solid.glb`, `lit-shadow.glb`, `ibl.glb`, `ibl-occlusion.glb`, and `ibl-sky.hdr`.

The fixture structures and regeneration scripts are recorded in [`assets/fixtures/README.md`](../../assets/fixtures/README.md). Provenance and licences are in [`assets/ATTRIBUTION.md`](../../assets/ATTRIBUTION.md); decoder test data is attributed in [`tests/fixtures/ATTRIBUTION.md`](../../tests/fixtures/ATTRIBUTION.md).
