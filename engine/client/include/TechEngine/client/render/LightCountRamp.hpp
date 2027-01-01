#pragma once

#include <array>

namespace TechEngine {
    // The light views' colours, from 0 lights to LIGHT_COUNT_RAMP_MAX, evenly spaced on a log2(1 + count) scale. Also in
    // engine/assets/client/shaders/lighting/LightCountRamp.glsl; change both together.
    inline constexpr float LIGHT_COUNT_RAMP_MAX = 512.0f;

    inline constexpr std::array<std::array<float, 3>, 9> LIGHT_COUNT_RAMP{
        std::array<float, 3>{0.0f, 0.0f, 0.2f},
        std::array<float, 3>{0.0f, 0.0f, 1.0f},
        std::array<float, 3>{0.0f, 1.0f, 1.0f},
        std::array<float, 3>{0.0f, 1.0f, 0.5f},
        std::array<float, 3>{0.0f, 1.0f, 0.0f},
        std::array<float, 3>{1.0f, 1.0f, 0.0f},
        std::array<float, 3>{1.0f, 0.65f, 0.0f},
        std::array<float, 3>{1.0f, 0.0f, 0.0f},
        std::array<float, 3>{1.0f, 1.0f, 1.0f},
    };
}
