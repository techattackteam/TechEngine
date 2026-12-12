// The binding numbers and FrameUniforms' layout are also in engine/client/src/render/FrameRenderer.cpp, the view modes are
// the values of ViewMode in engine/client/include/TechEngine/client/render/RenderView.hpp, and the shading models are the
// values of MaterialShadingModel in engine/core/include/TechEngine/core/material/Material.hpp; change both together.

const uint VIEW_MODE_LIT = 0u;
const uint VIEW_MODE_UNLIT = 1u;
const uint VIEW_MODE_WIREFRAME = 2u;
const uint VIEW_MODE_NORMALS = 3u;
const uint VIEW_MODE_ROUGHNESS = 4u;
const uint VIEW_MODE_METALLIC = 5u;
const uint VIEW_MODE_OCCLUSION = 6u;

const uint SHADING_MODEL_LIT = 0u;
const uint SHADING_MODEL_UNLIT = 1u;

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
    float specular;
    uint padding1;
    uint padding2;
};

layout(std140, binding = 0) uniform FrameUniforms {
    mat4 viewProjection;
    vec3 cameraPosition;
    float farPlane;
    uint viewMode;
    float exposure;
    // Zero until the DFG pass has run, and a zero handle must not be sampled.
    uvec2 dfgTable;
    vec3 toSun;
    uint hasSun;
    vec3 sunIlluminance;
    float sunAngularRadius;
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
