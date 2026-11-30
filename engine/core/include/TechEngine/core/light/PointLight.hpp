#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <string_view>

namespace TechEngine {
    struct PointLight {
        static constexpr std::string_view tag = "TechEngine::PointLight";

        // Linear RGB, not sRGB.
        Vec3 color = Vec3(1.0f);
        // Lumens.
        float luminousPower = 800.0f;
        // Metres. The light reaches nothing beyond it.
        float range = 10.0f;

        template<typename Archive>
        friend void visit(Archive& archive, PointLight& value) {
            archive.field("color.r", value.color.r);
            archive.field("color.g", value.color.g);
            archive.field("color.b", value.color.b);
            archive.field("luminousPower", value.luminousPower);
            archive.field("range", value.range);
        }
    };
}
