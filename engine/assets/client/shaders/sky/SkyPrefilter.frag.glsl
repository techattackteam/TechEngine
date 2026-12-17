#include "shaders/lighting/Sampling.glsl"
#include "SkyBake.glsl"

const uint SAMPLE_COUNT = 32u;

out vec4 outColor;

void main() {
    vec3 N = cubeDirection(face, gl_FragCoord.xy / float(targetSize));
    if (roughness == 0.0) {
        outColor = vec4(textureLod(samplerCube(source), N, 0.0).rgb, 1.0);
        return;
    }

    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangentX = normalize(cross(up, N));
    vec3 tangentY = cross(N, tangentX);
    float alpha = roughness * roughness;
    float texelSolidAngle = 4.0 * PI / (6.0 * float(sourceSize * sourceSize));

    // Filtered importance sampling (Colbert and Krivanek 2007, "GPU-Based Importance Sampling"; Lagarde and de Rousiers
    // 2014, "Moving Frostbite to PBR", Listing 19): each sample reads the source mip whose texels match the solid angle the
    // sample stands for, so 32 samples give the blur that plain importance sampling needs about a thousand for. With the
    // view along the normal, L = 2(N.H)H - N and the pdf of L is D(N.H) / 4.
    vec3 color = vec3(0.0);
    float totalWeight = 0.0;
    for (uint i = 0u; i < SAMPLE_COUNT; i++) {
        vec3 tangentH = importanceSampleGgx(hammersley(i, SAMPLE_COUNT), alpha);
        vec3 H = tangentX * tangentH.x + tangentY * tangentH.y + N * tangentH.z;
        float NoH = dot(N, H);
        vec3 L = 2.0 * NoH * H - N;
        float NoL = dot(N, L);
        if (NoL > 0.0) {
            float pdf = distributionGgx(NoH, alpha) / 4.0;
            float sampleSolidAngle = 1.0 / (float(SAMPLE_COUNT) * pdf);
            float mip = max(0.5 * log2(sampleSolidAngle / texelSolidAngle), 0.0);
            color += textureLod(samplerCube(source), L, mip).rgb * NoL;
            totalWeight += NoL;
        }
    }
    outColor = vec4(color / totalWeight, 1.0);
}
