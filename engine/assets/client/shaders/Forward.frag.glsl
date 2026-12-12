#include "ForwardCommon.glsl"
#include "ColorSpace.glsl"
#include "StandardSurface.glsl"
#include "Lobes.glsl"

in vec2 uv0;
in vec3 worldPosition;
in vec3 worldNormal;
in vec4 worldTangent;
flat in uint materialRecord;

out vec4 outColor;

// The largest finite value of the half-float colour target; anything above it would be written as infinity.
const float HALF_FLOAT_MAX = 65504.0;

vec3 sunSpecularDirection(vec3 reflected) {
    // TODO(S13-T4): the point of the sun's disk nearest the reflected view, or the reflected view when it falls inside the disk.
    return toSun;
}

vec3 lightSun(ShadingInputs shading, vec3 toView, vec3 dfg) {
    // TODO(S13-T4): Chan's diffuse toward toSun and GGX's specular toward sunSpecularDirection, the specular scaled by
    // 1 + F0 (1 / Ess - 1) with Ess = dfg.r + dfg.g, both times sunIlluminance and NoL.
    return vec3(0.0);
}

vec3 lightSurface(ShadingInputs shading) {
    // TODO(S13-T4): the view direction from cameraPosition, the DFG read (no compensation while dfgTable is zero), and
    // emissive plus the sun times a visibility of 1 when hasSun is set.
    return vec3(0.0);
}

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
        if (material.shadingModel == SHADING_MODEL_LIT) {
            color = lightSurface(toShadingInputs(surface));
        }
        color = min(color * exposure, vec3(HALF_FLOAT_MAX));
    }

#ifdef TE_ALPHA_BLENDED
    outColor = vec4(color, surface.opacity);
#else
    outColor = vec4(color, 1.0);
#endif
}
