# Architecture

Aurora is a Vulkan 1.3 forward renderer with a retained Scene and an internal per-frame graph. This page describes how one `render_scene` call becomes passes and barriers. The decisions behind the design live in the ADRs linked throughout.

## Layers

```
public headers            Engine, Window, Scene handles, math, logger
engine/src/engine.cpp     facade: handle validation, Scene store, settings
engine/src/vulkan_*       backend: instance, surface, device, swapchain, Scene GPU data
engine/src/frame_graph.*  pass planning, execution order, barriers, GPU timing
engine/src/{scene_lights,skybox,bloom,tonemap,ibl}.cpp   the render passes
engine/src/asset/         glTF, PNG, JPEG, Radiance HDR, JSON, and DEFLATE
platform/{win32,x11}/     the window backends
```

The public API never exposes Vulkan. `Engine` owns a CPU-side Scene store and a Vulkan backend; the backend owns the GPU objects. The frame graph and the pass implementations are internal and are not an extension point ([ADR-0006](../adr/0006-frame-graph-ordering-and-barriers.md)).

## The frame graph

Each frame builds a list of passes. A pass declares the images it reads and writes, the layout each image must have for that use, and the synchronization2 stage and access that perform it. The planner:

- topologically orders the passes from those reads and writes,
- computes each image's layout transitions and the barriers that must precede each pass,
- hands the executor an ordered plan with the barriers attached to each pass.

The executor records each pass's barriers in `vkCmdPipelineBarrier2` calls and opens the pass's dynamic-rendering scope, or lets the pass open its own scopes when the graph's single colour/depth attachment model does not fit. The shadow pass uses that escape hatch to render one cascade layer at a time while the graph still owns the shadow map's ordering and barriers.

The model is deliberately small: no transient memory aliasing, async compute, or multi-queue overlap in v1.0. The frame graph is structured so aliasing can be added later if profiling calls for it.

The graph also records one GPU timestamp pair around each planned pass. Those queries feed `Engine::gpu_timing()`, whose `GpuPassTiming::name` values are the stable pass labels.

## The stable pass order

When a Scene is rendered, the passes run in this order. A pass is absent when its content is absent, and `resolve` runs only while multisampling.

| Pass | Runs when | Writes | Notes |
|---|---|---|---|
| `shadow` | a shadow-casting Directional light is present | 2048x2048 four-layer depth map | one cascade per layer, single-sample |
| `skybox` | the Scene has an Environment | scene colour and depth | clears colour and depth, then draws the Environment |
| `opaque` | the Scene has geometry | scene colour and depth | loads the Skybox colour when there is one, samples cascaded shadows |
| `resolve` | MSAA sample count is above 1 | single-sample HDR image | resolves the multisampled scene colour |
| `bloom` | a Scene is rendered | half-resolution bloom chain | thresholded down/upsample chain, added by tone mapping |
| `tonemap` | a Scene is rendered | swapchain image | Exposure, bloom add, and the ACES curve |

The Skybox and opaque passes render into a multisampled `R16G16B16A16_SFLOAT` colour image and multisampled depth when MSAA is on; the `resolve` pass produces the single-sample HDR image that Bloom and tone mapping sample ([ADR-0011](../adr/0011-msaa-for-v1-anti-aliasing.md)). At one sample the scene renders directly into the HDR image and no `resolve` pass runs.

Bloom thresholds the resolved image with a fixed soft knee, builds a mip chain of up to five half-resolution levels with a 13-tap downsample and a 9-tap tent upsample, and tone mapping adds the result scaled by the Scene's bloom intensity before Exposure and ACES ([ADR-0009](../adr/0009-hdr-target-and-aces-tone-mapping.md), [ADR-0010](../adr/0010-bloom-before-tone-mapping.md)). The mip chain is private to the Bloom pass: the frame graph owns the resolved-image read and the level-zero transition, and the pass records the barriers among its own levels.

`render_frame` is the separate clear-only path: one `clear` pass writes the swapchain image directly, and the Scene passes do not run.

## Resources

The swapchain image is imported into the graph each frame. The swapchain-sized scene colour image, the single-sample HDR image, the matching depth image, and the four-layer shadow map are persistent: the engine's `GraphResourcePool` creates them at initialization and recreates them on resize or sample-count changes. The Bloom renderer owns its own half-resolution chain, recreated with the swapchain-sized targets. The Environment baker owns the per-Scene Environment maps.

Persistent images carry their layout from the previous frame into the plan, so the graph can skip redundant transitions; the executor records each image's final layout after the frame. A failed swapchain recreation leaves no swapchain behind, and the next frame rebuilds it before acquiring.

## Environment precompute

Image-based lighting comes from a Radiance RGBE `.hdr` Environment, which a Scene loads through `Engine::load_environment` ([ADR-0008](../adr/0008-runtime-prefiltered-ibl.md)). Loading decodes the image and runs a one-off GPU precompute outside the frame graph:

- the equirectangular image is resampled into a 512x512 cubemap with mips, used as the Skybox and the specular source,
- a 32x32 irradiance map is convolved for diffuse image-based light,
- a 128x128 GGX-prefiltered cubemap with five roughness mips supplies specular image-based light,
- one engine-wide 128x128 RG16F BRDF lookup table weights the specular term.

The precompute submits its work to the engine's graphics/present queue and blocks until its fence signals, which is why `load_environment` is a synchronous load. The maps are cached for the Environment's lifetime, and the BRDF LUT is built on the first load and kept until shutdown. Environment intensity and rotation are Scene settings applied when the Skybox and lighting sample the maps.

## Shaders

The GLSL sources live in `engine/shaders/`. At build time `glslc` compiles each one to SPIR-V (target environment Vulkan 1.2), and `cmake/embed_spirv.cmake` turns the SPIR-V into a generated C++ header that is compiled into the library. The engine reads no shader files at run time; a missing `glslc` fails the configure step rather than the render.

## Threading and the queue

The engine creates one graphics/present queue family at initialization and uses FIFO presentation. The public API is single-threaded: call `Engine` and `Window` functions from the thread that owns the window's platform connection. There are no internal worker threads; frame submission, environment precompute, and the waits that make resources safe to recreate all happen on that thread. Resize and minimize arrive through the window callback and pause or recreate the swapchain before the next frame.

## Decisions

- [ADR-0001](../adr/0001-no-third-party-dependencies.md) — no third-party dependencies.
- [ADR-0004](../adr/0004-forward-rendering-for-v1.md) — forward rendering for v1.0.
- [ADR-0006](../adr/0006-frame-graph-ordering-and-barriers.md) — the frame graph owns ordering and barriers.
- [ADR-0008](../adr/0008-runtime-prefiltered-ibl.md) — runtime-prefiltered Environments.
- [ADR-0009](../adr/0009-hdr-target-and-aces-tone-mapping.md) — HDR target and ACES tone mapping.
- [ADR-0010](../adr/0010-bloom-before-tone-mapping.md) — Bloom before tone mapping.
- [ADR-0011](../adr/0011-msaa-for-v1-anti-aliasing.md) — MSAA for v1 anti-aliasing.
