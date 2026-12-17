#include "shaders/forward/ForwardCommon.glsl"

layout (location = 0) in vec3 inPosition;
layout (location = 1) in vec4 inColor;

out vec4 color;

void main() {
    color = inColor;
    gl_Position = viewProjection * vec4(inPosition, 1.0);
}
