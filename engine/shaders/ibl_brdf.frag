#version 450

#include "ibl_common.glsl"

layout(location = 0) out vec2 out_brdf;

const uint kSampleCount = 1024u;

// Integrates the split-sum scale and bias terms for one (NdotV, roughness)
// pair. NdotV is the image's x axis and roughness its y axis.
void main() {
    vec2 uv = gl_FragCoord.xy / float(push.output_size);
    float n_dot_v = max(uv.x, 1e-3);
    float roughness = max(uv.y, 1e-3);
    vec3 view = vec3(sqrt(1.0 - n_dot_v * n_dot_v), 0.0, n_dot_v);
    vec3 normal = vec3(0.0, 0.0, 1.0);

    float scale = 0.0;
    float bias = 0.0;
    for (uint index = 0u; index < kSampleCount; ++index) {
        vec3 half_vector =
            ibl_importance_sample_ggx(ibl_hammersley(index, kSampleCount), normal, roughness);
        vec3 direction = normalize(2.0 * dot(view, half_vector) * half_vector - view);
        float n_dot_l = max(direction.z, 0.0);
        float n_dot_h = max(half_vector.z, 0.0);
        float v_dot_h = max(dot(view, half_vector), 0.0);
        if (n_dot_l > 0.0 && n_dot_h > 0.0) {
            float geometry = ibl_geometry_smith(n_dot_v, n_dot_l, roughness);
            float visibility = geometry * v_dot_h / (n_dot_h * n_dot_v);
            float fresnel = pow(1.0 - v_dot_h, 5.0);
            scale += (1.0 - fresnel) * visibility;
            bias += fresnel * visibility;
        }
    }
    out_brdf = vec2(scale, bias) / float(kSampleCount);
}
