#include "Lobes.glsl"

// The table's size is also DFG_TABLE_SIZE in engine/client/src/render/FrameRenderer.cpp; change both together.
const float DFG_TABLE_SIZE = 128.0;
const uint SAMPLE_COUNT = 1024u;

out vec4 outColor;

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

void main() {
    outColor = vec4(0.0, 0.0, 0.0, 1.0);
    // A texel's value belongs to its centre, so a linear read at (NoV, roughness) needs no remapping.
    float NoV = gl_FragCoord.x / DFG_TABLE_SIZE;
    float roughness = gl_FragCoord.y / DFG_TABLE_SIZE;

    float alpha = roughness * roughness;
    vec3 V = vec3(sqrt(1 - NoV * NoV), 0, NoV);

    for (uint i = 0u; i < SAMPLE_COUNT; i++) {
        vec3 H = importanceSampleGgx(hammersley(i, SAMPLE_COUNT), alpha);
        vec3 L = 2 * dot(V, H) * H - V;
        float NoL = L.z, NoH = H.z, VoH = max(dot(V, H), 0);
        if (NoL > 0) {
            float Gv = 4 * visibilitySmithGgxCorrelated(NoV, NoL, alpha) * NoL * VoH / NoH;
            float Fc = pow(1 - VoH, 5);
            outColor.r += Gv * (1 - Fc);
            outColor.g += Gv * Fc;
        }
    }

    float gloss = glossFromAlpha(alpha);
    for (uint i = 0u; i < SAMPLE_COUNT; i++) {
        vec2 point = hammersley(i, SAMPLE_COUNT);
        float phi = 2 * PI * point.x;
        float cosTheta = sqrt(1 - point.y);
        float sinTheta = sqrt(point.y);
        vec3 L = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
        vec3 H = normalize(V + L);
        outColor.b += diffuseChan(NoV, L.z, H.z, dot(L, H), gloss);
    }
    outColor = vec4(outColor.rgb / float(SAMPLE_COUNT), 1.0);
}
