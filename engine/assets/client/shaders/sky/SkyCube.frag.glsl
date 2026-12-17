#include "Equirect.glsl"
#include "SkyBake.glsl"

out vec4 outColor;

void main() {
    vec3 direction = cubeDirection(face, gl_FragCoord.xy / float(targetSize));
    // TODO(S13-T17): an lod that matches a cube texel's footprint in the image; lod 0 aliases an image much wider than
    // four faces.
    outColor = vec4(textureLod(sampler2D(source), equirectUv(direction), 0.0).rgb, 1.0);
}
