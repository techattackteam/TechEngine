#include "shaders/common/Math.glsl"
#include "Equirect.glsl"

// The binding number is also a constant in engine/client/src/render/FrameRenderer.cpp; change both together.
layout (std140, binding = 2) uniform SkyUniforms {
    mat4 inverseViewProjection;
    uvec2 image;
    float scale;
    uint padding;
};

in vec2 clipPosition;

out vec4 outColor;

void main() {
    vec4 farPoint = inverseViewProjection * vec4(clipPosition, 1.0, 1.0);
    vec3 direction = normalize(farPoint.xyz / farPoint.w);
    vec3 color = textureLod(sampler2D(image), equirectUv(direction), 0.0).rgb * scale;
    outColor = vec4(min(color, vec3(HALF_FLOAT_MAX)), 1.0);
}
