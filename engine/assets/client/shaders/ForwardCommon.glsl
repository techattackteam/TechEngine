// The binding numbers are also constants in engine/client/src/render/FrameRenderer.cpp; change both together.

struct GpuMaterial {
    vec4 baseColorFactor;
    vec3 emissiveFactor;
    float alphaCutoff;
    float occlusionStrength;
    float roughness;
    float metallic;
    float normalScale;
    uvec2 textureHandles[4];
    uint shadingModel;
    uint padding0;
    uint padding1;
    uint padding2;
};

layout(std140, binding = 0) uniform FrameUniforms {
    mat4 viewProjection;
    vec3 cameraPosition;
    float farPlane;
};

layout(std430, binding = 0) readonly buffer Materials {
    GpuMaterial materials[];
};

layout(std430, binding = 1) readonly buffer InstanceWorlds {
    mat4 instanceWorlds[];
};

layout(std430, binding = 2) readonly buffer DrawInstances {
    uvec2 drawInstances[];
};
