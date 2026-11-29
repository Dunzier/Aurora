# Agent environment

Build mechanics for agents running from a non-interactive shell. Human-facing
prerequisites and preset commands live in the [README](../../README.md); this
file covers only what differs when an agent drives the build.

`ctest` runs the binaries already on disk; it does not build. Chain the build
and test commands with `&&` (or run them separately) so a failed build never
ends in a green test run against stale binaries.

## Windows (Git Bash, cmd, PowerShell)

The presets compile with `cl`, so they need the Visual Studio developer
environment. [`scripts/with-msvc.cmd`](../../scripts/with-msvc.cmd) locates
Visual Studio with `vswhere`, calls `vcvars64.bat`, and forwards its
arguments.

From Git Bash:

```sh
cmd //c "scripts\\with-msvc.cmd cmake --preset windows-msvc-debug"
cmd //c "scripts\\with-msvc.cmd cmake --build --preset windows-msvc-debug"
cmd //c "scripts\\with-msvc.cmd ctest --preset windows-msvc-debug"
```

From cmd or PowerShell, drop the `cmd //c` prefix.

Real-window tests are opt-in because CI has no desktop:

```sh
cmd //c "scripts\\with-msvc.cmd cmake --preset windows-msvc-debug -DAURORA_WINDOW_TESTS=ON"
```

## Linux (WSL2)

Run commands through [`scripts/with-wsl.sh`](../../scripts/with-wsl.sh), which
enters the repo and exports the staged CMake, Ninja, X11, Vulkan, and WSLg
environment. From the repo root in Git Bash:

```sh
export WSL_UTF8=1   # keeps wsl.exe output readable from Windows shells
wsl -e bash scripts/with-wsl.sh cmake --preset linux-gcc-debug
wsl -e bash scripts/with-wsl.sh cmake --build --preset linux-gcc-debug
wsl -e bash scripts/with-wsl.sh ctest --preset linux-gcc-debug
```

The script sets `PATH`, `CMAKE_PREFIX_PATH` (the staged X11 sysroot),
`VULKAN_SDK`, `VK_LAYER_PATH`, `LD_LIBRARY_PATH`, and `DISPLAY`, so a fresh
configure and the validation layer work without repeating them.

The window backend and the X11 Vulkan surface need the X11 development
headers. When `sudo` needs a password, stage them without root instead:

```sh
mkdir -p ~/tools/x11-sysroot /tmp/aurora-x11-pkgs
cd /tmp/aurora-x11-pkgs
apt-get download libx11-dev x11proto-dev xtrans-dev libxau-dev libxdmcp-dev
for package in ./*.deb; do dpkg -x "$package" "$HOME/tools/x11-sysroot"; done
ln -sf /usr/lib/x86_64-linux-gnu/libX11.so.6 \
    "$HOME/tools/x11-sysroot/usr/lib/x86_64-linux-gnu/libX11.so"
```

If you run CMake outside the wrapper, pass
`-DCMAKE_PREFIX_PATH="$HOME/tools/x11-sysroot/usr"` to the configure step.
Installing `libx11-dev` system-wide is equivalent and preferable once a
password is available.

Real-window tests are opt-in and run under WSLg:

```sh
wsl -e bash scripts/with-wsl.sh cmake --preset linux-gcc-debug -DAURORA_WINDOW_TESTS=ON
wsl -e bash scripts/with-wsl.sh cmake --build --preset linux-gcc-debug
wsl -e bash scripts/with-wsl.sh ctest --preset linux-gcc-debug
```

They open real X11 windows, so they need the WSLg display rather than a pure
`wsl -e` build shell without one.

The WSL build touches the same source tree; see
[parallel-work.md](parallel-work.md) before running two agents.

## Vulkan development files (staged 2026-11-28)

CMake's `find_package(Vulkan)` needs the Vulkan headers and the loader import
library. CI installs the LunarG SDK on the Windows runners and `libvulkan-dev`
on the Linux runners. On this machine `sudo` and the SDK installer need a
password or admin rights, so both are staged per-user instead.

