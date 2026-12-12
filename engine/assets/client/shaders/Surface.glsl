struct SurfaceInputs {
    vec3 baseColor;
    float opacity;
    float roughness;
    float metallic;
    float specular;
    float occlusion;
    vec3 normal;
    vec3 emissive;
};

struct ShadingInputs {
    vec3 diffuseAlbedo;
    vec3 f0;
    float f90;
    float roughness;
    float occlusion;
    vec3 normal;
    vec3 emissive;
};

ShadingInputs toShadingInputs(SurfaceInputs surface) {
    ShadingInputs shading;
    shading.diffuseAlbedo = surface.baseColor * (1.0 - surface.metallic);
    shading.f0 = mix(vec3(0.08 * surface.specular), surface.baseColor, surface.metallic);
    shading.f90 = 1.0;
    shading.roughness = surface.roughness;
    shading.occlusion = surface.occlusion;
    shading.normal = surface.normal;
    shading.emissive = surface.emissive;
    return shading;
}
