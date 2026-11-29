#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec3 in_normal;
layout(location = 4) in vec4 in_tangent;
layout(location = 5) in vec2 in_uv1;

struct Light {
    vec4 direction;
    vec4 color;
};

// Shared by scene.vert, scene.frag, and shadow.vert; change all three together.
layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view;
    mat4 projection;
    vec4 camera_position;
    vec4 light_count;
    Light lights[8];
    mat4 cascade_view_projection[4];
    vec4 cascade_splits;
    vec4 cascade_texel_size;
    vec4 shadow_params;
    vec4 environment_params;
} frame;

layout(push_constant) uniform PushConstants {
    mat4 model;
} push;

layout(location = 0) out vec3 v_world_position;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec4 v_tangent;
layout(location = 3) out vec2 v_uv0;
layout(location = 4) out vec2 v_uv1;
layout(location = 5) out vec4 v_color;

void main() {
    vec4 world_position = push.model * vec4(in_position, 1.0);
    gl_Position = frame.projection * frame.view * world_position;

    mat3 normal_matrix = transpose(inverse(mat3(push.model)));
    v_world_position = world_position.xyz;
    v_normal = normal_matrix * in_normal;
    v_tangent = vec4(normal_matrix * in_tangent.xyz, in_tangent.w);
    v_uv0 = in_uv;
    v_uv1 = in_uv1;
    v_color = in_color;
}
