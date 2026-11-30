#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <string_view>

namespace TechEngine {
    // Shines along its entity's local -Z, the axis a Camera looks down.
    struct SpotLight {
        static constexpr std::string_view tag = "TechEngine::SpotLight";

        // Linear RGB, not sRGB.
        Vec3 color = Vec3(1.0f);
        // Lumens.
        float luminousPower = 800.0f;
        // Metres. The light reaches nothing beyond it.
        float range = 10.0f;
        // Degrees from the axis, half the cone's width. The light is full inside the inner angle and fades to none at the outer.
        float innerConeAngle = 0.0f;
        float outerConeAngle = 45.0f;

        template<typename Archive>
        friend void visit(Archive& archive, SpotLight& value) {
            archive.field("color.r", value.color.r);
            archive.field("color.g", value.color.g);
            archive.field("color.b", value.color.b);
            archive.field("luminousPower", value.luminousPower);
            archive.field("range", value.range);
            archive.field("innerConeAngle", value.innerConeAngle);
            archive.field("outerConeAngle", value.outerConeAngle);
        }
    };
}