### Windows

A portable Vulkan SDK layout lives in `C:\Users\startover\tools\VulkanSDK`:
Vulkan-Headers 1.4.309 under `Include\`, a `vulkan-1.lib` generated from the
installed 1.4.309 loader's export table under `Lib\`, and the Khronos
validation layer extracted from the official 1.4.309 installer under `Bin\`.
Export `VULKAN_SDK` before configuring, and `VK_LAYER_PATH` when running debug
builds to enable validation:

```sh
export VULKAN_SDK='C:\Users\startover\tools\VulkanSDK'
export VK_LAYER_PATH='C:\Users\startover\tools\VulkanSDK\Bin'
cmd //c "scripts\\with-msvc.cmd cmake --preset windows-msvc-debug"
```

The engine enables `VK_LAYER_KHRONOS_validation` automatically in debug builds
when the loader can find it; `VK_LOADER_DEBUG=layer` confirms it loaded. The
Vulkan runtime loader (`vulkan-1.dll`) and `vulkaninfo` are installed, and the
machine has a discrete NVIDIA GTX 1060.

### WSL

`libvulkan-dev` and `vulkan-validationlayers` are staged under
`~/tools/vulkan-sysroot`; `~/tools/VulkanSDK` exposes them in the layout
FindVulkan expects (`include/` and `lib/libvulkan.so`). The WSL wrapper sets
`VULKAN_SDK`, `VK_LAYER_PATH`, and `LD_LIBRARY_PATH`. To run outside the
wrapper:

```sh
export VULKAN_SDK="$HOME/tools/VulkanSDK"
export VK_LAYER_PATH="$HOME/tools/vulkan-sysroot/usr/share/vulkan/explicit_layer.d"
export LD_LIBRARY_PATH="$HOME/tools/vulkan-sysroot/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
```

WSL has lavapipe (CPU Vulkan) rather than a discrete GPU. The engine creates
its surface from the X11 window and renders through lavapipe, so the Viewer
and `viewer_window_acceptance` run under WSLg through the wrapper. The
acceptance check samples the presented clear colour with `XGetImage`, like the
Windows check, and also verifies the selected-device log, the resize, the exit
code, and both output streams.

## Performance host

The public-demo bar is measured on the Windows host with its discrete NVIDIA
GPU, not on WSL's lavapipe and not in CI. Capture the device and driver before
recording a result:

```sh
vulkaninfo --summary | grep -E 'deviceName|driverVersion|apiVersion'
nvidia-smi --query-gpu=name,driver_version --format=csv
```

`vulkaninfo` is the authoritative Vulkan view; `nvidia-smi` gives NVIDIA's
driver number when it is on `PATH`. Record the output, the date, the preset,
and the measured `gpu_timing()` snapshot in the milestone brief and README.

## Shader compiler (glslc)

The engine compiles `engine/shaders/*.vert` and `*.frag` with `glslc` at build
time and embeds the SPIR-V in the library. A missing `glslc` fails the
configure step. CI gets it from the LunarG SDK on Windows and the `glslc`
package on Linux.

On this machine both SDKs were staged without root:

- **Windows:** `glslc.exe` and the shaderc DLLs from Google's official shaderc
  Windows build live in `C:\Users\startover\tools\VulkanSDK\Bin`, next to the
  validation layer. `find_package(Vulkan)` and CMake's `find_program` both
  look under `VULKAN_SDK`.
- **WSL:** Ubuntu's `glslc` and `libshaderc1` packages were extracted into
  `~/tools/glslc` (`bin/glslc`, `lib/libshaderc.so.1`). `scripts/with-wsl.sh`
  adds those directories to `PATH` and `LD_LIBRARY_PATH`.

## Smoke run

`aurora-smoke` is the local acceptance check for the real Vulkan path. It loads
`assets/fixtures/solid.glb`, renders, drives a resize burst (three alternating
sizes, one larger than the initial window), reports the zero size of a
minimized window and renders through it, restores the size, then
re-initializes, reloads, and renders again. Run it from the repository root so
the asset path resolves. It needs a display, a Vulkan driver, and the
validation environment:

```sh
# Windows (Git Bash, from the repository root)
export VULKAN_SDK='C:\Users\startover\tools\VulkanSDK'
export VK_LAYER_PATH='C:\Users\startover\tools\VulkanSDK\Bin'
./build/windows-msvc-debug/aurora-smoke.exe

# WSL (the wrapper sets VULKAN_SDK, VK_LAYER_PATH, DISPLAY, and the loader path)
export WSL_UTF8=1
wsl -e bash scripts/with-wsl.sh ./build/linux-gcc-debug/aurora-smoke
```

It exits non-zero when any lifecycle step fails. With `AURORA_WINDOW_TESTS=ON`,
`ctest --preset <preset> -R smoke_run` also runs it and fails on any
`Validation Error` or `VUID-` line.

## Asset and decoder fixtures

Sample glTF assets live in `assets/` and decoder fixtures in
`tests/fixtures/`; both are committed with their licences and attribution, so
tests need no network access. The headless suite reads them through the
`AURORA_ASSETS_DIR` and `AURORA_TEST_FIXTURES_DIR` compile definitions.
The generated acceptance fixtures are `assets/fixtures/solid.glb`,
`assets/fixtures/lit-shadow.glb`, `assets/fixtures/ibl-occlusion.glb`, and
`assets/fixtures/ibl.glb`. The Windows and X11 drivers launch the Viewer on
`solid.glb` and `lit-shadow.glb` and assert red dominance on the lit floor plus
a significantly darker floor inside the occluder's shadow. The IBL acceptance
check runs `ibl.glb` twice, with `--environment none` and with
`assets/fixtures/ibl-sky.hdr`, and compares the runs; the showcase acceptance
launches the Viewer with no arguments on the bundled Showcase and Environment.
The real-window engine tests pair the occlusion fixture with `ibl-sky.hdr` to
check indirect light and occlusion.

CI's `glTF Validator` job (`.github/workflows/ci.yml`) runs
`./gltf_validator -r -a assets/` on every push. Confirm it on the commit under
test before reproducing locally:

```sh
gh run list --limit 30 --json databaseId,headSha --jq '.[] | select(.headSha | startswith("<sha>")) | .databaseId'
gh run view <id> --json jobs --jq '.jobs[] | "\(.name): \(.conclusion)"'
```

To reproduce locally (development tool, not linked code), stage the official
release under `~/tools/gltf-validator` and run it from there. Git Bash's `/tmp`
is not WSL's `/tmp`, so keep staged tools under `~/tools`:

```sh
wsl -e bash -lc 'mkdir -p ~/tools/gltf-validator && cd ~/tools/gltf-validator && \
  curl -sSL -o v.tar.xz https://github.com/KhronosGroup/glTF-Validator/releases/download/2.0.0-dev.3.10/gltf_validator-2.0.0-dev.3.10-linux64.tar.xz && \
  tar -xJf v.tar.xz && cd /mnt/e/dsh/01-engines/Aurora && ~/tools/gltf-validator/gltf_validator -r -a assets/'
```

## Formatting

Aurora's C++ is formatted with clang-format **19.1.5**. Run the check before
committing any C++ change:

```sh
bash scripts/check-format.sh
```

The script uses `$CLANG_FORMAT` when set, otherwise `clang-format` from
`PATH`. Visual Studio 2022 bundles a matching binary at
`…\VC\Tools\Llvm\x64\bin\clang-format.exe`; point `CLANG_FORMAT` at it on
Windows. CI installs the same 19.1.5 release and fails on any diff.

## Pushing

Git is configured with `http.proxy=http://127.0.0.1:7897`, which is often not
listening. When GitHub is reachable directly, override the proxy for the push:

```sh
git -c http.proxy= -c https.proxy= push origin main
```

If the direct route fails, check the real error before changing a layer: find
the proxy's listening port with `netstat -ano`, or use `gh`'s credential helper
(`gh auth setup-git` makes it persistent).
