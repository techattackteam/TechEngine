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

void main() {
    vec3 color = texelFetch(sampler2D(hdrImage), ivec2(gl_FragCoord.xy), 0).rgb;
    if (appliesTonemap == 1u) {
        if (tonemap == TONEMAP_PBR_NEUTRAL) {
            color = tonemapPbrNeutral(color);
        } else if (tonemap == TONEMAP_REINHARD) {
            color = tonemapReinhard(color);
        } else if (tonemap == TONEMAP_ACES_FITTED) {
            color = tonemapAcesFitted(color);
        }
    }
    outColor = vec4(linearToSrgb(color), 1.0);
}
