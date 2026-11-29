# Aurora

Aurora is a real-time Vulkan 1.3 rendering engine in C++20, shipped as a library with a thin reference Viewer, that loads glTF 2.0 assets and shades them with metallic-roughness PBR, image-based lighting, and cascaded shadows under HDR tone mapping.

![Aurora rendering the bundled IBL Showcase](docs/images/showcase.png)

## Features

- **Vulkan 1.3 renderer** on Windows and Linux/X11 (including WSLg), with no third-party libraries — only the OS, the Vulkan loader, and the toolchain ([ADR-0001](docs/adr/0001-no-third-party-dependencies.md)).
- **glTF 2.0.1 import** from GLB or `.gltf` with sidecar resources or base64 data URIs: node hierarchies, sparse accessors, metallic-roughness materials and their textures, alpha masking, and cameras.
- **Hand-written decoders** for PNG, baseline JPEG, and Radiance HDR, so textures and Environments need no image library.
- **Metallic-roughness PBR** under directional lights with cascaded shadow maps and a synthesized key light.
- **Image-based lighting** from runtime-prefiltered Radiance `.hdr` Environments: Skybox, irradiance, and prefiltered specular maps with the split-sum approximation, with material occlusion scaling the indirect light.
- **HDR pipeline** that renders into a 16-bit float target through 4x MSAA by default, adds thresholded bloom from a half-resolution mip chain, and resolves through exposure and ACES tone mapping, with a per-pass GPU timing snapshot.
- **Reference Viewer** that renders and auto-orbits the bundled IBL Showcase by default, accepts a scene path, `--environment`, `--msaa`, `--orbit`, and `--no-orbit`, logs the device and GPU timing, handles resize and minimize, and reports `--version`.
- **Tested and checked**: headless unit and acceptance tests, opt-in real-window tests, warnings-as-errors, clang-format 19.1.5, and a pinned glTF Validator over every committed asset; CI runs the headless suite on Windows and Linux.

## Quick start

