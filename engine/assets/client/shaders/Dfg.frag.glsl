#include "Lobes.glsl"

// The table's size is also DFG_TABLE_SIZE in engine/client/src/render/FrameRenderer.cpp; change both together.
const float DFG_TABLE_SIZE = 128.0;

out vec4 outColor;

vec2 hammersley(uint i, uint count) {
    // TODO(S13-T4): the i-th of count Hammersley points.
    return vec2(0.0);
}

// In the tangent frame of a normal along +Z.
vec3 importanceSampleGgx(vec2 point, float alpha) {
    // TODO(S13-T4): a half vector drawn from GGX's D.
    return vec3(0.0, 0.0, 1.0);
}

void main() {
    // A texel's value belongs to its centre, so a linear read at (NoV, roughness) needs no remapping.
    float NoV = gl_FragCoord.x / DFG_TABLE_SIZE;
    float roughness = gl_FragCoord.y / DFG_TABLE_SIZE;

    // TODO(S13-T4): red and green, the specular's scale and bias, by GGX importance sampling; blue, diffuseChan
    // integrated over the hemisphere with a white albedo, so that Lambert would give exactly 1.
    outColor = vec4(0.0, 0.0, 0.0, 1.0);
}
