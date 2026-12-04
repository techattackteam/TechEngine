#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <assets/import/ShaderImporter.hpp>
#include <assets/index/AssetIndex.hpp>
#include <edit/assets/ReloadShadersCommand.hpp>
#include <edit/session/EditSession.hpp>

#include <system_error>
#include <vector>

namespace TechEngine {
    ReloadShadersCommand::ReloadShadersCommand(const EditSession& session, FileAccess& files, const AssetIndex& index, ResourceCache& resources) : m_session(&session), m_files(&files), m_index(&index), m_resources(&resources) {
    }

    void ReloadShadersCommand::apply(Scene&) {
        if (m_session->getPlayState() != PlayState::Stopped) {
            TE_LOGGER_WARN("Reload shaders is ignored, because the editor is not Stopped");
            return;
        }

        const ShaderImporter importer(*m_files, &randomResourceId);
        std::vector<ResourceId> ids;
        for (const AssetRecord& record: m_index->getRecords()) {
            if (record.typeTag != SHADER_TYPE_TAG) {
                continue;
            }
            ShaderImportResult result;
            const std::error_code importError = importer.reimport(record.path, result);
            if (importError) {
                TE_LOGGER_ERROR("The shader {0} keeps its previous version, because its re-import failed: {1}", record.path, importError.message());
                continue;
            }
            if (!result.records.empty()) {
                TE_LOGGER_INFO("Re-imported the shader {0}", record.path);
                ids.push_back(result.records.front().id);
            }
        }

        if (ids.empty()) {
            TE_LOGGER_INFO("Reload shaders found no shader whose sources changed");
            return;
        }
        const std::error_code reloadError = m_resources->reload(ids);
        if (reloadError) {
            TE_LOGGER_ERROR("Not every re-imported shader was reloaded: {0}", reloadError.message());
        }
    }
}
