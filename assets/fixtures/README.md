# Generated acceptance fixtures

The real-window acceptance checks render the fixtures in this directory. Both
are generated data covered by the repository's MIT licence and contain no
third-party content. See [`../ATTRIBUTION.md`](../ATTRIBUTION.md).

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
