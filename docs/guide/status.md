# Status

Aurora is a real-time rendering library for Windows and Linux/X11. This page states what has been tested, what is deliberately limited, and what the API promises.

## Tested platforms and hardware

| Platform | Hardware and driver | Status |
|---|---|---|
| Windows 10/11 x64 | NVIDIA GeForce GTX 1060 3GB, NVIDIA driver 582.78 (Vulkan 1.4.312) | Validated |
| Linux/X11 | WSLg with lavapipe (CPU Vulkan) | Validated |
| Linux/X11 | other real GPUs | Best-effort; reports welcome |
| Windows and Linux | integrated GPUs | Best-effort |

The Windows host is the performance machine: the 1920x1080 target is measured there, not under lavapipe. The [README performance section](../../README.md#performance) records the measured frame times, and the [M5 brief](../milestones/M5-launch-and-v1.md#performance-record) records the v1.0 acceptance run.

CI is GPU-less and display-less. It builds debug and release on Windows and Linux, runs the headless suite, checks formatting, and runs the pinned Khronos glTF Validator over every committed asset. The real-window tests and the smoke run are local opt-ins; debug builds enable the Khronos validation layer when it is available, and the shipped paths run validation-clean.

## Deliberate limitations

- **Anti-aliasing** is 4x MSAA by default. There is no FXAA, SMAA, TAA, or motion-vector path, and MSAA does not remove shading aliasing inside primitives ([ADR-0011](../adr/0011-msaa-for-v1-anti-aliasing.md)).
- **Bloom** uses a fixed internal threshold and radius. There is no lens dirt, anamorphic blur, or exposure-linked threshold, and the only public control is the Scene's bloom intensity ([ADR-0010](../adr/0010-bloom-before-tone-mapping.md)).
- **Tone mapping** is the ACES fitted curve with manual Exposure. There is no automatic exposure, tonemap operator choice, or HDR display output ([ADR-0009](../adr/0009-hdr-target-and-aces-tone-mapping.md)).
- **Environments** are runtime-prefiltered Radiance RGBE images, one per Scene. Loading is blocking, and there is no generated Environment-cache format ([ADR-0008](../adr/0008-runtime-prefiltered-ibl.md)).
- **Rendering** is forward with one graphics/present queue. There is no clustered or deferred path, and the frame graph is internal rather than a public pass API ([ADR-0004](../adr/0004-forward-rendering-for-v1.md), [ADR-0006](../adr/0006-frame-graph-ordering-and-barriers.md)).
- **The Viewer** has no pointer or keyboard camera, no pause, and no fullscreen toggle; auto-orbit is its only motion. It is a reference application, not an editor.
- **Assets** are limited to the glTF 2.0 core scope on [Asset support](asset-support.md): no animations, skins, morph targets, BLEND alpha, Draco/meshopt, or KTX2 textures.
- **Platforms** are Windows and Linux/X11 only; native Wayland is not implemented. Integrated GPUs and Linux drivers beyond WSLg's lavapipe are best-effort.
- **Distribution** is source-only. There are no prebuilt binaries, and documentation is in-repo rather than a hosted site or generated API reference.

## Failure behaviour

Aurora fails well but does not recover. Device loss, out-of-memory, surface loss, swapchain recreation failure, and other Vulkan failures during a frame return `EngineStatus::VulkanError` with the failing call and `VkResult` in the error string; the Viewer logs the message and exits non-zero. A failed frame stops rendering until `shutdown` and `initialize`, even while the window is minimized, because a failed submission can leave synchronization objects that would hang a retry. Automatic device-lost recovery is out of scope: a host that wants to continue restarts the engine ([ADR-0014](../adr/0014-fail-well-without-device-lost-recovery.md)).

Initialization rejects a Vulkan loader older than 1.3 and a device without the required Vulkan 1.3 features before any frame renders. On Windows the loader is delay-loaded, so a missing or broken `vulkan-1.dll` is a descriptive initialization error; on Linux the operating system reports a missing `libvulkan` before `main`.

## API stability

The public headers — `engine.hpp`, `scene.hpp`, `window.hpp`, `math.hpp`, `log.hpp`, and the generated `version.hpp` — are the API contract. From v1.0.0 they follow semantic versioning for source compatibility: a 1.x release may add API and deprecate API, but code that compiled against an earlier 1.x release keeps compiling; removing or changing public API requires 2.0. There is deliberately no ABI promise, so rebuild against the version you use. [ADR-0012](../adr/0012-source-compatibility-at-v1-0.md) records the decision.

## Licence and reporting

Aurora is MIT licensed; see [LICENSE](../../LICENSE) and [Asset attribution](../../assets/ATTRIBUTION.md). Report bugs and feature requests through the repository's issue tracker, and security issues through the process in [SECURITY.md](../../SECURITY.md). Real-GPU reports on Linux are especially welcome.
