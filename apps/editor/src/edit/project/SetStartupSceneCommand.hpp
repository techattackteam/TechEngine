#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

namespace TechEngine {
    class AssetIndex;
    class FileAccess;
    class Project;

    class SetStartupSceneCommand final : public Command {
    private:
        Project* m_project = nullptr;
        FileAccess* m_files = nullptr;
        const AssetIndex* m_index = nullptr;
        ResourceId m_id;

    public:
        SetStartupSceneCommand(Project& project, FileAccess& files, const AssetIndex& index, ResourceId id);

        void apply(Scene& scene) override;
    };
}
