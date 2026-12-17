#include "shaders/common/Math.glsl"

// Every alpha below is the perceptual roughness squared.

// GGX (Walter et al. 2007, "Microfacet Models for Refraction through Rough Surfaces"): how many microfacets face along
// H. A smooth surface gives a tall, narrow peak and a rough one a low, wide one.
float distributionGgx(float NoH, float alpha) {
    float alphaPowered = alpha * alpha;
    float d = NoH * NoH * (alphaPowered - 1) + 1;
    float D = alphaPowered / (PI * d * d);
    return D;
}

// Height-correlated Smith masking and shadowing (Heitz 2014, "Understanding the Masking-Shadowing Function"), with the
// 1 / (4 NoL NoV) already folded in, so the specular is D * V * F with no further division.
float visibilitySmithGgxCorrelated(float NoV, float NoL, float alpha) {
    float alphaPowered = alpha * alpha;
    float viewTerm = NoL * sqrt(NoV * NoV * (1 - alphaPowered) + alphaPowered);
    float lightTerm = NoV * sqrt(NoL * NoL * (1 - alphaPowered) + alphaPowered);
    float V = 0.5 / (viewTerm + lightTerm);
    return V;
}

// Schlick's Fresnel (Schlick 1994, "An Inexpensive BRDF Model for Physically-based Rendering"): the reflectance rises
// from f0 seen head-on to f90 at a grazing angle.
vec3 fresnelSchlick(vec3 f0, float f90, float VoH) {
    return f0 + (f90 - f0) * pow(1 - VoH, 5);
}

// Inverts the gloss mapping of Chan 2018, "Material Advances in Call of Duty: WWII", alpha^2 = 2 / (1 + 2^(18 gloss)),
// giving a gloss from 0 (rough) to 1 (smooth).
float glossFromAlpha(float alpha) {
    return clamp(log2(2 / (alpha * alpha) - 1) / 18, 0, 1);
}

// Chan's multiscattering diffuse (Chan 2018, "Material Advances in Call of Duty: WWII"): flatter than Lambert on rough
// surfaces and darker at grazing angles on smooth ones.
// Without the albedo and the 1 / PI, so the DFG table's blue channel integrates the same function the lights use.
float diffuseChan(float NoV, float NoL, float NoH, float LoH, float gloss) {
    float roughEnd = LoH + pow(1 - LoH, 5);
    float smoothEnd = mix(1.0, 0.25, pow(1 - NoL, 5)) * mix(1.0, 0.25, pow(1 - NoV, 5));
    float blend = clamp(2.2 * gloss - 0.5, 0, 1);

    float A = 34.5 * gloss * gloss - 59 * gloss + 24.5;
    float B = max(73.2 * gloss - 21.2, 8.9);

    float Fd = mix(roughEnd, smoothEnd, blend) + A * exp2(-B * sqrt(NoH)) * LoH;
    return Fd;
}
