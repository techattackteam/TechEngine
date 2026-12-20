#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TechEngine {
    class AssetIndex;
    class ComponentRegistry;
    class FileAccess;

    struct SceneCreateRequest {
        std::string folder;
        std::string name;
    };

    class CreateSceneCommand final : public Command {
    private:
        FileAccess* m_files = nullptr;
        AssetIndex* m_index = nullptr;
        ComponentRegistry* m_registry = nullptr;
        SceneCreateRequest m_request;

    public:
        CreateSceneCommand(FileAccess& files, AssetIndex& index, ComponentRegistry& registry, SceneCreateRequest request);

        // A suffix of 0 adds nothing, and 1 turns New Scene into New Scene_1.tescene.
        static std::string outputPath(std::string_view folder, std::string_view name, std::uint32_t suffix);

        // The bytes of a new scene with the id `id`: Main Camera and Sun. The first-launch fallback writes these too.
        static void writeNewScene(ComponentRegistry& registry, ResourceId id, std::vector<std::byte>& out);

        // Writes a new scene at the first free outputPath, then lists the assets again. It does not open the scene.
        void apply(Scene& scene) override;
    };
}
