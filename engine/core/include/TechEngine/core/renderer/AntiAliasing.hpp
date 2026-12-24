#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace TechEngine {
    // Saved as a number in .terenderer, so add a value only at the end, or a saved number changes its meaning.
    enum class AntiAliasing : std::uint8_t { Off, Msaa2x, Msaa4x, Msaa8x };

    inline constexpr std::uint8_t ANTI_ALIASING_COUNT = 4;

    // Indexed by AntiAliasing's value.
    inline constexpr std::array<std::string_view, ANTI_ALIASING_COUNT> ANTI_ALIASING_NAMES = {"Off", "MSAA 2x", "MSAA 4x", "MSAA 8x"};
}
