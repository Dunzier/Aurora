#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
} frame;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
    float alpha_cutoff;
    uint flags;
} push;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;

void main() {
    gl_Position = frame.view_proj * push.model * vec4(in_position, 1.0);
    v_uv = in_uv;
    v_color = in_color;
}
