#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetPaths.hpp>
#include <edit/assets/AssetReferenceClearer.hpp>
#include <edit/assets/DeleteAssetsCommand.hpp>
#include <edit/assets/RefreshAssetsCommand.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <project/Project.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace TechEngine {
    DeleteAssetsCommand::DeleteAssetsCommand(EditSession& session, FileAccess& files, AssetIndex& index, const Project& project, const BackgroundTasks& tasks, std::vector<std::string> paths)
        : m_session(&session), m_files(&files), m_index(&index), m_project(&project), m_tasks(&tasks), m_paths(std::move(paths)) {
    }

    std::error_code DeleteAssetsCommand::findRefusal(const EditSession& session, const AssetIndex& index, const Project& project, const BackgroundTasks& tasks, const std::span<const std::string> paths) {
        SceneFile sceneFile;
        const bool hasSceneFile = session.getSceneFile(sceneFile);
        if (hasSceneFile && isAtOrUnderAny(sceneFile.path, paths)) {
            return ProjectError::DeletesOpenScene;
        }

        AssetRecord startupScene;
        const bool hasStartupScene = index.find(project.getExportStartupScene(Role::Client), startupScene);
        if (hasStartupScene && isAtOrUnderAny(startupScene.path, paths)) {
            return ProjectError::DeletesStartupScene;
        }

        const bool deletesEngineAsset = std::ranges::any_of(paths, [&index](const std::string& path) {
            return index.isEngineOwned(path);
        });
        if (deletesEngineAsset) {
            return ProjectError::DeletesEngineAsset;
        }

        const bool deletesSystemSettings = std::ranges::any_of(project.getSystemSettingsEntries(), [&index, paths](const SystemSettingsEntry& entry) {
            AssetRecord record;
            return index.find(entry.settings, record) && isAtOrUnderAny(record.path, paths);
        });
        if (deletesSystemSettings) {
            return ProjectError::DeletesSystemSettings;
        }

        if (tasks.isRunning()) {
            return ProjectError::CreateInProgress;
        }
        return {};
    }

    void DeleteAssetsCommand::collectDeletedRecords(const AssetIndex& index, const std::span<const std::string> paths, std::vector<AssetRecord>& out) {
        out.clear();
        for (const AssetRecord& record: index.getRecords()) {
            if (isAtOrUnderAny(record.path, paths)) {
                out.push_back(record);
            }
        }
    }

    bool DeleteAssetsCommand::isAtOrUnderAny(const std::string_view path, const std::span<const std::string> roots) {
        return std::ranges::any_of(roots, [path](const std::string& root) {
            return AssetPaths::isAtOrUnder(path, root);
        });
    }

    void DeleteAssetsCommand::apply(Scene& scene) {
        const std::error_code refusal = findRefusal(*m_session, *m_index, *m_project, *m_tasks, m_paths);
        if (refusal) {
            TE_LOGGER_WARN("Nothing is deleted: {0}", refusal.message());
            return;
        }

        std::vector<ResourceId> removedIds;
        std::vector<AssetRecord> removedRecords;
        std::size_t removedCount = 0;
        for (const std::string& path: m_paths) {
            const std::error_code removeError = m_files->remove(path, true);
            if (removeError && removeError != FileError::NotFound) {
                TE_LOGGER_ERROR("Failed to delete {0}, so it and what it holds stay: {1}", path, removeError.message());
                continue;
            }
            if (!removeError) {
                removedCount++;
            }

            collectDeletedRecords(*m_index, std::span<const std::string>(&path, 1), removedRecords);
            for (const AssetRecord& record: removedRecords) {
                removedIds.push_back(record.id);
                m_session->removeAsset(record.id);
            }
        }
        TE_LOGGER_INFO("Deleted {0} of {1} selected paths, which held {2} indexed assets", removedCount, m_paths.size(), removedIds.size());

        AssetReferenceClearer clearer(removedIds);
        const SceneAsset sceneAsset{};
        sceneAsset.visitReferences(scene, clearer);
        if (clearer.getClearedCount() > 0) {
            TE_LOGGER_INFO("Emptied {0} references to deleted assets in the open scene", clearer.getClearedCount());
            m_session->recordSceneChange();
        }

        RefreshAssetsCommand(*m_files, *m_index).apply(scene);
    }
}
