#include "shaders/common/Fullscreen.glsl"

void main() {
    gl_Position = vec4(fullscreenCorner(), 0.0, 1.0);
}
