#version 450

#include "ibl_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D equirect_map;

layout(location = 0) out vec4 out_color;

void main() {
    vec2 uv = gl_FragCoord.xy / float(push.output_size);
    vec3 direction = ibl_face_direction(push.face, uv);
    vec2 source_uv = ibl_direction_to_equirect(direction);
    float output_texel_solid_angle =
        4.0 * kIblPi / (6.0 * float(push.output_size) * float(push.output_size));
    float source_texel_solid_angle =
        4.0 * kIblPi / (float(push.source_size) * float(push.source_height));
    float lod = max(0.0, 0.5 * log2(output_texel_solid_angle / source_texel_solid_angle));
    out_color = vec4(textureLod(equirect_map, source_uv, lod).rgb, 1.0);
}
