#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/shader/Shader.hpp>

#include <assets/index/AssetIndex.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    class FileAccess;

    struct ShaderImportRequest {
        std::string sourcePath;
        std::string name;
    };

    struct ShaderImportResult {
        std::vector<AssetRecord> records;
    };

    class ShaderImporter {
    private:
        FileAccess* m_files = nullptr;
        std::function<ResourceId()> m_generateId;

    public:
        ShaderImporter(FileAccess& files, std::function<ResourceId()> generateId);

        static std::string outputPath(std::string_view sourcePath, std::string_view name, std::uint32_t suffix);

        static void toLf(std::string& text);

        std::error_code importFile(const ShaderImportRequest& request, ShaderImportResult& out) const;

        // Writes the shader only when a stage's flattened text or includes changed, so an include's edit counts. `out` holds
        // the shader's record only when it was rewritten.
        std::error_code reimport(std::string_view assetPath, ShaderImportResult& out) const;

        // Creates a shader for each set of stage sources under `folder` that no shader in `shaderPaths` names. A .glsl with no
        // stage in its name is only ever an include, and a stage whose other stages are missing is logged and skipped,
        // as is a compute source that shares its name with a vertex or fragment source beside it. `out` holds a record for
        // each shader created.
        std::error_code importMissing(std::string_view folder, std::span<const std::string> shaderPaths, ShaderImportResult& out) const;

        // Rewrites the renderer settings at `settingsPath` so each shader field names the shader at that field's path under
        // `shadersFolder`, found in `records`. Keeps the file's id whatever its format version, because the index skips a
        // file of an older version. `out` is the file's record, for the caller to index.
        std::error_code refreshRendererSettings(std::string_view settingsPath, std::string_view shadersFolder, std::span<const AssetRecord> records, AssetRecord& out) const;

    private:
        // The stages of the one shader that holds `stage`, in ShaderStage order.
        static std::span<const ShaderStage> getStageSet(ShaderStage stage);

        std::error_code flattenStages(std::string_view alias, std::string_view relativeSource, Shader& out) const;

        std::error_code flatten(std::string_view alias, std::string_view relativeSource, ShaderStageSource& out) const;

        std::error_code flattenFile(std::string_view alias, std::string_view relativePath, ShaderStageSource& flattened, std::string& destination) const;

        std::error_code resolveInclude(std::string_view alias, std::string_view includingPath, std::string_view includeName, std::string& out) const;

        static std::size_t skipBlanks(std::string_view line, std::size_t position);

        std::error_code createShaderFile(const ShaderImportRequest& request, std::span<const std::byte> bytes, std::string& out) const;
    };
}
