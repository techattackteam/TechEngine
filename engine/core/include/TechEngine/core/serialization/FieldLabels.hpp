#pragma once

#include <string_view>

namespace TechEngine {
    struct FieldLabels {
        // Both point at the visit's string literals; a reader that keeps them past the walk must copy them.
        std::string_view displayName;
        std::string_view tooltip;
        // A range applies only when min < max.
        float min = 0.0f;
        float max = 0.0f;
        // 0 keeps the inspector's default speed.
        float speed = 0.0f;
        bool color = false;
    };
}
