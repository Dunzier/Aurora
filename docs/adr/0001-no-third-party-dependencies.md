# No third-party dependencies beyond the OS and toolchain

Aurora links no third-party libraries. The C++ standard library, OS APIs and system libraries, the Vulkan headers/loader/driver, and the build and development toolchain (CMake, Ninja, MSVC/Clang, DXC or glslc as a build-time shader compiler, Git, GitHub, CI) are the only external code. Everything above that line — Vulkan entry-point loading, math, windowing and input, timing, filesystem access, logging, the test harness, image decoding, and glTF parsing — is written in this repository.

The alternative was to build on established libraries (volk, GLFW, glm, stb, doctest) and spend the saved time on rendering. We chose ownership instead: fewer moving parts, one dependency model across Windows and Linux, and code the project fully understands. The cost is real — asset import and platform plumbing become part of Aurora's own surface area.
