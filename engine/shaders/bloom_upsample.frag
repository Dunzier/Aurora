#version 450

// A 9-tap tent filter reads the next smaller mip and is added to the larger
// level with additive blending, so the upsampled glow accumulates on top of
// that level's own downsample.
layout(push_constant) uniform PushConstants {
    vec2 texel_size;  // Source texel size in UV units.
    float threshold;
    float knee;
} push;

layout(set = 0, binding = 0) uniform sampler2D source_image;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 tent9(vec2 uv, vec2 texel) {
    vec3 result = texture(source_image, uv + vec2(-1.0, -1.0) * texel).rgb;
    result += texture(source_image, uv + vec2(0.0, -1.0) * texel).rgb * 2.0;
    result += texture(source_image, uv + vec2(1.0, -1.0) * texel).rgb;
    result += texture(source_image, uv + vec2(-1.0, 0.0) * texel).rgb * 2.0;
    result += texture(source_image, uv).rgb * 4.0;
    result += texture(source_image, uv + vec2(1.0, 0.0) * texel).rgb * 2.0;
    result += texture(source_image, uv + vec2(-1.0, 1.0) * texel).rgb;
    result += texture(source_image, uv + vec2(0.0, 1.0) * texel).rgb * 2.0;
    result += texture(source_image, uv + vec2(1.0, 1.0) * texel).rgb;
    return result / 16.0;
}

void main() {
    out_color = vec4(tent9(v_uv, push.texel_size), 1.0);
}
