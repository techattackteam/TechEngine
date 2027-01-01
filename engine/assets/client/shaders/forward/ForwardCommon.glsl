// The binding numbers and FrameUniforms' layout are also in engine/client/src/render/FrameRenderer.cpp, GpuLight's layout is
// also in engine/client/src/render/LightList.hpp, the view modes are the values of ViewMode in engine/client/include/TechEngine/client/render/RenderView.hpp, and the shading models are the
// values of MaterialShadingModel in engine/core/include/TechEngine/core/material/Material.hpp; change both together.

const uint VIEW_MODE_LIT = 0u;
const uint VIEW_MODE_UNLIT = 1u;
const uint VIEW_MODE_WIREFRAME = 2u;
const uint VIEW_MODE_NORMALS = 3u;
const uint VIEW_MODE_ROUGHNESS = 4u;
const uint VIEW_MODE_METALLIC = 5u;
const uint VIEW_MODE_OCCLUSION = 6u;
const uint VIEW_MODE_DEPTH = 7u;
const uint VIEW_MODE_TILE_LIGHTS = 8u;
const uint VIEW_MODE_DEPTH_BIN_LIGHTS = 9u;
const uint VIEW_MODE_SHADED_LIGHTS = 10u;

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

struct GpuLight {
    vec3 position;
    float inverseRangeSquared;
    vec3 intensity;
    float coneScale;
    vec3 direction;
    float coneOffset;
    // A sphere in world space, and the light is 0 everywhere outside it.
    vec3 boundsCenter;
    float boundsRadius;
};

layout (std140, binding = 0) uniform FrameUniforms {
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
    // Lights, LightTiles and LightBins are not bound when this is 0, so none of them may be read.
    uint lightCount;
    // 1 when the view's image has more than one sample.
    uint multisampled;
    // Both zero until a sky is baked, and a zero handle must not be sampled.
    uvec2 skyCube;
    uvec2 skyIrradiance;
    float skyIntensity;
    float skyLastMip;
    // In pixels.
    uvec2 viewExtent;
    // A view depth is in bin log2(depth) * lightBinScale + lightBinOffset.
    float lightBinScale;
    float lightBinOffset;
};

layout (std430, binding = 0) readonly buffer Materials {
    GpuMaterial materials[];
};

layout (std430, binding = 1) readonly buffer InstanceWorlds {
    mat4 instanceWorlds[];
};

layout (std430, binding = 2) readonly buffer DrawInstances {
    uvec2 drawInstances[];
};

layout (std430, binding = 3) readonly buffer Lights {
    GpuLight lights[];
};
