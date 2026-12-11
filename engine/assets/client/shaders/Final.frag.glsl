#include "ColorSpace.glsl"

// The binding number is also a constant in engine/client/src/render/FrameRenderer.cpp, and the tonemaps are the values of
// Tonemap in engine/core/include/TechEngine/core/renderer/Tonemap.hpp; change both together.
const uint TONEMAP_PBR_NEUTRAL = 0u;
const uint TONEMAP_REINHARD = 1u;
const uint TONEMAP_ACES_FITTED = 2u;

layout(std140, binding = 1) uniform FinalUniforms {
    uvec2 hdrImage;
    uint tonemap;
    uint appliesTonemap;
};

out vec4 outColor;

void main() {
    vec3 color = texelFetch(sampler2D(hdrImage), ivec2(gl_FragCoord.xy), 0).rgb;
    // TODO(S13-T1): when appliesTonemap is 1, apply the curve that tonemap names: Khronos PBR Neutral, Reinhard on
    // luminance, or Narkowicz's fit of ACES.
    outColor = vec4(linearToSrgb(color), 1.0);
}
