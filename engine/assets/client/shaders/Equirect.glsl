// u wraps where the direction crosses the image's left and right edges, so screen-space derivatives jump there and
// an implicit-lod sample picks the smallest mip: sample with an explicit lod.

const float PI = 3.14159265358979323846;

vec2 equirectUv(vec3 direction) {
    float u = 0.5 + atan(direction.x, -direction.z) / (2.0 * PI);
    float v = 0.5 - asin(clamp(direction.y, -1.0, 1.0)) / PI;
    return vec2(u, v);
}
