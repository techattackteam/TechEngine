#include "ForwardCommon.glsl"

in vec2 uv0;
flat in uint materialRecord;

out vec4 outColor;

vec3 linearToSrgb(vec3 linear) {
    vec3 lower = 12.92 * linear;
    vec3 upper = 1.055 * pow(max(linear, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lower, upper, step(vec3(0.0031308), linear));
}

void main() {
    GpuMaterial material = materials[materialRecord];
    vec4 baseColor = material.baseColorFactor;
    uvec2 baseColorHandle = material.textureHandles[0];
    if (baseColorHandle != uvec2(0)) {
        sampler2D baseColorTexture = sampler2D(baseColorHandle);
        baseColor *= texture(baseColorTexture, uv0);
    }

#ifdef TE_ALPHA_CUTOUT
    if (baseColor.a < material.alphaCutoff) {
        discard;
    }
#endif

#ifdef TE_ALPHA_BLENDED
    outColor = vec4(linearToSrgb(baseColor.rgb), baseColor.a);
#else
    outColor = vec4(linearToSrgb(baseColor.rgb), 1.0);
#endif
}
