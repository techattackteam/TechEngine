#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <string_view>

namespace TechEngine {
    struct PointLight {
        static constexpr std::string_view tag = "TechEngine::PointLight";

        Vec3 color = Vec3(1.0f);
        float luminousPower = 800.0f;
        float range = 10.0f;

        template<typename Archive>
        friend void visit(Archive& archive, PointLight& value) {
            archive.field("color", value.color, {.tooltip = "Linear RGB, not sRGB.", .min = 0.0f, .max = 1.0f, .color = true});
            archive.field("luminousPower", value.luminousPower, {.tooltip = "Lumens. A household bulb gives about 800.", .min = 0.0f, .max = 100000.0f, .speed = 1.0f});
            archive.field("range", value.range, {.tooltip = "Metres. The light reaches nothing beyond it.", .min = 0.0f, .max = 1000.0f, .speed = 1.0f});
        }
    };
}
