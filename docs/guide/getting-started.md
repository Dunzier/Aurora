# Getting started

This page takes a fresh checkout to a rendered frame on Windows or Linux/X11. It summarizes the [README](../../README.md); [Using the engine](using-the-engine.md) covers embedding Aurora in your own application.

## Prerequisites

**Windows** — Windows 10 or 11 x64, Visual Studio 2022 with the **Desktop development with C++** workload, CMake 3.25 or newer, Ninja, and the [LunarG Vulkan SDK](https://vulkan.lunarg.com/) 1.3 or newer with `VULKAN_SDK` set. The SDK supplies the Vulkan headers and loader import library and `glslc`, which compiles the shaders at build time. Run the commands from the **x64 Native Tools Command Prompt for VS 2022**, or call `VC\Auxiliary\Build\vcvars64.bat` first.

**Linux** — a C++20 compiler (tested with GCC 13 on Ubuntu 24.04), CMake 3.25 or newer, Ninja, X11 development headers, the Vulkan loader and headers, and `glslc`:

```sh
sudo apt install build-essential cmake ninja-build libx11-dev libvulkan-dev vulkan-validationlayers glslc
```

The validation layer is optional but recommended; debug builds enable it when the loader can find it. The full prerequisite details are in the [README](../../README.md#prerequisites).

## Build and test

Windows, from an MSVC developer command prompt:

```sh
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

Linux:

```sh
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

Substitute `windows-msvc-release` or `linux-gcc-release` for a release build. Build trees live under `build/<preset>/`. Warnings in Aurora's own code are build errors by default.

The headless suite needs no GPU or display. The real-window tests are opt-in because CI has neither:

```sh
cmake --preset windows-msvc-debug -DAURORA_WINDOW_TESTS=ON
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

On Linux substitute `linux-gcc-debug`; the tests need an X display such as WSLg. With the option on, CTest also drives the reference Viewer and runs the smoke check, failing on any Vulkan validation output.

## Run the Viewer

Run the Viewer from the repository root so the bundled assets resolve:

```sh
./build/windows-msvc-debug/aurora-viewer.exe   # Windows
./build/linux-gcc-debug/aurora-viewer           # Linux/X11, including WSLg
```

With no arguments the Viewer loads the bundled Showcase (`assets/showcase/ibl-showcase.glb`) under the CC0 Poly Haven Environment `assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr`, applies the Showcase's tuned Exposure, Environment intensity, rotation, and Bloom, renders with 4x MSAA, and orbits the camera one revolution per minute. Close the window to exit with status 0.

A positional path inspects your own asset, `--environment <path>` or `--environment none` chooses image-based lighting, `--msaa N` chooses 1, 2, 4, or 8 samples, `--orbit` and `--no-orbit` control the Showcase motion, and `--version` prints the version without opening a window. The [README](../../README.md#run-the-viewer) documents the flags and the tuned look.

## Run the smoke check

`aurora-smoke` is the non-interactive acceptance run for the real Vulkan path. Run it from the repository root:

```sh
./build/windows-msvc-debug/aurora-smoke.exe   # Windows
./build/linux-gcc-debug/aurora-smoke           # Linux/X11, including WSLg
```

It opens a window, initializes the engine, loads `assets/fixtures/solid.glb`, renders, drives a burst of alternating client sizes, reports the zero size a minimized window has and renders through it, restores the size, then repeats initialize/load/render/shutdown. It exits 0 only when every step succeeds and logs the failing step otherwise. With `AURORA_WINDOW_TESTS=ON`, `ctest -R smoke_run` runs it and fails on validation output.

## Where next

- [Using the engine](using-the-engine.md) — the public API and a complete host loop.
- [Architecture](architecture.md) — the frame graph, render passes, and Environment precompute.
- [Asset support](asset-support.md) — what the glTF importer and image decoders accept.
- [Status](status.md) — tested hardware, deliberate limitations, and the stability policy.
