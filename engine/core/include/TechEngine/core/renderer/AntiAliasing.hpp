#pragma once

#include <cstdint>

namespace TechEngine {
    // Saved as a number in .terenderer, so add a value only at the end, or a saved number changes its meaning.
    enum class AntiAliasing : std::uint8_t { Off, Msaa2x, Msaa4x, Msaa8x };

    inline constexpr std::uint8_t ANTI_ALIASING_COUNT = 4;
}
