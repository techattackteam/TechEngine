#include "ColorSpace.glsl"

// The binding number is also a constant in engine/client/src/render/FrameRenderer.cpp, and the tonemaps are the values of
// Tonemap in engine/core/include/TechEngine/core/renderer/Tonemap.hpp; change both together.
const uint TONEMAP_PBR_NEUTRAL = 0u;
const uint TONEMAP_REINHARD = 1u;
const uint TONEMAP_ACES_FITTED = 2u;
// No curve: values above 1 clip in the sRGB encode.
const uint TONEMAP_NONE = 3u;

layout (std140, binding = 1) uniform FinalUniforms {
    uvec2 hdrImage;
    uint tonemap;
    uint appliesTonemap;
};

out vec4 outColor;

vec3 applyTonemap(vec3 color) {
    if (appliesTonemap == 1u) {
        if (tonemap == TONEMAP_PBR_NEUTRAL) {
            color = tonemapPbrNeutral(color);
        } else if (tonemap == TONEMAP_REINHARD) {
            color = tonemapReinhard(color);
        } else if (tonemap == TONEMAP_ACES_FITTED) {
            color = tonemapAcesFitted(color);
        }
    }
    return color;
}

void main() {
    ivec2 texel = ivec2(gl_FragCoord.xy);
    #ifdef TE_MULTISAMPLE
    // Tone mapping before the resolve (Pettineo 2012, "Experimenting with Reconstruction Filters for MSAA Resolve"): the
    // curve bounds each sample before the average, so one very bright sample cannot take over an edge pixel.
    sampler2DMS image = sampler2DMS(hdrImage);
    int sampleCount = textureSamples(image);
    vec3 color = vec3(0.0);
    for (int i = 0; i < sampleCount; i++) {
        color += applyTonemap(texelFetch(image, texel, i).rgb);
    }
    color /= float(sampleCount);
    #else
    vec3 color = applyTonemap(texelFetch(sampler2D(hdrImage), texel, 0).rgb);
    #endif
    outColor = vec4(linearToSrgb(color), 1.0);
}
