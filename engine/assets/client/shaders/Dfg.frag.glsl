#include "Lobes.glsl"

// The table's size is also DFG_TABLE_SIZE in engine/client/src/render/FrameRenderer.cpp; change both together.
const float DFG_TABLE_SIZE = 128.0;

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
    int N = 1024;
    // A texel's value belongs to its centre, so a linear read at (NoV, roughness) needs no remapping.
    float NoV = gl_FragCoord.x / DFG_TABLE_SIZE;
    float roughness = gl_FragCoord.y / DFG_TABLE_SIZE;

    float alpha = roughness * roughness;
    vec3 V = vec3(sqrt(1 - NoV * NoV), 0, NoV);

    // Red and green are the scale and bias of the specular's Fresnel, so that the specular's integral over the hemisphere is
    for (uint i = 0; i < N; i++) {
        vec3 H = importanceSampleGgx(hammersley(i, N), alpha);
        vec3 L = 2 * dot(V, H) * H - V;
        float NoL = L.z, NoH = H.z, VoH = max(dot(V, H), 0);
        if (NoL > 0) {
            float Gv = 4 * visibilitySmithGgxCorrelated(NoV, NoL, alpha) * NoL * VoH / NoH;
            float Fc = pow(1 - VoH, 5);
            outColor.r += Gv * (1 - Fc);
            outColor.g += Gv * Fc;
        }
    }

    // Blue is the diffuse's integral over the hemisphere, so that Lambert would give exactly 1.
    float gloss = glossFromAlpha(alpha);
    for (int i = 0; i < N; i++) {
        vec2 point = hammersley(uint(i), uint(N));
        float phi = 2 * PI * point.x;
        float cosTheta = sqrt(1 - point.y);
        float sinTheta = sqrt(point.y);
        vec3 L = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
        vec3 H = normalize(V + L);
        outColor.b += diffuseChan(NoV, L.z, H.z, dot(L, H), gloss);
    }
    outColor = vec4(outColor.r / float(N), outColor.g / float(N), outColor.b / float(N), 1.0);
}
