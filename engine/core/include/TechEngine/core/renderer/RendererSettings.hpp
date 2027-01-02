#pragma once

#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    struct Shader;

    inline constexpr BlobKind RENDERER_SETTINGS_KIND{0x53524554, 9};

    inline constexpr StringId RENDERER_SETTINGS_TYPE_TAG{"TechEngine.RendererSettings"};

    inline constexpr std::string_view RENDERER_SETTINGS_SYSTEM = "renderer";

    struct RendererSettings {
        ResourceId id;
        AssetRef<Shader> forwardShader;
        AssetRef<Shader> shapeShader;
        AssetRef<Shader> gridShader;
        AssetRef<Shader> finalShader;
        AssetRef<Shader> dfgShader;
        AssetRef<Shader> skyShader;
        AssetRef<Shader> skyCubeShader;
        AssetRef<Shader> skyPrefilterShader;
        AssetRef<Shader> skyShShader;
        AssetRef<Shader> lightTilesShader;
        AssetRef<Shader> instanceWorldsShader;
        Tonemap tonemap = Tonemap::PbrNeutral;
        AntiAliasing antiAliasing = AntiAliasing::Msaa4x;

        void write(std::vector<std::byte>& out) const;

        std::error_code read(std::span<const std::byte> bytes);

        static std::error_code loadPayload(std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies);

        // Lists each shader that is set, the forward shader first, and render reads the upload's dependency slots back in that order.
        void collectDependencies(std::vector<ResourceId>& out) const;

        bool operator==(const RendererSettings&) const = default;

        // The shaders are left out: the editor names them at every startup, so an edited one would not last.
        template<typename Archive>
        friend void visit(Archive& archive, RendererSettings& value) {
            // The archives have no enum field, so each enum travels as a byte. An unknown byte reads back as the default.
            std::uint8_t tonemap = static_cast<std::uint8_t>(value.tonemap);
            archive.field("tonemap", tonemap, {.options = TONEMAP_NAMES});
            value.tonemap = tonemap < TONEMAP_COUNT ? static_cast<Tonemap>(tonemap) : Tonemap::PbrNeutral;
            std::uint8_t antiAliasing = static_cast<std::uint8_t>(value.antiAliasing);
            archive.field("antiAliasing", antiAliasing, {.displayName = "Anti-aliasing", .options = ANTI_ALIASING_NAMES});
            value.antiAliasing = antiAliasing < ANTI_ALIASING_COUNT ? static_cast<AntiAliasing>(antiAliasing) : AntiAliasing::Msaa4x;
        }
    };
}
