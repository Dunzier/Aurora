#version 450

#include "ibl_common.glsl"

layout(set = 0, binding = 0) uniform samplerCube environment_map;

layout(location = 0) out vec4 out_color;

const uint kSampleCount = 1024u;

void main() {
    vec2 uv = gl_FragCoord.xy / float(push.output_size);
    vec3 normal = ibl_face_direction(push.face, uv);
    if (push.roughness <= 0.0) {
        out_color = vec4(textureLod(environment_map, normal, 0.0).rgb, 1.0);
        return;
    }

    // The split-sum prefilter importance-samples GGX with the view along the
    // normal. Sampling the environment at the LOD matching each sample's solid
    // angle removes point-sample noise without widening the distribution.
    vec3 view = normal;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (uint index = 0u; index < kSampleCount; ++index) {
        vec3 half_vector =
            ibl_importance_sample_ggx(ibl_hammersley(index, kSampleCount), normal,
                                      push.roughness);
        vec3 direction = normalize(2.0 * dot(view, half_vector) * half_vector - view);
        float n_dot_l = max(dot(normal, direction), 0.0);
        if (n_dot_l > 0.0) {
            float n_dot_h = max(dot(normal, half_vector), 0.0);
            float v_dot_h = max(dot(view, half_vector), 0.0);
            float pdf = ibl_distribution_ggx(n_dot_h, push.roughness) * n_dot_h /
                        (4.0 * v_dot_h) + 0.0001;
            float lod =
                ibl_sample_lod(1.0 / (float(kSampleCount) * pdf), float(push.source_size));
            sum += textureLod(environment_map, direction, lod).rgb * n_dot_l;
            weight += n_dot_l;
        }
    }
    out_color = vec4(sum / max(weight, 1e-4), 1.0);
}
