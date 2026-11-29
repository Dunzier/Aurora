# Using the engine

Aurora is a library. A host application creates a platform window with the window helper, hands that window to `aurora::Engine`, loads or builds a Scene, and calls `render_scene` once per frame. This page walks the public API; the headers in [`engine/include/aurora/`](../../engine/include/aurora/) are the reference, and [Getting started](getting-started.md) builds the repository.

## The public surface

Six headers make up the API:

| Header | Contents |
|---|---|
| `aurora/engine.hpp` | `Engine`, `EngineDesc`, `EngineStatus`, `DeviceInfo`, `GpuTiming`, and the Scene operations |
| `aurora/scene.hpp` | `SceneHandle`, `NodeHandle`, `MeshHandle`, `EnvironmentHandle`, and `DirectionalLight` |
| `aurora/window.hpp` | `Window`, `WindowDesc`, `WindowSize`, and `NativeWindowHandle` |
| `aurora/math.hpp` | `Vec2`, `Vec3`, `Vec4`, `Mat4`, `Quat`, `Transform`, and the projection helpers |
| `aurora/log.hpp` | `Logger` and `LogLevel` |
| `aurora/version.hpp` | Generated version numbers |

The headers expose no Vulkan or platform types: a scene is addressed through opaque 64-bit handles, and a window through `NativeWindowHandle`. A consumer that includes only these headers never needs the Vulkan headers.

## Lifecycle and threading

The normal sequence is:

1. Create a `Window` and an `Engine`.
2. Create an empty Scene if you are building one, set engine-wide state such as the MSAA sample count, and apply any Scene settings that are legal before initialization.
3. `initialize` the engine against the window and its current client size.
4. Load an asset or use the Scene you created, attach an Environment, and set the remaining Scene settings.
5. Pump window events and render frames until the window closes.
6. `shutdown` the engine and close the window.

The engine is single-threaded: call its functions from the thread that owns the window's platform connection. `shutdown` is idempotent, and the engine may be initialized again afterwards.

## A complete host

The following program renders the bundled Showcase in a window. Run it from the repository root so the bundled asset paths resolve; it compiles against the public headers alone.

```cpp
#include <aurora/engine.hpp>
#include <aurora/log.hpp>
#include <aurora/window.hpp>

#include <memory>
#include <string>

int main() {
    aurora::Logger logger;
    std::string error;

    std::unique_ptr<aurora::Window> window = aurora::Window::create(
        {.title = "Aurora host", .size = {1280, 720}}, error);
    if (!window) {
        logger.error("window: " + error);
        return 1;
    }

    std::unique_ptr<aurora::Engine> engine = aurora::Engine::create(error);
    if (!engine) {
        logger.error("engine: " + error);
        window->close();
        return 1;
    }

    const auto fail = [&](const char* stage) {
        logger.error(std::string(stage) + ": " + error);
        engine->shutdown();
        window->close();
        return 1;
    };

    // Engine-wide and CPU-side Scene settings are legal before initialize.
    if (engine->set_msaa_samples(4, error) != aurora::EngineStatus::Ok) {
        return fail("MSAA");
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    if (engine->initialize(desc, error) != aurora::EngineStatus::Ok) {
        return fail("initialize");
    }

    // Loading assets needs an initialized engine. Run from the repository root
    // so the bundled paths resolve.
    aurora::SceneHandle scene;
    if (engine->load_scene("assets/showcase/ibl-showcase.glb", scene, error) !=
        aurora::EngineStatus::Ok) {
        return fail("scene");
    }

    aurora::EnvironmentHandle environment;
    if (engine->load_environment(
            scene, "assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr",
            environment, error) != aurora::EngineStatus::Ok) {
        return fail("environment");
    }

    if (engine->set_scene_exposure(scene, 1.0F, error) != aurora::EngineStatus::Ok ||
        engine->set_scene_environment_intensity(scene, 1.0F, error) !=
            aurora::EngineStatus::Ok ||
        engine->set_scene_bloom_intensity(scene, 0.5F, error) != aurora::EngineStatus::Ok) {
        return fail("scene settings");
    }

    window->set_resize_callback([&engine, &logger](aurora::WindowSize size) {
        std::string resize_error;
        if (engine->resize(size, resize_error) != aurora::EngineStatus::Ok) {
            logger.error("resize: " + resize_error);
        }
    });

    int exit_code = 0;
    while (window->pump_events()) {
        // While minimized the engine returns Ok and draws nothing.
        if (engine->render_scene(scene, error) != aurora::EngineStatus::Ok) {
            logger.error("render: " + error);
            exit_code = 1;
            break;
        }
    }

    engine->shutdown();
    window->close();
    return exit_code;
}
```

