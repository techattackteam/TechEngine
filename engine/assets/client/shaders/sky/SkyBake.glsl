// The binding number and SkyBakeUniforms' layout are also in engine/client/src/render/SkyLighting.cpp; change both together.
layout (std140, binding = 3) uniform SkyBakeUniforms {
    // The equirect image in the cube pass, and the source cube in the prefilter and the SH passes.
    uvec2 source;
    uint face;
    float roughness;
    // The image's height in the cube pass, and the source cube's face size in the prefilter and the SH passes.
    uint sourceSize;
    uint sourceLevel;
    uint targetSize;
    uint padding;
};

// Each face's centre direction, and the directions that u and v run along it, in GL's face order +X, -X, +Y, -Y, +Z, -Z.
const vec3 FACE_FORWARD[6] = vec3[](vec3(1.0, 0.0, 0.0), vec3(-1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, -1.0, 0.0), vec3(0.0, 0.0, 1.0), vec3(0.0, 0.0, -1.0));
const vec3 FACE_U[6] = vec3[](vec3(0.0, 0.0, -1.0), vec3(0.0, 0.0, 1.0), vec3(1.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), vec3(-1.0, 0.0, 0.0));
const vec3 FACE_V[6] = vec3[](vec3(0.0, -1.0, 0.0), vec3(0.0, -1.0, 0.0), vec3(0.0, 0.0, 1.0), vec3(0.0, 0.0, -1.0), vec3(0.0, -1.0, 0.0), vec3(0.0, -1.0, 0.0));

// uv runs from 0 to 1 across the face, with v = 0 on the face's first row.
vec3 cubeDirection(uint face, vec2 uv) {
    vec2 st = uv * 2.0 - 1.0;
    return normalize(FACE_FORWARD[face] + st.x * FACE_U[face] + st.y * FACE_V[face]);
}
