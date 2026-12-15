#pragma once

#include <TechEngine/app/Command.hpp>

#include <assets/import/TextureImporter.hpp>
#include <assets/index/AssetIndex.hpp>

namespace TechEngine {
    class App;
    class BackgroundTasks;
    class FileAccess;

    class ImportSkyCommand final : public Command {
    private:
        App* m_app = nullptr;
        FileAccess* m_files = nullptr;
        AssetIndex* m_index = nullptr;
        BackgroundTasks* m_tasks = nullptr;
        SkyImportRequest m_request;

    public:
        ImportSkyCommand(App& app, FileAccess& files, AssetIndex& index, BackgroundTasks& tasks, SkyImportRequest request);

        // Starts the import as a task on `tasks` and returns at once. The job touches the index only through a
        // RefreshAssetsCommand it submits when the file is written, so everything passed here must outlive the task's job.
        void apply(Scene& scene) override;
    };
}
