#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <algorithm>
#include <string_view>

namespace TechEngine {
    // Half angles from the axis, in degrees.
    struct SpotCone {
        float innerAngle = 0.0f;
        float outerAngle = 0.0f;
    };

    // Shines along its entity's local -Z, the axis a Camera looks down.
    struct SpotLight {
        static constexpr std::string_view tag = "TechEngine::SpotLight";
        static constexpr float MIN_OUTER_CONE_ANGLE = 0.5f;
        static constexpr float MAX_OUTER_CONE_ANGLE = 90.0f;
        static constexpr float MIN_CONE_FADE_ANGLE = 0.1f;
        static constexpr float MAX_INNER_CONE_ANGLE = 89.8f;

        Vec3 color = Vec3(1.0f);
        float luminousPower = 800.0f;
        float range = 10.0f;
        // Degrees from the axis, half the cone's width. A scene file or code can put the inner angle past the outer one; only
        // an edit in the inspector cannot. Light and draw with getCone(), never with these.
        float innerConeAngle = 0.0f;
        float outerConeAngle = 45.0f;

        template<typename Archive>
        friend void visit(Archive& archive, SpotLight& value) {
            // A range applies only while its min is under its max, so both limits stop short of closing the other field's range.
            const float highestInner = std::clamp(value.outerConeAngle - MIN_CONE_FADE_ANGLE, MIN_OUTER_CONE_ANGLE - MIN_CONE_FADE_ANGLE, MAX_INNER_CONE_ANGLE);
            const float lowestOuter = std::clamp(value.innerConeAngle + MIN_CONE_FADE_ANGLE, MIN_OUTER_CONE_ANGLE, MAX_INNER_CONE_ANGLE + MIN_CONE_FADE_ANGLE);
            archive.field("color", value.color, {.tooltip = "Linear RGB, not sRGB.", .min = 0.0f, .max = 1.0f, .color = true});
            archive.field("luminousPower", value.luminousPower, {.tooltip = "Lumens. A household bulb gives about 800.", .min = 0.0f, .max = 100000.0f, .speed = 1.0f});
            archive.field("range", value.range, {.tooltip = "Metres. The light reaches nothing beyond it.", .min = 0.0f, .max = 1000.0f, .speed = 1.0f});
            archive.field("innerConeAngle", value.innerConeAngle, {.tooltip = "Degrees from the axis. The light is full inside this angle. It stops 0.1 below the outer angle.", .min = 0.0f, .max = highestInner, .speed = 1.0f});
            archive.field("outerConeAngle", value.outerConeAngle, {.tooltip = "Degrees from the axis. The light fades to nothing at this angle. It stops 0.1 above the inner angle.", .min = lowestOuter, .max = MAX_OUTER_CONE_ANGLE, .speed = 1.0f});
        }

        SpotCone getCone() const;
    };
}
