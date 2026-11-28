# Aurora

Aurora is a real-time rendering engine shipped as a C++ library, with a thin reference Viewer that links it. The repository is currently a foundation build: the engine library, the Viewer, the test harness, and CI exist, but the renderer does not yet open a window or submit Vulkan work.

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

```sh
sudo apt install build-essential cmake ninja-build
```

The current foundation build does not use Vulkan or X11; those prerequisites arrive with the renderer tickets.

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

The Viewer prints the Aurora version and exits with status 0.

Warnings in Aurora's own code are build errors by default. For local experimentation you can relax that with
`-DAURORA_WARNINGS_AS_ERRORS=OFF` on the configure step; CI keeps it on.

## Repository layout

```
engine/include/aurora/   public headers — the product's API
engine/src/              engine implementation
viewer/                  reference application
tests/                   unit tests and the hand-written test harness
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

## Continuous integration

GitHub Actions builds Windows with MSVC and Linux with GCC in debug and release, then runs CTest on each. Warnings in Aurora's own code fail the build.
