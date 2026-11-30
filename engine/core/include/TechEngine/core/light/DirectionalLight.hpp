#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <string_view>

namespace TechEngine {
    // Shines along its entity's local -Z, the axis a Camera looks down.
    struct DirectionalLight {
        static constexpr std::string_view tag = "TechEngine::DirectionalLight";

        // Linear RGB, not sRGB.
        Vec3 color = Vec3(1.0f);
        // Lux, on a surface that faces the light.
        float illuminance = 10.0f;

        template<typename Archive>
        friend void visit(Archive& archive, DirectionalLight& value) {
            archive.field("color.r", value.color.r);
            archive.field("color.g", value.color.g);
            archive.field("color.b", value.color.b);
            archive.field("illuminance", value.illuminance);
        }
    };
}
