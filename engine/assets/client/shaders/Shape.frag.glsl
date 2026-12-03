#include "ColorSpace.glsl"

in vec4 color;

out vec4 outColor;

void main() {
    outColor = vec4(linearToSrgb(color.rgb), 1.0);
}
