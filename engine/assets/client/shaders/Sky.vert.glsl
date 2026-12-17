out vec2 clipPosition;

void main() {
    vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    clipPosition = corner * 2.0 - 1.0;
    gl_Position = vec4(clipPosition, 0.0, 1.0);
}
