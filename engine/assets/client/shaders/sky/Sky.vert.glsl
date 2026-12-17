#include "shaders/common/Fullscreen.glsl"

out vec2 clipPosition;

void main() {
    clipPosition = fullscreenCorner();
    gl_Position = vec4(clipPosition, 0.0, 1.0);
}
