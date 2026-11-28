# Windows and Linux are the v1.0 platforms; Vulkan is the only graphics API

Aurora targets Windows and Linux from day one, with both kept building in CI. Windows is the primary development machine; Linux keeps the platform layer honest and serves the open-source audience. Vulkan is the only graphics API. On Linux, the window layer targets X11 for v1.0 (it runs under XWayland on Wayland desktops); native Wayland is a post-launch platform task. macOS (which would need MoltenVK or a Metal backend) and Android are explicitly out of scope for v1.0.

Vulkan was chosen because it is the only modern low-level API available on both target platforms without a third-party translation layer, which the dependency policy forbids.
