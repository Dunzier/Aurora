#pragma once

#include <aurora/engine.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "harness.hpp"
#include "pixel_probe.hpp"

// The shared real-window scenario for ibl-occlusion.glb. Without an
// Environment the quad's two halves match; with one, the unoccluded half
// brightens and the occluded half does not; rotating the Environment changes
// the indirect light; clearing restores the direct-light-only result.
//
// `capture` returns one window sample at a client-relative x fraction. Pixel
// types expose 8-bit red, green, and blue members.
template <typename Pixel, typename Capture>
void run_ibl_occlusion_scenario(aurora::Engine& engine, aurora::SceneHandle scene,
                                const std::filesystem::path& environment_path, Capture capture,
                                double occluded_x = 0.43, double unoccluded_x = 0.57) {
    using aurora::test::pixel_distance;
    using aurora::test::pixel_level;
    using aurora::test::wait_for_settled_pixel;

    std::string error;
    const auto sample = [&](double x_fraction,
                            std::optional<Pixel> previous) -> std::optional<Pixel> {
        return wait_for_settled_pixel([&]() -> std::optional<Pixel> { return capture(x_fraction); },
                                      std::move(previous));
    };

    // Without an Environment there is no indirect light, so the occlusion
    // channel changes nothing and both halves match.
    for (int frame = 0; frame < 3; ++frame) {
        CHECK(engine.render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<Pixel> direct_left = sample(occluded_x, std::nullopt);
    const std::optional<Pixel> direct_right = sample(unoccluded_x, std::nullopt);
    CHECK(direct_left.has_value());
    CHECK(direct_right.has_value());
    if (direct_left.has_value() && direct_right.has_value()) {
        CHECK(pixel_distance(*direct_left, *direct_right) <= 12);
    }

    // The Environment brightens the unoccluded half, and the occlusion channel
    // suppresses only its indirect light.
    aurora::EnvironmentHandle environment;
    CHECK(engine.load_environment(scene, environment_path.string(), environment, error) ==
          aurora::EngineStatus::Ok);
    CHECK(engine.set_scene_environment_intensity(scene, 4.0F, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < 3; ++frame) {
        CHECK(engine.render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    // The unoccluded half's capture also proves the compositor has presented
    // the Environment frame; the occluded half is sampled after it.
    const std::optional<Pixel> lit_right = sample(unoccluded_x, direct_right);
    const std::optional<Pixel> lit_left = sample(occluded_x, std::nullopt);
    CHECK(lit_left.has_value());
    CHECK(lit_right.has_value());
    if (direct_right.has_value() && lit_right.has_value()) {
        CHECK(pixel_level(*lit_right) > pixel_level(*direct_right) + 20);
    }
    if (lit_left.has_value() && lit_right.has_value()) {
        CHECK(pixel_level(*lit_right) > pixel_level(*lit_left) + 20);
    }

    // Rotating the Environment moves the sky's bright lobe away from the
    // quad's normal, so the indirect light changes.
    CHECK(engine.set_scene_environment_rotation(scene, 3.14159265F, error) ==
          aurora::EngineStatus::Ok);
    for (int frame = 0; frame < 3; ++frame) {
        CHECK(engine.render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<Pixel> rotated_right = sample(unoccluded_x, lit_right);
    CHECK(rotated_right.has_value());
    if (lit_right.has_value() && rotated_right.has_value()) {
        CHECK(pixel_distance(*lit_right, *rotated_right) > 20);
    }

    // Clearing the Environment removes indirect light and restores equality.
    CHECK(engine.set_scene_environment_rotation(scene, 0.0F, error) == aurora::EngineStatus::Ok);
    CHECK(engine.clear_scene_environment(scene, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < 3; ++frame) {
        CHECK(engine.render_scene(scene, error) == aurora::EngineStatus::Ok);
    }
    const std::optional<Pixel> cleared_right = sample(unoccluded_x, rotated_right);
    const std::optional<Pixel> cleared_left = sample(occluded_x, std::nullopt);
    CHECK(cleared_left.has_value());
    CHECK(cleared_right.has_value());
    if (cleared_left.has_value() && cleared_right.has_value()) {
        CHECK(pixel_distance(*cleared_left, *cleared_right) <= 12);
    }
}
