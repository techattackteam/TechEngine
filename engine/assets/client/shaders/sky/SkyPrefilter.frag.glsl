#include "shaders/common/Math.glsl"
#include "shaders/common/Random.glsl"
#include "shaders/lighting/Sampling.glsl"
#include "SkyBake.glsl"

const uint SAMPLE_COUNT = 1024u;
const float HDR_LINEAR = 1024.0;
const float HDR_MAX = 16384.0;

out vec4 outColor;

// Karis 2013, "Tone mapping" (graphicrants.blogspot.com), as Filament's runtime prefilter applies it to every sample:
// luminance up to HDR_LINEAR passes unchanged, and above it is squeezed smoothly towards HDR_MAX, so a sun thousands of
// times brighter than the sky no longer dominates the samples that land on it. The scale is 1 at HDR_LINEAR, so the curve
// has no visible edge.
vec3 compressHdr(vec3 color) {
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    if (luma <= HDR_LINEAR) {
        return color;
    }
    float scale = (HDR_LINEAR * HDR_LINEAR - HDR_MAX * luma) / ((2.0 * HDR_LINEAR - HDR_MAX - luma) * luma);
    return color * scale;
}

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
    // A random rotation of the sample set around N for each texel (Cranley and Patterson 1976, "Randomization of Number
    // Theoretic Methods for Multiple Integration"). Without it every texel uses the same samples, laid out by a tangent
    // frame that turns quickly around +Z, so a bright sun leaves a whorl. Only the azimuth moves, so the GGX distribution
    // stays exact.
    float rotation = float(pcg3d(uvec3(uvec2(gl_FragCoord.xy), face)).x) * 2.3283064365386963e-10;

    // Filtered importance sampling (Colbert and Krivanek 2007, "GPU-Based Importance Sampling"; Lagarde and de Rousiers
    // 2014, "Moving Frostbite to PBR", Listing 19): each sample reads the source mip whose texels match the solid angle the
    // sample stands for. For a sky without a sun, 32 samples are enough this way; a sun in the image still needs
    // SAMPLE_COUNT and compressHdr to leave no pattern. The + 1 is
    // Filament's K = 4 ("Physically Based Rendering in Filament", 9.2.2): each footprint covers four times the sample's
    // solid angle, so neighbouring samples overlap instead of showing the sample pattern. With the view along the normal,
    // L = 2(N.H)H - N and the pdf of L is D(N.H) / 4.
    vec3 color = vec3(0.0);
    float totalWeight = 0.0;
    for (uint i = 0u; i < SAMPLE_COUNT; i++) {
        vec2 point = hammersley(i, SAMPLE_COUNT);
        point.x = fract(point.x + rotation);
        vec3 tangentH = importanceSampleGgx(point, alpha);
        vec3 H = tangentX * tangentH.x + tangentY * tangentH.y + N * tangentH.z;
        float NoH = dot(N, H);
        vec3 L = 2.0 * NoH * H - N;
        float NoL = dot(N, L);
        if (NoL > 0.0) {
            float pdf = distributionGgx(NoH, alpha) / 4.0;
            float sampleSolidAngle = 1.0 / (float(SAMPLE_COUNT) * pdf);
            float mip = max(0.5 * log2(sampleSolidAngle / texelSolidAngle) + 1.0, 0.0);
            color += compressHdr(textureLod(samplerCube(source), L, mip).rgb) * NoL;
            totalWeight += NoL;
        }
    }
    outColor = vec4(color / totalWeight, 1.0);
}
