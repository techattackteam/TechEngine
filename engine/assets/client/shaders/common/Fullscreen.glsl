// Drawn as FULLSCREEN_VERTEX_COUNT vertices with no vertex buffer, in engine/client/src/render/PassProgram.hpp.
vec2 fullscreenCorner() {
    vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    return corner * 2.0 - 1.0;
}
