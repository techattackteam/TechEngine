#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/platform/files/VirtualPath.hpp>

#include <assets/import/ShaderImporter.hpp>
#include <assets/index/AssetPaths.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace TechEngine {
    static constexpr std::string_view GLSL_EXTENSION = ".glsl";
    static constexpr std::string_view SHADER_EXTENSION = ".teshader";
    static constexpr std::string_view INCLUDE_DIRECTIVE = "include";
    static constexpr std::array<ShaderStage, 2> PAIR_STAGES{ShaderStage::Vertex, ShaderStage::Fragment};

    struct RendererShaderField {
        // Under the shaders folder, with no extension.
        std::string_view path;
        AssetRef<Shader> RendererSettings::* field;
    };

    // A RendererSettings shader field with no row here is written null.
    static constexpr std::array<RendererShaderField, 11> RENDERER_SHADER_FIELDS{{
        {"forward/Forward", &RendererSettings::forwardShader},
        {"editor/Shape", &RendererSettings::shapeShader},
        {"editor/Grid", &RendererSettings::gridShader},
        {"image/Final", &RendererSettings::finalShader},
        {"lighting/Dfg", &RendererSettings::dfgShader},
        {"sky/Sky", &RendererSettings::skyShader},
        {"sky/SkyCube", &RendererSettings::skyCubeShader},
        {"sky/SkyPrefilter", &RendererSettings::skyPrefilterShader},
        {"sky/SkySh", &RendererSettings::skyShShader},
        {"lighting/LightTiles", &RendererSettings::lightTilesShader},
        {"forward/InstanceWorlds", &RendererSettings::instanceWorldsShader},
    }};

    ShaderImporter::ShaderImporter(FileAccess& files, std::function<ResourceId()> generateId) : m_files(&files), m_generateId(std::move(generateId)) {
    }

    std::string ShaderImporter::outputPath(const std::string_view sourcePath, const std::string_view name, const std::uint32_t suffix) {
        return AssetPaths::besideSource(sourcePath, name.empty() ? AssetPaths::shaderNameOf(sourcePath) : name, suffix, SHADER_EXTENSION);
    }

    void ShaderImporter::toLf(std::string& text) {
        std::size_t writePosition = 0;
        for (std::size_t readPosition = 0; readPosition < text.size(); readPosition++) {
            if (text[readPosition] == '\r' && readPosition + 1 < text.size() && text[readPosition + 1] == '\n') {
                continue;
            }
            text[writePosition++] = text[readPosition];
        }
        text.resize(writePosition);
    }

    std::error_code ShaderImporter::importFile(const ShaderImportRequest& request, ShaderImportResult& out) const {
        TE_PROFILER_FUNCTION();
        if (AssetPaths::lowerExtensionOf(request.sourcePath) != GLSL_EXTENSION) {
            return ProjectError::UnsupportedShaderType;
        }

        VirtualPathParts parts;
        const std::error_code splitError = splitVirtualPath(request.sourcePath, parts);
        if (splitError) {
            return splitError;
        }

        Side side = Side::Common;
        if (!AssetPaths::sideOf(parts.relative, side)) {
            return ProjectError::SourceNotInAssets;
        }

        if (side != Side::Client) {
            return ProjectError::ShaderNotClient;
        }

        Shader shader;
        const std::error_code flattenError = flattenStages(parts.alias, parts.relative, shader);
        if (flattenError) {
            return flattenError;
        }
        shader.id = m_generateId();
        std::vector<std::byte> shaderBytes;
        shader.write(shaderBytes);

        std::string path;
        const std::error_code createError = createShaderFile(request, shaderBytes, path);
        if (createError) {
            return createError;
        }

        out.records.clear();
        out.records.push_back(AssetRecord{shader.id, SHADER_TYPE_TAG, side, std::move(path)});
        return {};
    }

    std::error_code ShaderImporter::reimport(const std::string_view assetPath, ShaderImportResult& out) const {
        TE_PROFILER_FUNCTION();
        out.records.clear();

        std::vector<std::byte> bytes;
        const std::error_code readError = m_files->read(assetPath, bytes);
        if (readError) {
            return readError;
        }

        Shader original;
        const std::error_code shaderReadError = original.read(bytes);
        if (shaderReadError) {
            return shaderReadError;
        }

        Side side = Side::Common;
        if (!AssetPaths::sideOf(original.importBlock.sourcePath, side)) {
            return ProjectError::SourceNotInAssets;
        }
        if (side != Side::Client) {
            return ProjectError::ShaderNotClient;
        }

        VirtualPathParts assetParts;
        const std::error_code splitError = splitVirtualPath(assetPath, assetParts);
        if (splitError) {
            return splitError;
        }

        Shader shader;
        for (const ShaderStageSource& originalStage: original.stages) {
            ShaderStageSource stage;
            const std::error_code flattenError = flatten(assetParts.alias, originalStage.sourcePath, stage);
            if (flattenError) {
                return flattenError;
            }
            stage.stage = originalStage.stage;
            shader.stages.push_back(std::move(stage));
        }

        shader.id = original.id;
        shader.importBlock = original.importBlock;
        if (shader == original) {
            return {};
        }
        bytes.clear();
        shader.write(bytes);

        const std::error_code writeError = m_files->write(assetPath, bytes);
        if (writeError) {
            return writeError;
        }

        out.records.push_back(AssetRecord{shader.id, SHADER_TYPE_TAG, side, std::string(assetPath)});
        return {};
    }

    std::error_code ShaderImporter::importMissing(const std::string_view folder, const std::span<const std::string> shaderPaths, ShaderImportResult& out) const {
        TE_PROFILER_FUNCTION();
        out.records.clear();
        std::vector<std::string> namedSources;
        for (const std::string& path: shaderPaths) {
            std::vector<std::byte> bytes;
            const std::error_code readError = m_files->read(path, bytes);
            if (readError) {
                return readError;
            }
            Shader shader;
            const std::error_code shaderReadError = shader.read(bytes);
            if (shaderReadError) {
                return shaderReadError;
            }

            VirtualPathParts shaderParts;
            const std::error_code splitError = splitVirtualPath(path, shaderParts);
            if (splitError) {
                return splitError;
            }
            for (const ShaderStageSource& stage: shader.stages) {
                namedSources.push_back(std::string(shaderParts.alias) + "://" + stage.sourcePath);
            }
        }

        std::vector<std::string> paths;
        const std::error_code listError = m_files->list(folder, true, paths);
        if (listError) {
            return listError;
        }

        std::vector<std::string> handledShaders;
        for (const std::string& path: paths) {
            ShaderStage stage = ShaderStage::Vertex;
            if (!AssetPaths::shaderStageOf(path, stage)) {
                continue;
            }
            if (std::ranges::find(namedSources, path) != namedSources.end()) {
                continue;
            }

            FileStatus status;
            const std::error_code statusError = m_files->status(path, status);
            if (statusError) {
                return statusError;
            }
            if (status.isDirectory) {
                continue;
            }

            // Only a pair reaches one shader from two sources. A compute source marked here would hide the pair of its name.
            if (stage != ShaderStage::Compute) {
                std::string shaderKey = AssetPaths::join(AssetPaths::folderOf(path), AssetPaths::shaderNameOf(path));
                if (std::ranges::find(handledShaders, shaderKey) != handledShaders.end()) {
                    continue;
                }
                handledShaders.push_back(std::move(shaderKey));
            }

            ShaderImportRequest request;
            request.sourcePath = path;
            ShaderImportResult imported;
            const std::error_code importError = importFile(request, imported);
            if (importError == ProjectError::ShaderStageMissing || importError == ProjectError::ShaderNameTaken) {
                TE_LOGGER_WARN("No shader is created from {0}: {1}", path, importError.message());
                continue;
            }
            if (importError) {
                return importError;
            }
            out.records.insert(out.records.end(), std::make_move_iterator(imported.records.begin()), std::make_move_iterator(imported.records.end()));
        }
        return {};
    }

    std::error_code ShaderImporter::refreshRendererSettings(const std::string_view settingsPath, const std::string_view shadersFolder, const std::span<const AssetRecord> records, AssetRecord& out) const {
        TE_PROFILER_FUNCTION();
        VirtualPathParts parts;
        const std::error_code splitError = splitVirtualPath(settingsPath, parts);
        if (splitError) {
            return splitError;
        }
        Side side = Side::Common;
        if (!AssetPaths::sideOf(parts.relative, side)) {
            return ProjectError::SourceNotInAssets;
        }

        std::vector<std::byte> bytes;
        const std::error_code readError = m_files->read(settingsPath, bytes);
        if (readError) {
            return readError;
        }

        // Reader::readHeader refuses any version but the current one, so the header is read field by field here.
        Reader reader{bytes};
        std::uint32_t magic = 0;
        reader.read(magic);
        if (reader.ok() && magic != RENDERER_SETTINGS_KIND.magic) {
            return ReadError::BadMagic;
        }
        std::uint16_t formatVersion = 0;
        std::uint16_t flags = 0;
        std::uint64_t id = 0;
        reader.read(formatVersion);
        reader.read(flags);
        reader.read(id);
        if (!reader.ok()) {
            return reader.error();
        }
        if (id == 0) {
            return ReadError::Malformed;
        }

        RendererSettings settings;
        RendererSettings current;
        const std::error_code currentError = current.read(bytes);
        if (currentError && formatVersion >= RENDERER_SETTINGS_KIND.version) {
            return currentError;
        }
        if (!currentError) {
            settings.tonemap = current.tonemap;
            settings.antiAliasing = current.antiAliasing;
        }
        settings.id = ResourceId(id);
        for (const RendererShaderField& row: RENDERER_SHADER_FIELDS) {
            const std::string shaderPath = AssetPaths::join(shadersFolder, std::string(row.path) + std::string(SHADER_EXTENSION));
            const auto record = std::ranges::find_if(records, [&shaderPath](const AssetRecord& candidate) {
                return candidate.typeTag == SHADER_TYPE_TAG && candidate.path == shaderPath;
            });
            if (record != records.end()) {
                settings.*row.field = AssetRef<Shader>{record->id, {}};
            }
        }

        std::vector<std::byte> refreshed;
        settings.write(refreshed);
        if (refreshed != bytes) {
            const std::error_code writeError = m_files->write(settingsPath, refreshed);
            if (writeError) {
                return writeError;
            }
        }

        out = AssetRecord{settings.id, RENDERER_SETTINGS_TYPE_TAG, side, std::string(settingsPath)};
        return {};
    }

    std::span<const ShaderStage> ShaderImporter::getStageSet(const ShaderStage stage) {
        if (stage == ShaderStage::Compute) {
            static constexpr std::array<ShaderStage, 1> COMPUTE_STAGE{ShaderStage::Compute};
            return COMPUTE_STAGE;
        } else {
            return PAIR_STAGES;
        }
    }

    std::error_code ShaderImporter::flattenStages(const std::string_view alias, const std::string_view relativeSource, Shader& out) const {
        ShaderStage requestedStage = ShaderStage::Vertex;
        if (!AssetPaths::shaderStageOf(relativeSource, requestedStage)) {
            return ProjectError::ShaderHasNoStage;
        }

        if (requestedStage == ShaderStage::Compute) {
            for (const ShaderStage pairStage: PAIR_STAGES) {
                const std::string pairPath = AssetPaths::shaderStageSourceOf(relativeSource, pairStage);
                FileStatus pairStatus;
                const std::error_code pairStatusError = m_files->status(std::string(alias) + "://" + pairPath, pairStatus);
                if (pairStatusError == FileError::NotFound) {
                    continue;
                }
                if (pairStatusError) {
                    return pairStatusError;
                }
                if (!pairStatus.isDirectory) {
                    return ProjectError::ShaderNameTaken;
                }
            }
        }

        Shader flattened;
        for (const ShaderStage stageKind: getStageSet(requestedStage)) {
            const std::string stagePath = AssetPaths::shaderStageSourceOf(relativeSource, stageKind);
            FileStatus status;
            const std::error_code statusError = m_files->status(std::string(alias) + "://" + stagePath, status);
            if (statusError == FileError::NotFound && stageKind != requestedStage) {
                return ProjectError::ShaderStageMissing;
            }
            if (statusError) {
                return statusError;
            }

            ShaderStageSource stage;
            const std::error_code flattenError = flatten(alias, stagePath, stage);
            if (flattenError) {
                return flattenError;
            }
            stage.stage = stageKind;
            flattened.stages.push_back(std::move(stage));
        }

        flattened.importBlock.sourcePath = flattened.stages.front().sourcePath;
        out = std::move(flattened);
        return {};
    }

    std::error_code ShaderImporter::flatten(const std::string_view alias, const std::string_view relativeSource, ShaderStageSource& out) const {
        ShaderStageSource flattened;
        flattened.sourcePath = std::string(relativeSource);
        std::string source;
        const std::error_code flattenError = flattenFile(alias, relativeSource, flattened, source);
        if (flattenError) {
            return flattenError;
        }

        flattened.source = std::move(source);
        out = std::move(flattened);
        return {};
    }

    std::error_code ShaderImporter::flattenFile(const std::string_view alias, const std::string_view relativePath, ShaderStageSource& flattened, std::string& destination) const {
        std::vector<std::byte> bytes;
        const std::error_code readError = m_files->read(std::string(alias) + "://" + std::string(relativePath), bytes);
        if (readError) {
            return readError;
        }

        std::string text;
        if (!bytes.empty()) {
            text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }
        toLf(text);

        std::size_t lineStart = 0;
        while (lineStart < text.size()) {
            const std::size_t lineEnd = text.find('\n', lineStart);
            const bool hasNewline = lineEnd != std::string::npos;
            const std::size_t lineLength = (hasNewline ? lineEnd : text.size()) - lineStart;
            const std::string_view line{text.data() + lineStart, lineLength};

            std::size_t directivePosition = skipBlanks(line, 0);
            bool isInclude = false;
            std::size_t pathPosition = 0;
            if (directivePosition < line.size() && line[directivePosition] == '#') {
                directivePosition = skipBlanks(line, directivePosition + 1);
                const bool hasDirective = line.substr(directivePosition).starts_with(INCLUDE_DIRECTIVE);
                const std::size_t afterDirective = directivePosition + INCLUDE_DIRECTIVE.size();
                const bool directiveEnds = hasDirective && (afterDirective == line.size() || line[afterDirective] == ' ' || line[afterDirective] == '	');
                if (hasDirective && directiveEnds) {
                    isInclude = true;
                    pathPosition = afterDirective;
                }
            }

            if (!isInclude) {
                destination.append(line);
                if (hasNewline) {
                    destination.push_back('\n');
                }
            } else {
                pathPosition = skipBlanks(line, pathPosition);
                if (pathPosition == line.size() || line[pathPosition] != '"') {
                    return ProjectError::MalformedInclude;
                }

                const std::size_t pathEnd = line.find('"', pathPosition + 1);
                if (pathEnd == std::string_view::npos || pathEnd == pathPosition + 1) {
                    return ProjectError::MalformedInclude;
                }

                const std::string_view includeName = line.substr(pathPosition + 1, pathEnd - pathPosition - 1);
                std::string includePath;
                const std::error_code resolveError = resolveInclude(alias, relativePath, includeName, includePath);
                if (resolveError) {
                    return resolveError;
                }
                const bool alreadyPasted = includePath == flattened.sourcePath || std::ranges::find(flattened.includePaths, includePath) != flattened.includePaths.end();
                if (!alreadyPasted) {
                    flattened.includePaths.push_back(includePath);
                    std::string includedText;
                    const std::error_code includeError = flattenFile(alias, includePath, flattened, includedText);
                    if (includeError) {
                        return includeError;
                    }
                    destination.append(includedText);
                    if (hasNewline && !includedText.empty() && includedText.back() != '\n') {
                        destination.push_back('\n');
                    }
                }
            }

            if (!hasNewline) {
                break;
            }
            lineStart = lineEnd + 1;
        }
        return {};
    }

    std::error_code ShaderImporter::resolveInclude(const std::string_view alias, const std::string_view includingPath, const std::string_view includeName, std::string& out) const {
        FileStatus status;
        std::string beside = AssetPaths::join(AssetPaths::folderOf(includingPath), includeName);
        const std::error_code besideError = m_files->status(std::string(alias) + "://" + beside, status);
        if (!besideError) {
            out = std::move(beside);
            return {};
        }
        if (besideError != FileError::NotFound) {
            return besideError;
        }

        std::string fromRoot = AssetPaths::join(AssetPaths::sideFolderOf(includingPath), includeName);
        const std::error_code rootError = m_files->status(std::string(alias) + "://" + fromRoot, status);
        if (rootError) {
            return rootError;
        }
        out = std::move(fromRoot);
        return {};
    }

    std::size_t ShaderImporter::skipBlanks(const std::string_view line, std::size_t position) {
        while (position < line.size() && (line[position] == ' ' || line[position] == '	')) {
            position++;
        }
        return position;
    }

    std::error_code ShaderImporter::createShaderFile(const ShaderImportRequest& request, const std::span<const std::byte> bytes, std::string& out) const {
        const auto candidate = [&request](const std::uint32_t suffix) {
            return outputPath(request.sourcePath, request.name, suffix);
        };
        const auto create = [this, bytes](const std::string& path) {
            return m_files->createFile(path, bytes);
        };
        return AssetPaths::claimFirstFree(candidate, create, out);
    }
}
