#version 450

// The first downsample thresholds the scene radiance tap by tap with the fixed
// soft knee, then filters the thirteen taps; later levels only filter. Each tap
// below the threshold contributes nothing, so isolated highlights keep their
// full energy instead of being averaged down before they are thresholded.
layout(push_constant) uniform PushConstants {
    vec2 texel_size;  // Source texel size in UV units.
    float threshold;  // Zero disables the prefilter on later levels.
    float knee;
} push;

layout(set = 0, binding = 0) uniform sampler2D source_image;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 soft_knee(vec3 color, float threshold, float knee) {
    float brightness = max(color.r, max(color.g, color.b));
    float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 1e-5);
    float contribution = max(soft, brightness - threshold) / max(brightness, 1e-5);
    return color * contribution;
}

vec3 tap(vec2 uv) {
    vec3 color = texture(source_image, uv).rgb;
    return push.threshold > 0.0 ? soft_knee(color, push.threshold, push.knee) : color;
}

vec3 downsample13(vec2 uv, vec2 texel) {
    vec3 a = tap(uv + vec2(-2.0, -2.0) * texel);
    vec3 b = tap(uv + vec2(0.0, -2.0) * texel);
    vec3 c = tap(uv + vec2(2.0, -2.0) * texel);
    vec3 d = tap(uv + vec2(-1.0, -1.0) * texel);
    vec3 e = tap(uv + vec2(1.0, -1.0) * texel);
    vec3 f = tap(uv + vec2(-2.0, 0.0) * texel);
    vec3 g = tap(uv);
    vec3 h = tap(uv + vec2(2.0, 0.0) * texel);
    vec3 i = tap(uv + vec2(-1.0, 1.0) * texel);
    vec3 j = tap(uv + vec2(1.0, 1.0) * texel);
    vec3 k = tap(uv + vec2(-2.0, 2.0) * texel);
    vec3 l = tap(uv + vec2(0.0, 2.0) * texel);
    vec3 m = tap(uv + vec2(2.0, 2.0) * texel);
    return (a + c + k + m) * (1.0 / 32.0) + (b + f + h + l) * (2.0 / 32.0) +
           (d + e + i + j) * (3.0 / 32.0) + g * (8.0 / 32.0);
}

void main() {
    out_color = vec4(downsample13(v_uv, push.texel_size), 1.0);
}
