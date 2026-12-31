#include "shaders/forward/ForwardCommon.glsl"
#include "LightMasks.glsl"

layout (local_size_x = 8, local_size_y = 8) in;

layout (std430, binding = 4) writeonly buffer LightTiles {
    uint lightTiles[];
};

bool touchesTile(GpuLight light, vec4 planes[4]) {
    for (int i = 0; i < 4; i++) {
        if (dot(planes[i], vec4(light.boundsCenter, 1.0)) < -light.boundsRadius) {
            return false;
        }
    }
    return true;
}

void main() {
    uvec2 tile = gl_GlobalInvocationID.xy;
    uvec2 tileCount = getLightTileCount();
    if (any(greaterThanEqual(tile, tileCount))) {
        return;
    }

    vec2 tileMin = vec2(tile * LIGHT_TILE_SIZE) / vec2(viewExtent) * 2.0 - 1.0;
    vec2 tileMax = vec2((tile + 1u) * LIGHT_TILE_SIZE) / vec2(viewExtent) * 2.0 - 1.0;

    mat4 rows = transpose(viewProjection);
    vec4 planes[4] = vec4[4](
    rows[0] - tileMin.x * rows[3],
    tileMax.x * rows[3] - rows[0],
    rows[1] - tileMin.y * rows[3],
    tileMax.y * rows[3] - rows[1]
    );

    for (int i = 0; i < 4; i++) {
        planes[i] /= length(planes[i].xyz);
    }

    uint wordCount = getLightWordCount();
    uint wordStart = (tile.y * tileCount.x + tile.x) * wordCount;
    for (uint word = 0u; word < wordCount; word++) {
        uint mask = 0u;
        for (uint bit = 0u; bit < 32u; bit++) {
            uint lightIndex = word * 32u + bit;
            if (lightIndex >= lightCount) {
                break;
            }
            if (touchesTile(lights[lightIndex], planes)) {
                mask |= 1u << bit;
            }
        }
        lightTiles[wordStart + word] = mask;
    }
}
