#pragma once

#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <cstdint>
#include <string_view>

namespace TechEngine {
    enum class CameraPathInterpolation : std::uint8_t { Smooth, Linear, Step };

    enum class CameraPathEasing : std::uint8_t { Linear, EaseIn, EaseOut, EaseInOut };

    // The pose comes from its entity's world Transform. The interpolation and the easing shape the segment from this key to the next.
    struct CameraPathKey {
        static constexpr std::string_view tag = "TechEngine::CameraPathKey";

        float time = 0.0f;
        CameraPathInterpolation interpolation = CameraPathInterpolation::Smooth;
        CameraPathEasing easing = CameraPathEasing::Linear;
        float verticalFieldOfView = 60.0f;
        float exposure = 0.0f;
        Entity lookAtTarget;

        template<typename Archive>
        friend void visit(Archive& archive, CameraPathKey& value) {
            archive.field("time", value.time, {.tooltip = "Seconds from the start of the path.", .min = 0.0f, .max = 3600.0f, .speed = 0.05f});
            // The archives have no enum field, so both enums travel as bytes. An unknown byte reads back as the default.
            std::uint8_t interpolation = static_cast<std::uint8_t>(value.interpolation);
            archive.field("interpolation", interpolation, {.tooltip = "How the camera reaches the next key. 0 Smooth curves through the keys, 1 Linear moves straight, 2 Step holds this key and cuts to the next.", .min = 0.0f, .max = 2.0f, .speed = 0.05f});
            value.interpolation = interpolation <= static_cast<std::uint8_t>(CameraPathInterpolation::Step) ? static_cast<CameraPathInterpolation>(interpolation) : CameraPathInterpolation::Smooth;
            std::uint8_t easing = static_cast<std::uint8_t>(value.easing);
            archive.field("easing", easing, {.tooltip = "How the speed changes on the way to the next key. 0 Linear, 1 Ease In, 2 Ease Out, 3 Ease In Out.", .min = 0.0f, .max = 3.0f, .speed = 0.05f});
            value.easing = easing <= static_cast<std::uint8_t>(CameraPathEasing::EaseInOut) ? static_cast<CameraPathEasing>(easing) : CameraPathEasing::Linear;
            archive.field("verticalFieldOfView", value.verticalFieldOfView, {.tooltip = "Vertical, in degrees.", .min = 1.0f, .max = 179.0f, .speed = 0.5f});
            archive.field("exposure", value.exposure, {.tooltip = "EV100. A higher value darkens the image; about 15 suits direct sunlight.", .min = -10.0f, .max = 20.0f, .speed = 0.1f});
            archive.field("lookAtTarget", value.lookAtTarget, {.tooltip = "When set, the camera at this key aims at this entity instead of using the key's rotation."});
        }
    };
}
