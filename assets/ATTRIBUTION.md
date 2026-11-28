# Asset attribution

Every committed asset keeps its upstream licence file next to it. Assets are
data consumed at runtime; none of them is code linked into Aurora, so they do
not affect [ADR-0001](../docs/adr/0001-no-third-party-dependencies.md).

## Khronos glTF Sample Assets

The following files are unmodified copies from the
[Khronos glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets)
repository at commit `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`:

| Asset | Files | Licence |
|---|---|---|
| Triangle | `Triangle/glTF/Triangle.gltf`, `Triangle/glTF/Triangle.bin` | CC0 1.0 — see `Triangle/LICENSE.md` |
| SimpleTexture | `SimpleTexture/glTF/SimpleTexture.gltf`, `.bin`, `testTexture.png` | CC0 1.0 — see `SimpleTexture/LICENSE.md` |
| BoxTextured | `BoxTextured/glTF-Binary/BoxTextured.glb` | CC BY 4.0 — see `BoxTextured/LICENSE.md` |
| SimpleSparseAccessor | `SimpleSparseAccessor/glTF/SimpleSparseAccessor.gltf`, `.bin` | CC BY 4.0 — see `SimpleSparseAccessor/LICENSE.md` |

BoxTextured additionally carries the Cesium logo and trademark notice. Its
licence file (`BoxTextured/LICENSE.md`) is the authoritative statement, and
the notice text is kept at
`BoxTextured/LicenseRef-LegalMark-Cesium.txt`. Keep both with the asset when
redistributing; the model licence does not grant any right to use the Cesium
mark outside this content.

## Generated fixtures

`fixtures/solid.glb` is generated for Aurora's acceptance drivers. It contains
a single unlit red quad and no third-party content, and is covered by the
repository's MIT licence. See `fixtures/README.md` for its structure.

## Test fixtures

Decoder fixtures live under `tests/fixtures/`. Their provenance and licences
are recorded in `tests/fixtures/ATTRIBUTION.md`.

## Decoder test data

PngSuite images (`tests/fixtures/pngsuite/`) are © Willem van Schaik and
redistributed under the permission notice in `PngSuite.LICENSE`. The
libjpeg-turbo test images (`tests/fixtures/jpeg/testorig.jpg`,
`testimgint.jpg`, `testimgari.jpg`) are covered by `tests/fixtures/jpeg/
LICENSE.txt`. The remaining JPEG fixtures were generated for Aurora with
Pillow and are covered by the repository's MIT licence.
