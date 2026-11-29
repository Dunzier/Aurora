#version 450

layout(push_constant) uniform PushConstants {
    mat4 camera_world;
    vec4 projection;  // x = tan(half fov x), y = tan(half fov y), z = orthographic
    vec4 settings;    // x = intensity, y = rotation, z = width, w = height
} push;

layout(set = 0, binding = 0) uniform samplerCube environment_map;

layout(location = 0) out vec4 out_color;

void main() {
    // Framebuffer coordinates grow downward; the renderer flips Y in the
    // viewport, so the top of the frame is clip-space +Y.
    vec2 ndc = vec2(gl_FragCoord.x / push.settings.z * 2.0 - 1.0,
                    1.0 - gl_FragCoord.y / push.settings.w * 2.0);
    vec3 view_direction = vec3(0.0, 0.0, -1.0);
    if (push.projection.z == 0.0) {
        view_direction = vec3(ndc.x * push.projection.x, ndc.y * push.projection.y, -1.0);
    }
    vec3 direction = normalize(mat3(push.camera_world) * view_direction);

    // Rotate the sampled direction about +Y so hosts can align a captured
    // Environment with an authored Scene without re-running the precompute.
    float cosine = cos(push.settings.y);
    float sine = sin(push.settings.y);
    direction = vec3(cosine * direction.x + sine * direction.z, direction.y,
                     -sine * direction.x + cosine * direction.z);

    out_color = vec4(texture(environment_map, direction).rgb * push.settings.x, 1.0);
}
