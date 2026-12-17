#pragma once

#include <cstdint>

namespace TechEngine {
    // Saved as a number in .terenderer, and engine/assets/client/shaders/image/Final.frag.glsl compares the same numbers; change
    // all three together, and add a value only at the end, so a saved number keeps its curve.
    enum class Tonemap : std::uint8_t { PbrNeutral, Reinhard, AcesFitted, None };

    inline constexpr std::uint8_t TONEMAP_COUNT = 4;
}
