#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/clientapp/ClientApp.hpp>
#include <TechEngine/platform/process/Process.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/LooseSource.hpp>
#include <edit/EditorCommands.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/console/ConsoleHistory.hpp>
#include <edit/console/ConsoleLog.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/RememberedScenes.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <edit/snapshot/EditorSnapshotSlot.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <edit/tasks/TaskList.hpp>
#include <project/Project.hpp>
#include <ui/ClosePrompt.hpp>
#include <ui/ImGuiBridge.hpp>
#include <ui/PanelsManager.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    class ShaderImporter;

    class EditorApp : public ClientApp {
    private:
        std::filesystem::path m_projectRoot;
        std::filesystem::path m_engineRoot;
        std::filesystem::path m_exportFolder;
        std::filesystem::path m_runtimePath;
        std::filesystem::path m_exportedRuntimePath;
        enum class RunExport : std::uint8_t { None, Succeeded, Failed };
        // Stored on the simulation thread when Run's export finishes, taken on main.
        std::atomic<RunExport> m_runExport = RunExport::None;
        Project m_project;
        AssetIndex m_assets;
        LooseSource m_source;
        BackgroundTasks m_tasks;
        // Main thread only.
        TaskList m_taskList;
        ImGuiBridge m_imguiBridge;
        // Simulation thread only: commands and publishEdits read and write it there.
        EditSession m_session;
        // Simulation thread only.
        AssetEditor m_assetEditor;
        std::uint64_t m_loggedEditRevision = 0;
        EditorSnapshotSlot m_snapshotSlot;
        // Main thread only.
        EditorSnapshot m_snapshot;
        // Main thread only: the open the panels show, which m_snapshot is ahead of until switchScene runs.
        std::uint64_t m_sceneRevision = 0;
        ResourceId m_shownScene;
        // The startup load reads it on the simulation thread, so main must not write it before the first snapshot.
        RememberedScenes m_rememberedScenes;
        // Main thread only.
        ConsoleHistory m_consoleHistory;
        EditorCommands m_commands;
        PanelsManager m_panels;
        // Main thread only.
        std::vector<ViewRequest> m_viewRequests;
        // Main thread only.
        bool m_cursorLocked = false;
        // Main thread only: the time of the last ImGui frame on a null client, which has no platform backend to keep it.
        double m_imguiTime = 0.0;
        ClosePrompt m_closePrompt;
        // Main thread only.
        Process m_runtime;
        bool m_runPending = false;
        ConsoleLog m_console;

    public:
        EditorApp(std::filesystem::path projectRoot, std::filesystem::path engineRoot, std::filesystem::path exportFolder, std::filesystem::path runtimePath, RenderBackend backend);

        ~EditorApp() override;

        const AssetIndex& getAssetIndex() const;

    protected:
        void init() override;

        void configureSimulation() override;

        bool simulationTicks() const override;

        std::error_code simulationStartupLoad(Scene& scene) override;

        void simulationShutdown() override;

        void mainThreadUpdate() override;

        void publishEdits(const Scene& scene) override;

        void describeFrameExtraction(FrameExtractionOptions& out) const override;

        bool takeSnapshot(EditorSnapshot& out);

        // Simulation thread only, or before the simulation starts.
        EditSession& getSession();

        std::unique_ptr<Command> makeExportCommand(std::function<void(bool exported)> onFinished);

        std::unique_ptr<Command> makeRunCommand();

        // Never while the simulation thread runs.
        void waitForImports();

        // Main thread only.
        void exportProject();

        // Main thread only.
        bool canRun() const;

        // Main thread only.
        void runProject();

        // Main thread only.
        void pollRuntime();

        // Main thread only. With unsaved edits it asks first.
        void requestOpenScene(ResourceId scene, std::string path);

        // Main thread only.
        void handleCloseRequest();

        // Main thread only.
        void handleCloseChoice(CloseChoice choice);

        void shutdown() override;

    private:
        void createImGuiContext();

        void initImGuiPlatform();

        void newImGuiPlatformFrame();

        void loadLayout();

        void saveLayout();

        void loadRememberedScenes();

        void saveRememberedScenes();

        std::error_code createSettingsFolder();

        // Moves the panels, the scene view's camera and the remembered scenes to the snapshot's open scene.
        void switchScene();

        void rememberSceneCamera();

        void buildImGuiFrame();

        void setCursorLocked(bool locked);

        void updateTitle();

        void drawClosePrompt();

        void startRuntime();

        void stopImGui();

        // Main thread, before the simulation starts: it writes the index.
        void importEngineAssets();

        // Names the engine's shaders in the settings file at path, and indexes it when an older version kept it out.
        void refreshRendererSettings(const ShaderImporter& importer, std::string_view path);

        void createStartupScene(Scene& scene);

        ResourceId createAsset(std::string_view path, StringId typeTag, Side side, const std::function<void(ResourceId, std::vector<std::byte>&)>& write);

        std::error_code checkNewAssetPath(std::string_view path) const;
    };
}
