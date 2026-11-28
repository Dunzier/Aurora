#version 450

layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 base_color_factor;
    vec4 emissive_factor;
    float metallic_factor;
    float roughness_factor;
    float normal_scale;
    float occlusion_strength;
    float alpha_cutoff;
    uint flags;
} material;

layout(set = 1, binding = 1) uniform sampler2D base_color_texture;

layout(location = 0) in vec2 v_uv0;
layout(location = 1) in vec2 v_uv1;
layout(location = 2) in vec4 v_color;

const uint kMaskAlpha = 1u;
const uint kBaseUv1 = 2u;

void main() {
    if ((material.flags & kMaskAlpha) != 0u) {
        vec2 uv = ((material.flags & kBaseUv1) != 0u) ? v_uv1 : v_uv0;
        vec4 texel = texture(base_color_texture, uv);
        float alpha = material.base_color_factor.a * texel.a * v_color.a;
        if (alpha < material.alpha_cutoff) {
            discard;
        }
    }
}
