#pragma once

#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <string_view>

namespace TechEngine {
    struct Texture;

    // Ignores its entity's transform: the image's center column always faces the same world direction.
    struct SkyLight {
        static constexpr std::string_view tag = "TechEngine::SkyLight";

        AssetRef<Texture> image;
        float intensity = 1.0f;
        bool drawAsBackground = true;
        bool active = true;

        template<typename Archive>
        friend void visit(Archive& archive, SkyLight& value) {
            archive.field("image", value.image, {.tooltip = "A latitude-longitude sky made by Create sky... An image that holds the sun lights the scene a second time beside the sun light, so paint the sun out or use a sky without it."});
            archive.field("intensity", value.intensity, {.tooltip = "Scales the image. The sky's luminance in cd/m2 is the image's value times this.", .min = 0.0f, .max = 1000000.0f, .speed = 1.0f});
            archive.field("drawAsBackground", value.drawAsBackground, {.tooltip = "Draws the image behind the scene in the Lit view mode."});
            archive.field("active", value.active, {.tooltip = "The sky light the scene uses. Turning it on turns it off on every other sky light."});
        }
    };
}
