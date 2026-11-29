#version 450

void main() {
    // One oversized triangle covers the frame at the far plane. The fragment
    // shader turns each fragment into a world-space view ray.
    vec2 position = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(position * 2.0 - 1.0, 1.0, 1.0);
}
