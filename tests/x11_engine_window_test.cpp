#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <X11/Xlib.h>

#include "harness.hpp"
#include "ibl_occlusion_scenario.hpp"
#include "pixel_probe.hpp"
#include "render_probes.hpp"
#include "x11_test_utils.hpp"

namespace {

constexpr int kFramesPerSize = 3;

}  // namespace

AURORA_TEST(engine_initializes_and_renders_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 engine test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    const aurora::EngineStatus status = engine->initialize(desc, error);
    CHECK(status == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    if (status != aurora::EngineStatus::Ok) {
        engine->shutdown();
        window->close();
        return;
    }

    CHECK(!engine->device().name.empty());
    CHECK(!engine->gpu_timing().available);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    }

    const aurora::GpuTiming& clear_timing = engine->gpu_timing();
    CHECK(clear_timing.available);
    CHECK(clear_timing.total_milliseconds >= 0.0);
    CHECK_EQ(clear_timing.passes.size(), std::size_t{1});
    if (clear_timing.passes.size() == 1) {
        CHECK_STR_EQ(clear_timing.passes[0].name, "clear");
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_loads_and_renders_a_scene_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 scene test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "BoxTextured/glTF-Binary/BoxTextured.glb";
    aurora::SceneHandle scene;
    error.clear();
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    CHECK(error.empty());
    CHECK(scene);
    CHECK(engine->active_camera(scene));
    CHECK_EQ(engine->meshes(scene).size(), std::size_t{1});

    CHECK(engine->set_scene_exposure(scene, 2.0f, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    const aurora::GpuTiming& scene_timing = engine->gpu_timing();
    CHECK(scene_timing.available);
    CHECK(scene_timing.total_milliseconds >= 0.0);
    CHECK_EQ(scene_timing.passes.size(), std::size_t{5});
    if (scene_timing.passes.size() == 5) {
        CHECK_STR_EQ(scene_timing.passes[0].name, "shadow");
        CHECK_STR_EQ(scene_timing.passes[1].name, "opaque");
        CHECK_STR_EQ(scene_timing.passes[2].name, "resolve");
        CHECK_STR_EQ(scene_timing.passes[3].name, "bloom");
        CHECK_STR_EQ(scene_timing.passes[4].name, "tonemap");
    }

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display != nullptr) {
        const auto xwindow = static_cast<::Window>(window->native_handle().value);
        CHECK(resize_x11_window(display, xwindow, 500, 400));
        CHECK(engine->resize({500, 400}, error) == aurora::EngineStatus::Ok);
        CHECK(engine->set_scene_exposure(scene, 0.5f, error) == aurora::EngineStatus::Ok);
        for (int frame = 0; frame < kFramesPerSize; ++frame) {
            CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
        }
        XCloseDisplay(display);
    }

    error.clear();
    CHECK(engine->render_scene(aurora::SceneHandle{}, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    engine->shutdown();
    CHECK(engine->meshes(scene).empty());
    window->close();
}

AURORA_TEST(engine_changes_the_msaa_sample_count_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 MSAA test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/solid.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    // Turning multisampling off recreates the targets and pipelines before the
    // next frame and keeps presenting the scene.
    error.clear();
    CHECK(engine->set_msaa_samples(1, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{1});
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    // A higher count is clamped to what the device supports and still renders.
    error.clear();
    CHECK(engine->set_msaa_samples(8, error) == aurora::EngineStatus::Ok);
    const std::uint32_t active = engine->msaa_samples();
    // The device's 4x support is established above, so eight samples clamps
    // to four or stays at eight.
    CHECK(active == 4 || active == 8);
    CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_msaa_smooths_scene_edges_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 MSAA probe test", .size = {480, 320}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    CHECK(engine->set_msaa_samples(1, error) == aurora::EngineStatus::Ok);
    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);

    Display* display = reinterpret_cast<Display*>(window->native_handle().connection);
    const ::Window xwindow = static_cast<::Window>(window->native_handle().value);
    const auto capture = [&]() -> std::optional<aurora::test::ProbeImage> {
        aurora::test::ProbeImage image;
        if (!capture_x11_image(display, xwindow, image)) {
            return std::nullopt;
        }
        static_cast<void>(window->pump_events());
        return image;
    };

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<aurora::test::ProbeImage> single_sample =
        aurora::test::wait_for_settled_image(capture);

    CHECK(engine->set_msaa_samples(4, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<aurora::test::ProbeImage> multisampled =
        aurora::test::wait_for_settled_image(capture);

    CHECK(single_sample.has_value());
    CHECK(multisampled.has_value());
    if (single_sample.has_value() && multisampled.has_value()) {
        const aurora::test::MsaaMeasurement probe = aurora::test::measure_msaa(
            *single_sample, *multisampled, 0.68, 0.15, 0.92, 0.52, 0.80, 0.33, 0.95, 0.05);
        CHECK(probe.max_edge_difference >= 16);
        CHECK(probe.differing_pixels >= 20);
        CHECK(probe.variation_multi < probe.variation_single);
        CHECK(probe.interior_difference <= 8);
        CHECK(probe.background_difference <= 8);
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_bloom_bleeds_into_its_neighbourhood_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 bloom test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);

    Display* display = reinterpret_cast<Display*>(window->native_handle().connection);
    const ::Window xwindow = static_cast<::Window>(window->native_handle().value);
    const auto capture = [&]() -> std::optional<aurora::test::ProbeImage> {
        aurora::test::ProbeImage image;
        if (!capture_x11_image(display, xwindow, image)) {
            return std::nullopt;
        }
        static_cast<void>(window->pump_events());
        return image;
    };

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/lit-shadow.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    aurora::NodeHandle light_node;
    CHECK(engine->create_node(scene, {}, light_node, error) == aurora::EngineStatus::Ok);
    CHECK(engine->set_node_light(scene, light_node,
                                 aurora::DirectionalLight{.color = {1.0F, 1.0F, 1.0F},
                                                          .intensity = 12.566370614F,
                                                          .cast_shadows = false},
                                 error) == aurora::EngineStatus::Ok);

    const auto present = [&](float bloom_intensity) {
        CHECK(engine->set_scene_bloom_intensity(scene, bloom_intensity, error) ==
              aurora::EngineStatus::Ok);
        for (int frame = 0; frame < kFramesPerSize; ++frame) {
            CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
        }
    };
    present(0.0F);
    const std::optional<aurora::test::ProbeImage> flat =
        aurora::test::wait_for_settled_image(capture);
    present(1.0F);
    const std::optional<aurora::test::ProbeImage> bloomed =
        aurora::test::wait_for_settled_image(capture);

    CHECK(flat.has_value());
    CHECK(bloomed.has_value());
    if (flat.has_value() && bloomed.has_value()) {
        const aurora::test::BloomMeasurement probe =
            aurora::test::measure_bloom(*flat, *bloomed, 0.20, 0.02, 0.80, 0.06);
        CHECK(probe.max_gain >= 8);
        CHECK(probe.dark_change <= 16);
        CHECK(probe.dark_red <= 90);
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_loads_replaces_and_clears_an_environment_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 environment test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/solid.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);
    CHECK(!engine->environment(scene));

    const std::filesystem::path fixture =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl-sky.hdr";
    aurora::EnvironmentHandle environment;
    error.clear();
    CHECK(engine->load_environment(scene, fixture.string(), environment, error) ==
          aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(environment);
    CHECK(engine->environment(scene) == environment);

    // Settings are legal with an Environment attached and do not rerun the
    // precompute.
    CHECK(engine->set_scene_environment_intensity(scene, 2.0F, error) == aurora::EngineStatus::Ok);
    CHECK(engine->set_scene_environment_rotation(scene, 1.25F, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    // The Environment adds the skybox pass between shadow and opaque, and the
    // resolved scene path keeps the resolve pass before tone mapping.
    const aurora::GpuTiming& environment_timing = engine->gpu_timing();
    CHECK(environment_timing.available);
    CHECK_EQ(environment_timing.passes.size(), std::size_t{6});
    if (environment_timing.passes.size() == 6) {
        CHECK_STR_EQ(environment_timing.passes[0].name, "shadow");
        CHECK_STR_EQ(environment_timing.passes[1].name, "skybox");
        CHECK_STR_EQ(environment_timing.passes[2].name, "opaque");
        CHECK_STR_EQ(environment_timing.passes[3].name, "resolve");
        CHECK_STR_EQ(environment_timing.passes[4].name, "bloom");
        CHECK_STR_EQ(environment_timing.passes[5].name, "tonemap");
    }

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        engine->shutdown();
        window->close();
        return;
    }
    const auto xwindow = static_cast<::Window>(window->native_handle().value);

    // Captures the background above the centred red quad once the server has
    // settled on a stable image.
    const auto capture_pixel = [&]() -> std::optional<X11Pixel> {
        X11Pixel sample;
        if (!capture_x11_pixel(display, xwindow, 0.08, 0.08, sample)) {
            return std::nullopt;
        }
        return sample;
    };
    const std::optional<X11Pixel> sky_pixel =
        aurora::test::wait_for_settled_pixel(capture_pixel, std::optional<X11Pixel>{});
    CHECK(sky_pixel.has_value());

    // Intensity scales the Skybox without rerunning the precompute.
    CHECK(engine->set_scene_environment_intensity(scene, 0.5F, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<X11Pixel> dim_pixel =
        aurora::test::wait_for_settled_pixel(capture_pixel, sky_pixel);
    CHECK(dim_pixel.has_value());
    if (sky_pixel.has_value() && dim_pixel.has_value()) {
        CHECK(aurora::test::pixel_distance(*sky_pixel, *dim_pixel) > 20);
        CHECK(aurora::test::pixel_level(*dim_pixel) < aurora::test::pixel_level(*sky_pixel));
    }
    CHECK(engine->set_scene_environment_intensity(scene, 2.0F, error) == aurora::EngineStatus::Ok);

    // A second load replaces the Environment: the new handle differs and the
    // previous one no longer matches the Scene.
    aurora::EnvironmentHandle replacement;
    error.clear();
    CHECK(engine->load_environment(scene, fixture.string(), replacement, error) ==
          aurora::EngineStatus::Ok);
    CHECK(replacement != environment);
    CHECK(engine->environment(scene) == replacement);

    // A failed replacement leaves the previous Environment attached.
    aurora::EnvironmentHandle failed;
    const std::filesystem::path missing =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/no-such-environment.hdr";
    error.clear();
    CHECK(engine->load_environment(scene, missing.string(), failed, error) ==
          aurora::EngineStatus::IoError);
    CHECK(!error.empty());
    CHECK(!failed);
    CHECK(engine->environment(scene) == replacement);

    const std::filesystem::path not_hdr =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/solid.glb";
    error.clear();
    CHECK(engine->load_environment(scene, not_hdr.string(), failed, error) ==
          aurora::EngineStatus::AssetError);
    CHECK(!error.empty());
    CHECK(!failed);
    CHECK(engine->environment(scene) == replacement);

    // Clearing detaches and invalidates the handle; clearing again is a no-op.
    // The background then returns to the clear colour the skybox replaced.
    CHECK(engine->clear_scene_environment(scene, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(!engine->environment(scene));
    CHECK(engine->clear_scene_environment(scene, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<X11Pixel> clear_pixel =
        aurora::test::wait_for_settled_pixel(capture_pixel, sky_pixel);
    CHECK(clear_pixel.has_value());
    if (sky_pixel.has_value() && clear_pixel.has_value()) {
        CHECK(aurora::test::pixel_distance(*sky_pixel, *clear_pixel) > 20);
    }

    // Reattaching after a clear issues a fresh handle, and the skybox survives
    // a swapchain recreation.
    aurora::EnvironmentHandle reattached;
    CHECK(engine->load_environment(scene, fixture.string(), reattached, error) ==
          aurora::EngineStatus::Ok);
    CHECK(reattached != environment);
    CHECK(reattached != replacement);
    CHECK(engine->environment(scene) == reattached);

    CHECK(resize_x11_window(display, xwindow, 500, 400));
    CHECK(engine->resize({500, 400}, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    // The recreated swapchain still shows the Skybox rather than the clear
    // colour, and the timing snapshot still names its pass.
    const std::optional<X11Pixel> resized_pixel =
        aurora::test::wait_for_settled_pixel(capture_pixel, clear_pixel);
    CHECK(resized_pixel.has_value());
    if (clear_pixel.has_value() && resized_pixel.has_value()) {
        CHECK(aurora::test::pixel_distance(*clear_pixel, *resized_pixel) > 20);
    }
    bool skybox_after_resize = false;
    for (const aurora::GpuPassTiming& pass : engine->gpu_timing().passes) {
        if (pass.name == "skybox") {
            skybox_after_resize = true;
        }
    }
    CHECK(skybox_after_resize);

    CHECK(engine->destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(!engine->environment(scene));
    error.clear();
    CHECK(engine->load_environment(scene, fixture.string(), reattached, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    // Shutdown releases every remaining Environment and invalidates handles.
    aurora::SceneHandle other;
    CHECK(engine->create_scene(other, error) == aurora::EngineStatus::Ok);
    CHECK(engine->load_environment(other, fixture.string(), reattached, error) ==
          aurora::EngineStatus::Ok);
    CHECK(engine->environment(other) == reattached);
    engine->shutdown();
    CHECK(!engine->environment(other));

    window->close();
    XCloseDisplay(display);
}

AURORA_TEST(engine_ibl_brightens_and_occlusion_scales_indirect_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 IBL test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl-occlusion.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        engine->shutdown();
        window->close();
        return;
    }
    const auto xwindow = static_cast<::Window>(window->native_handle().value);

    const auto capture = [&](double x_fraction) -> std::optional<X11Pixel> {
        X11Pixel frame;
        if (!capture_x11_pixel(display, xwindow, x_fraction, 0.5, frame)) {
            return std::nullopt;
        }
        return frame;
    };
    const std::filesystem::path fixture =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl-sky.hdr";
    run_ibl_occlusion_scenario<X11Pixel>(*engine, scene, fixture, capture);

    engine->shutdown();
    window->close();
    XCloseDisplay(display);
}

AURORA_TEST(engine_resizes_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 resize test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        engine->shutdown();
        window->close();
        return;
    }
    const auto xwindow = static_cast<::Window>(window->native_handle().value);

    CHECK(resize_x11_window(display, xwindow, 500, 400));
    const aurora::WindowSize resized{500, 400};
    CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    }

    // Resize without notifying the engine so the next acquire or present
    // reports the surface change and the explicit recovery path runs.
    CHECK(resize_x11_window(display, xwindow, 640, 480));
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
    XCloseDisplay(display);
}

AURORA_TEST(engine_can_initialize_again_after_shutdown_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 restart test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    for (int cycle = 0; cycle < 2; ++cycle) {
        const aurora::EngineStatus status = engine->initialize(desc, error);
        CHECK(status == aurora::EngineStatus::Ok);
        if (status != aurora::EngineStatus::Ok) {
            engine->shutdown();
            window->close();
            return;
        }
        CHECK(!engine->device().name.empty());
        CHECK(!engine->gpu_timing().available);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
        engine->shutdown();
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_pauses_while_an_x11_window_is_minimized) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 minimize test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    std::vector<aurora::WindowSize> forwarded;
    window->set_resize_callback([&engine, &forwarded](aurora::WindowSize size) {
        forwarded.push_back(size);
        std::string resize_error;
        engine->resize(size, resize_error);
    });

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        engine->shutdown();
        window->close();
        return;
    }
    const auto xwindow = static_cast<::Window>(window->native_handle().value);
    CHECK(wait_viewable(display, xwindow));
    CHECK(window->pump_events());

    // A window manager iconifies by unmapping the window; the backend reports
    // it as a zero resize and the engine pauses.
    CHECK(XUnmapWindow(display, xwindow) != 0);
    XSync(display, False);
    const auto minimized_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((forwarded.empty() || forwarded.back() != (aurora::WindowSize{0, 0})) &&
           std::chrono::steady_clock::now() < minimized_deadline) {
        if (!window->pump_events()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!forwarded.empty());
    if (!forwarded.empty()) {
        CHECK(forwarded.back() == (aurora::WindowSize{0, 0}));
    }
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    // Restoring maps the window again; the engine recreates the swapchain for
    // the restored size.
    CHECK(XMapWindow(display, xwindow) != 0);
    XSync(display, False);
    CHECK(wait_viewable(display, xwindow));
    const auto restored_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((forwarded.empty() || forwarded.back() == (aurora::WindowSize{0, 0})) &&
           std::chrono::steady_clock::now() < restored_deadline) {
        if (!window->pump_events()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!forwarded.empty());
    if (!forwarded.empty()) {
        CHECK(forwarded.back() == desc.size);
    }
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
    XCloseDisplay(display);
}