## Building a Scene instead of loading one

`load_scene` imports a glTF asset and adopts its default scene. To build a Scene at run time, use `create_scene` and then add nodes and lights:

```cpp
aurora::SceneHandle scene;
engine->create_scene(scene, error);                    // legal before initialize
aurora::NodeHandle sun;
engine->create_node(scene, {}, sun, error);            // {} is a root node
const aurora::Transform placement{
    .translation = {0.0F, 8.0F, 0.0F},
    .rotation = aurora::Quat::from_axis_angle({1.0F, 0.0F, 0.0F}, -0.9F),
    .scale = {1.0F, 1.0F, 1.0F},
};
engine->set_node_transform(scene, sun, placement, error);
engine->set_node_light(scene, sun,
                       {.color = {1.0F, 0.9F, 0.8F}, .intensity = 3.0F,
                        .cast_shadows = true},
                       error);
```

Check each returned `EngineStatus` as in the complete example.

Imported meshes and the active camera come from `load_scene`; enumerate them with `meshes`, `lights`, and `active_camera`. Geometry cannot be created through the API, so a run-time-built Scene carries lights and transforms but no imported meshes.

## Settings and defaults

| Setting | API | Default | Scope | Legal before `initialize` |
|---|---|---|---|---|
| MSAA samples | `set_msaa_samples` / `msaa_samples` | 4 | Engine; persists across shutdown | Yes |
| Exposure | `set_scene_exposure` | 1.0 | Scene | Yes |
| Bloom intensity | `set_scene_bloom_intensity` | 0.0 | Scene | Yes |
| Environment load | `load_environment` | none | Scene | No; needs an initialized engine |
| Environment clear | `clear_scene_environment` | none | Scene | Yes |
| Environment intensity | `set_scene_environment_intensity` | 1.0 | Scene | Yes |
| Environment rotation | `set_scene_environment_rotation` | 0 radians | Scene | Yes |

Exposure is a finite, positive scale applied before tone mapping. Bloom intensity is finite and non-negative; zero leaves the tone-mapped image unchanged. Environment intensity and rotation scale and turn the light and Skybox; they persist across Environment replacement and clear. MSAA accepts 1, 2, 4, or 8 and is clamped to what the device supports.

Every value setter validates its input: invalid values, invalid scene handles, and handles that are stale or belong to another engine return `EngineStatus::InvalidArgument` with a descriptive error.

## Errors and failure behaviour

Calls return an `EngineStatus` and fill a `std::string& error` on failure; the string is cleared first and left empty on success. The statuses are `Ok`, `InvalidArgument`, `NotInitialized`, `AlreadyInitialized`, `UnsupportedPlatform`, `VulkanError`, `IoError`, and `AssetError`. Operational failures are not exceptions. `Window::create` and `Window::set_size` report with a `bool` and an error string instead.

A Vulkan failure during a frame returns `VulkanError` with the failing call and `VkResult`, and stops rendering: later frames return that same failure until `shutdown` and `initialize`, even while the window is minimized. Aurora does not recover a lost device or surface, so a host that wants to continue restarts the engine. See [Status](status.md#failure-behaviour) and [ADR-0014](../adr/0014-fail-well-without-device-lost-recovery.md) for the boundary.

## Handles and lifetimes

Scene, node, mesh, and Environment handles are opaque 64-bit values; default-constructed handles are invalid. Scene IDs come from one process-wide counter and are never reused, and node and mesh handles encode their owning scene. A handle becomes invalid when its scene is destroyed or the engine shuts down; an Environment handle also becomes invalid when its Environment is replaced or cleared. Passing an invalid, stale, or foreign handle returns `InvalidArgument` rather than touching another object.

## Rendering

`render_scene` is the full path: it draws the Scene's Environment, geometry, shadows, bloom, and tone mapping into the window. `render_frame` is the clear-only path that writes the swapchain directly; it is useful as a lifecycle check but does not draw a Scene.

While the window is minimized, both calls do nothing and return `Ok`, unless a frame has already failed; then the latched failure is returned. Forward resizes from the window callback with `Engine::resize`; a zero size pauses rendering until a non-zero size arrives.

## Where next

- [Architecture](architecture.md) — what the engine does with those calls.
- [Asset support](asset-support.md) — the glTF, image, and Environment content Aurora accepts.
