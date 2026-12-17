#include "shaders/forward/ForwardCommon.glsl"

out vec3 worldPosition;

const vec2 CORNERS[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0)
);

void main() {
    vec2 corner = CORNERS[gl_VertexID] * farPlane;
    worldPosition = vec3(cameraPosition.x + corner.x, 0.0, cameraPosition.z + corner.y);
    gl_Position = viewProjection * vec4(worldPosition, 1.0);
}
