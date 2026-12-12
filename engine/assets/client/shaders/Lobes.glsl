const float PI = 3.14159265359;

// Every alpha below is the perceptual roughness squared.

float distributionGgx(float NoH, float alpha) {
    float alphaPowered = alpha * alpha;
    float d = NoH * NoH * (alphaPowered - 1) + 1;
    float D = alphaPowered / (PI * d * d);
    return D;
}

float visibilitySmithGgxCorrelated(float NoV, float NoL, float alpha) {
    float alphaPowered = alpha * alpha;
    float a2 = alphaPowered;
    float viewTerm = NoL * sqrt(NoV * NoV * (1 - a2) + a2);
    float lightTerm = NoV * sqrt(NoL * NoL * (1 - a2) + a2);
    float V = 0.5 / (viewTerm + lightTerm);
    return V;
}

vec3 fresnelSchlick(vec3 f0, float f90, float VoH) {
    return f0 + (f90 - f0) * pow(1 - VoH, 5);
}

float glossFromAlpha(float alpha) {
    return clamp(log2(2 / (alpha * alpha) - 1) / 18, 0, 1);
}

// Without the albedo and the 1 / PI, so the DFG table's blue channel integrates the same function the lights use.
float diffuseChan(float NoV, float NoL, float NoH, float LoH, float gloss) {
    float roughEnd = LoH + pow(1 - LoH, 5);                                           // Fd0, the rough end
    float smoothEnd = mix(1.0f, 0.25f, pow(1 - NoL, 5)) * mix(1.0f, 0.25f, pow(1 - NoV, 5));  // Fd1, the smooth end
    float blend = clamp(2.2 * gloss - 0.5, 0, 1);

    float A = 34.5 * gloss * gloss - 59 * gloss + 24.5;
    float B = max(73.2 * gloss - 21.2, 8.9);

    float Fd = mix(roughEnd, smoothEnd, blend) + A * exp2(-B * sqrt(NoH)) * LoH;// the last term is the retroreflective bump
    return Fd;
}
