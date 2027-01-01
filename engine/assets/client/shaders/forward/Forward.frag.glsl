#include "ForwardCommon.glsl"
#include "shaders/image/ColorSpace.glsl"
#include "shaders/surface/StandardSurface.glsl"
#include "shaders/lighting/LightMasks.glsl"
#include "shaders/lighting/LightCountRamp.glsl"
#include "shaders/lighting/Lobes.glsl"
#include "shaders/lighting/Sh.glsl"

layout (std430, binding = 4) readonly buffer LightTiles {
    uint lightTiles[];
};

layout (std430, binding = 5) readonly buffer LightBins {
    uint lightBins[];
};

in vec2 uv0;
in vec3 worldPosition;
in vec3 worldNormal;
in vec4 worldTangent;
flat in uint materialRecord;

out vec4 outColor;

// Moves the reflected ray to the nearest point on the sun's disk (Lagarde and de Rousiers 2014, "Moving Frostbite to
// PBR"), so a smooth surface shows a round highlight instead of a dot.
vec3 sunSpecularDirection(vec3 reflected) {
    float reflectedToSun = clamp(dot(reflected, toSun), -1.0, 1.0);
    float diskCosine = cos(sunAngularRadius);
    if (reflectedToSun >= diskCosine) {
        return reflected;
    }

    vec3 tangent = reflected - reflectedToSun * toSun;
    float tangentLengthSquared = dot(tangent, tangent);
    if (tangentLengthSquared <= 1e-8) {
        vec3 referenceAxis = abs(toSun.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        tangent = normalize(cross(toSun, referenceAxis));
    } else {
        tangent *= inversesqrt(tangentLengthSquared);
    }

    return diskCosine * toSun + sin(sunAngularRadius) * tangent;
}

// The diffuse and NoL use toLight; only the sun's disk gives the specular another direction.
vec3 evaluateLobes(ShadingInputs shading, vec3 toView, vec3 toLight, vec3 specularToLight, vec3 dfg) {
    vec3 N = shading.normal;
    float NoL = dot(N, toLight);
    if (NoL <= 0.0) {
        return vec3(0.0);
    }
    float NoV = clamp(dot(N, toView), 1e-4, 1.0);
    float alpha = shading.roughness * shading.roughness;

    vec3 H = normalize(toView + toLight);
    float NoH = clamp(dot(N, H), 0.0, 1.0);
    float LoH = clamp(dot(toLight, H), 0.0, 1.0);
    vec3 diffuse = shading.diffuseAlbedo / PI * diffuseChan(NoV, NoL, NoH, LoH, glossFromAlpha(alpha));

    vec3 specularHalf = normalize(toView + specularToLight);
    float specularNoL = clamp(dot(N, specularToLight), 0.0, 1.0);
    float specularNoH = clamp(dot(N, specularHalf), 0.0, 1.0);
    float specularVoH = clamp(dot(toView, specularHalf), 0.0, 1.0);
    vec3 specular = distributionGgx(specularNoH, alpha) * visibilitySmithGgxCorrelated(NoV, specularNoL, alpha) * fresnelSchlick(shading.f0, shading.f90, specularVoH);

    // GGX loses the light that bounces more than once between microfacets. The scale below (Turquin 2019, "Practical
    // multiple scattering compensation for microfacet models") puts it back, using the single-scattering albedo from
    // the DFG table.
    float singleScatter = dfg.r + dfg.g;
    specular *= 1.0 + shading.f0 * (1.0 / singleScatter - 1.0);

    if (dot(toLight, shading.vertexNormal) <= 0.0) {
        specular = vec3(0.0);
    }

    return (diffuse + specular) * NoL;
}

vec3 lightSun(ShadingInputs shading, vec3 toView, vec3 dfg) {
    vec3 specularDirection = sunSpecularDirection(reflect(-toView, shading.normal));
    return evaluateLobes(shading, toView, toSun, specularDirection, dfg) * sunIlluminance;
}

vec3 lightLocal(ShadingInputs shading, vec3 toView, vec3 dfg, GpuLight light) {
    vec3 lightVector = light.position - worldPosition;
    // The 0.0001 floor is 1 cm squared, so a pixel at the light divides by it instead of by zero.
    float distanceSquared = max(dot(lightVector, lightVector), 0.0001);
    vec3 toLight = lightVector * inversesqrt(distanceSquared);

    // The inverse-square law, times a window that fades it smoothly to exactly 0 at the light's range (Lagarde and de Rousiers
    // 2014, "Moving Frostbite to PBR"). The cone below comes from the same paper.
    float rangeFactor = distanceSquared * light.inverseRangeSquared;
    float window = clamp(1.0 - rangeFactor * rangeFactor, 0.0, 1.0);
    float distanceAttenuation = window * window / distanceSquared;

    // light.direction points away from the light, hence -toLight. The scale and offset map cos(outer)..cos(inner) to 0..1.
    float cone = clamp(dot(light.direction, -toLight) * light.coneScale + light.coneOffset, 0.0, 1.0);
    float coneAttenuation = cone * cone;

    return evaluateLobes(shading, toView, toLight, toLight, dfg) * light.intensity * distanceAttenuation * coneAttenuation;
}

// How fast the sky's reflection fades below the horizon: at 3 it is gone about 19 degrees below. Tuned on Sponza, not from a paper.
const float HORIZON_FADE = 3.0;

// Fdez-Aguera 2019, "A Multiple-Scattering Microfacet Model for Real-Time Image-based Lighting", Listing 1: the DFG
// table's scale and bias give the single-scattered specular, and the energy it loses, 1 - Ess, comes back as
// multiple scattering lit by the irradiance.
vec3 lightSky(ShadingInputs shading, vec3 toView, vec3 dfg) {
    vec3 reflected = reflect(-toView, shading.normal);
    vec3 radiance = textureLod(samplerCube(skyCube), reflected, shading.roughness * skyLastMip).rgb;

    // A normal map can tilt the reflection into the surface, where the sky is hidden (Russell 2015, "Horizon Occlusion for
    // Normal Mapped Reflections"). It fades by its angle below the vertex normal's horizon: dot(reflected, shading.normal)
    // is NoV, so it would not see it.
    float horizon = clamp(1.0 + HORIZON_FADE * dot(reflected, shading.vertexNormal), 0.0, 1.0);
    radiance *= horizon * horizon;

    vec3 irradiance = shIrradiance(skyIrradiance, shading.normal) / PI;

    vec3 singleScatter = shading.f0 * dfg.r + shading.f90 * dfg.g;
    float singleScatterAlbedo = dfg.r + dfg.g;
    vec3 averageFresnel = shading.f0 + (1.0 - shading.f0) / 21.0;
    vec3 multipleScatter = singleScatter * averageFresnel / (1.0 - averageFresnel * (1.0 - singleScatterAlbedo));
    vec3 specular = singleScatter * radiance + multipleScatter * (1.0 - singleScatterAlbedo) * irradiance;

    vec3 diffuse = shading.diffuseAlbedo * dfg.b * irradiance;

    return (specular + diffuse) * skyIntensity * shading.occlusion;
}

uint getDepthBin() {
    float viewDepth = max(1.0 / gl_FragCoord.w, 1e-6);
    return uint(clamp(log2(viewDepth) * lightBinScale + lightBinOffset, 0.0, float(LIGHT_BIN_COUNT - 1u)));
}

// Each mask holds the 32 lights from word * 32 on.
uint getTileMask(uint word) {
    uvec2 tile = uvec2(gl_FragCoord.xy) / LIGHT_TILE_SIZE;
    uint tileIndex = tile.y * getLightTileCount().x + tile.x;
    return lightTiles[tileIndex * getLightWordCount() + word];
}

uint getDepthBinMask(uint word) {
    return lightBins[getDepthBin() * getLightWordCount() + word];
}

// The lights that can reach this pixel.
uint getLightMask(uint word) {
    return getTileMask(word) & getDepthBinMask(word);
}

vec3 lightSurface(ShadingInputs shading) {
    vec3 toView = normalize(cameraPosition - worldPosition);
    float NoV = clamp(dot(shading.normal, toView), 0.0, 1.0);
    vec3 dfg = vec3(1.0, 0.0, 1.0);
    if (dfgTable != uvec2(0)) {
        dfg = textureLod(sampler2D(dfgTable), vec2(NoV, shading.roughness), 0.0).rgb;
    }

    vec3 color = shading.emissive;
    if (hasSun != 0u) {
        float sunVisibility = 1.0;
        color += sunVisibility * lightSun(shading, toView, dfg);
    }
    for (uint word = 0u; word < getLightWordCount(); word++) {
        uint mask = getLightMask(word);
        while (mask != 0u) {
            uint light = word * 32u + uint(findLSB(mask));
            mask &= mask - 1u;
            float lightVisibility = 1.0;
            color += lightVisibility * lightLocal(shading, toView, dfg, lights[light]);
        }
    }
    if (skyCube != uvec2(0)) {
        color += lightSky(shading, toView, dfg);
    }
    return color;
}

uint countShownLights(uint shadingModel) {
    if (viewMode == VIEW_MODE_TILE_LIGHTS) {
        uint count = 0u;
        for (uint word = 0u; word < getLightWordCount(); word++) {
            count += bitCount(getTileMask(word));
        }
        return count;
    }

    if (viewMode == VIEW_MODE_DEPTH_BIN_LIGHTS) {
        uint count = 0u;
        for (uint word = 0u; word < getLightWordCount(); word++) {
            count += bitCount(getDepthBinMask(word));
        }
        return count;
    }

    if (viewMode == VIEW_MODE_SHADED_LIGHTS && shadingModel == SHADING_MODEL_LIT) {
        uint count = 0u;
        for (uint word = 0u; word < getLightWordCount(); word++) {
            count += bitCount(getLightMask(word));
        }
        return count;
    }
    return 0u;
}

vec3 getLightView(SurfaceInputs surface, uint shadingModel) {
    uint count = countShownLights(shadingModel);
    // Both halves are sRGB values, as the ramp in the editor's panel is.
    vec3 color = mix(linearToSrgb(surface.baseColor), getLightCountColor(count), 0.5);
    if (viewMode == VIEW_MODE_TILE_LIGHTS) {
        uvec2 pixelInTile = uvec2(gl_FragCoord.xy) % LIGHT_TILE_SIZE;
        if (pixelInTile.x == 0u || pixelInTile.y == 0u) {
            color = mix(color, vec3(1.0), 0.3);
        }
    }
    if (viewMode == VIEW_MODE_DEPTH_BIN_LIGHTS && getDepthBin() % 2u == 1u) {
        color *= 0.7;
    }
    return color;
}

bool getShownData(SurfaceInputs surface, uint shadingModel, out vec3 data) {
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
    if (viewMode == VIEW_MODE_DEPTH) {
        // The distance along the view, black at the camera and white at the far plane. Its logarithm keeps the near metres apart.
        float viewDepth = 1.0 / gl_FragCoord.w;
        data = vec3(log2(1.0 + viewDepth) / log2(1.0 + farPlane));
        return true;
    }
    if (viewMode == VIEW_MODE_TILE_LIGHTS || viewMode == VIEW_MODE_DEPTH_BIN_LIGHTS || viewMode == VIEW_MODE_SHADED_LIGHTS) {
        data = getLightView(surface, shadingModel);
        return true;
    }
    return false;
}

void main() {
    GpuMaterial material = materials[materialRecord];
    SurfaceInputs surface = evaluateSurface(material, uv0, worldNormal, worldTangent);

    // In a multisampled view the cut-out pipelines turn this into coverage, so every write to outColor carries it.
    float coverage = 1.0;
    #ifdef TE_ALPHA_CUTOUT
    if (multisampled != 0u) {
        // Sharpened alpha to coverage (Golus 2017, "Anti-aliased Alpha Test: The Esoteric Alpha To Coverage"): the alpha
        // goes from 0 to 1 across about one pixel, centred on the cutoff, so the edge covers only part of the samples.
        coverage = (surface.opacity - material.alphaCutoff) / max(fwidth(surface.opacity), 0.0001) + 0.5;
    } else if (surface.opacity < material.alphaCutoff) {
        discard;
    }
    #endif

    vec3 data;
    if (getShownData(surface, material.shadingModel, data)) {
        // The final pass sRGB-encodes every mode, so data goes in decoded to come out as its own byte.
        outColor = vec4(srgbToLinear(data), coverage);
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
    outColor = vec4(color, coverage);
    #endif
}
