#include "Equirect.glsl"
#include "SkyBake.glsl"

out vec4 outColor;

void main() {
    vec3 direction = cubeDirection(face, gl_FragCoord.xy / float(targetSize));
    vec2 uv = equirectUv(direction);
    vec2 uvDx = dFdx(uv);
    vec2 uvDy = dFdy(uv);
    uvDx.x -= round(uvDx.x);
    uvDy.x -= round(uvDy.x);
    // textureSize on a bindless sampler crashes Mesa's shader compiler under zink, so the height comes in sourceSize.
    float footprint = length(vec2(uvDx.y, uvDy.y)) * float(sourceSize);
    float lod = log2(max(footprint, 1.0));
    outColor = vec4(textureLod(sampler2D(source), uv, lod).rgb, 1.0);
}
