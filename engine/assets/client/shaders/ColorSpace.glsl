vec3 linearToSrgb(vec3 linear) {
    vec3 lower = 12.92 * linear;
    vec3 upper = 1.055 * pow(max(linear, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lower, upper, step(vec3(0.0031308), linear));
}
