// The tile size is also in engine/client/src/render/FrameRenderer.cpp, and the bin count and the word count in
// engine/client/src/render/LightBins.hpp; change both together. A mask holds one bit per light, light 0 in the lowest bit of
// its first word, and the masks of two neighbouring tiles or bins follow each other.

const uint LIGHT_TILE_SIZE = 32u;
const uint LIGHT_BIN_COUNT = 256u;

uint getLightWordCount() {
    return (lightCount + 31u) / 32u;
}

uvec2 getLightTileCount() {
    return (viewExtent + LIGHT_TILE_SIZE - 1u) / LIGHT_TILE_SIZE;
}
