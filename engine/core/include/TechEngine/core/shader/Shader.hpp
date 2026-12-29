#pragma once

#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/assets/ImportBlock.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace TechEngine {
    inline constexpr BlobKind SHADER_KIND{0x48534554, 2};

    inline constexpr StringId SHADER_TYPE_TAG{"TechEngine.Shader"};

    enum class ShaderStage : std::uint8_t {
        Vertex,
        Fragment,
        Compute,
    };

    inline constexpr std::size_t SHADER_STAGE_COUNT = 3;

    struct ShaderStageSource {
        ShaderStage stage = ShaderStage::Vertex;
        // In the form of ImportBlock::sourcePath.
        std::string sourcePath;
        // Each file an #include pulled in, in the same form. The stage's own source is not listed.
        std::vector<std::string> includePaths;
        // The flattened GLSL, with LF line endings only.
        std::string source;

        bool operator==(const ShaderStageSource&) const = default;
    };

    struct Shader {
        ResourceId id;
        ImportBlock importBlock;
        // In ShaderStage order, each stage at most once, and compute only alone. Read refuses anything else.
        std::vector<ShaderStageSource> stages;

        void write(std::vector<std::byte>& out) const;

        std::error_code read(std::span<const std::byte> bytes);

        // Null when the shader has no such stage.
        const ShaderStageSource* findStage(ShaderStage stage) const;

        static std::error_code loadPayload(std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies);

        bool operator==(const Shader&) const = default;
    };
}
