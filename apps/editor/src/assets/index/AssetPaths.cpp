#include <TechEngine/platform/files/FileError.hpp>

#include <assets/index/AssetPaths.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace TechEngine {
    static constexpr std::string_view REFUSED_NAME_CHARACTERS = "/\\:*?\"<>|";
    static constexpr std::string_view ASSETS_FOLDER = "assets/";
    static constexpr std::string_view SHADER_SOURCE_EXTENSION = ".glsl";
    static constexpr std::array<std::pair<ShaderStage, std::string_view>, SHADER_STAGE_COUNT> SHADER_STAGE_EXTENSIONS{{
        {ShaderStage::Vertex, ".vert"},
        {ShaderStage::Fragment, ".frag"},
    }};

    bool AssetPaths::isValidName(const std::string_view name) {
        if (name.empty() || name.back() == '.' || name.back() == ' ') {
            return false;
        }
        return std::ranges::none_of(name, [](const char character) {
            return static_cast<unsigned char>(character) < 0x20 || REFUSED_NAME_CHARACTERS.find(character) != std::string_view::npos;
        });
    }

    std::string_view AssetPaths::nameOf(const std::string_view path) {
        const std::size_t slash = path.rfind('/');
        if (slash == std::string_view::npos) {
            return path;
        }
        return path.substr(slash + 1);
    }

    std::string_view AssetPaths::stemOf(const std::string_view path) {
        const std::size_t slash = path.find_last_of('/');
        const std::string_view fileName = slash == std::string_view::npos ? path : path.substr(slash + 1);
        const std::size_t dot = fileName.find_last_of('.');
        if (dot == std::string_view::npos || dot == 0) {
            return fileName;
        }
        return fileName.substr(0, dot);
    }

    std::string_view AssetPaths::folderOf(const std::string_view path) {
        const std::size_t slash = path.find_last_of('/');
        if (slash == std::string_view::npos) {
            return {};
        }
        return path.substr(0, slash);
    }

    bool AssetPaths::isAtOrUnder(const std::string_view path, const std::string_view root) {
        if (!path.starts_with(root)) {
            return false;
        }
        return path.size() == root.size() || path[root.size()] == '/';
    }

    std::string AssetPaths::join(const std::string_view folder, const std::string_view name) {
        if (folder.empty()) {
            return std::string(name);
        }
        return std::string(folder) + "/" + std::string(name);
    }

    std::string AssetPaths::withSuffix(const std::string_view name, const std::uint32_t suffix) {
        if (suffix == 0) {
            return std::string(name);
        }
        return std::string(name) + "_" + std::to_string(suffix);
    }

    std::string AssetPaths::lowerExtensionOf(const std::string_view path) {
        const std::size_t slash = path.find_last_of('/');
        const std::size_t dot = path.find_last_of('.');
        if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) {
            return {};
        }
        std::string extension(path.substr(dot));
        std::ranges::transform(extension, extension.begin(), [](const char character) {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        });
        return extension;
    }

    bool AssetPaths::sideOf(const std::string_view relativePath, Side& out) {
        if (!relativePath.starts_with(ASSETS_FOLDER)) {
            return false;
        }
        const std::string_view inside = relativePath.substr(ASSETS_FOLDER.size());
        const std::size_t slash = inside.find('/');
        if (slash == std::string_view::npos) {
            return false;
        }
        static constexpr std::array<std::pair<std::string_view, Side>, 3> SIDES{{{"common", Side::Common}, {"client", Side::Client}, {"server", Side::Server}}};
        const std::string_view name = inside.substr(0, slash);
        for (const std::pair<std::string_view, Side>& side: SIDES) {
            if (side.first == name) {
                out = side.second;
                return true;
            }
        }
        return false;
    }

    std::string_view AssetPaths::sideFolderOf(const std::string_view relativePath) {
        Side side = Side::Common;
        if (!sideOf(relativePath, side)) {
            return {};
        }
        return relativePath.substr(0, relativePath.find('/', ASSETS_FOLDER.size()));
    }

    bool AssetPaths::shaderStageOf(const std::string_view path, ShaderStage& out) {
        if (lowerExtensionOf(path) != SHADER_SOURCE_EXTENSION) {
            return false;
        }
        const std::string stageExtension = lowerExtensionOf(stemOf(path));
        for (const std::pair<ShaderStage, std::string_view>& stage: SHADER_STAGE_EXTENSIONS) {
            if (stageExtension == stage.second) {
                out = stage.first;
                return true;
            }
        }
        return false;
    }

    std::string_view AssetPaths::shaderNameOf(const std::string_view path) {
        ShaderStage stage = ShaderStage::Vertex;
        const std::string_view stem = stemOf(path);
        return shaderStageOf(path, stage) ? stemOf(stem) : stem;
    }

    std::string AssetPaths::shaderStageSourceOf(const std::string_view path, const ShaderStage stage) {
        ShaderStage pathStage = ShaderStage::Vertex;
        if (shaderStageOf(path, pathStage) && pathStage == stage) {
            return std::string(path);
        }
        const auto extension = std::ranges::find(SHADER_STAGE_EXTENSIONS, stage, &std::pair<ShaderStage, std::string_view>::first);
        return join(folderOf(path), std::string(shaderNameOf(path)) + std::string(extension->second) + std::string(SHADER_SOURCE_EXTENSION));
    }

    std::string AssetPaths::besideSource(const std::string_view sourcePath, const std::string_view name, const std::uint32_t suffix, const std::string_view extension) {
        const std::string_view fileName = name.empty() ? stemOf(sourcePath) : name;
        return join(folderOf(sourcePath), withSuffix(fileName, suffix)) + std::string(extension);
    }

    std::error_code AssetPaths::claimFirstFree(const std::function<std::string(std::uint32_t suffix)>& candidate, const std::function<std::error_code(const std::string& path)>& create, std::string& out) {
        std::error_code createError;
        std::uint32_t suffix = 0;
        do {
            std::string path = candidate(suffix++);
            createError = create(path);
            if (!createError) {
                out = std::move(path);
            }
        } while (createError == FileError::AlreadyExists);
        return createError;
    }
}
