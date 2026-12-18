#include <TechEngine/app/App.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetPaths.hpp>
#include <edit/assets/ImportModelCommand.hpp>
#include <edit/assets/RefreshAssetsCommand.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace TechEngine {
    ImportModelCommand::ImportModelCommand(App& app, FileAccess& files, AssetIndex& index, BackgroundTasks& tasks, ModelImportRequest request) : m_app(&app), m_files(&files), m_index(&index), m_tasks(&tasks), m_request(std::move(request)) {
    }

    void ImportModelCommand::apply(Scene&) {
        if (!m_request.name.empty() && !AssetPaths::isValidName(m_request.name)) {
            TE_LOGGER_WARN("A model or mesh cannot be named '{0}', so nothing is created from {1}", m_request.name, m_request.sourcePath);
            return;
        }
        const std::string_view name = m_request.name.empty() ? AssetPaths::stemOf(m_request.sourcePath) : std::string_view(m_request.name);
        std::string title = "Creating " + std::string(name);
        m_tasks->start(std::move(title), [app = m_app, files = m_files, index = m_index, tasks = m_tasks, request = std::move(m_request)](const std::uint64_t id) {
            const ImportProgress progress(MODEL_STEP_COUNT, [tasks, id](std::string line, const float fraction) {
                return tasks->report(id, std::move(line), fraction);
            });
            ModelImportResult result;
            const ModelImporter importer(*files, &randomResourceId);
            const std::error_code importError = importer.importFile(request, result, progress);
            if (importError == ProjectError::ImportCancelled) {
                TE_LOGGER_INFO("Import of {0} was cancelled", request.sourcePath);
                tasks->finish(id, importError);
                return;
            }
            if (importError) {
                TE_LOGGER_ERROR("Failed to import {0}: {1}", request.sourcePath, importError.message());
                tasks->finish(id, importError);
                return;
            }
            const auto countOf = [&result](const StringId typeTag) {
                return std::ranges::count(result.records, typeTag, &AssetRecord::typeTag);
            };
            if (request.mode == ImportMode::MergedMesh) {
                TE_LOGGER_INFO("Imported {0} into {1} as one merged mesh, {2} materials and {3} textures", request.sourcePath, result.folder, countOf(MATERIAL_TYPE_TAG), countOf(TEXTURE_TYPE_TAG));
            } else {
                TE_LOGGER_INFO("Imported {0} into {1}: {2} nodes, {3} meshes, {4} materials and {5} textures", request.sourcePath, result.folder, result.nodeCount, countOf(MESH_TYPE_TAG), countOf(MATERIAL_TYPE_TAG), countOf(TEXTURE_TYPE_TAG));
            }

            const std::error_code submitError = app->submitCommand(std::make_unique<RefreshAssetsCommand>(*files, *index));
            if (submitError) {
                TE_LOGGER_WARN("The simulation refused the refresh after {0}, so its files are listed on the next refresh: {1}", result.folder, submitError.message());
            }
            tasks->finish(id, {});
        });
    }
}
