# Agent environment

Build mechanics for agents running from a non-interactive shell. Human-facing
prerequisites and preset commands live in the [README](../../README.md); this
file covers only what differs when an agent drives the build.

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

Portable CMake and Ninja live under `~/tools` on this machine:

```sh
export PATH="$HOME/tools/cmake-3.31.6-linux-x86_64/bin:$HOME/tools/ninja-bin:$PATH"
export WSL_UTF8=1   # keeps wsl.exe output readable from Windows shells
cd /mnt/e/dsh/01-engines/Aurora
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

The window backend needs the X11 development headers. When `sudo` needs a
password, stage them without root instead:

```sh
mkdir -p ~/tools/x11-sysroot /tmp/aurora-x11-pkgs
cd /tmp/aurora-x11-pkgs
apt-get download libx11-dev x11proto-dev xtrans-dev libxau-dev libxdmcp-dev
for package in ./*.deb; do dpkg -x "$package" "$HOME/tools/x11-sysroot"; done
ln -sf /usr/lib/x86_64-linux-gnu/libX11.so.6 \
    "$HOME/tools/x11-sysroot/usr/lib/x86_64-linux-gnu/libX11.so"
```

Then add `-DCMAKE_PREFIX_PATH="$HOME/tools/x11-sysroot/usr"` to the configure
step. Installing `libx11-dev` system-wide is equivalent and preferable once a
password is available.

Real-window tests run under WSLg (`DISPLAY=:0`):

```sh
cmake --preset linux-gcc-debug -DAURORA_WINDOW_TESTS=ON
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

They open real X11 windows, so they need the WSLg display rather than a pure
`wsl -e` build shell without one.

Use absolute paths, and wrap one-shot invocations as
`wsl -e bash -lc '<commands>'`. The WSL build touches the same source tree;
see [parallel-work.md](parallel-work.md) before running two agents.

## Missing development headers (checked 2026-11-28)

- **Windows:** the Vulkan runtime loader is installed (`vulkan-1.dll`), but
  the Vulkan SDK is not (`VULKAN_SDK` unset, no headers, no validation
  layers). The engine bring-up ticket needs a portable LunarG Vulkan SDK
  installed and `VULKAN_SDK` set.
- **WSL:** `libvulkan-dev` is missing; the engine bring-up ticket needs it.
  `libx11-dev` is staged under `~/tools/x11-sysroot` (see above) because
  `sudo` needs a password on this machine. The CI change for the X11 window
  backend installs `libx11-dev` on the Linux runners.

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
