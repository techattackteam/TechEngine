#include <TechEngine/app/App.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <edit/assets/AssetEditor.hpp>
#include <edit/project/SaveSceneCommand.hpp>
#include <edit/session/EditSession.hpp>

#include <cstddef>
#include <memory>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace TechEngine {
    SaveSceneCommand::SaveSceneCommand(EditSession& session, FileAccess& files, AssetEditor& assetEditor, App& app, const AfterSave after) : m_session(&session), m_files(&files), m_assetEditor(&assetEditor), m_app(&app), m_after(after) {
    }

    SaveSceneCommand::SaveSceneCommand(EditSession& session, FileAccess& files, AssetEditor& assetEditor, App& app, std::unique_ptr<OpenSceneCommand> open)
        : m_session(&session), m_files(&files), m_assetEditor(&assetEditor), m_app(&app), m_after(AfterSave::Open), m_open(std::move(open)) {
    }

    void SaveSceneCommand::apply(Scene& scene) {
        const bool isSceneSaved = saveScene(scene);
        const bool areAssetsSaved = saveAssets();
        if (!isSceneSaved || !areAssetsSaved) {
            return;
        }
        if (m_after == AfterSave::Close) {
            m_app->requestStop();
        }
        if (m_after == AfterSave::Open) {
            m_open->apply(scene);
        }
    }

    bool SaveSceneCommand::saveScene(const Scene& scene) const {
        SceneFile file;
        const bool hasFile = m_session->getSceneFile(file);
        if (!hasFile) {
            if (!m_session->hasUnsavedEdits()) {
                return true;
            }
            TE_LOGGER_WARN("The scene was not saved: the editor did not open it from a file, so saving could overwrite one it never loaded");
            return false;
        }

        std::vector<std::byte> bytes;
        SceneAsset{file.id}.write(scene, bytes);
        const std::error_code writeError = m_files->write(file.path, bytes);
        if (writeError) {
            TE_LOGGER_WARN("Failed to save the scene to {0}: {1}", file.path, writeError.message());
            return false;
        }

        m_session->recordSave();
        TE_LOGGER_INFO("Saved the scene to {0}", file.path);
        return true;
    }

    bool SaveSceneCommand::saveAssets() const {
        // A copy, because recordAssetSave erases from the set.
        const std::unordered_set<ResourceId> unsaved = m_session->getUnsavedAssets();
        for (const ResourceId id: unsaved) {
            const std::error_code saveError = m_assetEditor->save(id);
            if (saveError) {
                TE_LOGGER_WARN("Failed to save the asset {0:#018x}: {1}", id.value(), saveError.message());
                continue;
            }
            m_session->recordAssetSave(id);
            TE_LOGGER_INFO("Saved the asset {0:#018x}", id.value());
        }
        return m_session->getUnsavedAssets().empty();
    }
}
