#include "shaders/common/Math.glsl"
#include "shaders/lighting/Sh.glsl"
#include "SkyBake.glsl"

out vec4 outColor;

float cubeAreaElement(float x, float y) {
    return atan(x * y, sqrt(x * x + y * y + 1.0));
}

void main() {
    uint coefficient = uint(gl_FragCoord.x);
    uint levelSize = max(sourceSize >> sourceLevel, 1u);
    float texelScale = 2.0 / float(levelSize);
    float basis[SH_COEFFICIENT_COUNT];
    vec3 sum = vec3(0.0);
    for (uint cubeFace = 0u; cubeFace < 6u; cubeFace++) {
        for (uint y = 0u; y < levelSize; y++) {
            for (uint x = 0u; x < levelSize; x++) {
                vec2 texel = vec2(x, y);
                vec2 lower = texel * texelScale - 1.0;
                vec2 upper = (texel + 1.0) * texelScale - 1.0;
                float solidAngle = cubeAreaElement(upper.x, upper.y) - cubeAreaElement(lower.x, upper.y)
                    - cubeAreaElement(upper.x, lower.y) + cubeAreaElement(lower.x, lower.y);
                vec3 direction = cubeDirection(cubeFace, (texel + 0.5) / float(levelSize));
                shBasis(direction, basis);
                vec3 radiance = textureLod(samplerCube(source), direction, float(sourceLevel)).rgb;
                sum += radiance * basis[coefficient] * solidAngle;
            }
        }
    }

    float bandScale = coefficient == 0u ? PI : (coefficient < 4u ? 2.0 * PI / 3.0 : PI / 4.0);
    outColor = vec4(sum * bandScale, 1.0);
}
