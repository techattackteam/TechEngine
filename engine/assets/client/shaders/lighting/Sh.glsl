// The irradiance texture holds one coefficient per texel, in this order, and engine/client/src/render/SkyLighting.cpp
// counts them too: L00, L1-1, L10, L11, L2-2, L2-1, L20, L21, L22. Each is already convolved with the cosine lobe, so a
// texel holds A_l x L_lm, not L_lm. The basis takes Ramamoorthi and Hanrahan's z as the engine's y and their y as the
// engine's z, so L10 is the up axis.
const uint SH_COEFFICIENT_COUNT = 9u;

// The first nine real spherical harmonics (Ramamoorthi and Hanrahan 2001, "An Efficient Representation for Irradiance
// Environment Maps", Eq. 3): a constant, three linear and five quadratic functions of a unit direction.
void shBasis(vec3 direction, out float basis[SH_COEFFICIENT_COUNT]) {
    vec3 n = normalize(direction);
    basis[0] = 0.282095;
    basis[1] = 0.488603 * n.z;
    basis[2] = 0.488603 * n.y;
    basis[3] = 0.488603 * n.x;
    basis[4] = 1.092548 * n.x * n.z;
    basis[5] = 1.092548 * n.z * n.y;
    basis[6] = 0.315392 * (3.0 * n.y * n.y - 1.0);
    basis[7] = 1.092548 * n.x * n.y;
    basis[8] = 0.546274 * (n.x * n.x - n.z * n.z);
}

vec3 shIrradiance(uvec2 coefficients, vec3 normal) {
    float basis[SH_COEFFICIENT_COUNT];
    shBasis(normal, basis);
    vec3 irradiance = vec3(0.0);
    for (uint i = 0u; i < SH_COEFFICIENT_COUNT; i++) {
        vec3 texel = texelFetch(sampler2D(coefficients), ivec2(i, 0), 0).rgb;
        irradiance += basis[i] * texel;
    }
    return irradiance;
}
