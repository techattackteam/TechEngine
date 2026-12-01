#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/platform/files/VirtualPath.hpp>

#include <assets/import/ShaderImporter.hpp>
#include <assets/index/AssetPaths.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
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

    ShaderImporter::ShaderImporter(FileAccess& files, std::function<ResourceId()> generateId) : m_files(&files), m_generateId(std::move(generateId)) {
    }

    std::string ShaderImporter::outputPath(const std::string_view sourcePath, const std::string_view name, const std::uint32_t suffix) {
        return AssetPaths::besideSource(sourcePath, name, suffix, SHADER_EXTENSION);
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
        const std::error_code flattenError = flatten(parts.alias, parts.relative, shader);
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
        const std::error_code flattenError = flatten(assetParts.alias, original.importBlock.sourcePath, shader);
        if (flattenError) {
            return flattenError;
        }

        shader.id = original.id;
        shader.importBlock = original.importBlock;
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

            const std::string sourcePath = std::string(shaderParts.alias) + "://" + shader.importBlock.sourcePath;
            VirtualPathParts sourceParts;
            const std::error_code sourceSplitError = splitVirtualPath(sourcePath, sourceParts);
            if (sourceSplitError) {
                return sourceSplitError;
            }
            namedSources.push_back(sourcePath);
        }

        std::vector<std::string> paths;
        const std::error_code listError = m_files->list(folder, true, paths);
        if (listError) {
            return listError;
        }

        std::vector<std::string> shaderSources;
        for (const std::string& path: paths) {
            if (AssetPaths::lowerExtensionOf(path) != GLSL_EXTENSION) {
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
            shaderSources.push_back(path);
        }

        std::vector<std::string> includedSources;
        for (const std::string& path: shaderSources) {
            VirtualPathParts parts;
            const std::error_code splitError = splitVirtualPath(path, parts);
            if (splitError) {
                return splitError;
            }

            Shader shader;
            const std::error_code flattenError = flatten(parts.alias, parts.relative, shader);
            if (flattenError) {
                return flattenError;
            }
            for (const std::string& includePath: shader.includePaths) {
                includedSources.push_back(std::string(parts.alias) + "://" + includePath);
            }
        }

        for (const std::string& path: shaderSources) {
            const bool alreadyNamed = std::ranges::find(namedSources, path) != namedSources.end();
            const bool included = std::ranges::find(includedSources, path) != includedSources.end();
            if (alreadyNamed || included) {
                continue;
            }

            ShaderImportRequest request;
            request.sourcePath = path;
            ShaderImportResult imported;
            const std::error_code importError = importFile(request, imported);
            if (importError) {
                return importError;
            }
            out.records.insert(out.records.end(), std::make_move_iterator(imported.records.begin()), std::make_move_iterator(imported.records.end()));
        }
        return {};
    }

    std::error_code ShaderImporter::flatten(const std::string_view alias, const std::string_view relativeSource, Shader& out) const {
        Shader flattened;
        flattened.importBlock.sourcePath = std::string(relativeSource);
        std::string source;
        const std::error_code flattenError = flattenFile(alias, relativeSource, flattened, source);
        if (flattenError) {
            return flattenError;
        }

        flattened.source = std::move(source);
        out = std::move(flattened);
        return {};
    }

    std::error_code ShaderImporter::flattenFile(const std::string_view alias, const std::string_view relativePath, Shader& flattened, std::string& destination) const {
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
                const bool directiveEnds = afterDirective == line.size() || line[afterDirective] == ' ' || line[afterDirective] == '	';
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
                const bool alreadyPasted = includePath == flattened.importBlock.sourcePath || std::ranges::find(flattened.includePaths, includePath) != flattened.includePaths.end();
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
