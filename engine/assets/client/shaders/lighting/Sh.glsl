// The irradiance texture holds one coefficient per texel, in this order, and engine/client/src/render/FrameRenderer.cpp
// counts them too: L00, L1-1, L10, L11, L2-2, L2-1, L20, L21, L22. Each is already convolved with the cosine lobe, so a
// texel holds A_l x L_lm, not L_lm. The basis takes Ramamoorthi and Hanrahan's z as the engine's y and their y as the
// engine's z, so L10 is the up axis.
const uint SH_COEFFICIENT_COUNT = 9u;

void shBasis(vec3 direction, out float basis[SH_COEFFICIENT_COUNT]) {
    // TODO(S13-T17): Eq. 3's basis, with the axes above.
    for (uint i = 0u; i < SH_COEFFICIENT_COUNT; i++) {
        basis[i] = 0.0;
    }
}

vec3 shIrradiance(uvec2 coefficients, vec3 normal) {
    // TODO(S13-T17): the sum of each texel times shBasis(normal).
    return vec3(0.0);
}
