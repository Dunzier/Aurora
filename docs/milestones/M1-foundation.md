# M1 — Foundation

**Goal:** Aurora opens a window, owns a Vulkan swapchain, clears it every frame, survives resizing, and shuts down cleanly on Windows and Linux. CI builds both platforms and runs unit tests.

## Definition of done

- **Windows:** `aurora-viewer.exe` opens a window, clears it continuously, resizes without validation errors, and exits cleanly on close.
- **Linux (WSL2):** the same viewer builds and runs under X11 via WSLg.
- **CI:** GitHub Actions builds on `windows-latest` (MSVC) and `ubuntu-latest` (GCC), and runs the unit tests on both.
- **Smoke:** `aurora-smoke` opens a window, initializes the engine, renders, resizes once, renders again, and completes a second initialize/shutdown cycle on Windows and under WSLg, validation-clean. It is a local command; CI builds it but does not run it.
- **Tests:** the math types and the test harness are covered; no rendering golden tests yet.
- **Dependencies:** nothing outside the allowlist in [ADR-0001](../adr/0001-no-third-party-dependencies.md).

## Environment (checked 2026-11-23)

- Windows 11, VS2022 Community (MSVC 14.44), CMake 3.31.6, Ninja 1.13.1, Git 2.44.
- The Vulkan runtime loader 1.4.309 is installed (`vulkan-1.dll`; `vulkaninfo` works). The Vulkan SDK is **not** installed: no headers, no shader compiler. Install a portable SDK before coding.
- WSL2 Ubuntu 24.04 is running with g++ 13.3, WSLg (`DISPLAY=:0`), and the lavapipe Vulkan driver. `cmake`, `ninja`, and the X11/Vulkan development headers are missing; install `cmake ninja-build libx11-dev libvulkan-dev` inside the distro.
- Windows has no g++/clang in `PATH`; Windows builds use MSVC.

## Work order

1. **Repo skeleton** — CMake presets for Windows and Linux debug/release, directory layout, `.gitignore`, CI workflow.
2. **Test harness** — a minimal header-only runner (no third-party framework) wired into CTest.
3. **Math** — vec2/3/4, mat4, quat, transforms; unit tests.
4. **Logging** — a minimal level-based logger to stdout; no session files yet.
5. **Platform window layer** — one interface, two hand-written backends: Win32 and X11. Create/destroy, event pump, resize notification, native handle access.
6. **Vulkan bootstrap** — instance, surface, device selection, swapchain, image views, dynamic rendering, command buffers, semaphores/fences, acquire/present, resize recreation, clean teardown.
7. **Viewer** — main loop that polls events, clears the image, presents, and exits on close.
8. **Smoke run** — a non-interactive executable that drives the window, engine, resize, and repeated lifecycle without a human.
9. **CI** — install Vulkan development headers on both runners; configure, build, and run CTest.

## Repository layout

```
engine/include/aurora/   public headers — the product's API
engine/src/              engine implementation
viewer/                  reference application
smoke/                   non-interactive acceptance executable
platform/win32/          Win32 window and input backend
platform/x11/            X11 window and input backend
tests/                   unit tests and the test harness
CMakePresets.json        configure, build, and test presets
cmake/                   CMake modules and helper scripts
docs/                    ADRs, roadmap, milestone briefs
```

## Constraints carried from ADRs

- No third-party libraries beyond the OS and toolchain ([ADR-0001](../adr/0001-no-third-party-dependencies.md)).
- Vulkan only; X11 on Linux ([ADR-0002](../adr/0002-windows-and-linux-vulkan-only.md)).
- The library is the product; the viewer is a consumer ([ADR-0003](../adr/0003-library-and-reference-viewer.md)).
- No frame graph, shaders, or scene model in M1; the scene model starts in M2 and the frame graph in M3.

## Out of scope

Frame graph, shader compilation, glTF and image decoding, scene API, PBR, shadow maps, GPU timing, bloom, anti-aliasing.
