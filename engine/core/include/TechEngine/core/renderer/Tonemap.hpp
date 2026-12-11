#pragma once

#include <cstdint>

namespace TechEngine {
    // Saved as a number in .terenderer, and engine/assets/client/shaders/Final.frag.glsl compares the same numbers; change
    // all three together.
    enum class Tonemap : std::uint8_t { PbrNeutral, Reinhard, AcesFitted };

    inline constexpr std::uint8_t TONEMAP_COUNT = 3;
}
