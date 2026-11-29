# Generated fixtures

The real-window acceptance checks render `solid.glb`, `lit-shadow.glb`, and
`ibl.glb`, the headless decoder tests read `ibl-sky.hdr`, and the real-window
engine tests pair `ibl-occlusion.glb` with `ibl-sky.hdr`. All are generated
data covered by the repository's MIT licence and contain no third-party
content. See [`../ATTRIBUTION.md`](../ATTRIBUTION.md).

## solid.glb

`solid.glb` is a small, deterministic GLB used by the real-window lifecycle
checks:

- one mesh with a 2×2 quad in the XY plane at `z = 0`,
- two counter-clockwise triangles with u16 indices,
- one material with linear `baseColorFactor` `[1, 0, 0, 1]`, no texture,
- no camera, so the loader synthesizes the three-quarter framing camera.

The synthesized key light shades it, so the centre of the presented scene is
red-dominant. Both an sRGB and a linear swapchain present that same colour,
which is why the Windows and X11 acceptance drivers assert red dominance rather
than an exact value.

## lit-shadow.glb

`lit-shadow.glb` exercises the shadow path:

- a red 16×16 floor quad in the XZ plane at `y = 0`,
- a red 2×2 quad raised to `y = 2` that casts the shadow,
- an authored perspective camera at `(0, 3, 6)` looking at the origin with a
  45° vertical field of view,
- no lights, so the loader's synthesized key light lights the floor.

The camera sits on the floor's centre line, which puts the lit floor across the
lower client area and the occluder's shadow in a band above the centre. The
acceptance drivers sample these client-relative fractions:

- lit floor: `x = 0.50`, `y = 0.65`, `0.75`, and `0.85`;
- shadow: `x = 0.48`–`0.52`, `y = 0.42`–`0.45`;
- the occluder itself sits higher, clear of both.

A lit sample must be red-dominant, and every shadow sample must be at least 40
(of 255) darker in red than the lit samples.

Regenerate the fixture with the committed script:

```sh
python assets/fixtures/generate_lit_shadow.py
```

The script uses only the Python standard library and is deterministic: the
same script produces the same bytes.

## ibl-occlusion.glb

`ibl-occlusion.glb` isolates the indirect-lighting terms for the real-window
IBL tests:

- one grey 2×2 quad in the XY plane at `z = 0`, UV-mapped 0..1,
- an authored perspective camera at `(0, 0, 5)` looking at the origin with a
  45° vertical field of view,
- one material with `baseColorFactor` `[0.8, 0.8, 0.8, 1]`, metallic 0,
  roughness 1, and occlusion strength 1,
- a 4×1 grayscale occlusion texture whose left half is black and right half is
  white, so the quad's left half receives no indirect light and its right half
  receives all of it,
- no lights, so the loader's synthesized key light lights both halves equally.

At 320×240 the quad spans client-relative x 0.32–0.68 and y 0.26–0.74; the
window tests sample `(0.43, 0.5)` for the occluded half and `(0.57, 0.5)` for
the unoccluded half. Without an Environment the two samples match; with one,
the unoccluded half is brighter.

Regenerate the fixture with the committed script:

```sh
python assets/fixtures/generate_ibl_occlusion.py
```

The script uses only the Python standard library and a stored-DEFLATE PNG
stream, so the same script produces the same bytes on every platform.

## ibl.glb

`ibl.glb` drives the real-window image-based-lighting acceptance checks:

- a 40×40 grey floor quad in the XZ plane at `y = 0` with
  `baseColorFactor` `[0.15, 0.15, 0.15, 1]`, metallic 0, and roughness 0.9,
- three unit spheres floating with their centres at `(-2.8, 2, 0)`,
  `(0, 2, 0)`, and `(2.8, 2, 0)`:
  - chrome: `[0.95, 0.95, 0.95, 1]`, metallic 1, roughness 0.1,
  - rough metal: `[0.3, 0.3, 0.3, 1]`, metallic 1, roughness 0.95,
  - red dielectric: `[0.62, 0.04, 0.04, 1]`, metallic 0, roughness 0.28,
- an authored perspective camera at `(0, 2.6, 7.6)` looking at `(0, 1, 0)`
  with a 45° vertical field of view, pitched down by about 12°,
- no lights, so the loader's synthesized key light supplies direct light and
  shadows; pairing the fixture with `ibl-sky.hdr` supplies image-based light.

The spheres float two units above the floor so the key light's shadows land
on the floor below and behind them, clear of their silhouettes. At the 3:2
client area the checks resize to, the sphere centres project near
`x = 0.20`, `0.50`, and `0.80` at `y = 0.33`, the top corners show sky, and
the lower half is lit floor. The checks run the Viewer twice, once with
`--environment none` and once with the Environment, at a user scene's neutral
exposure and Environment intensity of 1.

Client-relative samples:

- skybox corner: `x = 0.05`, `y = 0.05`;
- floor: `x = 0.50`, `y = 0.82` — the lit floor compared across runs;
- shadow: `x = 0.68` to `0.74` and `y = 0.54` to `0.58` in 0.02 steps (12
  samples) — the red dielectric sphere's shadow;
- chrome: `x = 0.16` to `0.25` in 0.015 steps and `y = 0.255` to `0.33` in
  0.015 steps (42 samples) around the sun's reflection;
- rough metal: `x = 0.44` to `0.56` and `y = 0.24` to `0.34` in 0.02 steps
  (42 samples) around the same reflection.

Thresholds on 8-bit client-area channels, mirrored in both platform drivers:

- blue-dominant: blue ≥ 160 and blue − red ≥ 80, which the clear colour
  `(59, 77, 117)` fails and the sky passes;
- floor brightness: the Environment run's floor sum of channels exceeds the
  direct-light run's by at least 60;
- shadow: every shadow sample's red is at least 40 below the same run's lit
  floor red;
- spheres: the chrome grid's brightest red exceeds the rough metal grid's by
  at least 40.

Regenerate the fixture with the committed script:

```sh
python assets/fixtures/generate_ibl.py
```

The script uses only the Python standard library and is deterministic: the
same script produces the same bytes.

## ibl-sky.hdr

`ibl-sky.hdr` is a Radiance RGBE equirectangular sky read by the headless HDR
decoder tests, the real-window engine tests, and the `ibl.glb` acceptance
Environment:

- 64×32 pixels in the standard `-Y 32 +X 64` layout with new-style RLE
  scanlines,
- a blue gradient upper hemisphere, deep blue at the zenith and lighter at the
  horizon,
- dark neutral ground below the equator,
- a warm bright lobe centred on the authored direction: azimuth 0° (+Z),
  30° above the horizon, at image column `u = 0.5` and row `v = 1/3`.

The engine's equirectangular convention maps `u` to longitude -180°..+180°
with +Z at the image centre and +X at `u = 0.75`, and `v` to latitude
+90°..-90° from the top row down.

Regenerate the fixture with the committed script:

```sh
python assets/fixtures/generate_ibl_sky.py
```

The script uses only the Python standard library and IEEE arithmetic (plus
`frexp` and `sqrt`), so the same bytes come out on every platform.
