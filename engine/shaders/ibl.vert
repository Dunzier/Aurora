#version 450

void main() {
    // One oversized triangle covers the face; the fragment shaders derive the
    // output direction from gl_FragCoord.
    vec2 position = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
}
