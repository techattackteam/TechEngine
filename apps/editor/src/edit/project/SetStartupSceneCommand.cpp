#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/project/SetStartupSceneCommand.hpp>
#include <project/Project.hpp>

#include <system_error>

namespace TechEngine {
    SetStartupSceneCommand::SetStartupSceneCommand(Project& project, FileAccess& files, const AssetIndex& index, const ResourceId id) : m_project(&project), m_files(&files), m_index(&index), m_id(id) {
    }

    void SetStartupSceneCommand::apply(Scene&) {
        AssetRecord record;
        const bool indexed = m_index->find(m_id, record);
        if (!indexed || record.typeTag != SCENE_TYPE_TAG || record.side == Side::Server) {
            TE_LOGGER_WARN("The startup scene stays as it is: {0:#018x} is not an indexed client or common scene", m_id.value());
            return;
        }

        const ResourceId previous = m_project->getExportStartupScene(Role::Client);
        m_project->setExportStartupScene(Role::Client, m_id);
        const std::error_code saveError = m_project->save(*m_files, PROJECT_MANIFEST_PATH);
        if (saveError) {
            m_project->setExportStartupScene(Role::Client, previous);
            TE_LOGGER_ERROR("The startup scene stays as it is, because {0} was not saved: {1}", PROJECT_MANIFEST_PATH, saveError.message());
            return;
        }
        TE_LOGGER_INFO("The startup scene is now {0}", record.path);
    }
}
