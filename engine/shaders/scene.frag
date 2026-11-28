#version 450

layout(set = 1, binding = 0) uniform sampler2D base_color_texture;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
    float alpha_cutoff;
    uint flags;
} push;

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 out_color;

const uint kHasTexture = 1u;
const uint kMaskAlpha = 2u;

void main() {
    vec4 texel = ((push.flags & kHasTexture) != 0u)
                     ? texture(base_color_texture, v_uv)
                     : vec4(1.0);
    vec4 color = push.base_color_factor * texel * v_color;
    if ((push.flags & kMaskAlpha) != 0u && color.a < push.alpha_cutoff) {
        discard;
    }
    out_color = vec4(color.rgb, 1.0);
}
