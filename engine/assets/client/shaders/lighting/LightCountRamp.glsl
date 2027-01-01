// Also in engine/client/include/TechEngine/client/render/LightCountRamp.hpp, which the editor's panel draws; change both together.
const float LIGHT_COUNT_RAMP_MAX = 512.0;
const int LIGHT_COUNT_RAMP_SIZE = 9;
const vec3 LIGHT_COUNT_RAMP[LIGHT_COUNT_RAMP_SIZE] = vec3[](
    vec3(0.0, 0.0, 0.2),
    vec3(0.0, 0.0, 1.0),
    vec3(0.0, 1.0, 1.0),
    vec3(0.0, 1.0, 0.5),
    vec3(0.0, 1.0, 0.0),
    vec3(1.0, 1.0, 0.0),
    vec3(1.0, 0.65, 0.0),
    vec3(1.0, 0.0, 0.0),
    vec3(1.0, 1.0, 1.0)
);

vec3 getLightCountColor(uint count) {
    float heat = clamp(log2(1.0 + float(count)) / log2(1.0 + LIGHT_COUNT_RAMP_MAX), 0.0, 1.0);
    float position = heat * float(LIGHT_COUNT_RAMP_SIZE - 1);
    int stop = min(int(position), LIGHT_COUNT_RAMP_SIZE - 2);
    return mix(LIGHT_COUNT_RAMP[stop], LIGHT_COUNT_RAMP[stop + 1], position - float(stop));
}
