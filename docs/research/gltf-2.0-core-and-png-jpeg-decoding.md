# glTF 2.0 Core and PNG/JPEG Decoding: the Minimum Spec-Grounded Subset for M2

**Date:** 2026-11-28
**Repository state:** `main` at `bb36eb9`
**Scope:** the smallest glTF 2.0 core subset that can parse and display a static, base-coloured mesh; the PNG and JPEG features that subset implies; the Khronos sample assets and validator that can test it. Windows and Linux/X11, C++20, no third-party libraries.
**Method:** primary specifications were read at the URLs below on 2026-11-28; sample-asset files were downloaded into fresh temporary directories outside the repository and inspected byte-wise (no downloaded file was executed); Khronos repository commits are named in the citations. This is the only file added to the repository.

## TL;DR

- The published glTF core specification is still **2.0.1 (2021-10-11)**. glTF **2.1 is only an announced plan** (Khronos blog, 2026-06-11); no 2.1 HTML/PDF exists at the registry. M2 should target 2.0.1 and ignore unknown `2.x` properties.
- The minimum renderable subset is small: `asset`, `buffers`/`bufferViews`/`accessors`, `meshes`/`primitives`, `nodes`/`scenes`, and a material with `baseColorFactor`/`baseColorTexture`. Indices, material, and node transforms are optional; `POSITION` accessors must have `min`/`max`.
- Core glTF's `image.mimeType` enum admits only `image/png` and `image/jpeg`. The spec has **no literal sentence "clients MUST support PNG and JPEG"**; support is implied by the schema and the normative references, not stated as a decoder requirement.
- A conforming PNG decoder must handle **all five colour types, every allowed bit depth, both interlace methods, all five filter types, and zlib/DEFLATE**. A "PNG subset" is therefore not PNG-conforming, even if it is adequate for a fixed asset set.
- The two smallest textured core models, BoxTextured (5,956-byte GLB) and Duck (120,484-byte GLB), use **indexed-colour PNG (colour type 3)**, not RGBA8. A truecolour-only PNG decoder fails them.
- JPEG "baseline" is narrow: SOF0, Huffman, 8-bit, sequential DCT. **JFIF does not mean baseline**: JFIF permits progressive JPEG, and Khronos DamagedHelmet's metallic-roughness texture is progressive (SOF2, 4:4:4). A baseline-only decoder rejects a valid glTF texture.
- The glTF Validator (`KhronosGroup/glTF-Validator`) checks structure, references, accessor bounds, image metadata, and many extensions; it does not render or test decoder pixels. It runs in CI (Khronos's own sample-asset CI uses it) and is a development tool, not linked code.

---

## 1. glTF 2.0 core

### 1.1 Current edition and status

The Khronos registry states "The current version of glTF is 2.0" and links the 2.0.1 HTML and PDF ([registry](https://registry.khronos.org/glTF/)). The HTML title block reads `version 2.0.1`, and the footer reads `Version 2.0.1 / Last updated 2021-10-11 23:01:54 UTC` ([glTF 2.0.1 §1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#foreword)). The canonical HTML URL is <https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html>.

glTF 2.1 is not published. Khronos's 2026-06-11 post says the working group "is excited to announce **plans** for glTF 2.1", that "the full specification, detailed explainers, and schema definitions **will be developed** openly", and asks readers to "stay tuned ... as we **approach the release** of glTF 2.1" ([Khronos blog, 2026-06-11](https://www.khronos.org/blog/introducing-gltf-2.1-with-complex-scenes)). On 2026-11-28 the registry's 2.1 HTML and PDF URLs both returned HTTP 404. The blog describes 2.1 as backward-compatible and lists external assets, a `files` array, shapes, BVHs, 64-bit GLB, thumbnails, and promotion of WebP and other extensions; none of that changes what a 2.0.1 loader must do today. A 2.0.1 parser should still ignore unknown properties (the schema allows additional properties) and check `extensionsRequired` before loading.

The GitHub `main` branch (`KhronosGroup/glTF` at `da88a3b`) may contain editorial clarifications newer than the registry artifact; the registry 2.0.1 HTML is the published edition used here. Note that `asset.version` is `<major>.<minor>` (`"2.0"`), not the patch edition (`"2.0.1"`); the pattern is `^[0-9]+\.[0-9]+$` ([§5.9.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-asset)).

### 1.2 Minimum object graph for a static, base-coloured mesh

| Layer | Objects | Needed for M2? | Notes |
|---|---|---|---|
| Root | `asset` | Yes | `asset` is the only mandatory root property, and its `version` is required ([§3.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#asset), [§5.17](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-gltf)) |
| Scene | `scenes`, `scene`, `nodes` | Yes | `scene` is the default scene; an asset with no scenes is a library ([§3.5.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#scenes-overview)) |
| Geometry | `meshes`, `primitives`, `accessors`, `bufferViews`, `buffers` | Yes | Primitive `attributes` is required; `indices`, `material`, and `mode` are optional ([§5.23](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh), [§5.24](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh-primitive)) |
| Material | `materials`, `pbrMetallicRoughness`, `baseColorFactor`, `baseColorTexture` | For colour | Omitting `material` means the default material ([§3.9.6](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#default-material)) |
| Texture | `textures`, `images`, `samplers` | Only if textured | `sampler` is optional on a texture; `source` is optional but its absence is undefined ([§3.8.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#textures)) |
| Out of M2 scope | `animations`, `skins`, `cameras`, morph targets | No | Parse and ignore; do not fail merely because they exist |

An untextured mesh therefore needs only `asset`, `scenes`/`scene`, `nodes`, `meshes`, `accessors`, `bufferViews`, and `buffers`. Adding a base-colour texture adds `materials`, `textures`, `images`, and optionally `samplers`. BoxTextured, Duck, and SimpleTexture all use exactly this shape (see §2).

### 1.3 Required versus defaulted properties

| Property | Required? | Default or constraint | Source |
|---|---|---|---|
| `asset.version` | Yes | Pattern `^[0-9]+\.[0-9]+$`; `minVersion` optional and must not exceed `version` | [§5.9](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-asset) |
| `buffer.byteLength` | Yes | `uri` optional only for the first GLB buffer; data URI media type must be `application/octet-stream` or `application/gltf-buffer` | [§5.10](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-buffer) |
| `bufferView.buffer`, `byteLength` | Yes | `byteOffset` defaults to 0; `byteStride` and `target` optional | [§5.11](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-bufferview) |
| `accessor.componentType`, `count`, `type` | Yes | `bufferView` optional (zeros); `byteOffset` 0; `normalized` false; `min`/`max` optional except `POSITION` | [§5.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-accessor) |
| `mesh.primitives` | Yes | At least one primitive | [§5.23](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh) |
| `primitive.attributes` | Yes | `indices`, `material`, `targets` optional; `mode` default 4 (TRIANGLES) | [§5.24](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh-primitive) |
| `material.pbrMetallicRoughness` | No | When absent, all PBR defaults apply | [§5.19](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material) |
| `material.alphaMode` | No | `"OPAQUE"` | [§5.19.9](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material) |
| `material.alphaCutoff` | No | `0.5`; must be ignored unless `alphaMode` is `MASK`; must not be defined when `alphaMode` is undefined | [§5.19.10](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material) |
| `material.doubleSided` | No | `false` | [§5.19.11](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material) |
| `pbrMetallicRoughness.baseColorFactor` | No | `[1,1,1,1]`; components in [0,1] | [§5.22.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material-pbrmetallicroughness) |
| `pbrMetallicRoughness.baseColorTexture` | No | When absent, sampled as 1.0 in all components | [§5.22.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material-pbrmetallicroughness) |
| `pbrMetallicRoughness.metallicFactor`, `roughnessFactor` | No | `1` each | [§5.22.3-4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material-pbrmetallicroughness) |
| `texture.source`, `texture.sampler` | No | Undefined `source` is undefined/placeholder; undefined `sampler` means repeat wrapping and auto filtering | [§5.29](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-texture) |
| `image.uri` or `image.bufferView` | One of them | `mimeType` required when `bufferView` is used; allowed values `image/jpeg`, `image/png` | [§5.18](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-image) |
| `sampler.wrapS`, `wrapT` | No | `10497` (REPEAT) | [§5.26](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-sampler) |
| `textureInfo.index` | Yes | `texCoord` default 0 | [§5.30](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-textureinfo) |
| `scene.nodes` | No | A scene may be empty; listed nodes must be roots | [§5.27](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-scene) |
| `node.matrix` or TRS | No | Identity when neither is present; `T * R * S` composition | [§5.25](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-node) |

### 1.4 Buffer, bufferView, and accessor rules

- **Byte order and values.** All accessor data is little-endian. Floats are IEEE-754 single precision; `NaN`, `+Infinity`, and `-Infinity` are forbidden. Signed 32-bit integer components are not supported; the component types are 5120 (i8), 5121 (u8), 5122 (i16), 5123 (u16), 5125 (u32), and 5126 (f32) ([§3.6.2.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#accessor-data-types)).
- **Bounds.** A buffer's resource length must be at least `buffer.byteLength`; a bufferView must fit its buffer; an accessor must fit its bufferView using the effective stride and element size ([§3.6.1.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#buffers-and-buffer-views-overview), [§3.6.2.4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#data-alignment)).
- **Alignment.** `accessor.byteOffset` and `accessor.byteOffset + bufferView.byteOffset` must be multiples of the component size. Every vertex attribute element must start on a 4-byte boundary, so `accessor.byteOffset` and `bufferView.byteStride` are multiples of 4. Matrix columns start on 4-byte boundaries, with padding after columns whose row size is not a multiple of 4 ([§3.6.2.4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#data-alignment)).
- **Stride.** When `bufferView.byteStride` is absent, accessor elements are tightly packed. When present, it is 4–252 bytes and a multiple of the component size; it may be defined only for vertex-attribute data, and is mandatory when two or more vertex accessors share the same bufferView ([§3.6.1.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#buffers-and-buffer-views-overview), [§5.11.4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-bufferview)).
- **Sparse accessors.** `sparse.count` must not exceed `accessor.count`; indices must be strictly increasing and less than `accessor.count`; index component types are 5121, 5123, or 5125. If `accessor.bufferView` is absent, the base array is zeros and `sparse` replaces entries. `min`/`max` describe the values after substitution ([§3.6.2.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#sparse-accessors), [§5.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-accessor-sparse)).
- **Bounds metadata.** Animation input and vertex `POSITION` accessors **must** define `min` and `max`; for other accessors they are optional. The JSON values must match the binary values; for floats they are single-precision and should be rounded with `fround` before comparison ([§3.6.2.5](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#accessors-bounds), [§3.7.2.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#meshes-overview)).
- **Indices.** An index accessor must be `SCALAR` with an unsigned integer component type (5121, 5123, or 5125). It must not contain the maximum value for its type (primitive-restart collision), and every index must be less than the vertex count. All attribute accessors of one primitive must have the same `count` ([§3.7.2.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#meshes-overview), [§5.24.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh-primitive)).

### 1.5 Primitive modes and index component types

| `mode` | Topology | M2 |
|---|---|---|
| 0 | POINTS | Optional |
| 1 | LINES | Optional |
| 2 | LINE_LOOP | Optional |
| 3 | LINE_STRIP | Optional |
| 4 | TRIANGLES (default) | Required |
| 5 | TRIANGLE_STRIP | Optional |
| 6 | TRIANGLE_FAN | Optional |

Mode values and the default of 4 are in [§5.24.4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh-primitive); topology equations are in [§3.7.2.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#meshes-overview). Index component types are 5121 (u8), 5123 (u16), and 5125 (u32); 5120, 5122, and 5126 are invalid for indices ([§5.24.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-mesh-primitive)). The inspected Khronos samples all use mode 4 and u16 indices.

### 1.6 Material base colour, alpha, and double siding

- `baseColorFactor` is a **linear** multiplier, default `[1,1,1,1]`. `baseColorTexture` RGB is encoded with the **sRGB** transfer function and must be decoded to linear before lighting; the alpha component is linear and the stored texels **must not be premultiplied**. If alpha is absent, alpha coverage is 1.0. If the texture is absent, all components sample as 1.0. If both factor and texture are present, the factor multiplies the decoded texture values; `COLOR_0` vertex colour is an additional linear multiplier ([§3.9.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#metallic-roughness-material), [§5.22.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-material-pbrmetallicroughness)).
- The base-colour texture **must contain 8-bit values** encoded with the sRGB transfer function ([§3.9.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#metallic-roughness-material)). A 16-bit PNG used as a base-colour texture is therefore not a conforming glTF base colour, even though PNG itself permits 16-bit samples.
- `alphaMode`: `OPAQUE` ignores alpha; `MASK` renders fully opaque when alpha >= `alphaCutoff` and fully transparent otherwise; `BLEND` uses the Porter-Duff over operator. `alphaCutoff` is ignored outside `MASK` ([§3.9.4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#alpha-coverage)).
- `doubleSided` defaults to `false` (back-face culling enabled). When `true`, culling is disabled and back-facing normals must be reversed before lighting ([§3.9.5](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#double-sided)).
- The default material is a material with no properties specified, so all defaults apply; it emits no light and is black unless the scene has lighting ([§3.9.6](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#default-material)). In an M2 base-colour-only viewer it appears white rather than black.
- `normalTexture`, `occlusionTexture`, and `emissiveTexture` are optional additional textures. M2 may ignore them, but must not fail merely because they are present ([§3.9.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#additional-textures)).

### 1.7 Textures, samplers, and images

- glTF 2.0 supports only **static 2D textures** ([§3.8.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#textures)). A texture refers to an `image` by `source` and a `sampler` by `sampler`. If `sampler` is undefined, repeat wrapping and auto filtering must be used; if `source` is undefined, the image must come from an extension or application, otherwise behaviour is undefined.
- Sampler `wrapS`/`wrapT` default to `10497` (REPEAT); allowed values are 33071 (CLAMP_TO_EDGE), 33648 (MIRRORED_REPEAT), and 10497 (REPEAT). Implementations **must** follow wrap modes and **should** follow filter modes ([§3.8.4.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#samplers), [§5.26](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-sampler)).
- An image is one of: a URI/IRI to an external file, a `data:` URI, or a `bufferView` (in which case `mimeType` is required). The image bytes must match `mimeType` when defined. For sniffing, the spec gives PNG's 8-byte signature and JPEG's `FF D8 FF` prefix ([§3.8.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#images)).
- The only core `image.mimeType` values are `image/png` and `image/jpeg` ([§5.18.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-image)). Both PNG and JPEG are normative references ([§2.2.4.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#introduction-normative-references)), and §2.6 discusses their file extensions and media types, but the core text does **not** contain an explicit sentence that a client MUST implement both decoders. Treat both as required in practice for M2, while noting the claim is schema-implied rather than an explicit MUST.
- Texture coordinates have their origin at the **upper-left** corner ([§3.8.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#images)). This matches Vulkan's conventional image origin and avoids the OpenGL-style vertical flip.
- **PNG rules:** PNG images should not contain animations, non-square pixel ratios, or embedded ICC profiles; if present, those features **must be ignored** by the client ([§2.6](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#file-extensions-and-media-types)). Any colour-space information (ICC profiles, intents, gamma values) from PNG **must be ignored**; the transfer function is defined by the glTF object referring to the image ([§3.8.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#images)).
- **JPEG rules:** JPEG images **must be compatible with JFIF**; JPEG ICC profiles are ignored if present; Exif chunks may be ignored ([§2.6](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#file-extensions-and-media-types), [§3.8.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#images)).
- `textureInfo.texCoord` defaults to 0, naming `TEXCOORD_0`; the primitive must actually have that attribute for the material to apply ([§5.30.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#reference-textureinfo)).

### 1.8 Extensions, including unknown extensions

- Every extension used must be listed in top-level `extensionsUsed`; every extension required to load or render the asset must also be listed in `extensionsRequired`, which must be a subset of `extensionsUsed` ([§3.12](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#specifying-extensions)).
- If a client does not support an extension listed in `extensionsRequired`, the asset **should not** be loaded ([§3.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#asset)). Extensions that are only in `extensionsUsed` may be ignored; §2.5 requires forward compatibility so that a 2.0 client can "gracefully ignore" new features it does not understand ([§2.5](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#versioning)).
- Unknown JSON properties are allowed throughout the schema ("Additional properties are allowed" on every object). An M2 parser must skip them rather than reject the asset. The core-only sample list exists precisely to provide assets with no `extensionsRequired` ([Models-core.md](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Models-core.md)).

### 1.9 GLB container layout and alignment

- A GLB file begins with a 12-byte header: `uint32 magic` (`0x46546C67`, ASCII `glTF`), `uint32 version` (2), and `uint32 length` (total file length including header and chunks). The header version describes the container, not the asset; clients must still check `asset.version`/`minVersion` in the JSON chunk ([§4.4.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#binary-header)).
- Each chunk is `uint32 chunkLength`, `uint32 chunkType`, then `chunkData`. Chunk starts and ends must be 4-byte aligned. Chunks must appear in order: exactly one JSON chunk first, then zero or one BIN chunk. Unknown chunk types **must be ignored**, which lets extensions add chunks after the first two ([§4.4.3.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#chunks-overview)).
- The JSON chunk is padded with trailing spaces (`0x20`); the BIN chunk is padded with trailing zeros (`0x00`) ([§4.4.3.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#structured-json-content), [§4.4.3.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#binary-buffer)).
- A buffer whose data comes from the BIN chunk must be the first element of `buffers` and must have no `uri`; when such a buffer exists, a BIN chunk must be present. The BIN chunk may be up to 3 bytes longer than `buffer.byteLength` to satisfy padding ([§3.6.1.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#glb-stored-buffer)).

### 1.10 Coordinate system, units, and URIs

- glTF is right-handed: **+Y up, +Z forward, -X right**; the front of an asset faces +Z. Linear distances are **meters**, angles are radians, positive rotation is counter-clockwise, and RGB primaries use ITU-R BT.709 chromaticities ([§3.4](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#coordinate-system-and-units)). Aurora's existing right-handed, -Z-forward view convention is compatible; place the camera on the +Z side of a model whose front faces +Z ([math.hpp](../../engine/include/aurora/math.hpp), lines 20-23, 459-462).
- Buffers and images may use `data:` URIs (RFC 2397). The data URI's `mediatype` must match the content; base64 adds about 33% to the payload ([§2.8](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#uris)).
- Relative paths are `path-noscheme`/`ipath-noscheme` per RFC 3986 §4.2 or RFC 3987 §2.2, with reserved characters percent-encoded, resolved relative to the current glTF asset. Clients **may** support additional URI components such as `http://`, `file://`, authorities, absolute paths, queries, or fragments; assets using them are less portable ([§2.8](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#uris)).

---

## 2. Khronos glTF-Sample-Assets

Repository: <https://github.com/KhronosGroup/glTF-Sample-Assets> at commit `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`. The machine-readable index is [model-index.json](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/model-index.json); the core-only list is [Models-core.md](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Models-core.md). Sizes and encodings below were read from the files at that commit; PNG/JPEG headers were parsed locally.

| Model | Form and size | Image encoding | Extensions required | License | M2 usefulness |
|---|---|---|---|---|---|
| Triangle | `.gltf` 1,037 B + `.bin` 44 B | None | None | CC0-1.0 | Parser smoke test; POSITION only, u16 indices, `min`/`max` |
| TriangleWithoutIndices | `.gltf`, no texture | None | None | CC0-1.0 | Non-indexed path |
| SimpleTexture | `.gltf` 1,566 B + `.bin` 108 B + PNG 3,229 B | PNG colour type 6 (RGBA), 8-bit, 256×256, non-interlaced | None | CC0-1.0 | Smallest textured CC0 asset; RGBA path |
| SimpleSparseAccessor | `.gltf` 1,756 B + `.bin` 284 B | None | None | CC BY 4.0 | Sparse-accessor path; 3 displaced vertices |
| BoxTextured | GLB 5,956 B | PNG colour type 3 (indexed), 8-bit, 256×256, PLTE, non-interlaced | None | CC BY 4.0 + Cesium logo trademark | Best single textured smoke asset; indexed-PNG path |
| Duck | GLB 120,484 B | PNG colour type 3 (indexed), 8-bit, 512×512, PLTE, non-interlaced | None | SCEA Shared Source License | Indexed-PNG path, but licence is not permissive |
| MetalRoughSpheres | `.gltf` 11,899 B + `.bin` 11,199,904 B + two small PNGs | PNG | None | CC BY 4.0 | PBR test, but 11 MB of vertex data |
| Avocado | GLB 8,110,040 B | PNG (three multi-MB textures) | None | CC0-1.0 | Too large for routine CI |
| BoomBox | GLB 10,614,184 B | PNG (four textures, three multi-MB) | None | CC0-1.0 | Too large for routine CI |
| DamagedHelmet | GLB 3,773,916 B | JPEG, five 2048×2048 textures | None | CC BY 4.0 + CC BY-NC 4.0 | JPEG path; non-commercial licence blocks vendoring |
| Sponza | `.gltf` + external textures | JPEG-dominated (external) | None | CryEngine Limited License Agreement | Not suitable for an MIT public repo |

Sources for the rows: per-model `LICENSE.md` files, e.g. [BoxTextured](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/BoxTextured/LICENSE.md), [Duck](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Duck/LICENSE.md), [DamagedHelmet](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/DamagedHelmet/LICENSE.md), and [Models-core.md](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Models-core.md). The GLB and image files inspected are at the same commit, for example [BoxTextured.glb](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/BoxTextured/glTF-Binary/BoxTextured.glb), [Duck.glb](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Duck/glTF-Binary/Duck.glb), and [DamagedHelmet's JPEGs](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/DamagedHelmet/glTF).

Findings from the actual files:

- **The two smallest textured core models use indexed PNG, not RGBA.** BoxTextured's embedded PNG is `IHDR` 256×256, bit depth 8, colour type 3, with a 96-byte `PLTE`; Duck's is 512×512, type 3, with a 162-byte `PLTE`. Both are non-interlaced and have no `tRNS`. A decoder that only accepts truecolour/RGBA PNG fails both.
- **SimpleTexture is RGBA8.** Its PNG is colour type 6, bit depth 8, 256×256, non-interlaced, with `sBIT`, `pHYs`, `tEXt`, and `IDAT`. A decoder that only accepts palette PNG fails it.
- **None of the small core models inspected here uses JPEG.** JPEG first appears in multi-megabyte assets. DamagedHelmet's five JPEGs are four baseline SOF0 files (4:2:0: Y 2×2, Cb/Cr 1×1) and one **progressive SOF2** file (4:4:4), `Default_metalRoughness.jpg`. All five carry a JFIF APP0 marker.
- **The inspected core models need no extension.** BoxTextured's and Duck's GLB JSON have no `extensionsUsed` or `extensionsRequired`; their only material property is `pbrMetallicRoughness.baseColorTexture` (plus `metallicFactor: 0`), and their sampler is `LINEAR` magnification with `NEAREST_MIPMAP_LINEAR` minification and `REPEAT` wrapping.
- **Licences are not uniform.** Triangle, SimpleTexture, Avocado, and BoomBox are CC0; BoxTextured, MetalRoughSpheres, and SimpleSparseAccessor are CC BY 4.0; BoxTextured also carries a Cesium logo trademark; Duck is SCEA Shared Source; DamagedHelmet includes CC BY-NC 4.0; Sponza is CryEngine. The CC0 set is the least encumbered for vendoring; CC BY assets need attribution and licence-file preservation.

---

## 3. PNG

### 3.1 Current edition and underlying references

The current PNG specification is the **W3C Recommendation of 24 June 2025**, *Portable Network Graphics (PNG) Specification (Third Edition)*, at <https://www.w3.org/TR/png-3/>. It supersedes the W3C Recommendation of 10 November 2003 (Second Edition) ([PNG 3rd ed. §F.8](https://www.w3.org/TR/png-3/#changes-since-the-w3c-recommendation-of-10-november-2003-png-second-edition)). The third edition's scope explicitly includes "frame-based animation" (APNG) ([§2 Scope](https://www.w3.org/TR/png-3/#1Scope)), and it adds chunks such as `cICP`, `mDCV`, and `cLLI`.

glTF 2.0.1 normatively references **ISO/IEC 15948** ([glTF §2.2.4.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#introduction-normative-references)), which is based on PNG Second Edition, not the 2025 third edition. The practical consequence is that APNG and the newer HDR colour chunks are outside glTF 2.0.1's normative reference; glTF already says animations and colour-space information must be ignored ([glTF §2.6](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#file-extensions-and-media-types), [§3.8.3](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#images)).

PNG compression is zlib **RFC 1950** (Informational, May 1996) and DEFLATE **RFC 1951** (Informational, May 1996); both are normative references in the PNG specification ([PNG §G.1](https://www.w3.org/TR/png-3/#normative-references)). Chunk CRCs use the CRC-32 defined by ISO/IEC 3309 and ITU-T V.42, not the zlib Adler-32 ([PNG §5.5](https://www.w3.org/TR/png-3/#5CRC-algorithm)).

### 3.2 Decoder conformance: MUST versus MAY

A conforming PNG decoder must be able to read **any conforming PNG datastream**, including private chunks it does not recognise. Specifically it must support all standardised critical chunks and all standardised compression, filter, and interlace methods; all valid colour-type/bit-depth combinations; and it must treat unknown **critical** chunks as fatal while unknown **ancillary** chunks are never an error ([PNG §13](https://www.w3.org/TR/png-3/#13Decoders), [§15.3.3](https://www.w3.org/TR/png-3/#15ConformanceDecoder), [§13.1](https://www.w3.org/TR/png-3/#13Decoders.Errors)).

- **MUST:** IHDR, PLTE (when required), IDAT, IEND; compression method 0; filter method 0 with filter types 0–4; interlace methods 0 and 1; every colour type and allowed bit depth; error on unrecognised IHDR method/type/depth values; error on unknown critical chunks.
- **SHOULD:** verify the 8-byte signature and per-chunk CRCs; report syntax errors. CRC checking is recommended, not an absolute conformance condition ([§13.1](https://www.w3.org/TR/png-3/#13Decoders.Errors), [§13.2](https://www.w3.org/TR/png-3/#13Error-checking)).
- **MAY ignore:** every ancillary chunk, including text, background, physical dimensions, suggested palettes, Exif, and colour-space chunks. `tRNS` is ancillary but carries alpha, so ignoring it silently turns transparent pixels opaque; a renderer that cares about alpha should process it. APNG's `acTL`/`fcTL`/`fdAT` are ancillary and must be ignored for glTF; the static `IDAT` image still decodes ([§11.3.6](https://www.w3.org/TR/png-3/#animation-information)).
- **Error recovery:** out-of-range palette indices must display as opaque black ([§13.1](https://www.w3.org/TR/png-3/#13Decoders.Errors)); truncated data, bad CRC, or a missing `IEND` may be treated as fatal, optionally salvaging already-decoded rows.

A decoder that accepts only, say, 8-bit RGBA is **not PNG-conforming**, but glTF does not require PNG conformance; it requires correctly decoding the images in assets the loader accepts. That distinction is what makes a documented subset defensible for M2.

### 3.3 Colour types, bit depths, filters, and interlacing

| Colour type | Name | Allowed bit depths | Pixel model | Notes |
|---|---|---|---|---|
| 0 | Greyscale | 1, 2, 4, 8, 16 | One sample per pixel | `tRNS` gives one transparent grey value |
| 2 | Truecolour | 8, 16 | R,G,B | `PLTE` optional (suggested palette); `tRNS` gives one transparent RGB value |
| 3 | Indexed-colour | 1, 2, 4, 8 | Palette index | `PLTE` required; sample depth is always 8 bits; `tRNS` gives per-entry alpha |
| 4 | Greyscale with alpha | 8, 16 | Grey, A | `tRNS` forbidden |
| 6 | Truecolour with alpha | 8, 16 | R,G,B,A | `tRNS` forbidden |

The table is [PNG §11.2.1 Table 12](https://www.w3.org/TR/png-3/#11IHDR); colour-type semantics are [§6.1](https://www.w3.org/TR/png-3/#6Colour-values). There is no colour type 1, 5, or 7. Bit depth is per sample, except that indexed-colour sample depth is 8 bits regardless of the index bit depth.

Filter method 0 defines exactly five filter types: 0 None, 1 Sub, 2 Up, 3 Average, 4 Paeth. Filters operate on **bytes**, not pixels, and the same set applies at every bit depth; the set cannot be extended ([§9.2 Table 11](https://www.w3.org/TR/png-3/#9Filter-types)). The Paeth predictor must use exact integer arithmetic and the specified comparison order ([§9.4](https://www.w3.org/TR/png-3/#9Filter-type-4-Paeth)).

Interlace method 0 is sequential; method 1 is Adam7, seven passes over an 8×8 repeating pattern. Passes can be empty for images narrower or shorter than five pixels, and interlaced scanlines are padded to whole bytes ([§8.1](https://www.w3.org/TR/png-3/#8InterlaceMethods)).

### 3.4 Chunks that affect pixels

| Chunk | Class | Pixel effect | M2 handling |
|---|---|---|---|
| `IHDR` | Critical | Width, height, bit depth, colour type, compression/filter/interlace methods | Parse and validate |
| `PLTE` | Critical | Palette for colour type 3; optional suggested palette for 2/6 | Required for type 3; otherwise skip |
| `IDAT` | Critical | Compressed filtered scanlines; may be split arbitrarily, concatenation is one zlib stream | Concatenate and inflate |
| `IEND` | Critical | End of datastream | Stop |
| `tRNS` | Ancillary | Alpha for palette entries, or one transparent grey/RGB value | Process if alpha is supported; otherwise reject or document opaque rendering |
| `gAMA`, `cHRM`, `iCCP`, `sRGB`, `cICP`, `mDCV`, `cLLI` | Ancillary | Colour-space/transfer/HDR metadata | **Ignore** per glTF §3.8.3 |
| `acTL`, `fcTL`, `fdAT` | Ancillary | APNG animation control and frames | **Ignore** per glTF §2.6; decode static `IDAT` |
| `bKGD`, `hIST`, `pHYs`, `sBIT`, `sPLT`, `tEXt`, `zTXt`, `iTXt`, `eXIf`, `tIME` | Ancillary | Background, histogram, density, significant bits, suggested palette, text, Exif, timestamp | Skip |
| Unknown ancillary | Ancillary | None | Skip; never an error |
| Unknown critical | Critical | Unknown | Fatal error |

Sources: [PNG §5.4](https://www.w3.org/TR/png-3/#5Chunk-naming-conventions), [§5.6 Table 7](https://www.w3.org/TR/png-3/#5ChunkOrdering), [§11.2](https://www.w3.org/TR/png-3/#11Critical-chunks), [§11.3](https://www.w3.org/TR/png-3/#11Ancillary-chunks). Critical-chunk order is IHDR first, PLTE (if present) before the first IDAT and required for type 3, IDAT chunks consecutive, IEND last. `IDAT` boundaries are arbitrary and need not align with deflate blocks or scanlines ([§10.2](https://www.w3.org/TR/png-3/#10CompressionFSL)).

### 3.5 zlib and DEFLATE requirements

PNG compression method 0 is DEFLATE with a sliding window of at most 32,768 bytes, stored in the zlib format. The zlib header must specify compression method 8 and a window of at most 32,768 bytes, and must not specify a preset dictionary. The zlib check value is an Adler-32 over the uncompressed data; it is separate from the PNG chunk CRC ([§10.1](https://www.w3.org/TR/png-3/#10CompressionCM0)).

The DEFLATE stream is a sequence of blocks, each stored uncompressed, LZ77-compressed with fixed Huffman codes, or LZ77-compressed with custom Huffman codes; a final-block bit marks the end ([§10.1](https://www.w3.org/TR/png-3/#10CompressionCM0), [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951)). A decoder therefore needs a bit reader, a canonical Huffman decoder that handles all three block types, an LZ77 window of up to 32 KiB, and an Adler-32 check. The output size must be bounded: width × height × bytes-per-pixel plus filter bytes, or the decompressor can be used as a memory bomb.

### 3.6 Typical glTF PNGs and complexity drivers

The inspected sample assets use non-interlaced 8-bit images: indexed-colour with `PLTE` (BoxTextured, Duck) and RGBA8 (SimpleTexture). None carries `gAMA`, `sRGB`, or `iCCP`; SimpleTexture carries `sBIT`, `pHYs`, and `tEXt`. Real exporters commonly emit RGB8 or RGBA8 non-interlaced PNG; palette PNG is common for small UI/logo-like textures; Adam7 interlacing and 16-bit samples are legal but rarer.

Complexity drivers, in rough order:

1. **DEFLATE/zlib** — dynamic Huffman tables, LZ77 match/copy, stored and fixed blocks, Adler-32, bounded output. This is the largest self-contained algorithm.
2. **Colour-type expansion** — five colour types, bit depths 1/2/4/8/16, palette lookup, `tRNS`, 16-to-8-bit scaling, and alpha synthesis.
3. **Filters** — five byte-level reconstruction functions with correct `bpp` handling for sub-byte depths.
4. **Adam7** — seven passes, empty-pass handling, per-pass width/height and filter state.
5. **Chunk/CRC/error plumbing** — chunk ordering, unknown-critical failure, CRC verification, IDAT concatenation, trailing-byte tolerance.
6. **Robustness** — dimension caps, overflow checks, decompression bounds, palette-index validation.

A full-featured PNG decoder is plausibly **1.5k–2.5k lines** of C++ plus tests; an 8-bit non-interlaced subset with all five colour types is plausibly **1k–1.5k lines**. These are order-of-magnitude estimates grounded in the feature count above, not measurements.

### 3.7 Standard test suite and licence

**PngSuite** is the de facto PNG conformance corpus: about two hundred small test images (mostly 32×32) covering all colour types, bit depths, interlacing, filters, chunk ordering, gamma, transparency, and a corrupted-file set; current archive `PngSuite-2017jul19` ([PngSuite page](http://www.schaik.com/pngsuite/)). Its licence is short and permissive:

> "Permission to use, copy, modify and distribute these images for any purpose and without fee is hereby granted. (c) Willem van Schaik, 1996, 2011" ([PngSuite.LICENSE](http://www.schaik.com/pngsuite/PngSuite.LICENSE)).

That makes PngSuite suitable for vendoring a subset into Aurora's test data with the copyright notice preserved. It tests the decoder, not glTF; pair it with glTF assets for end-to-end coverage. The PNG specification's informative sample-implementation section points at libpng and the PNG web site's test images ([§E.3](https://www.w3.org/TR/png-3/#E-Sample-implementation)), but PngSuite is the practical freely licensed suite.

---

## 4. JPEG

### 4.1 Current editions

The JPEG core is **ITU-T Recommendation T.81 (09/92)**, in force, with Corrigendum 1 (01/04); its text is identical to **ISO/IEC 10918-1:1994** ([ITU T.81 page](https://www.itu.int/rec/T-REC-T.81/en)). A free copy is hosted by W3C at <https://www.w3.org/Graphics/JPEG/itu-t81.pdf>. The file-interchange layer is **ITU-T T.871 (05/2011) | ISO/IEC 10918-5**, in force, with Erratum 1 (03/13); it is substantially based on JFIF version 1.02 (1992) ([ITU T.871 page](https://www.itu.int/rec/T-REC-T.871/en), [JFIF 1.02](https://www.w3.org/Graphics/JPEG/jfif3.pdf)). glTF 2.0.1 references both 10918-1 and 10918-5 ([glTF §2.2.4.1](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#introduction-normative-references)).

### 4.2 What "baseline" includes

| Characteristic | Baseline sequential | Source |
|---|---|---|
| Transform | DCT-based, 8×8 blocks | [T.81 §3.1.8, §4.11 Table 1](https://www.itu.int/rec/T-REC-T.81/en) |
| Sample precision | 8 bits per component | Table 1 |
| Coding order | Sequential | Table 1 |
| Entropy coding | Huffman only; up to 2 DC and 2 AC tables per scan | Table 1, F.2.2 |
| Components per scan | Decoders must process scans with 1, 2, 3, or 4 components | Table 1 |
| Scan structure | Interleaved and non-interleaved | Table 1 |
| Frame marker | SOF0 | Table B.1 |
| Quantisation tables | 8-bit precision (`Pq = 0`) in baseline | Table B.4 |
| Restart | Optional DRI/RSTm | B.2.4.4, E.2.4 |
| DNL | Optional; Y=0 means line count follows in DNL | B.2.5, E.2.4 |

Baseline is the process every DCT-based decoder must implement; a decoder that implements any other DCT-based process must also implement baseline ([T.81 §7](https://www.itu.int/rec/T-REC-T.81/en)).

### 4.3 Markers a baseline decoder must handle

| Marker | Meaning | Baseline handling |
|---|---|---|
| `SOI` | Start of image | Parse |
| `APP0` (`JFIF\0`) | JFIF identifier, version, density, thumbnail | Parse; must be the first marker after SOI for JFIF ([T.871 §6.3, §10.1](https://www.itu.int/rec/T-REC-T.871/en)) |
| `APP0` (`JFXX\0`) | JFIF extension (thumbnail) | Skip; unsupported JFIF extensions must be skipped ([T.871 §6.4](https://www.itu.int/rec/T-REC-T.871/en)) |
| Other `APPn`, `COM` | Application/comment segments | Skip; they do not affect decoding ([T.81 B.1.1.3](https://www.itu.int/rec/T-REC-T.81/en), [T.871 §6.5](https://www.itu.int/rec/T-REC-T.871/en)) |
| `DQT` | Quantisation table(s) | Parse; baseline `Pq=0` |
| `SOF0` | Baseline DCT frame header | Parse width, height, components, sampling factors, table selectors |
| `DHT` | Huffman table(s) | Parse DC/AC tables; code lengths max 16 bits |
| `DRI` | Restart interval | Parse; enables RSTm |
| `SOS` | Scan header | Parse component selectors, table selectors, Ss/Se/Ah/Al |
| `RST0`–`RST7` | Restart markers | Recognise, reset DC predictors, continue |
| `DNL` | Define number of lines | Recognise if `Y=0`; rare |
| `EOI` | End of image | Stop |
| `SOF1`, `SOF2`, `SOF3`, `SOF5`–`SOF7`, `SOF9`–`SOF11`, `SOF13`–`SOF15` | Extended sequential, progressive, lossless, differential, arithmetic, hierarchical | Reject unless deliberately implemented |
| `DHP`, `EXP` | Hierarchical progression/expand | Reject |
| `TEM`, `RES` | Reserved | Reject or skip per spec |

Marker code assignments are in [T.81 Table B.1](https://www.itu.int/rec/T-REC-T.81/en). Any marker may be preceded by fill bytes `0xFF` ([B.1.1.2](https://www.itu.int/rec/T-REC-T.81/en)). Inside entropy-coded data, an `0xFF` byte is followed by a stuffed `0x00`; a decoder must unstuff it rather than treat it as a marker ([B.1.1.5 note 2, F.1.2.3](https://www.itu.int/rec/T-REC-T.81/en)). For glTF/JFIF, also reject 12-bit precision, 4-component (CMYK/YCCK) frames, and 16-bit quantisation tables; T.81's baseline allows 4-component scans in general, but JFIF restricts files to 1 or 3 components and 8-bit samples ([T.871 §1, §6.1](https://www.itu.int/rec/T-REC-T.871/en)).

### 4.4 Restart markers

`DRI` defines a restart interval `Ri` in MCUs. `RST0`–`RST7` repeat modulo 8 within each scan. At each restart the decoder resets the DC prediction to zero for every component in the scan and resynchronises on the expected marker; the final interval may be shorter than `Ri`. `SOI` disables restart intervals; a `DRI` with `Ri=0` disables them for following scans. A decoder must correctly recognise restart markers and reset when they appear ([T.81 B.2.4.4](https://www.itu.int/rec/T-REC-T.81/en), [E.2.4](https://www.itu.int/rec/T-REC-T.81/en)).

### 4.5 Chroma subsampling, upsampling, and YCbCr to RGB

- Each frame component has horizontal/vertical sampling factors `Hi`/`Vi`; an interleaved MCU contains `Hi × Vi` data units of that component. 4:2:0 is Y 2×2 with Cb/Cr 1×1; 4:2:2 is Y 2×1; 4:4:4 is 1×1 for all ([T.81 A.2.3](https://www.itu.int/rec/T-REC-T.81/en)). JFIF notes that 4:2:0 is the most common form and that other subsampling forms are discouraged because some applications may not support them ([T.871 §9 note 3](https://www.itu.int/rec/T-REC-T.871/en)).
- JFIF defines the spatial position of subsampled samples relative to the highest-resolution component, but **does not mandate an upsampling filter** for baseline ([T.871 §9](https://www.itu.int/rec/T-REC-T.871/en)). T.81 defines a bilinear upsampling filter only for hierarchical mode's `EXP` marker ([T.81 J.1.1.2](https://www.itu.int/rec/T-REC-T.81/en)). For baseline, nearest-neighbour replication is the simplest choice consistent with the spec's silence; bilinear or triangle filtering is a quality improvement, not a conformance requirement.
- Three-component JFIF is YCbCr, not RGB. Conversion uses the ITU-R BT.601 luma/chroma definitions with full 8-bit range: `R = Y + 1.402(Cr-128)`, `G = Y - 0.3441(Cb-128) - 0.7141(Cr-128)`, `B = Y + 1.772(Cb-128)`, clamped to 0–255 ([T.871 §7](https://www.itu.int/rec/T-REC-T.871/en)). JFIF images are top-down; the first encoded samples are the upper-left corner ([T.871 §8](https://www.itu.int/rec/T-REC-T.871/en)).
- T.81 recommends completing incomplete MCUs at the right/bottom edges by replicating the rightmost column and bottom row ([T.81 A.2.4](https://www.itu.int/rec/T-REC-T.81/en)).

### 4.6 Progressive JPEG relative to baseline

Progressive DCT (SOF2) is an **extended** process, specified in Annex G, not part of baseline ([T.81 §4.11 Table 1, Annex G](https://www.itu.int/rec/T-REC-T.81/en)). It codes DCT coefficients in multiple scans using spectral selection (frequency bands) and successive approximation (bit-plane refinement); each scan may use up to four Huffman/arithmetic tables, and AC refinement scans introduce EOBRUN state ([T.81 G.1](https://www.itu.int/rec/T-REC-T.81/en)). A progressive decoder must retain a coefficient buffer for the whole image across scans, not just one MCU row.

Crucially, **JFIF does not imply baseline**. JFIF's syntax supports "any JPEG process ... provided the encoded image has 1 or 3 colour channels and 8 bits per colour channel", and it only *recommends* baseline for maximum compatibility ([T.871 §6.1](https://www.itu.int/rec/T-REC-T.871/en)). A JFIF decoder is allowed to report an error when the data uses non-baseline features it does not support ([T.871 §5](https://www.itu.int/rec/T-REC-T.871/en)). So a baseline-only decoder can be conforming to T.81/T.871, but it will reject some valid glTF JPEGs, including DamagedHelmet's progressive metallic-roughness texture.

### 4.7 Typical glTF JPEGs and complexity

The inspected Khronos JPEGs are 8-bit, 3-component, JFIF APP0 files at 2048×2048. Four are baseline SOF0 with 4:2:0 sampling; DamagedHelmet's `Default_metalRoughness.jpg` is progressive SOF2 with 4:4:4 sampling. libjpeg-turbo's `testorig.jpg` and `testimgint.jpg` are baseline SOF0 4:2:0 at 227×149; its `testimgari.jpg` is arithmetic-coded SOF9, a useful negative test.

Complexity drivers, in rough order:

1. **Marker/segment parser** — lengths, fill bytes, APPn/COM skipping, JFIF APP0, byte stuffing.
2. **Huffman decoder** — canonical tables from BITS/HUFFVAL, 16-bit maximum code length, DC category + additional bits, AC run/size with EOB and ZRL.
3. **Baseline reconstruction** — dequantisation, zig-zag ordering, 8×8 IDCT, level shift (+128), clamp to 0–255 ([T.81 A.3.1, A.3.3, A.3.4, A.3.6, F.2.2](https://www.itu.int/rec/T-REC-T.81/en)).
4. **Colour path** — upsampling, YCbCr→RGB, grayscale handling, edge MCU replication.
5. **Restart handling** — DRI/RSTm, DC predictor reset, resynchronisation.
6. **Progressive** — coefficient buffer, spectral bands, successive approximation, EOBRUN, refinement scans. This is the largest single jump.
7. **Arithmetic coding / 12-bit / lossless** — separate, rarer processes; not needed for M2.

A baseline decoder is plausibly **1.5k–2.5k lines**; adding progressive is plausibly **+0.8k–1.5k lines**; arithmetic coding is another substantial decoder and should be rejected. These are order-of-magnitude estimates, not measurements.

### 4.8 Test images and licences

| Source | Contents | Licence | Suitability |
|---|---|---|---|
| libjpeg-turbo `testimages` | `testorig.jpg`, `testimgint.jpg` (SOF0 4:2:0), `testimgari.jpg` (SOF9 arithmetic), monkey images | `testorig*`/`testimg*` under the IJG Licence; other images under BSD-3-Clause; ICC profiles under MIT/ICC terms ([LICENSE.txt](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/main/testimages/LICENSE.txt)) | Good small regression set; preserve notices |
| ITU-T T.83 | Compliance test data for generic encoder/decoder tests, shipped on three diskettes with the Recommendation | T.83 text is paid; the page states no general redistribution grant for the test data ([ITU T.83 page](https://www.itu.int/rec/T-REC-T.83/en)) | Authoritative but not clearly vendorable |
| Kodak True Color Image Suite | 24 images, mostly 768×512 | No formal licence grant; widely redistributed on the belief it is unrestricted ([distribution page](https://r0k.us/graphics/kodak/)) | Avoid for a public MIT repo without legal review |
| PngSuite | PNG, not JPEG | Permissive (see §3.7) | PNG only |

We found no freely licensed, PngSuite-equivalent official JPEG corpus. libjpeg-turbo's handful of files is the practical starting point; add Aurora-generated fixtures encoded with an independent tool (baseline 4:2:0, baseline 4:4:4, progressive 4:2:0, progressive 4:4:4, grayscale, restart-enabled, truncated/negatives) and dedicate them to the repo. Do not rely on Kodak.

---

## 5. Aurora implications (analysis)

**This section is analysis, not spec fact.** It applies the findings above to Aurora's M2 scope and ADR-0001.

### 5.1 Minimum M2 subset

Target **glTF 2.0.1 core**, not 2.1. Parse JSON (RFC 8259) and GLB; support `asset`, `buffers`, `bufferViews`, `accessors`, `meshes`/`primitives`, `nodes`/`scenes`, `materials` with `baseColorFactor`/`baseColorTexture`, and `textures`/`images`/`samplers`. Support `mode` 4 (TRIANGLES) and index types 5121/5123/5125; honour `POSITION` `min`/`max`, 4-byte vertex alignment, `byteStride`, and sparse accessors. Implement `OPAQUE` and `MASK` alpha; `BLEND` can be deferred if assets using it are documented as unsupported. Implement the default material. Reject assets whose `extensionsRequired` contains an unsupported extension, and reject `asset.minVersion` above 2.0.

For images, the minimum useful pair is:

- **PNG:** colour types 0, 2, 3, 4, 6 at 8-bit, non-interlaced, filter types 0–4, zlib/DEFLATE, `PLTE` and `tRNS`. This covers BoxTextured and Duck (type 3), SimpleTexture (type 6), and grayscale/RGB assets. 16-bit and Adam7 can be rejected with a clear error; base-colour 16-bit is invalid glTF anyway.
- **JPEG:** baseline SOF0, 8-bit, 1 or 3 components, Huffman, 4:2:0/4:2:2/4:4:4, restart markers, JFIF APP0, YCbCr→RGB. Reject SOF1/2/3/5-7/9-11/13-15, 12-bit, 4-component, and 16-bit DQT.

Treat a failed texture as a **local** failure: bind an error-colour or placeholder and keep rendering the primitive, rather than failing the whole asset. glTF already allows a placeholder when `texture.source` is undefined ([§3.8.2](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#textures)); extending that policy to unsupported encodings is an application decision, but it makes DamagedHelmet's baseline albedo usable even if its progressive metallic-roughness texture is rejected.

### 5.2 Decoder approach options

| Option | Must implement | Must reject | Sample impact | Effort/risk |
|---|---|---|---|---|
| A. PNG truecolour/RGBA only | 8-bit type 2/6, filters, zlib | Palette PNG, grayscale, 16-bit, Adam7, all JPEG | Fails BoxTextured and Duck; loads SimpleTexture only | Low, but not useful enough |
| B. PNG all 8-bit colour types, non-interlaced | Types 0/2/3/4/6, `PLTE`, `tRNS`, filters, zlib | 16-bit, Adam7, all JPEG | Loads BoxTextured, Duck, SimpleTexture; Avocado/BoomBox if 8-bit/non-interlaced; fails all JPEG assets | Medium-low |
| C. B + baseline JPEG | B + SOF0 Huffman 8-bit, restart, YCbCr | SOF2 progressive, SOF1/3/9/10, 12-bit, 4-component, 16-bit DQT | Loads all small PNG assets and DamagedHelmet's baseline albedo; its progressive metallic-roughness texture fails | Medium |
| D. C + progressive JPEG | C + SOF2, spectral selection, successive approximation, EOBRUN | Arithmetic, 12-bit, 4-component | Loads DamagedHelmet fully; broad real-world coverage | Medium-high |
| E. OS decoders (WIC / system libs) | Platform-specific plumbing | Platform-dependent | Windows only with WIC; Linux needs libpng/libjpeg-turbo | Conflicts with ADR-0001's in-repo image-decoding line; not portable |

Option B is the smallest set that can honestly claim "loads the smallest Khronos textured models". Option C is the smallest set that matches the M2 phrase "PNG/JPEG textures" for the common baseline JPEG case. Option D is what a "loads real glTF scenes" claim eventually needs, because progressive JPEG is valid JFIF and appears in Khronos's own showcase asset. If M2 only needs base colour, C is defensible with a documented limitation; if the team wants DamagedHelmet to render correctly as a whole, D is the honest bar.

### 5.3 Rejection impact on real assets

| Asset | Encoding | PNG-only (B) | Baseline JPEG (C) | Progressive (D) |
|---|---|---|---|---|
| Triangle, SimpleSparseAccessor | No texture | Loads | Loads | Loads |
| SimpleTexture | PNG type 6 RGBA8 | Loads | Loads | Loads |
| BoxTextured | PNG type 3 indexed | Loads only if palette is implemented | Same | Same |
| Duck | PNG type 3 indexed | Loads only if palette is implemented | Same | Same |
| Avocado, BoomBox | PNG (multi-MB) | Loads if 8-bit/non-interlaced (memory cost) | Same | Same |
| DamagedHelmet | 4 baseline + 1 progressive JPEG | Fails all textures | Base colour loads; metallic-roughness progressive fails | Loads fully |
| Sponza | JPEG-dominated (restrictive licence) | Fails JPEG textures | Likely loads if baseline | Likely loads |

The two surprises that should drive the plan are: (1) **indexed PNG is mandatory** for the smallest textured Khronos assets, so a "PNG decoder" that only handles RGBA is not enough; and (2) **baseline JPEG is not the same as JFIF**, so a baseline-only decoder cannot claim full JPEG support for glTF.

### 5.4 Effort estimates

Order-of-magnitude estimates, grounded in the feature counts above, not measured:

| Component | Rough C++ lines | Main risk |
|---|---|---|
| JSON parser + glTF object model | 1.5k–2.5k | Number parsing, UTF-8, error reporting, unknown-property tolerance |
| GLB reader | 0.2k | Chunk alignment, length validation |
| PNG 8-bit all colour types, non-interlaced | 1k–1.5k | DEFLATE, palette, `tRNS`, filters |
| PNG 16-bit + Adam7 | +0.5k–1k | Interlace passes, 16-to-8 scaling |
| Baseline JPEG | 1.5k–2.5k | Huffman, IDCT accuracy, upsampling, YCbCr |
| Progressive JPEG | +0.8k–1.5k | Coefficient buffer, scan state, EOBRUN/refinement |
| Tests, fuzz/negative cases, test-asset tooling | 1k–2k | Error paths, limits |

The estimate supports a staged plan: B for the first M2 slice, C as the M2 bar, D as the follow-up that removes the largest real-asset gap. Implementing E (OS decoders) would move effort into platform plumbing and split behaviour across Windows and Linux, and it conflicts with ADR-0001's explicit statement that image decoding is written in this repository.

### 5.5 OS-provided decoders and ADR-0001

ADR-0001 allows "OS APIs and system libraries" but then explicitly places "image decoding, and glTF parsing" in the list of things "written in this repository" ([ADR-0001](../adr/0001-no-third-party-dependencies.md)). Windows WIC is an OS API (available since Vista; native JPEG/JFIF 1.02 and PNG 1.2 codecs with decoders) ([Microsoft WIC overview](https://learn.microsoft.com/en-us/windows/win32/wic/-wic-about-windows-imaging-codec)). Linux has no equivalent base-OS image decoder; libpng and libjpeg-turbo are separately packaged system libraries ([libpng](http://www.libpng.org/pub/png/libpng.html), [libjpeg-turbo](https://libjpeg-turbo.org/)).

So WIC sits at the boundary: it is an OS API, but using it for image decoding would contradict the ADR's explicit enumeration and would leave Linux without a matching path. This report does not re-litigate the ADR; it records that choosing WIC or system libjpeg/libpng is an ADR-level decision, not an implementation detail. Using glTF Validator, PngSuite, or libjpeg-turbo *test images* in CI is not the same question: they are development/test inputs, not code linked into Aurora.

### 5.6 Test assets and CI

- **Parser smoke:** Triangle (CC0, no texture) and SimpleSparseAccessor (CC BY 4.0, sparse) cover the smallest geometry paths.
- **Texture smoke:** SimpleTexture (CC0, RGBA8 PNG) and BoxTextured (CC BY 4.0 plus Cesium trademark, indexed PNG) cover the two PNG paths that matter. Duck is indexed too but its SCEA licence is awkward for a public MIT repo.
- **JPEG smoke:** generate Aurora-owned fixtures (baseline 4:2:0, baseline 4:4:4, progressive 4:2:0, progressive 4:4:4, grayscale, restart-enabled, arithmetic-negative) rather than vendoring DamagedHelmet (CC BY-NC) or Sponza (CryEngine). If a real Khronos JPEG asset is wanted, use it locally only.
- **Decoder conformance:** vendor a PngSuite subset (permissive) and libjpeg-turbo test images (IJG/BSD, notices preserved). Add the arithmetic `testimgari.jpg` as a negative test; add truncated/corrupt PNG/JPEG fixtures generated by Aurora.
- **glTF validation:** run the Khronos validator on every committed `.gltf`/`.glb` in CI (see §6), but do not treat it as a decoder test: it validates structure and metadata, not pixels.
- **Golden images:** render a known asset and compare a small region or hash; this is the only check that catches decoder colour/alpha errors. Keep the reference image small and the tolerance explicit.

### 5.7 Robustness checklist

Untrusted assets make every length and offset adversarial. At minimum: validate GLB chunk lengths/alignment and total file length; cap JSON size and nesting; bounds-check every bufferView/accessor and sparse index; use checked arithmetic for `byteOffset + stride * count`; cap decoded image dimensions and total pixels; cap zlib output to the expected filtered size; validate PNG chunk lengths, CRCs (as a warning or error), colour-type/bit-depth combinations, and palette indices; validate JPEG marker lengths, Huffman tables, component counts, and scan parameters; reject 4-component/12-bit JPEG; guard IDCT and upsampling buffers; reject path traversal in URIs or resolve them against a fixed asset root; cap `data:` URI size. PNG's own security section notes chunk lengths up to 2^31−1 and deflate overrun risks ([PNG §13.3](https://www.w3.org/TR/png-3/#13Security-considerations)); T.81's length-prefixed marker segments give the corresponding JPEG bounds ([T.81 B.1.1.4](https://www.itu.int/rec/T-REC-T.81/en)).

---

## 6. Khronos glTF Validator

**Canonical repository:** <https://github.com/KhronosGroup/glTF-Validator>, at commit `40a561d` (README at that commit: <https://github.com/KhronosGroup/glTF-Validator/blob/40a561dad1bfaee4f1adbcb3d0fb0718fdf6b200/README.md>). It is a Dart implementation with a CLI, an npm package (`gltf-validator`), a NuGet third-party package, and a browser drag-and-drop tool at <https://github.khronos.org/glTF-Validator>.

**What it checks** ([README](https://github.com/KhronosGroup/glTF-Validator/blob/40a561dad1bfaee4f1adbcb3d0fb0718fdf6b200/README.md)):

- JSON syntax and GLBv2 container correctness.
- Every property and type in the glTF JSON schemas, including implicit value limits; internal reference validity; data-URI encoding.
- Binary buffers: forbidden/incorrect accessor values (`NaN`, invalid quaternions, indecomposable matrices), `accessor.min`/`max`, sparse accessors, animation inputs/outputs.
- Images: non-power-of-two warnings, unsupported image features such as animations or custom colour spaces.
- Extensions: the current list includes `EXT_texture_webp`, many `KHR_materials_*`, `KHR_mesh_quantization`, `KHR_texture_transform`, `KHR_lights_punctual`, and others.

It does **not** render, compare pixels, or prove that Aurora's PNG/JPEG decoder is correct. It also predates published glTF 2.1, so treat 2.1-only constructs as out of scope until a validator release supports them.

**How to run it.** The CLI writes `<asset>.report.json`, prints a log to stderr, and returns a non-zero exit code if at least one error is found. Key options: `-o/--stdout` (report to stdout), `-r/--validate-resources` (validate embedded/referenced buffers and images; default on), `-a/--all` (print all issue messages; implies `-m`), `-m/--messages`, `-t/--write-timestamp`, `-p/--absolute-path`, `-c/--config`, `-h/--threads`. Directory input is validated recursively ([README usage](https://github.com/KhronosGroup/glTF-Validator/blob/40a561dad1bfaee4f1adbcb3d0fb0718fdf6b200/README.md)).

**CI.** Yes. Khronos's own sample-asset CI downloads the Linux release, extracts it, and runs `./gltf_validator -r -a ./Models/`, then uploads the `*.report.json` files; the job fails on validator errors ([glTF-Sample-Assets `ci.yml`](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/main/.github/workflows/ci.yml)). The latest release at the time of writing is `2.0.0-dev.3.10` (2024-10-22), with `linux64`, `macos64`, `win64`, and `web` assets ([releases](https://github.com/KhronosGroup/glTF-Validator/releases)). Aurora can add a CI step that downloads the matching asset and runs it over `assets/` or a test-asset directory; this is a development tool, not a linked dependency, so it does not change ADR-0001's linkage position.

---

## 7. Uncertainties

- **glTF 2.1 timing.** Khronos announced *plans* on 2026-06-11 and says the spec "will be developed"; no 2.1 HTML/PDF existed at the registry on 2026-11-28. The publication date and final core changes are unknown. The blog promises backward compatibility, but that cannot be verified against a published 2.1 text yet.
- **PNG edition vs ISO.** glTF 2.0.1 references ISO/IEC 15948, which corresponds to PNG Second Edition (2003), while the current W3C edition is the 2025 third edition that includes APNG and HDR chunks. It is not stated whether a future glTF revision will reference the third edition; for 2.0.1, treating APNG/HDR chunks as ignorable ancillary data is the safe reading.
- **JPEG edition mapping.** The ITU T.871 PDF is headed ISO/IEC 10918-5:2012(E) and approved 2011-05-14; glTF links the ISO catalogue entry (standard 54989). The exact ISO publication year/edition was not independently verified because the ISO site blocks automated fetches.
- **"MUST support PNG/JPEG".** The core spec's `image.mimeType` enum admits only those two formats, and both are normative references, but no sentence explicitly says a client MUST implement both decoders. The practical requirement is inferred; a strict reading could allow a client that rejects all textured assets, which is obviously not the intent.
- **WIC capabilities.** Microsoft's overview confirms WIC exists since Vista and ships JPEG (JFIF 1.02) and PNG (PNG 1.2) decoders, but it does not document progressive JPEG, 16-bit PNG, Adam7, or colour-management behaviour in that page. Do not assume WIC covers every case without testing.
- **Sample-asset licences.** Licences were read at commit `e124e8d`; they can change. DamagedHelmet's CC BY-NC component and Sponza's CryEngine licence make them unsuitable for an MIT public repo regardless of technical fit. BoxTextured's Cesium logo is a trademark separate from its CC BY 4.0 copyright licence.
- **JPEG test corpus.** We found no freely licensed PngSuite-equivalent JPEG suite. ITU T.83's data is paid and its redistribution terms are unclear; Kodak's suite has no formal grant. The practical path is libjpeg-turbo's small set plus Aurora-generated fixtures.
- **Validator coverage.** The validator is at `2.0.0-dev.3.10` (a development version) and validates structure/metadata, not decoded pixels. It will not catch a PNG filter bug, an IDCT error, or a colour-space mistake.
- **Effort figures.** The line-count ranges in §3.6, §4.7, and §5.4 are order-of-magnitude estimates derived from the feature matrix, not measurements from a prototype.
