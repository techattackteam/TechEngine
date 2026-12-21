struct SurfaceInputs {
    vec3 baseColor;
    float opacity;
    float roughness;
    float metallic;
    float specular;
    float occlusion;
    vec3 normal;
    vec3 vertexNormal;
    // How much the normal changes from this pixel to the next: the squared lengths of its two screen derivatives, summed.
    float normalChange;
    vec3 emissive;
};

struct ShadingInputs {
    vec3 diffuseAlbedo;
    vec3 f0;
    float f90;
    float roughness;
    float occlusion;
    vec3 normal;
    vec3 vertexNormal;
    vec3 emissive;
};

const float MIN_PERCEPTUAL_ROUGHNESS = 0.045;

// Tokuyoshi and Kaplanyan 2021, "Stable Geometric Specular Antialiasing with Projected-Space NDF Filtering", Equation 13:
// alpha^2 grows by the variance of the normals under the pixel, up to a limit, so a highlight smaller than a pixel spreads
// out instead of sparkling.
float widenRoughness(float roughness, float normalChange) {
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    float sigmaSquared = 0.15915494;
    float kappa = 0.18;
    float widenedAlphaSquared = min(alphaSquared + min(2.0 * sigmaSquared * normalChange, kappa), 1.0);
    float widenedAlpha = sqrt(widenedAlphaSquared);
    float widenedRoughness = sqrt(widenedAlpha);
    return widenedRoughness;
}

ShadingInputs toShadingInputs(SurfaceInputs surface) {
    ShadingInputs shading;
    shading.diffuseAlbedo = surface.baseColor * (1.0 - surface.metallic);
    shading.f0 = mix(vec3(0.08 * surface.specular), surface.baseColor, surface.metallic);
    shading.f90 = 1.0;
    shading.roughness = widenRoughness(max(surface.roughness, MIN_PERCEPTUAL_ROUGHNESS), surface.normalChange);
    shading.occlusion = surface.occlusion;
    shading.normal = surface.normal;
    shading.vertexNormal = surface.vertexNormal;
    shading.emissive = surface.emissive;
    return shading;
}
