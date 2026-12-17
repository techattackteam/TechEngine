#include "ForwardCommon.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inTangent;
layout(location = 3) in vec2 inUv0;

out vec2 uv0;
out vec3 worldPosition;
out vec3 worldNormal;
out vec4 worldTangent;
flat out uint materialRecord;

void main() {
    uvec2 drawInstance = drawInstances[gl_BaseInstance + gl_InstanceID];
    uv0 = inUv0;

    mat3 world3 = mat3(instanceWorlds[drawInstance.x]);
    worldNormal = transpose(inverse(world3)) * inNormal;
    if (determinant(world3) < 0.0) {
        worldTangent = vec4(world3 * inTangent.xyz, -inTangent.w);
    } else {
        worldTangent = vec4(world3 * inTangent.xyz, inTangent.w);
    }
    materialRecord = drawInstance.y;
    vec4 world = instanceWorlds[drawInstance.x] * vec4(inPosition, 1.0);
    worldPosition = world.xyz;
    gl_Position = viewProjection * world;
}
