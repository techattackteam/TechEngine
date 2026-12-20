#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

#include <system_error>

namespace TechEngine {
    class AssetIndex;
    class EditSession;
    class ResourceCache;
    struct SceneBytes;

    class OpenSceneCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        ResourceCache* m_resources = nullptr;
        ResourceHandle<SceneBytes>* m_sceneHandle = nullptr;
        const AssetIndex* m_assets = nullptr;
        ResourceId m_id;

    public:
        OpenSceneCommand(EditSession& session, ResourceCache& resources, ResourceHandle<SceneBytes>& sceneHandle, const AssetIndex& assets, ResourceId id);

        void apply(Scene& scene) override;

        std::error_code open(Scene& scene);
    };
}
