#version 450

// The Scene's bloom is added to the resolved HDR image before exposure, so the
// ACES curve compresses the combined image. An sRGB swapchain attachment
// encodes the result, but a non-sRGB fallback does not, so the shader applies
// the transfer itself there.
layout(constant_id = 0) const uint kApplySrgbTransfer = 0u;

layout(push_constant) uniform PushConstants {
    float exposure;
    float bloom_intensity;
} push;

layout(set = 0, binding = 0) uniform sampler2D hdr_color;
layout(set = 0, binding = 1) uniform sampler2D bloom_color;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 aces_fitted(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
}

vec3 srgb_transfer(vec3 color) {
    const vec3 low = color * 12.92;
    const vec3 high = 1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(low, high, step(vec3(0.0031308), color));
}

void main() {
    vec3 color = texture(hdr_color, v_uv).rgb +
                 texture(bloom_color, v_uv).rgb * push.bloom_intensity;
    color *= push.exposure;
    color = aces_fitted(color);
    if (kApplySrgbTransfer != 0u) {
        color = srgb_transfer(color);
    }
    out_color = vec4(color, 1.0);
}
