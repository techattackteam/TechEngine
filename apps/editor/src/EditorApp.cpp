#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/assets/AssetSource.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>

#include <EditorApp.hpp>
#include <assets/import/ShaderImporter.hpp>
#include <assets/index/AssetPaths.hpp>
#include <edit/assets/CreateSceneCommand.hpp>
#include <edit/project/ExportCommand.hpp>
#include <edit/project/OpenSceneCommand.hpp>
#include <ui/EditorTheme.hpp>

#include <ImGuizmo.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_internal.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace TechEngine {
    static constexpr std::string_view EDITOR_TITLE = "TechEngine Editor";
    static constexpr std::string_view PROJECT_ASSETS_ROOT = "project://assets";
    static constexpr std::string_view ENGINE_ASSETS_ROOT = "engine://assets";
    static constexpr std::string_view ENGINE_CLIENT_ASSETS = "engine://assets/client";
    static constexpr std::string_view ENGINE_SHADERS_FOLDER = "engine://assets/client/shaders";
    static constexpr std::string_view ENGINE_RENDERER_SETTINGS_PATH = "engine://assets/client/Renderer.terenderer";
    static constexpr std::string_view STARTUP_SCENE_PATH = "project://assets/common/Startup.tescene";
    static constexpr std::string_view SETTINGS_FOLDER = "project://editorSettings";
    static constexpr std::string_view LAYOUT_PATH = "project://editorSettings/layout.ini";
    static constexpr std::string_view REMEMBERED_SCENES_PATH = "project://editorSettings/scenes.toml";

    EditorApp::EditorApp(std::filesystem::path projectRoot, std::filesystem::path engineRoot, std::filesystem::path exportFolder, std::filesystem::path runtimePath, const RenderBackend backend)
        : ClientApp(Role::Client, std::string(EDITOR_TITLE), backend), m_projectRoot(std::move(projectRoot)), m_engineRoot(std::move(engineRoot)), m_exportFolder(std::move(exportFolder)), m_runtimePath(std::move(runtimePath)), m_source(m_files, m_assets),
          m_tasks(
              m_jobs,
              [this] {
                  ClientApp::wakeMainThread();
              }),
          m_taskList(m_tasks), m_imguiBridge(backend), m_commands(*this, m_session, m_registry, m_files, m_resources, m_sceneHandle, m_assets, m_project, m_tasks), m_panels(
                                                                                                                                                                        m_commands,
                                                                                                                                                                        m_consoleHistory,
                                                                                                                                                                        m_taskList,
                                                                                                                                                                        [this] {
                                                                                                                                                                            exportProject();
                                                                                                                                                                        },
                                                                                                                                                                        [this] {
                                                                                                                                                                            runProject();
                                                                                                                                                                        },
                                                                                                                                                                        [this](const ResourceId scene, std::string path) {
                                                                                                                                                                            requestOpenScene(scene, std::move(path));
                                                                                                                                                                        }),
          m_console([this] {
              ClientApp::wakeMainThread();
          }) {
    }

    EditorApp::~EditorApp() {
        // Keeps a running import job off the members destroyed below.
        waitForImports();
        stopImGui();
    }

    void EditorApp::init() {
        const std::error_code consoleError = m_console.start();
        if (consoleError) {
            TE_LOGGER_WARN("The console shows no log, because its sink did not register: {0}", consoleError.message());
        }
        m_mounts.mount("project", m_projectRoot);
        m_mounts.mount("engine", m_engineRoot);
        const std::error_code loadError = m_project.load(m_files, PROJECT_MANIFEST_PATH);
        TE_CHECK(!loadError, "Failed to load project.toml under {0}: {1}", m_projectRoot.string(), loadError.message());

        const auto& root = m_project.root();
        m_mounts.mount("assets", root / "assets" / "common", 0);
        m_mounts.mount("assets", root / "assets" / "client", 100);
        const std::error_code indexError = m_assets.build(m_files, PROJECT_ASSETS_ROOT, ENGINE_ASSETS_ROOT);
        TE_CHECK(!indexError, "Failed to index the assets under {0}: {1}", root.string(), indexError.message());
        importEngineAssets();
        TE_LOGGER_INFO("Indexed {0} assets with {1} duplicates", m_assets.getRecords().size(), m_assets.getDuplicates().size());
        TE_LOGGER_INFO("Opened project '{0}' at {1}", m_project.name(), root.string());
        m_exportedRuntimePath = m_exportFolder / m_project.name() / m_runtimePath.filename();
        loadRememberedScenes();

        // The hook's start runs inside startClient() and needs the context; the platform backend needs the open window.
        createImGuiContext();
        // The first NewFrame builds the default layout when no dock node exists, so a later load loses to it.
        loadLayout();
        startClient(&m_imguiBridge);
        initImGuiPlatform();
        // Nothing consumes the input buffer while the simulation is Stopped, so an attached one fills until it overflows.
        detachInput();
    }

    void EditorApp::importEngineAssets() {
        std::vector<std::string> shaderPaths;
        for (const AssetRecord& record: m_assets.getRecords()) {
            if (record.typeTag == SHADER_TYPE_TAG && m_assets.isEngineOwned(record.path)) {
                shaderPaths.push_back(record.path);
            }
        }

        const ShaderImporter importer(m_files, [this] {
            return m_assets.generateId();
        });
        for (const std::string& shaderPath: shaderPaths) {
            ShaderImportResult reimportResult;
            const std::error_code reimportError = importer.reimport(shaderPath, reimportResult);
            if (reimportError) {
                TE_LOGGER_ERROR("The engine shader {0} keeps its previous version, because its re-import failed: {1}", shaderPath, reimportError.message());
                continue;
            }
            if (!reimportResult.records.empty()) {
                TE_LOGGER_INFO("Re-imported the engine shader {0}", shaderPath);
            }
        }
        ShaderImportResult result;
        const std::error_code importError = importer.importMissing(ENGINE_CLIENT_ASSETS, shaderPaths, result);
        if (importError) {
            TE_LOGGER_ERROR("The engine's missing shaders under {0} were not all imported: {1}", ENGINE_CLIENT_ASSETS, importError.message());
        }
        for (AssetRecord& record: result.records) {
            TE_LOGGER_INFO("Imported the engine shader {0}", record.path);
            m_assets.add(std::move(record));
        }

        AssetRecord settings;
        const std::error_code refreshError = importer.refreshRendererSettings(ENGINE_RENDERER_SETTINGS_PATH, ENGINE_SHADERS_FOLDER, m_assets.getRecords(), settings);
        if (refreshError) {
            TE_LOGGER_ERROR("The engine's renderer settings at {0} were not refreshed: {1}", ENGINE_RENDERER_SETTINGS_PATH, refreshError.message());
            return;
        }
        AssetRecord indexed;
        if (!m_assets.find(settings.id, indexed)) {
            m_assets.add(std::move(settings));
        }
    }

    void EditorApp::configureSimulation() {
        ClientApp::configureSimulation();
        m_registry.registerComponent<MeshRenderer>(MeshRenderer::tag);
        m_registry.registerComponent<Camera, &Camera::main>(Camera::tag);
        m_registry.registerComponent<DirectionalLight, &DirectionalLight::sun>(DirectionalLight::tag);
        m_registry.registerComponent<PointLight>(PointLight::tag);
        m_registry.registerComponent<SpotLight>(SpotLight::tag);
        m_registry.registerComponent<SkyLight, &SkyLight::active>(SkyLight::tag);
        m_registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
        m_registry.registerComponent<CameraPathKey>(CameraPathKey::tag, &CameraPath::orderKeys);
        m_resources.registerLoader<SceneBytes>(SCENE_KIND, SCENE_TYPE_TAG, &SceneBytes::loadPayload);
        m_resources.registerLoader<Mesh>(MESH_KIND, MESH_TYPE_TAG, &Mesh::loadPayload);
        m_resources.registerLoader<Texture>(TEXTURE_KIND, TEXTURE_TYPE_TAG, &Texture::loadPayload);
        m_resources.registerLoader<Material>(MATERIAL_KIND, MATERIAL_TYPE_TAG, &Material::loadPayload);
        m_resources.registerLoader<Shader>(SHADER_KIND, SHADER_TYPE_TAG, &Shader::loadPayload);
        m_resources.registerLoader<RendererSettings>(RENDERER_SETTINGS_KIND, RENDERER_SETTINGS_TYPE_TAG, &RendererSettings::loadPayload);
        m_resources.markUploaded<Mesh>();
        m_resources.markUploaded<Texture>();
        m_resources.markUploaded<Material>();
        m_resources.markUploaded<Shader>();
        m_resources.markUploaded<RendererSettings>();
    }

    bool EditorApp::simulationTicks() const {
        return false;
    }

    std::error_code EditorApp::simulationStartupLoad(Scene& scene) {
        m_resources.setSource(m_source);
        const ResourceId lastOpened = m_rememberedScenes.getLastOpened();
        const ResourceId startupScene = m_project.getExportStartupScene(Role::Client);
        const bool named = startupScene.valid();
        const bool held = named && m_source.find(startupScene) != AssetAvailability::Unknown;
        // A scene moved under the server side since then is indexed but does not open here.
        const bool reopens = lastOpened.valid() && m_source.find(lastOpened) == AssetAvailability::Present;
        if (reopens || held) {
            const ResourceId id = reopens ? lastOpened : startupScene;
            const std::string_view kind = reopens ? "last opened" : "startup";
            const std::error_code loadError = OpenSceneCommand{m_session, m_resources, m_sceneHandle, m_assets, id}.open(scene);
            if (loadError) {
                TE_LOGGER_ERROR("The {0} scene {1:#018x} does not load, so the editor opens on an empty scene: {2}", kind, id.value(), loadError.message());
            } else {
                TE_LOGGER_INFO("Opened the {0} scene {1:#018x} with {2} root entities", kind, id.value(), scene.getRoots().size());
            }
        } else {
            if (named) {
                TE_LOGGER_ERROR("{0} names the startup scene {1:#018x}, but no asset file holds it, so the editor starts a new one", PROJECT_MANIFEST_PATH, startupScene.value());
            }
            createStartupScene(scene);
        }

        const ResourceId rendererSettings = m_project.getSystemSettings(RENDERER_SETTINGS_SYSTEM);
        if (!rendererSettings.valid()) {
            TE_LOGGER_ERROR("{0} names no renderer settings", PROJECT_MANIFEST_PATH);
        } else {
            const std::error_code settingsError = loadRendererSettings(rendererSettings);
            if (settingsError) {
                TE_LOGGER_ERROR("The renderer settings {0:#018x} that {1} names do not load: {2}", rendererSettings.value(), PROJECT_MANIFEST_PATH, settingsError.message());
            }
        }

        // Stopped, the editor gets no batch until the first edit, so without this the panels start empty.
        publishEdits(scene);
        return {};
    }

    void EditorApp::mainThreadUpdate() {
        ClientApp::mainThreadUpdate();
        pollRuntime();
        // Before the loop's next shouldClose() check, which would stop the app without asking.
        if (shouldClose()) {
            handleCloseRequest();
        }
        buildImGuiFrame();
    }

    void EditorApp::publishEdits(const Scene& scene) {
        EditorSnapshot snapshot;
        m_session.buildSnapshot(scene, m_registry, snapshot);
        snapshot.assets = m_assets.getRecords();
        snapshot.listing = m_assets.getListing();
        m_assets.collectSideFolders(snapshot.sideFolders);
        snapshot.listingRevision = m_assets.getListingRevision();
        snapshot.startupScene = m_project.getExportStartupScene(Role::Client);
        const RendererSettings* rendererSettings = m_resources.resolve(m_rendererSettingsHandle);
        snapshot.hasRendererSettings = rendererSettings != nullptr;
        if (rendererSettings != nullptr) {
            snapshot.rendererTonemap = rendererSettings->tonemap;
            snapshot.rendererAntiAliasing = rendererSettings->antiAliasing;
        }
        m_snapshotSlot.publish(std::move(snapshot));
        wakeMainThread();
    }

    void EditorApp::describeFrameExtraction(FrameExtractionOptions& out) const {
        out.extractsCameraPaths = true;
        out.preview = m_session.getCameraPathPreview();
    }

    bool EditorApp::takeSnapshot(EditorSnapshot& out) {
        return m_snapshotSlot.take(out);
    }

    EditSession& EditorApp::getSession() {
        return m_session;
    }

    std::unique_ptr<Command> EditorApp::makeExportCommand(std::function<void(bool exported)> onFinished) {
        return std::make_unique<ExportCommand>(m_session, m_project, m_assets, m_files, m_registry, m_resources, m_runtimePath, m_exportFolder, std::move(onFinished));
    }

    std::unique_ptr<Command> EditorApp::makeRunCommand() {
        return makeExportCommand([this](const bool exported) {
            m_runExport.store(exported ? RunExport::Succeeded : RunExport::Failed);
            wakeMainThread();
        });
    }

    void EditorApp::waitForImports() {
        m_tasks.waitForAll();
    }

    bool EditorApp::canRun() const {
        return !m_runPending && !m_runtime.isRunning();
    }

    void EditorApp::runProject() {
        // Set before the submit, because the simulation thread can finish the export before submitCommand returns.
        m_runPending = true;
        const std::error_code submitError = submitCommand(makeRunCommand());
        if (submitError) {
            m_runPending = false;
            TE_LOGGER_WARN("The simulation refused the export Run starts with: {0}", submitError.message());
        }
    }

    void EditorApp::requestOpenScene(const ResourceId scene, std::string path) {
        if (m_snapshot.openScene.id == scene) {
            return;
        }
        if (m_snapshot.hasUnsavedEdits()) {
            m_closePrompt.openBeforeOpening(scene, std::move(path));
        } else {
            m_commands.openScene(scene);
        }
    }

    void EditorApp::shutdown() {
        m_tasks.cancelAll();
        // Before the console stops, so a job's last log lines still reach it.
        waitForImports();
        // Before stopImGui(): the client holds its wake lock while GLFW may log an error, and a
        // console write from another thread takes that lock to wake main.
        const std::error_code consoleError = m_console.stop();
        if (consoleError) {
            TE_LOGGER_WARN("Failed to remove the console's log sink: {0}", consoleError.message());
        }
        stopImGui();
        ClientApp::shutdown();
    }

    const AssetIndex& EditorApp::getAssetIndex() const {
        return m_assets;
    }

    void EditorApp::createImGuiContext() {
        ImGui::CreateContext();
        m_panels.registerSettings();
        applyEditorTheme();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.IniFilename = nullptr;
        // Otherwise a gizmo drag on a floating scene view also drags the window, because the view's image is not an item
        // that claims the click.
        io.ConfigWindowsMoveFromTitleBarOnly = true;
        io.Fonts->AddFontDefaultVector();
    }

    void EditorApp::initImGuiPlatform() {
        if (getRenderBackend() == RenderBackend::Null) {
            // On Windows ImGui's GLFW backend subclasses the Win32 window, and a window on GLFW's null platform has none.
            ImGui::GetIO().BackendPlatformName = "techengine_null";
            return;
        }
        const bool initialized = ImGui_ImplGlfw_InitForOpenGL(nativeWindow(), true);
        TE_CHECK(initialized, "Failed to init ImGui_ImplGlfw");
        const float scale = ImGui_ImplGlfw_GetContentScaleForWindow(nativeWindow());
        ImGuiStyle& style = ImGui::GetStyle();
        style.ScaleAllSizes(scale);
        style.FontScaleDpi = scale;
    }

    void EditorApp::newImGuiPlatformFrame() {
        if (getRenderBackend() == RenderBackend::Gl) {
            ImGui_ImplGlfw_NewFrame();
            return;
        }
        ImGuiIO& io = ImGui::GetIO();
        int width = 0;
        int height = 0;
        glfwGetWindowSize(nativeWindow(), &width, &height);
        io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        io.DisplayFramebufferScale = ImVec2(1.0F, 1.0F);
        double now = glfwGetTime();
        // ImGui asserts on a frame time of zero, which two frames inside the timer's resolution would give.
        if (now <= m_imguiTime) {
            now = m_imguiTime + 0.00001;
        }
        io.DeltaTime = m_imguiTime > 0.0 ? static_cast<float>(now - m_imguiTime) : 1.0F / 60.0F;
        m_imguiTime = now;
    }

    void EditorApp::loadLayout() {
        std::vector<std::byte> bytes;
        const std::error_code readError = m_files.read(LAYOUT_PATH, bytes);
        if (readError == FileError::NotFound) {
            return;
        }
        if (readError) {
            TE_LOGGER_WARN("Failed to read {0}, so the editor opens on the default layout: {1}", LAYOUT_PATH, readError.message());
            return;
        }
        // LoadIniSettingsFromMemory reads a size of 0 as "up to the terminating zero", and an empty file has no data pointer.
        if (!bytes.empty()) {
            ImGui::LoadIniSettingsFromMemory(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }
    }

    void EditorApp::saveLayout() {
        ImGui::GetIO().WantSaveIniSettings = false;
        std::size_t size = 0;
        const char* text = ImGui::SaveIniSettingsToMemory(&size);

        const std::error_code folderError = createSettingsFolder();
        if (folderError) {
            TE_LOGGER_WARN("Failed to create {0}, so the layout is not saved: {1}", SETTINGS_FOLDER, folderError.message());
            return;
        }
        const std::span bytes{reinterpret_cast<const std::byte*>(text), size};
        const std::error_code writeError = m_files.write(LAYOUT_PATH, bytes);
        if (writeError) {
            TE_LOGGER_WARN("Failed to save the layout to {0}: {1}", LAYOUT_PATH, writeError.message());
        }
    }

    void EditorApp::loadRememberedScenes() {
        const std::error_code loadError = m_rememberedScenes.load(m_files, REMEMBERED_SCENES_PATH);
        if (loadError) {
            TE_LOGGER_WARN("Failed to read {0}, so the editor forgets the last opened scene and each scene's camera: {1}", REMEMBERED_SCENES_PATH, loadError.message());
        }
    }

    void EditorApp::saveRememberedScenes() {
        m_rememberedScenes.dropMissingCameras(m_snapshot.assets);
        const std::error_code folderError = createSettingsFolder();
        if (folderError) {
            TE_LOGGER_WARN("Failed to create {0}, so the open scene is not remembered: {1}", SETTINGS_FOLDER, folderError.message());
            return;
        }
        const std::error_code saveError = m_rememberedScenes.save(m_files, REMEMBERED_SCENES_PATH);
        if (saveError) {
            TE_LOGGER_WARN("Failed to save the open scene to {0}: {1}", REMEMBERED_SCENES_PATH, saveError.message());
        }
    }

    std::error_code EditorApp::createSettingsFolder() {
        const std::error_code folderError = m_files.createDirectory(SETTINGS_FOLDER);
        if (folderError == FileError::AlreadyExists) {
            return {};
        }
        return folderError;
    }

    void EditorApp::switchScene() {
        rememberSceneCamera();
        m_sceneRevision = m_snapshot.sceneRevision;
        m_shownScene = m_snapshot.openScene.id;
        m_panels.resetForScene();

        // Set even with no stored pose, because it also ends an ease the old scene started.
        FlyCamera& camera = m_panels.getSceneCamera();
        FlyCameraPose pose = camera.getPose();
        m_rememberedScenes.findCamera(m_shownScene, pose);
        camera.setPose(pose);

        // A failed open shows no scene, and the next launch must not lose the one before it.
        if (m_shownScene.valid()) {
            m_rememberedScenes.setLastOpened(m_shownScene);
        }
        saveRememberedScenes();
    }

    void EditorApp::rememberSceneCamera() {
        if (m_shownScene.valid()) {
            m_rememberedScenes.setCamera(m_shownScene, m_panels.getSceneCamera().getPose());
        }
    }

    void EditorApp::handleCloseRequest() {
        if (m_snapshot.hasUnsavedEdits()) {
            cancelClose();
            m_closePrompt.open();
        }
    }

    void EditorApp::buildImGuiFrame() {
        if (stopRequested()) {
            return;
        }

        std::vector<StoredLogRecord> consoleRecords;
        const std::size_t droppedRecords = m_console.drain(consoleRecords);
        m_consoleHistory.add(std::move(consoleRecords), droppedRecords);
        takeSnapshot(m_snapshot);
        updateTitle();

        m_imguiBridge.beginFrame();
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        const bool hadInput = !context.InputEventsQueue.empty();

        newImGuiPlatformFrame();
        ImGui::NewFrame();

        m_taskList.update(ImGui::GetTime());
        ImGuizmo::BeginFrame();

        RenderTiming timing;
        renderTiming(timing);

        if (m_snapshot.sceneRevision != m_sceneRevision) {
            switchScene();
        }
        m_panels.draw(m_snapshot, timing, canRun(), m_viewRequests);

        setCursorLocked(m_panels.wantsCursorLocked());
        setViews(m_viewRequests);
        drawClosePrompt();

        ImGui::Render();
        m_imguiBridge.publish(*ImGui::GetDrawData());

        if (ImGui::GetIO().WantSaveIniSettings) {
            saveLayout();
        }

        const bool inputLeft = !context.InputEventsQueue.empty();
        const bool holdingItem = ImGui::IsAnyItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (hadInput || inputLeft || holdingItem || m_panels.isSceneCameraMoving() || m_panels.isCameraPathPlaying()) {
            requestMainFrame();
        }

        double statsRefresh = 0.0;
        const bool showingStats = m_panels.getRenderStatsRefresh(statsRefresh);
        if (showingStats) {
            requestMainFrame(statsRefresh);
        }

        double taskChange = 0.0;
        const bool tasksChange = m_taskList.getNextChange(ImGui::GetTime(), taskChange);
        if (tasksChange) {
            requestMainFrame(taskChange);
        }
    }

    void EditorApp::setCursorLocked(const bool locked) {
        if (locked == m_cursorLocked) {
            return;
        }
        m_cursorLocked = locked;
        GLFWwindow* window = nativeWindow();
        if (locked && glfwRawMouseMotionSupported()) {
            glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
        }
        glfwSetInputMode(window, GLFW_CURSOR, locked ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
        // Locked, ImGui's mouse position follows GLFW's unbounded virtual cursor, so it would hover whatever panel that
        // position crosses.
        ImGuiIO& io = ImGui::GetIO();
        if (locked) {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        } else {
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        }
    }

    void EditorApp::updateTitle() {
        std::string title(EDITOR_TITLE);
        title += " - ";
        if (m_snapshot.openScene.path.empty()) {
            title += "Untitled";
        } else {
            title += AssetPaths::nameOf(m_snapshot.openScene.path);
        }
        if (m_snapshot.hasUnsavedEdits()) {
            title += "*";
        }
        setTitle(std::move(title));
    }

    void EditorApp::drawClosePrompt() {
        handleCloseChoice(m_closePrompt.draw());
    }

    void EditorApp::handleCloseChoice(const CloseChoice choice) {
        ResourceId openTarget;
        const bool opening = m_closePrompt.getOpenTarget(openTarget);
        switch (choice) {
            case CloseChoice::Save:
                if (opening) {
                    m_commands.saveAndOpen(openTarget);
                } else {
                    m_commands.saveAndClose();
                }
                break;
            case CloseChoice::Discard:
                if (opening) {
                    m_commands.openScene(openTarget);
                } else {
                    requestStop();
                }
                break;
            case CloseChoice::Cancel:
            case CloseChoice::None:
                break;
        }
    }

    void EditorApp::exportProject() {
        const std::error_code submitError = submitCommand(makeExportCommand({}));
        if (submitError) {
            TE_LOGGER_WARN("The simulation refused the export: {0}", submitError.message());
        }
    }

    void EditorApp::startRuntime() {
        const std::error_code startError = m_runtime.start(m_exportedRuntimePath, m_exportedRuntimePath.parent_path());
        if (startError) {
            TE_LOGGER_ERROR("Failed to start the runtime at {0}: {1}", m_exportedRuntimePath.string(), startError.message());
            return;
        }
        TE_LOGGER_INFO("Started the runtime at {0}", m_exportedRuntimePath.string());
    }

    void EditorApp::pollRuntime() {
        const RunExport runExport = m_runExport.exchange(RunExport::None);
        if (runExport != RunExport::None) {
            m_runPending = false;
            if (runExport == RunExport::Succeeded) {
                startRuntime();
            } else {
                TE_LOGGER_ERROR("Run did not start the runtime, because its export failed");
            }
        }

        // An idle editor waits for its next event, so an exit while nothing happens is logged on the next one.
        int exitCode = 0;
        const bool exited = m_runtime.pollExit(exitCode);
        if (exited) {
            TE_LOGGER_INFO("The runtime exited with code {0}", exitCode);
        }
    }

    void EditorApp::stopImGui() {
        const bool hasContext = ImGui::GetCurrentContext() != nullptr;
        if (hasContext && ImGui::GetIO().BackendPlatformUserData != nullptr) {
            ImGui_ImplGlfw_Shutdown();
        }
        stopClient();
        if (hasContext) {
            // ImGui raises WantSaveIniSettings only seconds after a change, so a panel moved just before closing is still unsaved.
            saveLayout();
            // With no scene shown yet the snapshot lists no assets, so a save would drop every camera.
            if (m_sceneRevision != 0) {
                rememberSceneCamera();
                saveRememberedScenes();
            }
            ImGui::DestroyContext();
        }
    }

    void EditorApp::createStartupScene(Scene& scene) {
        const std::vector<AssetRecord>& records = m_assets.getRecords();
        const auto existing = std::ranges::find(records, STARTUP_SCENE_PATH, &AssetRecord::path);
        ResourceId id;
        if (existing != records.end()) {
            TE_LOGGER_WARN("{0} names no startup scene, so the existing {1} becomes it", PROJECT_MANIFEST_PATH, STARTUP_SCENE_PATH);
            id = existing->id;
        } else {
            const std::error_code pathError = checkNewAssetPath(STARTUP_SCENE_PATH);
            if (pathError) {
                TE_LOGGER_ERROR("{0} exists but is not an indexed asset, so it is not overwritten and the editor opens on an empty scene: {1}", STARTUP_SCENE_PATH, pathError.message());
                return;
            }
            id = createAsset(STARTUP_SCENE_PATH, SCENE_TYPE_TAG, Side::Common, [this](const ResourceId newId, std::vector<std::byte>& bytes) {
                CreateSceneCommand::writeNewScene(m_registry, newId, bytes);
            });
        }

        const std::error_code loadError = OpenSceneCommand{m_session, m_resources, m_sceneHandle, m_assets, id}.open(scene);
        if (loadError) {
            TE_LOGGER_ERROR("The startup scene {0:#018x} does not load, so the editor opens on an empty scene: {1}", id.value(), loadError.message());
        }

        m_project.setExportStartupScene(Role::Client, id);
        const std::error_code saveError = m_project.save(m_files, PROJECT_MANIFEST_PATH);
        TE_CHECK(!saveError, "Failed to save {0}: {1}", PROJECT_MANIFEST_PATH, saveError.message());
    }

    ResourceId EditorApp::createAsset(const std::string_view path, const StringId typeTag, const Side side, const std::function<void(ResourceId, std::vector<std::byte>&)>& write) {
        const std::error_code pathError = checkNewAssetPath(path);
        TE_CHECK(!pathError, "{0} exists but is not an indexed asset, so it is not overwritten", path);

        const ResourceId id = m_assets.generateId();
        std::vector<std::byte> bytes;
        write(id, bytes);
        const std::error_code writeError = m_files.write(path, bytes);
        TE_CHECK(!writeError, "Failed to write {0}: {1}", path, writeError.message());

        const std::error_code rebuildError = m_assets.rebuild(m_files);
        TE_CHECK(!rebuildError, "Failed to list the assets again after writing {0}: {1}", path, rebuildError.message());
        AssetRecord record;
        const bool indexed = m_assets.find(id, record);
        TE_CHECK(indexed && record.typeTag == typeTag && record.side == side, "{0} was written but the index does not hold it as written", path);
        return id;
    }

    std::error_code EditorApp::checkNewAssetPath(const std::string_view path) const {
        FileStatus status;
        const std::error_code statusError = m_files.status(path, status);
        if (statusError == FileError::NotFound) {
            return {};
        }
        if (statusError) {
            return statusError;
        }
        return FileError::AlreadyExists;
    }
}
