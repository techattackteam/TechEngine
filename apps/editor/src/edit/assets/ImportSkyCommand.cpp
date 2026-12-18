#include <TechEngine/app/App.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <assets/index/AssetPaths.hpp>
#include <edit/assets/ImportSkyCommand.hpp>
#include <edit/assets/RefreshAssetsCommand.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <project/ProjectError.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace TechEngine {
    ImportSkyCommand::ImportSkyCommand(App& app, FileAccess& files, AssetIndex& index, BackgroundTasks& tasks, SkyImportRequest request) : m_app(&app), m_files(&files), m_index(&index), m_tasks(&tasks), m_request(std::move(request)) {
    }

    void ImportSkyCommand::apply(Scene&) {
        if (!m_request.name.empty() && !AssetPaths::isValidName(m_request.name)) {
            TE_LOGGER_WARN("A sky cannot be named '{0}', so nothing is created from {1}", m_request.name, m_request.sourcePath);
            return;
        }
        const std::string_view name = m_request.name.empty() ? AssetPaths::stemOf(m_request.sourcePath) : std::string_view(m_request.name);
        std::string title = "Creating " + std::string(name);
        m_tasks->start(std::move(title), [app = m_app, files = m_files, index = m_index, tasks = m_tasks, request = std::move(m_request)](const std::uint64_t id) {
            const ImportProgress progress(SKY_STEP_COUNT, [tasks, id](std::string line, const float fraction) {
                return tasks->report(id, std::move(line), fraction);
            });
            SkyImportResult result;
            const TextureImporter importer(*files, &randomResourceId);
            const std::error_code importError = importer.importSky(request, result, progress);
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
            const std::string path = result.records[0].path;
            TE_LOGGER_INFO("Imported {0} into {1}", request.sourcePath, path);

            const std::error_code submitError = app->submitCommand(std::make_unique<RefreshAssetsCommand>(*files, *index));
            if (submitError) {
                TE_LOGGER_WARN("The simulation refused the refresh after {0}, so it is listed on the next refresh: {1}", path, submitError.message());
            }
            tasks->finish(id, {});
        });
    }
}
