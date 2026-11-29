#version 450

#include "ibl_common.glsl"

layout(set = 0, binding = 0) uniform samplerCube environment_map;

layout(location = 0) out vec4 out_color;

const uint kSampleCount = 1024u;

void main() {
    vec2 uv = gl_FragCoord.xy / float(push.output_size);
    vec3 normal = ibl_face_direction(push.face, uv);
    vec3 up = abs(normal.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, normal));
    vec3 bitangent = cross(normal, tangent);
    // Cosine-weighted samples integrate irradiance; dividing by the sample
    // count stores irradiance / pi, the scale matching Lambert's BRDF.
    float lod = ibl_sample_lod(2.0 * kIblPi / float(kSampleCount), float(push.source_size));

    vec3 sum = vec3(0.0);
    for (uint index = 0u; index < kSampleCount; ++index) {
        vec3 local = ibl_importance_sample_cosine(ibl_hammersley(index, kSampleCount));
        vec3 direction = tangent * local.x + bitangent * local.y + normal * local.z;
        sum += textureLod(environment_map, direction, lod).rgb;
    }
    out_color = vec4(sum / float(kSampleCount), 1.0);
}
