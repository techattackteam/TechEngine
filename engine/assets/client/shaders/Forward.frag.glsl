#include "ForwardCommon.glsl"

in vec2 uv0;
in vec3 worldNormal;
flat in uint materialRecord;

out vec4 outColor;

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

    if (viewMode == VIEW_MODE_NORMALS) {
        outColor = vec4(normalize(worldNormal) * 0.5 + 0.5, 1.0);
        return;
    }

    if (viewMode == VIEW_MODE_LIT) {
        baseColor.rgb *= exposure;
    }

#ifdef TE_ALPHA_BLENDED
    outColor = vec4(baseColor.rgb, baseColor.a);
#else
    outColor = vec4(baseColor.rgb, 1.0);
#endif
}
