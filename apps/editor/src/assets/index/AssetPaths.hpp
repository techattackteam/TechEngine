#pragma once

#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/shader/Shader.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>

namespace TechEngine {
    class AssetPaths {
    public:
        static bool isValidName(std::string_view name);

        // The last part of a path, its extension kept.
        static std::string_view nameOf(std::string_view path);

        static std::string_view stemOf(std::string_view path);

        static std::string_view folderOf(std::string_view path);

        static bool isAtOrUnder(std::string_view path, std::string_view root);

        static std::string join(std::string_view folder, std::string_view name);

        static std::string withSuffix(std::string_view name, std::uint32_t suffix);

        static std::string lowerExtensionOf(std::string_view path);

        static bool sideOf(std::string_view relativePath, Side& out);

        // assets/client for assets/client/Shaders/Forward.glsl, or empty when the path is under no side folder.
        static std::string_view sideFolderOf(std::string_view relativePath);

        // The stage a shader source's name carries before .glsl, as .vert in Forward.vert.glsl.
        static bool shaderStageOf(std::string_view path, ShaderStage& out);

        // Forward for Forward.vert.glsl, and the stem for a name that carries no stage.
        static std::string_view shaderNameOf(std::string_view path);

        // The source of `stage` beside the stage source `path`: Forward.frag.glsl for Forward.vert.glsl and Fragment, and
        // `path` itself, in its own case, for its own stage.
        static std::string shaderStageSourceOf(std::string_view path, ShaderStage stage);

        static std::string besideSource(std::string_view sourcePath, std::string_view name, std::uint32_t suffix, std::string_view extension);

        static std::error_code claimFirstFree(const std::function<std::string(std::uint32_t suffix)>& candidate, const std::function<std::error_code(const std::string& path)>& create, std::string& out);
    };
}
