#include "ForwardCommon.glsl"
#include "ColorSpace.glsl"
#include "StandardSurface.glsl"

in vec2 uv0;
in vec3 worldNormal;
in vec4 worldTangent;
flat in uint materialRecord;

out vec4 outColor;

bool getShownData(SurfaceInputs surface, out vec3 data) {
    if (viewMode == VIEW_MODE_NORMALS) {
        data = surface.normal * 0.5 + 0.5;
        return true;
    }
    if (viewMode == VIEW_MODE_ROUGHNESS) {
        data = vec3(surface.roughness);
        return true;
    }
    if (viewMode == VIEW_MODE_METALLIC) {
        data = vec3(surface.metallic);
        return true;
    }
    if (viewMode == VIEW_MODE_OCCLUSION) {
        data = vec3(surface.occlusion);
        return true;
    }
    return false;
}

void main() {
    GpuMaterial material = materials[materialRecord];
    SurfaceInputs surface = evaluateSurface(material, uv0, worldNormal, worldTangent);

#ifdef TE_ALPHA_CUTOUT
    if (surface.opacity < material.alphaCutoff) {
        discard;
    }
#endif

    vec3 data;
    if (getShownData(surface, data)) {
        // The final pass sRGB-encodes every mode, so data goes in decoded to come out as its own byte.
        outColor = vec4(srgbToLinear(data), 1.0);
        return;
    }

    vec3 color = surface.baseColor;
    if (viewMode == VIEW_MODE_LIT) {
        // TODO(S13-T4): the light loop over toShadingInputs(surface) replaces the exposed base colour.
        color *= exposure;
    }

#ifdef TE_ALPHA_BLENDED
    outColor = vec4(color, surface.opacity);
#else
    outColor = vec4(color, 1.0);
#endif
}
