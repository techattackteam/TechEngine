#include "shaders/common/Math.glsl"
#include "Lobes.glsl"

vec2 hammersley(uint i, uint count) {
    float u = float(i) / float(count);
    float v = float(bitfieldReverse(i)) * 2.3283064365386963e-10;     // the radical inverse: 1 / 2^32
    return vec2(u, v);
}

// In the tangent frame of a normal along +Z.
vec3 importanceSampleGgx(vec2 point, float alpha) {
    float a2 = alpha * alpha;
    float phi = 2 * PI * point.x;
    float cosTheta = sqrt((1 - point.y) / (1 + (a2 - 1) * point.y));
    float sinTheta = sqrt(1 - cosTheta * cosTheta);
    return vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
}
