vec3 linearToSrgb(vec3 linear) {
    vec3 lower = 12.92 * linear;
    vec3 upper = 1.055 * pow(max(linear, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lower, upper, step(vec3(0.0031308), linear));
}

vec3 tonemapPbrNeutral(vec3 color) {
    float startCompression = 0.76;
    float desaturation = 0.5;

    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * pow(x, 2.0) : 0.04;
    color -= offset;

    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) {
        return color;
    }

    float d = 1 - startCompression;
    float newPeak = 1 - pow(d, 2) / (peak + d - startCompression);

    color = color * (newPeak / peak);

    float g = 1 - 1 / (desaturation * (peak - newPeak) + 1);

    return mix(color, vec3(newPeak), g);
}

vec3 tonemapReinhard(vec3 color) {
    float L = 0.2126 * color.r + 0.7152 * color.g + 0.0722 * color.b;
    color = color / (1 + L);
    return color;
}

vec3 tonemapAcesFitted(vec3 color) {
    color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
    color = clamp(color, 0.0, 1.0);
    return color;
}
