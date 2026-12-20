#pragma once

#include <span>
#include <string_view>

namespace TechEngine {
    struct FieldLabels {
        // These three point at the visit's static data; a reader that keeps them past the walk must copy them.
        std::string_view displayName;
        std::string_view tooltip;
        // Names an integer field's values from 0, so the inspector offers a list instead of a number.
        std::span<const std::string_view> options;
        // A range applies only when min < max.
        float min = 0.0f;
        float max = 0.0f;
        // 0 keeps the inspector's default speed.
        float speed = 0.0f;
        bool color = false;
    };
}
