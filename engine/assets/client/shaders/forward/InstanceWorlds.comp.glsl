// The binding numbers and the group size are also in engine/client/src/render/FrameRenderer.cpp, and NO_PREVIOUS_INSTANCE in
// engine/client/src/render/FrameView.hpp; change both together.

layout (local_size_x = 64) in;

const uint NO_PREVIOUS_INSTANCE = 0xFFFFFFFFu;

layout (std140, binding = 3) uniform InterpolationUniforms {
    // 0 is the previous packet and 1 is the current one.
    float blend;
    uint instanceCount;
};

layout (std430, binding = 1) writeonly buffer InstanceWorlds {
    mat4 instanceWorlds[];
};

// Not bound when there is no previous packet, or it has no instance.
layout (std430, binding = 2) readonly buffer PreviousWorlds {
    mat4 previousWorlds[];
};

layout (std430, binding = 3) readonly buffer CurrentWorlds {
    mat4 currentWorlds[];
};

// One per current instance: its index in previousWorlds, or NO_PREVIOUS_INSTANCE.
layout (std430, binding = 4) readonly buffer InstanceMatches {
    uint instanceMatches[];
};

// Orthonormalizes the axes, which also takes a mesh's shear and mirror out of the turn.
mat3 extractRotation(mat3 m) {
    vec3 x = normalize(m[0]);
    vec3 y = normalize(m[1] - x * dot(x, m[1]));
    return mat3(x, y, cross(x, y));
}

// A quaternion, as xyzw.
vec4 toQuaternion(mat3 m) {
    // Each is 4 times the square of a component.
    vec4 squares = 1.0 + vec4(m[0][0] - m[1][1] - m[2][2], m[1][1] - m[0][0] - m[2][2], m[2][2] - m[0][0] - m[1][1], m[0][0] + m[1][1] + m[2][2]);
    vec3 sums = vec3(m[1][0] + m[0][1], m[2][0] + m[0][2], m[2][1] + m[1][2]);
    vec3 differences = vec3(m[1][2] - m[2][1], m[2][0] - m[0][2], m[0][1] - m[1][0]);
    // Built from the largest, because a half turn has a w of 0.
    float largest = max(max(squares.x, squares.y), max(squares.z, squares.w));
    if (largest == squares.w) {
        return normalize(vec4(differences, squares.w));
    }
    if (largest == squares.x) {
        return normalize(vec4(squares.x, sums.x, sums.y, differences.x));
    }
    if (largest == squares.y) {
        return normalize(vec4(sums.x, squares.y, sums.z, differences.y));
    }
    return normalize(vec4(sums.y, sums.z, squares.z, differences.z));
}

mat3 toMatrix(vec4 q) {
    vec3 d = q.xyz * 2.0;
    float xx = q.x * d.x, yy = q.y * d.y, zz = q.z * d.z;
    float xy = q.x * d.y, xz = q.x * d.z, yz = q.y * d.z;
    float wx = q.w * d.x, wy = q.w * d.y, wz = q.w * d.z;
    return mat3(
    1.0 - yy - zz, xy + wz, xz - wy,
    xy - wz, 1.0 - xx - zz, yz + wx,
    xz + wy, yz - wx, 1.0 - xx - yy);
}

vec4 slerp(vec4 from, vec4 to, float t) {
    float cosAngle = dot(from, to);
    // q and -q are the same rotation, and the one with a positive dot is the short way round.
    if (cosAngle < 0.0) {
        to = -to;
        cosAngle = -cosAngle;
    }
    // sin(angle) goes to 0 here, and a lerp this close gives the same result.
    if (cosAngle > 0.9995) {
        return normalize(mix(from, to, t));
    }
    float angle = acos(cosAngle);
    return normalize(sin((1.0 - t) * angle) * from + sin(t * angle) * to);
}

void main() {
    uint index = gl_GlobalInvocationID.x;
    if (index >= instanceCount) {
        return;
    }

    mat4 current = currentWorlds[index];
    uint match = instanceMatches[index];
    if (match == NO_PREVIOUS_INSTANCE) {
        instanceWorlds[index] = current;
        return;
    }
    mat4 previous = previousWorlds[match];

    mat3 previousRotation = extractRotation(mat3(previous));
    mat3 currentRotation = extractRotation(mat3(current));
    // Scale, shear and mirror.
    mat3 previousRest = transpose(previousRotation) * mat3(previous);
    mat3 currentRest = transpose(currentRotation) * mat3(current);
    mat3 rotation = toMatrix(slerp(toQuaternion(previousRotation), toQuaternion(currentRotation), blend));
    mat3 linear = rotation * (previousRest * (1.0 - blend) + currentRest * blend);
    vec3 position = mix(previous[3].xyz, current[3].xyz, blend);

    instanceWorlds[index] = mat4(vec4(linear[0], 0.0), vec4(linear[1], 0.0), vec4(linear[2], 0.0), vec4(position, 1.0));
}
