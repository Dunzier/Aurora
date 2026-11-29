#version 450

layout(location = 0) out vec2 v_uv;

void main() {
    // One oversized triangle covers the view: (0,0), (2,0), (0,2) in UV space.
    vec2 position = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    v_uv = position;
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
}
