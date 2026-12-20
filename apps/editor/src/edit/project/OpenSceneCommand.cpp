#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/project/OpenSceneCommand.hpp>
#include <edit/scene/MaterialSlotRebuild.hpp>
#include <edit/session/EditSession.hpp>

#include <system_error>
#include <utility>

namespace TechEngine {
    OpenSceneCommand::OpenSceneCommand(EditSession& session, ResourceCache& resources, ResourceHandle<SceneBytes>& sceneHandle, const AssetIndex& assets, const ResourceId id)
        : m_session(&session), m_resources(&resources), m_sceneHandle(&sceneHandle), m_assets(&assets), m_id(id) {
    }

    void OpenSceneCommand::apply(Scene& scene) {
        const std::error_code openError = open(scene);
        if (openError) {
            TE_LOGGER_ERROR("The scene {0:#018x} does not open, so the editor shows an empty scene: {1}", m_id.value(), openError.message());
        }
    }

    std::error_code OpenSceneCommand::open(Scene& scene) {
        SceneFile openFile;
        const bool hasFile = m_session->getSceneFile(openFile);
        if (hasFile && openFile.id == m_id) {
            return {};
        }

        scene.clear();

        ResourceHandle<SceneBytes> opened;
        const std::error_code loadError = SceneAsset{m_id}.load(*m_resources, scene, opened);
        if (!loadError) {
            rebuildMaterialSlots(scene, *m_resources, opened);
        }

        // Released after the load, so a reference both scenes use is never freed and read again.
        m_resources->release(std::exchange(*m_sceneHandle, opened));
        m_resources->drainFrees();

        SceneFile file;
        if (!loadError) {
            AssetRecord record;
            const bool indexed = m_assets->find(m_id, record);
            if (indexed) {
                file = SceneFile{m_id, record.path};
            } else {
                TE_LOGGER_WARN("The scene {0:#018x} loaded but is not in the asset index, so it cannot be saved", m_id.value());
            }
        }
        m_session->switchScene(std::move(file));
        return loadError;
    }
}
