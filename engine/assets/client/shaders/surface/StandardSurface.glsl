#include "shaders/forward/ForwardCommon.glsl"
#include "Surface.glsl"

// The order of GpuMaterial's textureHandles, set in engine/client/src/render/device/material/Material.hpp.
const uint BASE_COLOR_INPUT = 0u;
const uint OCCLUSION_ROUGHNESS_METALLIC_INPUT = 1u;
const uint NORMAL_INPUT = 2u;
const uint EMISSIVE_INPUT = 3u;

SurfaceInputs evaluateSurface(GpuMaterial material, vec2 uv, vec3 vertexNormal, vec4 vertexTangent) {
    SurfaceInputs surface;

    vec4 baseColor = material.baseColorFactor;
    uvec2 baseColorHandle = material.textureHandles[BASE_COLOR_INPUT];
    if (baseColorHandle != uvec2(0)) {
        sampler2D baseColorTexture = sampler2D(baseColorHandle);
        baseColor *= texture(baseColorTexture, uv);
    }
    surface.baseColor = baseColor.rgb;
    surface.opacity = baseColor.a;
    surface.specular = material.specular;

    bool hasPackedMap = material.textureHandles[OCCLUSION_ROUGHNESS_METALLIC_INPUT] != uvec2(0);
    if (hasPackedMap) {
        sampler2D occlusionRoughnessMetallicTexture = sampler2D(material.textureHandles[OCCLUSION_ROUGHNESS_METALLIC_INPUT]);
        vec3 packedTexel = texture(occlusionRoughnessMetallicTexture, uv).rgb;
        surface.occlusion = 1.0 + material.occlusionStrength * (packedTexel.r - 1.0);
        surface.roughness = packedTexel.g * material.roughness;
        surface.metallic = packedTexel.b * material.metallic;
    } else {
        surface.occlusion = 1.0;
        surface.roughness = material.roughness;
        surface.metallic = material.metallic;
    }

    vec3 N = normalize(vertexNormal);
    surface.normal = N;
    surface.vertexNormal = N;
    bool hasNormalMap = material.textureHandles[NORMAL_INPUT] != uvec2(0);
    if (hasNormalMap) {
        sampler2D normalTexture = sampler2D(material.textureHandles[NORMAL_INPUT]);
        vec2 xy = texture(normalTexture, uv).rg * 2.0 - 1.0;
        float z = sqrt(max(0.0, 1.0 - dot(xy, xy)));
        xy *= material.normalScale;
        vec3 T = normalize(vertexTangent.xyz);
        vec3 B = cross(N, T) * vertexTangent.w;
        surface.normal = normalize(T * xy.x + B * xy.y + N * z);
    }
    if (!gl_FrontFacing) {
        surface.normal = -surface.normal;
        surface.vertexNormal = -surface.vertexNormal;
    }
    surface.normalChange = dot(dFdx(surface.normal), dFdx(surface.normal)) + dot(dFdy(surface.normal), dFdy(surface.normal));

    bool hasEmissiveMap = material.textureHandles[EMISSIVE_INPUT] != uvec2(0);
    if (hasEmissiveMap) {
        sampler2D emissiveTexture = sampler2D(material.textureHandles[EMISSIVE_INPUT]);
        surface.emissive = material.emissiveFactor * texture(emissiveTexture, uv).rgb;
    } else {
        surface.emissive = material.emissiveFactor;
    }

    return surface;
}
