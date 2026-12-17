#include "shaders/lighting/Sh.glsl"
#include "SkyBake.glsl"

out vec4 outColor;

void main() {
    // TODO(S13-T17): coefficient uint(gl_FragCoord.x), summed over every texel of the source's sourceLevel as radiance x
    // shBasis x the texel's solid angle, then times its band's A_l: pi, 2 pi / 3 or pi / 4.
    outColor = vec4(0.0, 0.0, 0.0, 1.0);
}
