#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <string_view>

namespace TechEngine {
    // Shines along its entity's local -Z, the axis a Camera looks down.
    struct DirectionalLight {
        static constexpr std::string_view tag = "TechEngine::DirectionalLight";

        Vec3 color = Vec3(1.0f);
        float illuminance = 10.0f;

        template<typename Archive>
        friend void visit(Archive& archive, DirectionalLight& value) {
            archive.field("color", value.color, {.tooltip = "Linear RGB, not sRGB.", .color = true});
            archive.field("illuminance", value.illuminance, {.tooltip = "Lux, on a surface that faces the light. Direct sunlight is about 100,000.", .min = 0.0f, .max = 150000.0f, .speed = 100.0f});
        }
    };
}
