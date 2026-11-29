// Shared helpers for the environment precompute. The face mapping inverts
// Vulkan's cubemap face selection, so sampling the prepared cube at a
// direction returns the equirectangular radiance for that direction.
#ifndef AURORA_IBL_COMMON_GLSL
#define AURORA_IBL_COMMON_GLSL

const float kIblPi = 3.14159265358979323846;

layout(push_constant) uniform PushConstants {
    int face;
    int output_size;
    int source_size;
    int source_height;
    float roughness;
} push;

// Vulkan cube layers are +X, -X, +Y, -Y, +Z, -Z. `uv` has its origin at the
// top-left of the rendered face, matching framebuffer coordinates.
vec3 ibl_face_direction(int face, vec2 uv) {
    float u = uv.x * 2.0 - 1.0;
    float v = uv.y * 2.0 - 1.0;
    vec3 direction;
    if (face == 0) {
        direction = vec3(1.0, -v, -u);
    } else if (face == 1) {
        direction = vec3(-1.0, -v, u);
    } else if (face == 2) {
        direction = vec3(u, 1.0, v);
    } else if (face == 3) {
        direction = vec3(u, -1.0, -v);
    } else if (face == 4) {
        direction = vec3(u, -v, 1.0);
    } else {
        direction = vec3(-u, -v, -1.0);
    }
    return normalize(direction);
}

// Equirectangular u spans longitude -180..+180 degrees with +Z at the centre
// and +X at u = 0.75; v spans latitude +90..-90 degrees from the top row down.
vec2 ibl_direction_to_equirect(vec3 direction) {
    return vec2(0.5 + atan(direction.x, direction.z) / (2.0 * kIblPi),
                0.5 - asin(clamp(direction.y, -1.0, 1.0)) / kIblPi);
}

vec2 ibl_hammersley(uint index, uint count) {
    uint bits = index;
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return vec2(float(index) / float(count), float(bits) * 2.3283064365386963e-10);
}

// Cosine-weighted hemisphere sample in a tangent frame whose +Z is the normal.
vec3 ibl_importance_sample_cosine(vec2 xi) {
    float phi = 2.0 * kIblPi * xi.x;
    float cos_theta = sqrt(1.0 - xi.y);
    float sin_theta = sqrt(xi.y);
    return vec3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);
}

vec3 ibl_importance_sample_ggx(vec2 xi, vec3 normal, float roughness) {
    float a = roughness * roughness;
    float phi = 2.0 * kIblPi * xi.x;
    float cos_theta = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y));
    float sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta));
    vec3 half_vector = vec3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);
    vec3 up = abs(normal.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, normal));
    vec3 bitangent = cross(normal, tangent);
    return normalize(tangent * half_vector.x + bitangent * half_vector.y + normal * half_vector.z);
}

float ibl_distribution_ggx(float n_dot_h, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denominator = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
    return a2 / (kIblPi * denominator * denominator);
}

float ibl_geometry_schlick_ggx(float n_dot_v, float roughness) {
    float k = (roughness * roughness) / 2.0;
    return n_dot_v / (n_dot_v * (1.0 - k) + k);
}

float ibl_geometry_smith(float n_dot_v, float n_dot_l, float roughness) {
    return ibl_geometry_schlick_ggx(n_dot_v, roughness) *
           ibl_geometry_schlick_ggx(n_dot_l, roughness);
}

// The LOD whose cube texel covers the solid angle one sample represents. It
// averages away point-sample noise while preserving the sampled distribution.
float ibl_sample_lod(float solid_angle_sample, float source_size) {
    float texel_solid_angle = 4.0 * kIblPi / (6.0 * source_size * source_size);
    return max(0.0, 0.5 * log2(solid_angle_sample / texel_solid_angle));
}

#endif
