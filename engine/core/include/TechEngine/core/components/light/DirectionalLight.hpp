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
        // Degrees, not radians.
        float angularDiameter = 0.53f;
        bool sun = true;

        template<typename Archive>
        friend void visit(Archive& archive, DirectionalLight& value) {
            archive.field("color", value.color, {.tooltip = "Linear RGB, not sRGB.", .min = 0.0f, .max = 1.0f, .color = true});
            archive.field("illuminance", value.illuminance, {.tooltip = "Lux, on a surface that faces the light. Direct sunlight is about 100,000.", .min = 0.0f, .max = 150000.0f, .speed = 100.0f});
            archive.field("angularDiameter", value.angularDiameter, {.tooltip = "Degrees. The sun's disk, which shapes highlights on smooth surfaces. The real sun is about 0.53.", .min = 0.0f, .max = 10.0f, .speed = 0.01f});
            archive.field("sun", value.sun, {.tooltip = "The directional light that lights the scene. Turning it on turns it off on every other directional light."});
        }
    };
}
