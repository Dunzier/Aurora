# Aurora

Aurora is a real-time rendering engine shipped as a C++ library, with a thin reference Viewer that links it. The repository is currently a foundation build: the engine library, the Viewer, the window helper, the test harness, and CI exist, but the renderer does not yet submit Vulkan work. On Windows and on Linux/X11 (including WSLg) the Viewer opens a real window, reports resizes, and exits cleanly on close; the Vulkan clear path is the next foundation ticket.

The roadmap lives in [docs/roadmap.md](docs/roadmap.md), architecture decisions in [docs/adr/](docs/adr/), and project vocabulary in [GLOSSARY.md](GLOSSARY.md). Aurora targets Windows and Linux (X11) with Vulkan and links no third-party libraries ([ADR-0001](docs/adr/0001-no-third-party-dependencies.md)).

## Prerequisites

### Windows

- Windows 10 or 11, x64.
- Visual Studio 2022 with the **Desktop development with C++** workload (MSVC 14.4x).
- CMake 3.25 or newer.
- Ninja 1.11 or newer (bundled with Visual Studio, CMake, or installed separately).
- An MSVC developer environment: the presets compile with `cl`, so run the commands below from the **x64 Native Tools Command Prompt for VS 2022**, or call
  `VC\Auxiliary\Build\vcvars64.bat` first.

### Linux

Tested on Ubuntu 24.04 with GCC 13.

- A C++20 compiler (GCC 13 or newer).
- CMake 3.25 or newer.
- Ninja.
- X11 development headers and library.

```sh
sudo apt install build-essential cmake ninja-build libx11-dev
```

The foundation build uses X11 for the window helper; Vulkan development headers arrive with the renderer ticket.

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

```sh
./build/windows-msvc-debug/aurora-viewer.exe   # Windows
./build/linux-gcc-debug/aurora-viewer           # Linux
```

On Windows and on Linux/X11 (including WSLg) the Viewer opens a window titled with the Aurora version. Resize it freely — resizes are logged to stdout — and close it to exit with status 0. The Linux Viewer needs a reachable X display; without one it reports that the display could not be opened and exits non-zero.

Pass `--version` to print the Aurora version and exit with status 0 without opening a window:

```sh
./build/windows-msvc-debug/aurora-viewer.exe --version   # Windows
./build/linux-gcc-debug/aurora-viewer --version           # Linux
```

Warnings in Aurora's own code are build errors by default. For local experimentation you can relax that with
`-DAURORA_WARNINGS_AS_ERRORS=OFF` on the configure step; CI keeps it on.

## Repository layout

```
engine/include/aurora/   public headers — the product's API
engine/src/              engine implementation
platform/win32/          Win32 window backend
platform/x11/            X11 window backend
viewer/                  reference application
tests/                   unit tests and the hand-written test harness
scripts/                 agent build, format, and worktree helpers
CMakePresets.json        configure, build, and test presets
docs/                    ADRs, roadmap, milestone briefs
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

Real-window tests are opt-in because they need a desktop and CI has none:

```sh
cmake --preset windows-msvc-debug -DAURORA_WINDOW_TESTS=ON
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

On Linux, substitute `linux-gcc-debug` in all three commands; the tests need an X display such as WSLg. On Windows they create a hidden Win32 window, resize it through `SetWindowPos`, verify the resize callback, and close it with `WM_CLOSE`. On Linux they create a hidden X11 window, resize it from a second X connection, and send `WM_DELETE_WINDOW`. With the option on, CTest also runs `viewer_window_acceptance`: it launches the real Viewer, resizes its window, requests close, and checks the exit code is 0 and the resize was logged. The Windows check drives the window from PowerShell; the Linux check uses [`tests/x11_window_driver.cpp`](tests/x11_window_driver.cpp) and needs a display such as WSLg. The Viewer's event-loop tests use a fake window and always run.

## Continuous integration

GitHub Actions builds Windows with MSVC and Linux with GCC in debug and release, then runs CTest on each. The Linux job installs `libx11-dev` for the window helper. Warnings in Aurora's own code fail the build. CI also checks C++ formatting with clang-format 19.1.5 via `scripts/check-format.sh`. CI leaves `AURORA_WINDOW_TESTS` off because its runners have no desktop; the real-window checks run locally.
