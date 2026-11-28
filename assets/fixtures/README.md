# Generated acceptance fixture

`solid.glb` is a small, deterministic GLB used by the real-window acceptance
checks:

- one mesh with a 2×2 quad in the XY plane at `z = 0`,
- two counter-clockwise triangles with u16 indices,
- one material with linear `baseColorFactor` `[1, 0, 0, 1]`, no texture,
- no camera, so the loader synthesizes the three-quarter framing camera.

The unlit pipeline renders the centre of the window as sRGB `RGB(255, 0, 0)`.
Both an sRGB and a linear swapchain present that same value, which is why the
Windows and X11 acceptance drivers can assert the centre pixel without
knowing the surface encoding.

The fixture is generated data, covered by the repository's MIT licence. See
[`../ATTRIBUTION.md`](../ATTRIBUTION.md).
