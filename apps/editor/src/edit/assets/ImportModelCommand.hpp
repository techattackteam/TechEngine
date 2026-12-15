#pragma once

#include <TechEngine/app/Command.hpp>

#include <assets/import/ModelImporter.hpp>

namespace TechEngine {
    class App;
    class AssetIndex;
    class BackgroundTasks;
    class FileAccess;

    class ImportModelCommand final : public Command {
    private:
        App* m_app = nullptr;
        FileAccess* m_files = nullptr;
        AssetIndex* m_index = nullptr;
        BackgroundTasks* m_tasks = nullptr;
        ModelImportRequest m_request;

    public:
        ImportModelCommand(App& app, FileAccess& files, AssetIndex& index, BackgroundTasks& tasks, ModelImportRequest request);

        // Starts the import as a task on `tasks` and returns at once. The job touches the index only through a second
        // command it submits when the files are written, so everything passed here must outlive the task's job.
        void apply(Scene& scene) override;
    };
}
