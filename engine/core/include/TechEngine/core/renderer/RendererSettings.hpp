#pragma once

#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    struct Shader;

    inline constexpr BlobKind RENDERER_SETTINGS_KIND{0x53524554, 1};

    inline constexpr StringId RENDERER_SETTINGS_TYPE_TAG{"TechEngine.RendererSettings"};

    inline constexpr std::string_view RENDERER_SETTINGS_SYSTEM = "renderer";

    struct RendererSettings {
        ResourceId id;
        AssetRef<Shader> forwardVertexShader;
        AssetRef<Shader> forwardFragmentShader;

        void write(std::vector<std::byte>& out) const;

        std::error_code read(std::span<const std::byte> bytes);

        // Lists each shader that is set, the vertex shader first, so render matches dependency slots to roles in that order.
        static std::error_code loadPayload(std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies);

        bool operator==(const RendererSettings&) const = default;
    };
}
