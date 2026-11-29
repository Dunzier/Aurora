#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

#include "harness.hpp"
#include "ibl_occlusion_scenario.hpp"
#include "pixel_probe.hpp"
#include "render_probes.hpp"
#include "showcase.hpp"
#include "win32_test_utils.hpp"

namespace {

constexpr int kFramesPerSize = 3;

struct ClientSums {
    long long red = 0;
    long long green = 0;
    long long blue = 0;

    [[nodiscard]] long long total() const noexcept {
        return red + green + blue;
    }
};

// Runs `render`, then polls the presented client area until the channel sums
// settle and differ from `previous`. Keeps the window's message queue drained
// so DWM keeps compositing its content while the test polls.
template <typename Render>
[[nodiscard]] std::optional<ClientSums>
settled_client_sums(aurora::Window& window, std::optional<ClientSums> previous, Render&& render) {
    render();
    const auto capture = [&window]() -> std::optional<ClientSums> {
        aurora::test::WindowCapture frame;
        if (!aurora::test::capture_win32_window(window, frame)) {
            return std::nullopt;
        }
        static_cast<void>(window.pump_events());
        return ClientSums{frame.red_sum(), frame.green_sum(), frame.blue_sum()};
    };
    return aurora::test::wait_for_settled_value<ClientSums>(
        capture, previous, [](const ClientSums& left, const ClientSums& right) {
            return left.red == right.red && left.green == right.green && left.blue == right.blue;
        });
}

// Copies the client area of a Win32 capture into the platform-neutral form the
// shared bloom and MSAA probes measure.
aurora::test::ProbeImage probe_image(const aurora::test::WindowCapture& capture) {
    aurora::test::ProbeImage image;
    if (capture.client_width <= 0 || capture.client_height <= 0) {
        return image;
    }
    image.width = capture.client_width;
    image.height = capture.client_height;
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const aurora::test::WindowCapture::Sample sample =
                capture.sample((static_cast<double>(x) + 0.5) / image.width,
                               (static_cast<double>(y) + 0.5) / image.height);
            image.pixels[static_cast<std::size_t>(y) * image.width + x] =
                aurora::test::ProbePixel{sample.red, sample.green, sample.blue};
        }
    }
    return image;
}

std::optional<aurora::test::ProbeImage> capture_probe(aurora::Window& window) {
    aurora::test::WindowCapture capture;
    if (!aurora::test::capture_win32_window(window, capture)) {
        return std::nullopt;
    }
    static_cast<void>(window.pump_events());
    return probe_image(capture);
}

}  // namespace

