#pragma once

#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/assets/ImportBlock.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace TechEngine {
    inline constexpr BlobKind SHADER_KIND{0x48534554, 1};

    inline constexpr StringId SHADER_TYPE_TAG{"TechEngine.Shader"};

    struct Shader {
        ResourceId id;
        ImportBlock importBlock;
        // Each file an #include pulled in, in the form of importBlock.sourcePath. The source itself is not listed.
        std::vector<std::string> includePaths;
        // The flattened GLSL, with LF line endings only.
        std::string source;

        void write(std::vector<std::byte>& out) const;

        std::error_code read(std::span<const std::byte> bytes);

        static std::error_code loadPayload(std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies);

        bool operator==(const Shader&) const = default;
    };
}
