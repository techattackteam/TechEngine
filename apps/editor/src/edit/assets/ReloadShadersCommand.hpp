#pragma once

#include <TechEngine/app/Command.hpp>

namespace TechEngine {
    class AssetIndex;
    class EditSession;
    class FileAccess;
    class ResourceCache;

    class ReloadShadersCommand final : public Command {
    private:
        const EditSession* m_session = nullptr;
        FileAccess* m_files = nullptr;
        const AssetIndex* m_index = nullptr;
        ResourceCache* m_resources = nullptr;

    public:
        ReloadShadersCommand(const EditSession& session, FileAccess& files, const AssetIndex& index, ResourceCache& resources);

        void apply(Scene& scene) override;
    };
}
