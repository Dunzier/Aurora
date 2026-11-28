# M2 — Scene + assets

**Goal:** Aurora displays a glTF 2.0 scene. The library owns a retained scene
of nodes, meshes, materials, textures, and cameras; a hand-written importer
reads glTF/GLB with PNG and baseline JPEG textures; the renderer draws unlit
base colour with a depth buffer; and the Viewer loads a scene from the command
line or the bundled BoxTextured sample.

## Definition of done

- **Public scene API:** `SceneHandle`, `NodeHandle`, and `MeshHandle` are opaque
  64-bit values with engine-owned lifetime. Scenes can be created, populated
  with nodes, positioned, attached to imported meshes, enumerated, and
  destroyed; stale, foreign, and invalid handles return descriptive
  `InvalidArgument` errors. Scene creation and node mutation work before
  `initialize`; shutdown releases every scene.
- **glTF 2.0.1 import:** GLB and `.gltf` assets load synchronously with
  sidecar buffers/images or base64 data URIs. Network and absolute URIs are
  rejected. Structural validation covers accessors, bufferViews, buffers,
  sparse accessors, node matrices, scenes, and required extensions.
- **Supported content:** indexed and non-indexed triangles, u8/u16/u32
  indices, POSITION, TEXCOORD_0/1 selected by the material, COLOR_0 (float or
  normalized u8/u16), baseColorFactor/baseColorTexture, OPAQUE and MASK alpha,
  doubleSided, and perspective/orthographic cameras. Unsupported primitive
  modes and animations/skins/morph targets are ignored with warnings.
- **Images:** PNG colour types 0/2/3/4/6 at 8 bits, non-interlaced, filters
  0-4, PLTE/tRNS, multiple IDATs, zlib/DEFLATE with Adler-32 and CRC checks;
  baseline JPEG (SOF0, Huffman, 8-bit, 1/3 components, 4:2:0/4:2:2/4:4:4,
  restart markers, YCbCr). Unsupported encodings are rejected with
  descriptive errors. A texture that fails to load or decode degrades to the
  material's base-colour factor with a warning.
- **Rendering:** unlit base colour = baseColorFactor × sRGB texture × COLOR_0,
  OPAQUE/MASK, double-sided culling, a depth buffer, a full mip chain, and
  glTF sampler wrap/filter modes. Shaders compile to SPIR-V at build time and
  are embedded in the library.
- **Viewer:** an optional positional scene path; no path loads
  `assets/BoxTextured/glTF-Binary/BoxTextured.glb`; load and render failures
  exit non-zero with the engine's message; `--version`, the window title, and
  resize/minimize/restore/close behaviour are unchanged.
- **Acceptance:** `aurora-smoke` loads a scene, resizes, and completes a
  second initialize/load/render cycle. The Windows and X11 acceptance drivers
  run the Viewer on the generated solid-colour fixture and assert the centre
  pixel is red. Real-window engine tests load and render scenes
  validation-clean.
- **CI:** headless decoder/parser/scene tests on Windows and Linux, the
  Viewer and smoke executables built on both, shaders compiled by glslc, and
  the pinned Khronos glTF Validator run over every committed asset and
  fixture. CI remains GPU-less and display-less.

## Deliberate limitations

Progressive/arithmetic/12-bit/four-component JPEG, 16-bit and Adam7 PNG,
BLEND alpha, lighting/PBR, animations, skins, morph targets, normal/occlusion/
emissive textures, network URIs, node deletion/reparenting, and camera
parameter mutation are out of scope for M2. The research note in
[`docs/research/gltf-2.0-core-and-png-jpeg-decoding.md`](../research/gltf-2.0-core-and-png-jpeg-decoding.md)
records the specification basis and the follow-up candidates.

## Assets

Triangle and SimpleTexture (CC0), BoxTextured and SimpleSparseAccessor
(CC BY 4.0), PngSuite decoder fixtures, libjpeg-turbo test images, and
Aurora-generated PNG/JPEG/GLB fixtures are committed with their notices.
Provenance is recorded in [`assets/ATTRIBUTION.md`](../../assets/ATTRIBUTION.md)
and [`tests/fixtures/ATTRIBUTION.md`](../../tests/fixtures/ATTRIBUTION.md).
