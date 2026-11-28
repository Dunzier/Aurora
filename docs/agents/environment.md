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

Use absolute paths, and wrap one-shot invocations as
`wsl -e bash -lc '<commands>'`. The WSL build touches the same source tree;
see [parallel-work.md](parallel-work.md) before running two agents.

## Missing development headers (checked 2026-11-28)

- **Windows:** the Vulkan runtime loader is installed (`vulkan-1.dll`), but
  the Vulkan SDK is not (`VULKAN_SDK` unset, no headers, no validation
  layers). The engine bring-up ticket needs a portable LunarG Vulkan SDK
  installed and `VULKAN_SDK` set.
- **WSL:** `libvulkan-dev` and `libx11-dev` are missing. The engine bring-up
  ticket needs `libvulkan-dev`; the X11 window ticket needs `libx11-dev`.
  Their CI changes install the same packages on the runners.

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
