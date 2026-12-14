#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <string_view>

namespace TechEngine {
    // Shines along its entity's local -Z, the axis a Camera looks down.
    struct SpotLight {
        static constexpr std::string_view tag = "TechEngine::SpotLight";

        Vec3 color = Vec3(1.0f);
        float luminousPower = 800.0f;
        float range = 10.0f;
        // Degrees from the axis, half the cone's width. The light is full inside the inner angle and fades to none at the outer.
        float innerConeAngle = 0.0f;
        float outerConeAngle = 45.0f;

        template<typename Archive>
        friend void visit(Archive& archive, SpotLight& value) {
            archive.field("color", value.color, {.tooltip = "Linear RGB, not sRGB.", .color = true});
            archive.field("luminousPower", value.luminousPower, {.tooltip = "Lumens. A household bulb gives about 800.", .min = 0.0f, .max = 100000.0f, .speed = 1.0f});
            archive.field("range", value.range, {.tooltip = "Metres. The light reaches nothing beyond it.", .min = 0.0f, .max = 1000.0f, .speed = 1.0f});
            archive.field("innerConeAngle", value.innerConeAngle, {.tooltip = "Degrees from the axis. The light is full inside this angle.", .min = 0.0f, .max = 90.0f, .speed = 1.0f});
            archive.field("outerConeAngle", value.outerConeAngle, {.tooltip = "Degrees from the axis. The light fades to nothing at this angle.", .min = 0.0f, .max = 90.0f, .speed = 1.0f});
        }
    };
}