Prerequisites — Visual Studio 2022 with the C++ workload, CMake 3.25+, Ninja, and the LunarG Vulkan SDK 1.3+ on Windows; GCC 13+, CMake, Ninja, X11 headers, the Vulkan loader, and `glslc` on Linux — are detailed under [Prerequisites](#prerequisites).

From an MSVC developer command prompt on Windows:

```sh
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
./build/windows-msvc-debug/aurora-viewer.exe
```

On Linux/X11:

```sh
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
./build/linux-gcc-debug/aurora-viewer
```

Run the Viewer from the repository root so the bundled Showcase and Environment resolve. [Build and test](#build-and-test), [Run the Viewer](#run-the-viewer), and [Run the smoke check](#run-the-smoke-check) cover the presets, flags, and opt-in real-window checks. The [handbook](docs/guide/getting-started.md) is the guided path from a fresh checkout to a rendered frame.

## Documentation

- [Handbook](docs/guide/getting-started.md): getting started, the public API, architecture, asset support, and status
- [Changelog](CHANGELOG.md): released changes, starting at v1.0.0
- [Roadmap](docs/roadmap.md) and [milestone briefs](docs/milestones/)
- [Architecture decision records](docs/adr/)
- [Glossary](GLOSSARY.md) of the project's vocabulary
- [Research notes](docs/research/) behind the importer and decoders
- [Asset attribution](assets/ATTRIBUTION.md) for committed samples and fixtures

## Technology

The engine creates a Vulkan 1.3 instance, a presentation surface from the host's native window handle, a logical device with one graphics/present queue, and a FIFO swapchain with an SRGB format when one is available. It owns a retained scene of nodes, meshes, materials, textures, lights, and cameras, and shades glTF 2.0.1 assets with the core metallic-roughness PBR model under directional lights and image-based light from HDR environments, with a depth buffer and hand-written PNG, baseline JPEG, and Radiance HDR decoders. On Windows and Linux/X11 (including WSLg) the Viewer loads the bundled IBL Showcase and CC0 Environment by default, renders it in a window titled with Aurora and the selected device, reports resizes, pauses while minimized, and exits cleanly on close.

Aurora targets Windows and Linux (X11) with Vulkan and links no third-party libraries ([ADR-0001](docs/adr/0001-no-third-party-dependencies.md)). Committed sample assets and test fixtures are attributed in [assets/ATTRIBUTION.md](assets/ATTRIBUTION.md) and [tests/fixtures/ATTRIBUTION.md](tests/fixtures/ATTRIBUTION.md).

## Prerequisites

### Windows

- Windows 10 or 11, x64.
- Visual Studio 2022 with the **Desktop development with C++** workload (MSVC 14.4x).
- CMake 3.25 or newer.
- Ninja 1.11 or newer (bundled with Visual Studio, CMake, or installed separately).
- An MSVC developer environment: the presets compile with `cl`, so run the commands below from the **x64 Native Tools Command Prompt for VS 2022**, or call
  `VC\Auxiliary\Build\vcvars64.bat` first.
- The [LunarG Vulkan SDK](https://vulkan.lunarg.com/) 1.3 or newer, with `VULKAN_SDK` set to its install directory. CMake uses it to find the Vulkan headers and the loader import library, and `glslc` from its `Bin` directory compiles the scene shaders at build time. Debug builds enable the Khronos validation layer when the SDK provides it.

### Linux

Tested on Ubuntu 24.04 with GCC 13.

- A C++20 compiler (GCC 13 or newer).
- CMake 3.25 or newer.
- Ninja.
- X11 development headers and library.
- Vulkan development headers and loader. The Khronos validation layer is optional but recommended for debug runs.
- `glslc` (the shader compiler from shaderc) to compile the scene shaders at build time.

```sh
sudo apt install build-essential cmake ninja-build libx11-dev libvulkan-dev vulkan-validationlayers glslc
```

The window helper and the Vulkan surface use X11 (Xlib), so the X11 development headers are required. On Windows the Vulkan SDK bundles `glslc`; on Linux it comes from the `glslc` package or a shaderc build. Shader compilation happens at build time and the resulting SPIR-V is embedded in the library, so no shader files are read at runtime.

## Build and test

Each preset selects the platform, compiler, and configuration. Build trees live under `build/<preset>/`.

List the presets available on your host:

```sh
cmake --list-presets
```

### Windows (MSVC)

From an MSVC developer command prompt:

```sh
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

For release, substitute `windows-msvc-release` in all three commands.

### Linux (GCC)

```sh
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

For release, substitute `linux-gcc-release` in all three commands.

### Run the Viewer

Run the Viewer from the repository root so its bundled assets resolve:

```sh
./build/windows-msvc-debug/aurora-viewer.exe   # Windows
./build/linux-gcc-debug/aurora-viewer           # Linux
```

With no arguments the Viewer loads `assets/showcase/ibl-showcase.glb` lit by the CC0 Poly Haven Environment `assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr` — a 2k equirectangular Radiance HDR of a partly cloudy midday sky (provenance and licence in [assets/ATTRIBUTION.md](assets/ATTRIBUTION.md)). The Showcase is a floor with chrome, gold, rough-metal, and red dielectric spheres; its authored camera also places Aurora's synthesized key light, so the shadowed directional light arrives from the Environment's sun. The Viewer applies the tuned exposure, Environment intensity, rotation, and bloom intensity that make up the Showcase's look.

Pass a positional path to inspect your own asset:

```sh
./build/windows-msvc-debug/aurora-viewer.exe path/to/scene.glb     # Windows
./build/linux-gcc-debug/aurora-viewer path/to/scene.gltf           # Linux
```

Pass `--environment <path>` to light a scene with another Radiance `.hdr` Environment, or `--environment none` to render without image-based lighting and without a Skybox:

```sh
./build/windows-msvc-debug/aurora-viewer.exe --environment path/to/sky.hdr
./build/windows-msvc-debug/aurora-viewer.exe path/to/scene.glb --environment none
```

Pass `--msaa N`, with N one of 1, 2, 4, or 8, to choose the scene path's sample count; the default is 4 and the engine clamps the request to what the device supports. `--msaa 1` disables multisampling and renders exactly as the pre-MSAA path did.

With no scene path the bundled Showcase orbits by default: one revolution per minute about +Y through the point its authored camera looks at, preserving the authored elevation and distance. A supplied scene stays static unless `--orbit` is given; `--no-orbit` disables the motion. The two flags are mutually exclusive ([ADR-0013](docs/adr/0013-viewer-auto-orbit.md)).

A user-supplied scene or Environment gets neutral Scene settings — exposure 1, Environment intensity 1, rotation 0. Only the bundled Showcase paired with the bundled Environment uses the tuned values.

On Windows the Viewer opens a window titled with the Aurora version and the selected device, for example `Aurora 1.0.0 - NVIDIA GeForce GTX 1060 3GB`, logs the device, scene, and Environment, and renders the scene continuously with FIFO (vsync) presentation. It logs the engine's GPU timing snapshot — total frame and per-pass milliseconds averaged over the last 60 frames — every five seconds. Resize it freely — resizes are logged to stdout and the swapchain is recreated — minimize it to pause rendering, restore it to resume, and close it to exit with status 0. A load or render failure logs the engine's descriptive error and exits non-zero.

On Linux/X11 (including WSLg) the Viewer does the same through the Vulkan driver behind the display, including lavapipe on WSL. It needs a reachable X display; without one the Viewer reports that the display could not be opened and exits non-zero.

Pass `--version` to print the Aurora version and exit with status 0 without opening a window:

```sh
./build/windows-msvc-debug/aurora-viewer.exe --version   # Windows
./build/linux-gcc-debug/aurora-viewer --version           # Linux
```

Warnings in Aurora's own code are build errors by default. For local experimentation you can relax that with
`-DAURORA_WARNINGS_AS_ERRORS=OFF` on the configure step; CI keeps it on.

### Run the smoke check

`aurora-smoke` is the non-interactive acceptance check for the real Vulkan path. Run it from the repository root. It opens a visible window, initializes the engine, loads the generated solid-colour fixture `assets/fixtures/solid.glb`, renders a fixed number of frames, drives a burst of alternating client sizes (including one larger than the initial size) and renders after each, reports the zero size a minimized window has and renders (which must pause and return `Ok`), restores the size and renders again, shuts down, then initializes, loads the scene again, renders one frame, and shuts down a second time. It exits 0 only when every step succeeds and logs the failing step otherwise:

```sh
./build/windows-msvc-debug/aurora-smoke.exe   # Windows
./build/linux-gcc-debug/aurora-smoke           # Linux/X11, including WSLg
```

Debug builds enable the Khronos validation layer when it is installed. To make validation output fail the run, execute the same executable through the opt-in CTest test, which checks both output streams:

```sh
cmake --preset windows-msvc-debug -DAURORA_WINDOW_TESTS=ON
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug -R smoke_run
```

On Linux, substitute `linux-gcc-debug`; the WSL wrapper sets the display and layer path. This stays local: CI leaves `AURORA_WINDOW_TESTS` off, builds the executable, and does not run it.

## Performance

The public-demo bar is 1920×1080 at 60 fps on GTX 1060-class hardware. On 2026-11-29 the bundled Showcase, rendered by the `windows-msvc-release` preset on an NVIDIA GeForce GTX 1060 3GB with driver 582.78 (Vulkan 1.4.312), averaged **1.69 ms** of GPU time over the last 60 frames at a 1920×1080 client area with its tuned Bloom intensity and the default 4x MSAA: `shadow` 0.31 ms, `skybox` 0.17 ms, `opaque` 0.82 ms, `resolve` 0.10 ms, `bloom` 0.20 ms, and `tonemap` 0.08 ms. A repeated run measured 1.68–1.82 ms total; both sit far below the 16.6 ms frame budget. The [M5 milestone brief](docs/milestones/M5-launch-and-v1.md#performance-record) records the v1.0 measurement, and the earlier M4 run without MSAA or Bloom recorded 1.50 ms (repeated 1.59–1.62 ms) in the [M4 brief](docs/milestones/M4-ibl-tone-mapping.md). The Viewer logs the same `gpu_timing()` snapshot every five seconds.

## Failure behaviour

Aurora fails well but does not recover. Device loss, out-of-memory, surface loss, swapchain recreation failure, and other Vulkan failures during a frame return `EngineStatus::VulkanError` with the failing call and `VkResult` in the error string; the Viewer logs that message and exits non-zero. A failed frame stops rendering: every later frame returns that same failure until `shutdown` and `initialize`, even while the window is minimized, because a failed submit can leave fences and semaphores that would hang a retry. Aurora does not recreate a lost device or surface; hosts that need to continue restart the engine. Device-lost recovery is deliberately out of scope ([ADR-0014](docs/adr/0014-fail-well-without-device-lost-recovery.md)).

`initialize` rejects a Vulkan loader older than 1.3 and a device without the required Vulkan 1.3 features with a descriptive error before any frame renders. The loader itself is a runtime dependency: on Windows the engine delay-loads `vulkan-1.dll`, so a missing loader returns a descriptive `VulkanError` from `initialize`, while on Linux the operating system reports the missing `libvulkan` before `main`. Either way the process exits non-zero without rendering. Debug builds enable the Khronos validation layer when it is available, and the shipped paths run validation-clean.

## API stability

Aurora's public headers — [`engine.hpp`](engine/include/aurora/engine.hpp), [`scene.hpp`](engine/include/aurora/scene.hpp), [`window.hpp`](engine/include/aurora/window.hpp), [`math.hpp`](engine/include/aurora/math.hpp), [`log.hpp`](engine/include/aurora/log.hpp), and the generated `version.hpp` — are the API contract. From v1.0.0 they follow semantic versioning for source compatibility: a 1.x release may add API and deprecate API, but code that compiled against an earlier 1.x release keeps compiling; removing or changing public API requires 2.0. There is deliberately no ABI promise: a binary built against one Aurora version or compiler is not guaranteed to link against another, so rebuild against the version you use. Internal headers, the renderer's GPU layout, and the reference Viewer are not part of the API. [ADR-0012](docs/adr/0012-source-compatibility-at-v1-0.md) records the decision and the rejected alternatives, and the [status page](docs/guide/status.md#api-stability) states the policy alongside the tested platforms.

## Scenes and assets

The public scene API lives in [`engine/include/aurora/scene.hpp`](engine/include/aurora/scene.hpp). `SceneHandle`, `NodeHandle`, `MeshHandle`, and `EnvironmentHandle` are opaque 64-bit values; default-constructed handles are invalid, scene IDs are never reused, and a handle becomes invalid when its scene is destroyed or the engine shuts down; an Environment handle also becomes invalid when its Environment is replaced or cleared. `Engine` creates and destroys scenes, creates nodes at the root or under a parent, assigns a node's local `Transform` (T * R * S), reads and writes a node's world transform (`node_world_transform` and `set_node_world_transform`, the latter recomputing the local transform from the parent chain), attaches an imported mesh, enumerates the scene's meshes, reports the active camera node, and renders the scene with `render_scene`, which draws into a swapchain-sized 16-bit float HDR target and resolves it to the swapchain through ACES tone mapping. `set_scene_exposure` sets the Scene's exposure — a positive linear scale applied before tone mapping, defaulting to 1.0. `load_environment` loads a Radiance `.hdr` Environment, preparing its split-sum image-based-lighting maps on the GPU before returning; `clear_scene_environment` detaches it, and `environment` reports the attached one. A Scene with an Environment draws it as a skybox behind the geometry, scaled by the Environment intensity and rotated about +Y, and samples its Irradiance map and Prefiltered environment map for indirect diffuse and specular light under the same settings; the material occlusion channel scales only that indirect light. A Scene without an Environment keeps the clear colour and contributes no indirect light. A second load replaces the Environment and makes the previous handle stale, a failed load leaves the previous Environment attached, and exposure, environment intensity, and environment rotation persist across replacement. `set_scene_environment_intensity` sets the Environment scale (default 1.0) and `set_scene_environment_rotation` sets its rotation about +Y in radians (default 0). `DirectionalLight` is a node component with linear RGB colour, lux intensity, and a shadow flag; `set_node_light`, `clear_node_light`, and `lights` manage it, and at most eight lights and the first shadow-casting light are used by a view. Scene creation, node creation, transforms, mesh attachment, light mutation, exposure, environment intensity, and environment rotation are CPU-side and legal before `initialize`; `load_scene`, `load_environment`, and `render_scene` require an initialized engine. `render_frame` remains the clear-only path and writes the swapchain directly. `set_scene_bloom_intensity` sets the Scene's bloom scale — finite, non-negative, default 0 so user scenes render unchanged — and is legal before `initialize`; the bundled Showcase tunes it, and tone mapping adds the thresholded, half-resolution bloom chain before exposure and the ACES curve. `set_msaa_samples` chooses the scene path's sample count — 1, 2, 4, or 8, default 4, clamped to the highest count the device supports for the colour and depth targets — and `msaa_samples` reports the active count. The setting is legal before `initialize`; while initialized a change recreates the multisampled colour and depth targets, the single-sample HDR image, and the affected pipelines before the next frame. The Skybox and opaque passes render into the multisampled image and a `resolve` pass produces the HDR image tone mapping consumes; at one sample the scene renders directly into the HDR image and no resolve runs.

The importer accepts glTF 2.0.1 as GLB or `.gltf` with sidecar resources or base64 data URIs. It supports the default scene, node TRS and decomposable matrices, indexed and non-indexed triangles with u8/u16/u32 indices, sparse accessors, POSITION, NORMAL, TANGENT, TEXCOORD_0/1, COLOR_0, the core metallic-roughness material (base-colour, metallic-roughness, normal, occlusion, and emissive factors and textures with per-texture UV sets and colour spaces), OPAQUE/MASK alpha, double-sided materials, sampler wrap/filter modes, and perspective or orthographic cameras. When an asset has no camera the loader synthesizes one framed to the scene bounds, and when it defines no lights the loader appends a key light above and in front of the active camera. Unknown properties and unused extensions are ignored; an `extensionsRequired` entry is rejected. Network, absolute, and authority URIs are rejected, as are paths that escape the asset directory.

PNG textures support 8-bit colour types 0/2/3/4/6, non-interlaced scanlines, filter types 0-4, PLTE/tRNS, multiple IDAT chunks, and zlib/DEFLATE with CRC and Adler-32 checks. Baseline JPEG textures support SOF0, Huffman coding, 8-bit precision, one or three components, 4:2:0/4:2:2/4:4:4 sampling, restart markers, and YCbCr-to-RGB. 16-bit and Adam7 PNG, progressive/arithmetic/12-bit/four-component JPEG, BLEND alpha, and animations/skins/morph targets are out of M2 and are rejected or ignored with a descriptive warning. A texture that cannot be loaded or decoded drops the material channel that references it instead of failing the asset; structural failures and filesystem failures are reported as `AssetError` and `IoError` respectively.

## Repository layout

```
engine/include/aurora/   public headers — the product's API
engine/src/              engine implementation
engine/shaders/          GLSL compiled to embedded SPIR-V at build time
platform/win32/          Win32 window backend
platform/x11/            X11 window backend
viewer/                  reference application
smoke/                   non-interactive acceptance executable
assets/                  committed glTF samples, showcase, Environment, attribution
tests/                   unit tests, decoder fixtures, acceptance drivers
scripts/                 agent build, format, and worktree helpers
cmake/                   CMake helper scripts (SPIR-V embedding)
CMakePresets.json        configure, build, and test presets
docs/                    ADRs, roadmap, milestone briefs, research notes, images
docs/guide/              handbook: getting started, API, architecture, assets, status
```

## Math conventions

Aurora's hand-written math library lives in [`engine/include/aurora/math.hpp`](engine/include/aurora/math.hpp): `Vec2`, `Vec3`, `Vec4`, `Mat4`, `Quat`, `Transform`, plus `look_at`, `perspective`, and `orthographic`.

- Scalars are 32-bit floats and angles are radians.
- The coordinate system is right-handed and Y-up; cameras look down their local -Z axis.
- Vectors are column vectors and matrices are column-major, so element (row, column) is `m[column][row]`.
- `A * B` applies B first, and transform composition follows parent * child.
- A `Transform` is T * R * S, so scale is applied first, then rotation, then translation.
- Transform composition is exact for translation and rotation and for a uniform parent scale. A non-uniform parent scale with a rotated child cannot be represented by T * R * S, so `Transform::operator*` approximates matrix multiplication in that case.
- Projections map view-space depth to clip-space [0, 1] for Vulkan. +Y stays up in clip space, so the renderer uses a negative viewport height to match Vulkan's Y-down clip space.

## Tests

Tests use a hand-written harness in [`tests/harness.hpp`](tests/harness.hpp) — registration via `AURORA_TEST`, assertions via `CHECK`, `CHECK_EQ`, `CHECK_STR_EQ`, and `CHECK_NEAR` — with no third-party test framework. The math tests add tolerance comparisons for vectors, matrices, and quaternions in [`tests/math_test_utils.hpp`](tests/math_test_utils.hpp). `ctest` runs the unit-test executable; inside it, every registered test runs and a non-zero exit status reports failure.

The engine facade's lifecycle contract — statuses and descriptive errors, invalid input, frame and resize before initialization, and idempotent shutdown — is tested headlessly, without a GPU; the zero-size minimize contract is covered by the real-window tests, and `aurora-smoke` drives a resize burst plus a zero-size minimize/restore against the real Vulkan path. The internal asset importer is tested directly through its own seam: the JSON parser, GLB container, glTF object model, accessor/sparse validation, PNG, JPEG, and Radiance HDR decoders, loader policy, and warning/degradation behaviour all run headlessly against committed fixture bytes. The public scene API is tested through `Engine`: handle validity and staleness, scene and node creation and destruction, foreign handles, pre-initialization use, asset loading through a headless engine, and shutdown invalidation. The Environment API is tested through the same seam: loading, replacing, and clearing an Environment, foreign and stale handles, shutdown invalidation, and intensity and rotation persistence; real-window tests load, replace, and clear an Environment validation-clean, verify indirect light brightens a scene, and check that occlusion scales only the indirect terms. GPU timing is tested headlessly through its rolling-average accumulator — the 60-frame smoothing window, pass-name ordering, and unavailable path — and the real-window tests assert the snapshot becomes available after rendering with the stable `clear`, `shadow`, `skybox`, `opaque`, `resolve`, `bloom`, and `tonemap` pass names. A real-window test renders a bright fixture with and without bloom and asserts the glow materially raises the presented red energy. A compile-time check ([`tests/public_headers_test.cpp`](tests/public_headers_test.cpp)) includes only Aurora's public headers and fails the build if Vulkan or platform headers leak into them.

Real-window tests are opt-in because they need a desktop and CI has none:

```sh
cmake --preset windows-msvc-debug -DAURORA_WINDOW_TESTS=ON
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

On Linux, substitute `linux-gcc-debug` in all three commands; the tests need an X display such as WSLg. On Windows they create Win32 windows, resize them through `SetWindowPos`, verify the resize callback (including the zero size a minimized window reports), and close them with `WM_CLOSE`; they also initialize the real engine against those windows, check a device was selected, render frames, recreate the swapchain by resizing twice, exercise out-of-date recovery by resizing once without notifying the engine, minimize and restore, shut down twice, re-initialize after shutdown, and repeat open/resize/close cycles. They also load and render BoxTextured through the real Vulkan pipeline, including a swapchain recreation, and verify invalid scene handles. The Windows tests capture the presented window at two exposures and assert the same scene renders materially brighter at the higher one. On Linux they create a hidden X11 window, verify that unmapping and mapping it reports the zero and restored sizes, resize it from a second X connection, and send `WM_DELETE_WINDOW`; they also initialize the real engine against a visible X11 window, render frames, resize it with and without notifying the engine, minimize it by unmapping, re-initialize after shutdown, and load and render a scene. With the option on, CTest also runs `viewer_window_acceptance`, `viewer_window_lit_shadow_acceptance`, `viewer_window_ibl_acceptance`, `viewer_window_showcase_acceptance`, `viewer_loader_acceptance`, and the `smoke_run` acceptance executable. The loader check copies the Viewer beside an invalid app-local `vulkan-1.dll` and asserts that the delay-loaded loader probe reports the unavailable loader and exits 1. The Windows check drives the real Viewer from PowerShell with the generated solid-red fixture: it waits for its window, resizes it, samples the centre of the presented lit scene (expected red dominance), moves it, minimizes and restores it twice, requests close, and checks the exit code is 0, the resize and minimize were logged, the title matches the logged device, and no validation errors were printed on either output stream. The Linux check uses [`tests/x11_window_driver.cpp`](tests/x11_window_driver.cpp) to resize the Viewer under a display such as WSLg, samples the presented scene centre for red dominance, and checks the exit code, the logged resize and selected device, the window title, and both output streams for validation errors. Both platform drivers also run the generated `lit-shadow.glb`: they assert that sampled lit-floor pixels are red-dominant and that pixels inside the raised occluder's shadow are significantly darker. The solid and lit-shadow checks pass `--environment none`, so their samples stay direct-light only. The solid check also passes `--msaa 1`, the pre-MSAA path, while the other checks run the default 4x, so the real-window acceptance covers both counts without validation output; the engine's real-window tests assert the active sample count, the `resolve` pass at 4x, its absence at 1x, and a live sample-count change. The solid, lit-shadow, and IBL acceptance runs pass `--no-orbit` so their sampled pixels are deterministic; the no-argument Showcase launch keeps auto-orbit enabled and samples only that a lit Skybox corner is present, which does not depend on the camera's azimuth. The Viewer's orbit tests drive a fake clock and assert the camera's world transform keeps the authored radius, elevation, and aim while turning one revolution per minute. The IBL check runs `ibl.glb` twice, once with `--environment none` and once with `ibl-sky.hdr`: the skybox corner is blue-dominant only with the Environment, the floor is significantly brighter with it, the red dielectric sphere's shadow stays significantly darker than the lit floor in both runs, and the chrome sphere's brightest sample materially exceeds the rough metal's. The showcase check launches the Viewer with no arguments from the repository root, samples a corner for a lit, non-clear Skybox pixel, and checks the exit code, the title against the logged device, and both output streams. [`assets/fixtures/README.md`](assets/fixtures/README.md) records the three fixtures' structure, sample points, and thresholds. The Viewer's event-loop and option-parsing tests use a fake window and a fake engine and always run; they cover the environment flags, the tuned Showcase settings, and the neutral settings for user content.

Debug builds enable the Khronos validation layer when the loader can find it; set `VK_LAYER_PATH` to the SDK's layer directory to run the real-window tests validation-clean.

## Continuous integration

GitHub Actions builds Windows with MSVC and Linux with GCC in debug and release, then runs CTest on each. The Windows job installs the LunarG Vulkan SDK with Chocolatey and exports `VULKAN_SDK`, which provides both the Vulkan headers and `glslc`; the Linux job installs `libx11-dev`, `libvulkan-dev`, `vulkan-validationlayers`, and `glslc`. The build compiles and embeds the scene shaders on both platforms. Warnings in Aurora's own code fail the build. CI also checks C++ formatting with clang-format 19.1.5 via `scripts/check-format.sh`. A separate job runs the pinned Khronos glTF Validator (`2.0.0-dev.3.10`) over every committed asset and generated fixture. CI leaves `AURORA_WINDOW_TESTS` off because its runners have no desktop; the real-window checks and the smoke executable run locally, and CI builds the smoke executable without running it.

## License

Aurora is released under the [MIT License](LICENSE), copyright © 2026 Dunzier. Committed sample assets and test fixtures keep their upstream licences; see [assets/ATTRIBUTION.md](assets/ATTRIBUTION.md) and [tests/fixtures/ATTRIBUTION.md](tests/fixtures/ATTRIBUTION.md).