AURORA_TEST(engine_initializes_renders_resizes_and_shuts_down_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora engine test", .size = {320, 240}, .visible = false}, error);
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

    // Timestamps are read after the frame fence, so the snapshot becomes
    // available once a clear frame has completed.
    const aurora::GpuTiming& clear_timing = engine->gpu_timing();
    CHECK(clear_timing.available);
    CHECK(clear_timing.total_milliseconds >= 0.0);
    CHECK_EQ(clear_timing.passes.size(), std::size_t{1});
    if (clear_timing.passes.size() == 1) {
        CHECK_STR_EQ(clear_timing.passes[0].name, "clear");
    }

    const aurora::WindowSize first_resize = aurora::test::resize_win32_window(*window, 500, 400);
    CHECK(first_resize.width > 0 && first_resize.height > 0);
    CHECK(engine->resize(first_resize, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    }

    const aurora::WindowSize second_resize = aurora::test::resize_win32_window(*window, 400, 300);
    CHECK(second_resize.width > 0 && second_resize.height > 0);
    CHECK(engine->resize(second_resize, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    // Resize the window without telling the engine so the next acquire or
    // present reports out-of-date and the explicit recovery path runs.
    const aurora::WindowSize untracked_resize =
        aurora::test::resize_win32_window(*window, 640, 480);
    CHECK(untracked_resize.width > 0 && untracked_resize.height > 0);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    error.clear();
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::AlreadyInitialized);
    CHECK(!error.empty());

    engine->shutdown();
    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_skips_frames_while_the_window_is_minimized) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora minimize test", .size = {320, 240}, .visible = false}, error);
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

    // A negative dimension is invalid host input, not a minimized window.
    error.clear();
    CHECK(engine->resize({-1, 480}, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    CHECK(engine->resize({0, 0}, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    CHECK(engine->resize(desc.size, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_loads_and_renders_a_scene_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora scene test", .size = {320, 240}, .visible = false}, error);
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
    CHECK_EQ(engine->meshes(scene).size(), std::size_t{1});
    CHECK(engine->active_camera(scene));

    // Exposure is scene state applied by the tone-mapping pass; changing it
    // between frames is legal and keeps the stable pass order.
    CHECK(engine->set_scene_exposure(scene, 2.0f, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    // A synthesized key light makes the imported scene shadow-casting, and the
    // multisampled scene path resolves into the HDR target, so its frames
    // carry the stable shadow, opaque, resolve, bloom, and tonemap passes.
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

    const aurora::WindowSize resized = aurora::test::resize_win32_window(*window, 500, 400);
    CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
    CHECK(engine->set_scene_exposure(scene, 0.5f, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    error.clear();
    CHECK(engine->render_scene(aurora::SceneHandle{}, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    engine->shutdown();
    CHECK(engine->meshes(scene).empty());
    window->close();
}

AURORA_TEST(engine_renders_scene_frames_with_the_requested_msaa_sample_count) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora MSAA count test", .size = {320, 240}, .visible = false}, error);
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
    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "BoxTextured/glTF-Binary/BoxTextured.glb";

    // One sample is the pre-MSAA path: the scene renders directly into the HDR
    // image, so the frame plan has no resolve pass.
    CHECK(engine->set_msaa_samples(1, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{1});
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{1});

    aurora::SceneHandle single_sample_scene;
    CHECK(engine->load_scene(asset.string(), single_sample_scene, error) ==
          aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(single_sample_scene, error) == aurora::EngineStatus::Ok);
    }
    const aurora::GpuTiming& single_sample_timing = engine->gpu_timing();
    CHECK(single_sample_timing.available);
    CHECK_EQ(single_sample_timing.passes.size(), std::size_t{4});
    if (single_sample_timing.passes.size() == 4) {
        CHECK_STR_EQ(single_sample_timing.passes[0].name, "shadow");
        CHECK_STR_EQ(single_sample_timing.passes[1].name, "opaque");
        CHECK_STR_EQ(single_sample_timing.passes[2].name, "bloom");
        CHECK_STR_EQ(single_sample_timing.passes[3].name, "tonemap");
    }
    engine->shutdown();

    // Four samples, the default, renders into multisampled colour and depth and
    // resolves into the HDR image before tone mapping.
    error.clear();
    CHECK(engine->set_msaa_samples(4, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});

    aurora::SceneHandle multisample_scene;
    CHECK(engine->load_scene(asset.string(), multisample_scene, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(multisample_scene, error) == aurora::EngineStatus::Ok);
    }
    const aurora::GpuTiming& multisample_timing = engine->gpu_timing();
    CHECK(multisample_timing.available);
    CHECK_EQ(multisample_timing.passes.size(), std::size_t{5});
    if (multisample_timing.passes.size() == 5) {
        CHECK_STR_EQ(multisample_timing.passes[0].name, "shadow");
        CHECK_STR_EQ(multisample_timing.passes[1].name, "opaque");
        CHECK_STR_EQ(multisample_timing.passes[2].name, "resolve");
        CHECK_STR_EQ(multisample_timing.passes[3].name, "bloom");
        CHECK_STR_EQ(multisample_timing.passes[4].name, "tonemap");
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_changes_the_msaa_sample_count_while_initialized) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora MSAA change test", .size = {320, 240}, .visible = false}, error);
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

    // Turning multisampling off recreates the HDR target before the next frame
    // and keeps presenting the scene.
    error.clear();
    CHECK(engine->set_msaa_samples(1, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{1});
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    // The recreated target follows the swapchain through the next resize.
    const aurora::WindowSize resized = aurora::test::resize_win32_window(*window, 400, 300);
    CHECK(resized.width > 0 && resized.height > 0);
    CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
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

AURORA_TEST(engine_msaa_smooths_scene_edges_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora MSAA probe test", .size = {480, 320}, .visible = true}, error);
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

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<aurora::test::ProbeImage> single_sample =
        aurora::test::wait_for_settled_image([&window] { return capture_probe(*window); });

    CHECK(engine->set_msaa_samples(4, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<aurora::test::ProbeImage> multisampled =
        aurora::test::wait_for_settled_image([&window] { return capture_probe(*window); });

    CHECK(single_sample.has_value());
    CHECK(multisampled.has_value());
    if (single_sample.has_value() && multisampled.has_value()) {
        // The right-hand red sphere's silhouette sits near x 0.69-0.91 and
        // y 0.17-0.49 at the 3:2 client aspect the fixture documents. Its
        // interior and the sky corner must not change with the sample count.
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

AURORA_TEST(engine_bloom_brightens_the_image_around_bright_highlights_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora bloom test", .size = {320, 240}, .visible = true}, error);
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
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/lit-shadow.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);

    // A strong extra light pushes the lit floor and occluder above the fixed
    // bloom threshold, so the glow is measurable while the clear band above
    // the floor stays dark.
    aurora::NodeHandle light_node;
    CHECK(engine->create_node(scene, {}, light_node, error) == aurora::EngineStatus::Ok);
    CHECK(engine->set_node_light(scene, light_node,
                                 aurora::DirectionalLight{.color = {1.0F, 1.0F, 1.0F},
                                                          .intensity = 12.566370614F,
                                                          .cast_shadows = false},
                                 error) == aurora::EngineStatus::Ok);

    // Bloom adds red light around the lit geometry, so a higher intensity must
    // raise the settled red sum of the presented client area.
    const auto presented = [&](std::optional<ClientSums> previous, float bloom_intensity) {
        return settled_client_sums(*window, previous, [&] {
            CHECK(engine->set_scene_bloom_intensity(scene, bloom_intensity, error) ==
                  aurora::EngineStatus::Ok);
            for (int frame = 0; frame < kFramesPerSize; ++frame) {
                CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
            }
        });
    };

    const std::optional<ClientSums> flat = presented(std::nullopt, 0.0F);
    const std::optional<aurora::test::ProbeImage> flat_image =
        aurora::test::wait_for_settled_image([&window] { return capture_probe(*window); });
    const std::optional<ClientSums> bloomed = presented(flat, 1.0F);
    const std::optional<aurora::test::ProbeImage> bloomed_image =
        aurora::test::wait_for_settled_image([&window] { return capture_probe(*window); });
    CHECK(flat.has_value());
    CHECK(bloomed.has_value());
    CHECK(flat_image.has_value());
    CHECK(bloomed_image.has_value());
    if (flat.has_value() && bloomed.has_value()) {
        // The glow adds materially more red than the flat image, not just a
        // capture-level difference.
        CHECK(bloomed->red > flat->red + flat->red / 100);
    }
    if (flat_image.has_value() && bloomed_image.has_value()) {
        // The capture shows the glow arriving outside a saturated highlight
        // while the blue clear band above the floor does not pick up red.
        const aurora::test::BloomMeasurement probe =
            aurora::test::measure_bloom(*flat_image, *bloomed_image, 0.20, 0.02, 0.80, 0.06);
        CHECK(probe.max_gain >= 8);
        CHECK(probe.dark_change <= 16);
        CHECK(probe.dark_red <= 90);
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_showcase_blooms_with_the_tuned_intensity_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora showcase bloom test", .size = {320, 240}, .visible = true}, error);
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
        std::filesystem::path(AURORA_ASSETS_DIR) / "showcase/ibl-showcase.glb";
    const std::filesystem::path environment =
        std::filesystem::path(AURORA_ASSETS_DIR) /
        "environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    aurora::EnvironmentHandle baked;
    CHECK(engine->load_environment(scene, environment.string(), baked, error) ==
          aurora::EngineStatus::Ok);
    CHECK(engine->set_scene_exposure(scene, aurora::viewer::kShowcaseSettings.exposure, error) ==
          aurora::EngineStatus::Ok);
    CHECK(engine->set_scene_environment_intensity(
              scene, aurora::viewer::kShowcaseSettings.environment_intensity, error) ==
          aurora::EngineStatus::Ok);
    CHECK(engine->set_scene_environment_rotation(
              scene, aurora::viewer::kShowcaseSettings.environment_rotation, error) ==
          aurora::EngineStatus::Ok);

    const auto presented = [&](std::optional<ClientSums> previous, float bloom_intensity) {
        return settled_client_sums(*window, previous, [&] {
            CHECK(engine->set_scene_bloom_intensity(scene, bloom_intensity, error) ==
                  aurora::EngineStatus::Ok);
            for (int frame = 0; frame < kFramesPerSize; ++frame) {
                CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
            }
        });
    };

    // The Showcase's sky and chrome highlights exceed the fixed threshold, so
    // the tuned intensity must add visible energy to the presented image.
    const std::optional<ClientSums> flat = presented(std::nullopt, 0.0F);
    const std::optional<ClientSums> bloomed =
        presented(flat, aurora::viewer::kShowcaseSettings.bloom_intensity);
    CHECK(flat.has_value());
    CHECK(bloomed.has_value());
    if (flat.has_value() && bloomed.has_value()) {
        CHECK(bloomed->total() > flat->total() + flat->total() / 100);
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_loads_replaces_and_clears_an_environment_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora environment test", .size = {320, 240}, .visible = true}, error);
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

    // Captures the background above the centred red quad once the compositor
    // has settled on a stable image.
    using Sample = aurora::test::WindowCapture::Sample;
    const auto capture_pixel = [&]() -> std::optional<Sample> {
        aurora::test::WindowCapture capture;
        if (!aurora::test::capture_win32_window(*window, capture)) {
            return std::nullopt;
        }
        return capture.sample(0.08, 0.08);
    };
    const std::optional<Sample> sky_pixel =
        aurora::test::wait_for_settled_pixel(capture_pixel, std::optional<Sample>{});
    CHECK(sky_pixel.has_value());

    // Intensity scales the Skybox without rerunning the precompute.
    CHECK(engine->set_scene_environment_intensity(scene, 0.5F, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<Sample> dim_pixel =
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
    const std::optional<Sample> clear_pixel =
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

    const aurora::WindowSize resized = aurora::test::resize_win32_window(*window, 500, 400);
    CHECK(resized.width > 0 && resized.height > 0);
    CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    // The recreated swapchain still shows the Skybox rather than the clear
    // colour, and the timing snapshot still names its pass.
    const std::optional<Sample> resized_pixel =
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

    // Scene destruction releases the Environment and makes its Scene handle
    // stale.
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
}

AURORA_TEST(engine_ibl_brightens_and_occlusion_scales_indirect_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora IBL test", .size = {320, 240}, .visible = true}, error);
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

    // The fixture is one quad whose left half is occluded and right half is
    // not; the camera puts those halves at x = 0.43 and 0.57.
    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl-occlusion.glb";
    aurora::SceneHandle scene;
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);

    using Sample = aurora::test::WindowCapture::Sample;
    const auto capture = [&](double x_fraction) -> std::optional<Sample> {
        aurora::test::WindowCapture frame;
        if (!aurora::test::capture_win32_window(*window, frame)) {
            return std::nullopt;
        }
        return frame.sample(x_fraction, 0.5);
    };
    const std::filesystem::path fixture =
        std::filesystem::path(AURORA_ASSETS_DIR) / "fixtures/ibl-sky.hdr";
    run_ibl_occlusion_scenario<Sample>(*engine, scene, fixture, capture);

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_exposure_changes_the_presented_image_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora exposure test", .size = {320, 240}, .visible = true}, error);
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

    // Renders the centre-filling red fixture at `exposure`, then polls the
    // presented centre pixel until the compositor has settled on an image that
    // differs from `previous_red`. FIFO presentation and DWM composition finish
    // after render_scene returns, so the capture is polled rather than sampled
    // once. Returns nullopt when no settled image appears before the deadline.
    const auto presented_red = [&](float exposure,
                                   std::optional<int> previous_red) -> std::optional<int> {
        CHECK(engine->set_scene_exposure(scene, exposure, error) == aurora::EngineStatus::Ok);
        for (int frame = 0; frame < kFramesPerSize; ++frame) {
            CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        std::optional<int> settled;
        while (std::chrono::steady_clock::now() < deadline) {
            aurora::test::WindowCapture capture;
            if (aurora::test::capture_win32_window(*window, capture)) {
                const int red = capture.sample(0.5, 0.5).red;
                if (settled.has_value() && *settled == red &&
                    (!previous_red.has_value() || *previous_red != red)) {
                    return settled;
                }
                settled = red;
            }
            // Keep the window's message queue drained so DWM keeps compositing
            // its presented content while the test polls.
            static_cast<void>(window->pump_events());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return std::nullopt;
    };

    const std::optional<int> dark_red = presented_red(0.2f, std::nullopt);
    const std::optional<int> bright_red =
        dark_red.has_value() ? presented_red(4.0f, dark_red) : std::nullopt;
    CHECK(dark_red.has_value());
    CHECK(bright_red.has_value());
    if (dark_red.has_value() && bright_red.has_value()) {
        // Exposure scales the linear image before the ACES curve, so the same
        // scene must present materially brighter at the higher exposure.
        CHECK(*bright_red > *dark_red + 40);
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_survives_a_minimized_surface_without_a_resize_notification) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora minimized surface test", .size = {320, 240}, .visible = false}, error);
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

    // Minimize the window without telling the engine; the surface itself has
    // no drawable area, so frames are skipped until the window is restored.
    const HWND hwnd = reinterpret_cast<HWND>(window->native_handle().value);
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    ShowWindow(hwnd, SW_RESTORE);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    ShowWindow(hwnd, SW_HIDE);

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_can_initialize_again_after_shutdown) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora restart test", .size = {320, 240}, .visible = false}, error);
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

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "BoxTextured/glTF-Binary/BoxTextured.glb";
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
        // Render a shadow-casting scene so the recreated depth/shadow images
        // and frame descriptor set are exercised, not just the clear path.
        aurora::SceneHandle scene;
        CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
        CHECK(scene);
        for (int frame = 0; frame < kFramesPerSize; ++frame) {
            CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
        }
        engine->shutdown();
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_survives_repeated_open_resize_close_cycles) {
    for (int cycle = 0; cycle < 3; ++cycle) {
        std::string error;
        const auto window = aurora::Window::create(
            {.title = "Aurora cycle test", .size = {320, 240}, .visible = false}, error);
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
        if (status != aurora::EngineStatus::Ok) {
            engine->shutdown();
            window->close();
            return;
        }
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

        const aurora::WindowSize resized =
            aurora::test::resize_win32_window(*window, 400 + cycle * 50, 300 + cycle * 50);
        CHECK(resized.width > 0 && resized.height > 0);
        CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

        CHECK(engine->resize({0, 0}, error) == aurora::EngineStatus::Ok);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
        CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

        engine->shutdown();
        engine->shutdown();
        window->close();
    }
}
