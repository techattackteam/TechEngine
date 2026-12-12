const float PI = 3.14159265359;

// Every alpha below is the perceptual roughness squared.

float distributionGgx(float NoH, float alpha) {
    // TODO(S13-T4): GGX's D.
    return 0.0;
}

float visibilitySmithGgxCorrelated(float NoV, float NoL, float alpha) {
    // TODO(S13-T4): the height-correlated Smith term in its full form, which already holds the 1 / (4 NoL NoV).
    return 0.0;
}

vec3 fresnelSchlick(vec3 f0, float f90, float VoH) {
    // TODO(S13-T4): Schlick's Fresnel.
    return f0;
}

float glossFromAlpha(float alpha) {
    // TODO(S13-T4): Chan's gloss from alpha, clamped to 0 and 1.
    return 0.0;
}

// Without the albedo and the 1 / PI, so the DFG table's blue channel integrates the same function the lights use.
float diffuseChan(float NoV, float NoL, float NoH, float LoH, float gloss) {
    // TODO(S13-T4): Chan's diffuse, with its retroreflective term.
    return 1.0;
}
