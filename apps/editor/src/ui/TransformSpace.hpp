#pragma once

#include <cstdint>

namespace TechEngine {
    // One value for the whole editor: the scene view's toolbar sets it, and the gizmo and the inspector's Transform both
    // follow it.
    enum class TransformSpace : std::uint8_t {
        Local,
        World,
    };
}
