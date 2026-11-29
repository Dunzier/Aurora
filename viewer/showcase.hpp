#pragma once

namespace aurora::viewer {

// The bundled Showcase and Environment the Viewer presents with no arguments,
// relative to the working directory.
inline constexpr char kShowcaseScenePath[] = "assets/showcase/ibl-showcase.glb";
inline constexpr char kShowcaseEnvironmentPath[] =
    "assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr";

// The Scene settings the Viewer applies after loading. The tuned values are
// for the bundled Showcase and Environment only: the rotation moves the
// Environment's sun (azimuth 34.2 degrees in its image) to world azimuth 0,
// where the Showcase's authored camera puts the synthesized key light.
struct SceneSettings {
    float exposure = 1.0f;
    float environment_intensity = 1.0f;
    float environment_rotation = 0.0f;
    float bloom_intensity = 0.0f;
};

inline constexpr SceneSettings kShowcaseSettings{
    .exposure = 0.9f,
    .environment_intensity = 0.6f,
    .environment_rotation = 0.596902604f,
    .bloom_intensity = 0.5f,
};

// The focus distance auto-orbit uses, tuned on the Showcase's authored
// camera-to-target distance (its floor centre at y = 1). An orbited scene of
// any kind places its focus point this far ahead of the authored camera and
// turns about +Y through it, preserving the authored elevation and radius.
inline constexpr float kOrbitFocusDistance = 7.9445595f;

}  // namespace aurora::viewer
