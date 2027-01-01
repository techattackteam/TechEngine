#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/resources/PackReader.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <EditorApp.hpp>
#include <assets/import/ModelTestFiles.hpp>
#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/assets/CreateSceneCommand.hpp>
#include <edit/camera/FlyCamera.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/project/OpenSceneCommand.hpp>
#include <edit/project/SaveSceneCommand.hpp>
#include <edit/scene/PlaceModelCommand.hpp>
#include <edit/session/RememberedScenes.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <project/Project.hpp>
#include <ui/ClosePrompt.hpp>
#include <ui/ImGuiTestContext.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using TechEngineTests::AppTestAccess;
using TechEngineTests::ScratchDirectory;

namespace {
    // Each editor gets its own engine root: the startup import writes shader assets into it.
    std::filesystem::path makeEngineRoot(const std::filesystem::path& projectRoot) {
        const std::filesystem::path engineRoot = projectRoot / "engine";
        std::filesystem::create_directories(engineRoot / "assets" / "common");
        std::filesystem::create_directories(engineRoot / "assets" / "client");
        return engineRoot;
    }

    class EditorProbe : public TechEngine::EditorApp {
    public:
        EditorProbe(const std::filesystem::path& projectRoot, const std::filesystem::path& exportFolder, const TechEngine::RenderBackend backend = TechEngine::RenderBackend::Null)
            : EditorApp(projectRoot, makeEngineRoot(projectRoot), exportFolder, exportFolder / "runtime", backend) {
        }

        using TechEngine::EditorApp::canRun;
        using TechEngine::EditorApp::describeFrameExtraction;
        using TechEngine::EditorApp::handleCloseChoice;
        using TechEngine::EditorApp::handleCloseRequest;
        using TechEngine::EditorApp::mainThreadUpdate;
        using TechEngine::EditorApp::pollRuntime;
        using TechEngine::EditorApp::publishEdits;
        using TechEngine::EditorApp::requestOpenScene;
        using TechEngine::EditorApp::runProject;
        using TechEngine::EditorApp::shouldClose;
        using TechEngine::EditorApp::shutdown;
        using TechEngine::EditorApp::simulationTicks;
        using TechEngine::EditorApp::stopRequested;
        using TechEngine::EditorApp::takeSnapshot;
        using TechEngine::EditorApp::waitForImports;
        using TechEngine::EditorApp::wakeMainThread;

        void advanceFrame(double deltaTime) {
            m_simulationThread.advance(deltaTime, [this](const TechEngine::SimulationContext& frame) {
                executeSimulationTick(frame);
            });
            publishFrame(AppTestAccess::scene(*this), m_simulationThread.simulationContext());
        }

        double ticksPerSecond() const {
            return m_simulationThread.timing().ticksPerSecond;
        }

        TechEngine::Role loopRole() const {
            return m_simulationThread.simulationContext().role;
        }

        void prepare() {
            init();
            finalizeSimulation();
        }

        void bootstrapSimulation() {
            finalizeSimulation();
        }

        bool registers(const TechEngine::ComponentTypeId type) const {
            return m_registry.find(type) != nullptr;
        }

        void writeNewScene(const TechEngine::ResourceId id, std::vector<std::byte>& out) {
            TechEngine::CreateSceneCommand::writeNewScene(m_registry, id, out);
        }

        std::error_code startupLoad() {
            return AppTestAccess::simulationStartupLoad(*this);
        }

        void bootstrap() {
            prepare();
            const std::error_code loadError = startupLoad();
            REQUIRE(loadError == std::error_code{});
        }

        const TechEngine::Scene& scene() const {
            return AppTestAccess::scene(*this);
        }

        const TechEngine::MountTable& mounts() const {
            return m_mounts;
        }

        const TechEngine::FileAccess& files() const {
            return m_files;
        }

        const TechEngine::ResourceCache& resources() const {
            return m_resources;
        }

        TechEngine::ResourceHandle<TechEngine::SceneBytes> sceneHandle() const {
            return m_sceneHandle;
        }

        TechEngine::ResourceHandle<TechEngine::RendererSettings> rendererSettingsHandle() const {
            return m_rendererSettingsHandle;
        }

        void exportProject() {
            makeExportCommand({})->apply(AppTestAccess::scene(*this));
        }

        void submitExport() {
            TechEngine::EditorApp::exportProject();
        }

        void applyRunCommand() {
            makeRunCommand()->apply(AppTestAccess::scene(*this));
        }

        void setCameraPathPreview(const TechEngine::CameraPathPreview preview) {
            getSession().setCameraPathPreview(preview);
        }

        void markEdited() {
            getSession().recordSceneChange();
            publishEdits(AppTestAccess::scene(*this));
            wakeMainThread();
            mainThreadUpdate();
        }

        void showFrame() {
            wakeMainThread();
            mainThreadUpdate();
        }

        // What the simulation thread does with a queued open, then the frame that shows it.
        void openScene(const TechEngine::ResourceId id) {
            TechEngine::OpenSceneCommand{getSession(), m_resources, m_sceneHandle, getAssetIndex(), id}.apply(AppTestAccess::scene(*this));
            publishEdits(AppTestAccess::scene(*this));
            showFrame();
        }

        void saveScene() {
            TechEngine::AssetEditor assetEditor{getSession(), m_resources, getAssetIndex(), m_files};
            TechEngine::SaveSceneCommand command{getSession(), m_files, assetEditor, *this, TechEngine::AfterSave::KeepOpen};
            command.apply(AppTestAccess::scene(*this));
        }

        // What the simulation thread does with a queued placement and the select that follows it.
        void placeAndSelect(const std::string& path) {
            TechEngine::Scene& live = AppTestAccess::scene(*this);
            const std::vector<TechEngine::Entity> before = live.getRoots();
            TechEngine::PlaceModelCommand{getSession(), m_files, m_resources, m_sceneHandle, getAssetIndex(), path, TechEngine::Entity{}}.apply(live);
            for (const TechEngine::Entity root: live.getRoots()) {
                if (std::ranges::find(before, root) == before.end()) {
                    getSession().setSelection({root}, root, 1);
                }
            }
            publishEdits(live);
        }

        void selectAsset(const TechEngine::ResourceId id) {
            getSession().setAssetSelection({id}, 1);
            publishEdits(AppTestAccess::scene(*this));
        }

        void markAssetUnsaved(const TechEngine::ResourceId id) {
            getSession().markAssetUnsaved(id);
            publishEdits(AppTestAccess::scene(*this));
            showFrame();
        }

        // What the simulation thread does last.
        void stopSimulation() {
            simulationShutdown();
            m_resources.shutdown();
        }
    };

    constexpr std::string_view DEV_MANIFEST = "name = \"Dev\"\n";
    constexpr std::string_view DEV_MANIFEST_WITH_SETTINGS = "name = \"Dev\"\n\n[settings]\nrenderer = \"0x5e77114650000001\"\n";
    constexpr TechEngine::ResourceId DEV_RENDERER_SETTINGS_ID{0x5e77114650000001};
    constexpr std::string_view DEV_RENDERER_SETTINGS_FILE = "assets/client/Renderer.terenderer";
    constexpr std::string_view STARTUP_SCENE_FILE = "assets/common/Startup.tescene";
    constexpr std::string_view STARTUP_SCENE_PATH = "project://assets/common/Startup.tescene";
    constexpr std::string_view MANIFEST_PATH = "project://project.toml";
    constexpr TechEngine::ResourceId OTHER_SCENE_ID{0x0BE5CE7E000000AA};
    constexpr std::string_view OTHER_SCENE_PATH = "project://assets/common/Other.tescene";
    constexpr std::string_view TRIANGLE_MESH_FILE = "assets/client/Triangle.temesh";
    constexpr std::string_view TRIANGLE_MESH_PATH = "project://assets/client/Triangle.temesh";
    constexpr std::string_view SPONZA_SOURCE_FILE = "assets/client/glTF/Sponza.gltf";
    constexpr std::string_view LARGE_SOURCE_FILE = "assets/client/Large.gltf";
    constexpr std::size_t LARGE_SOURCE_MESH_COUNT = 3000;
    constexpr std::string_view PANEL_LAYOUT_FILE = "editorSettings/layout.ini";
    constexpr std::string_view PANEL_LAYOUT_PATH = "project://editorSettings/layout.ini";
    constexpr std::string_view REMEMBERED_SCENES_FILE = "editorSettings/scenes.toml";
    constexpr std::string_view REMEMBERED_SCENES_PATH = "project://editorSettings/scenes.toml";
    constexpr TechEngine::ResourceId MAIN_SCENE_ID{0x0BE5CE7E00000001};
    constexpr TechEngine::ResourceId BROKEN_SCENE_ID{0x0BE5CE7E00000002};
    constexpr TechEngine::ResourceId MISSING_SCENE_ID{0x0BE5CE7E00000003};
    constexpr std::string_view SAVED_HIERARCHY = "[Window][Hierarchy]\nPos=10,20\nSize=300,400\nCollapsed=0\n";
    constexpr std::string_view MOVED_INSPECTOR = "[Window][Inspector]\nPos=30,40\nSize=200,300\nCollapsed=0\n";

    void writeProjectLayout(const ScratchDirectory& scratch) {
        scratch.writeFile("project.toml", DEV_MANIFEST);
        scratch.makeDirectory("assets/common");
        scratch.makeDirectory("assets/client");
        scratch.makeDirectory("assets/server");
    }

    void writeRendererSettings(const ScratchDirectory& scratch, const TechEngine::Tonemap tonemap = TechEngine::Tonemap::PbrNeutral, const TechEngine::AntiAliasing antiAliasing = TechEngine::AntiAliasing::Msaa4x) {
        scratch.writeFile("project.toml", DEV_MANIFEST_WITH_SETTINGS);
        TechEngine::RendererSettings settings;
        settings.id = DEV_RENDERER_SETTINGS_ID;
        settings.tonemap = tonemap;
        settings.antiAliasing = antiAliasing;
        std::vector<std::byte> bytes;
        settings.write(bytes);
        TechEngineTests::writeBytes(scratch, DEV_RENDERER_SETTINGS_FILE, bytes);
    }

    TechEngine::ResourceId savedStartupScene(const ScratchDirectory& scratch) {
        TechEngine::MountTable mounts;
        mounts.mount("project", scratch.root());
        const TechEngine::FileAccess files{mounts};
        TechEngine::Project project;
        REQUIRE(project.load(files, MANIFEST_PATH) == std::error_code{});
        CHECK(project.name() == "Dev");
        return project.getExportStartupScene(TechEngine::Role::Client);
    }

    std::string readPanelLayout(const ScratchDirectory& scratch) {
        TechEngine::MountTable mounts;
        mounts.mount("project", scratch.root());
        const TechEngine::FileAccess files{mounts};
        std::vector<std::byte> bytes;
        REQUIRE(files.read(PANEL_LAYOUT_PATH, bytes) == std::error_code{});
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    bool contains(const std::string_view text, const std::string_view part) {
        return text.find(part) != std::string_view::npos;
    }

    bool findRootNamed(const TechEngine::Scene& scene, const std::string_view name, TechEngine::Entity& out) {
        for (const TechEngine::Entity root: scene.getRoots()) {
            if (scene.getComponent<TechEngine::Name>(root).value == name) {
                out = root;
                return true;
            }
        }
        return false;
    }

    void checkNewScene(const TechEngine::Scene& scene) {
        const std::vector<TechEngine::Entity> roots = scene.getRoots();
        REQUIRE(roots.size() == 2);
        for (const TechEngine::Entity root: roots) {
            CHECK(scene.getChildren(root).empty());
            CHECK_FALSE(scene.hasComponent<TechEngine::MeshRenderer>(root));
        }
        TechEngine::Entity camera;
        REQUIRE(findRootNamed(scene, "Main Camera", camera));
        REQUIRE(scene.hasComponent<TechEngine::Camera>(camera));
        CHECK(scene.getComponent<TechEngine::Camera>(camera).main);
        TechEngine::Entity sun;
        REQUIRE(findRootNamed(scene, "Sun", sun));
        REQUIRE(scene.hasComponent<TechEngine::DirectionalLight>(sun));
        CHECK(scene.getComponent<TechEngine::DirectionalLight>(sun).sun);
    }

    void registerNewSceneComponents(TechEngine::ComponentRegistry& registry) {
        registry.registerComponent<TechEngine::Hierarchy>();
        registry.registerComponent<TechEngine::Transform>();
        registry.registerComponent<TechEngine::Name>();
        registry.registerComponent<TechEngine::MeshRenderer>();
        registry.registerComponent<TechEngine::Camera, &TechEngine::Camera::main>();
        registry.registerComponent<TechEngine::DirectionalLight, &TechEngine::DirectionalLight::sun>();
    }

    bool hasRootNamed(const TechEngine::Scene& scene, const std::string_view name) {
        return std::ranges::any_of(scene.getRoots(), [&scene, name](const TechEngine::Entity root) {
            return scene.getComponent<TechEngine::Name>(root).value == name;
        });
    }

    std::ptrdiff_t fileCount(const std::filesystem::path& directory) {
        return std::distance(std::filesystem::directory_iterator{directory}, std::filesystem::directory_iterator{});
    }

    void writeSceneFile(const ScratchDirectory& scratch, const std::string_view file, const TechEngine::ResourceId id) {
        TechEngine::ComponentRegistry registry;
        registerNewSceneComponents(registry);
        std::vector<std::byte> bytes;
        TechEngine::CreateSceneCommand::writeNewScene(registry, id, bytes);
        TechEngineTests::writeBytes(scratch, file, bytes);
    }

    // Main.tescene is the startup scene. Other.tescene loads too, and Broken.tescene is indexed but does not.
    void writeProjectWithScenes(const ScratchDirectory& scratch) {
        writeProjectLayout(scratch);
        scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x0be5ce7e00000001\"\n");
        writeSceneFile(scratch, "assets/common/Main.tescene", MAIN_SCENE_ID);
        writeSceneFile(scratch, "assets/common/Other.tescene", OTHER_SCENE_ID);
        TechEngineTests::writeBytes(scratch, "assets/common/Broken.tescene", TechEngineTests::assetBytes(TechEngine::SCENE_KIND, BROKEN_SCENE_ID, "not a scene"));
    }

    void writeRememberedScenes(const ScratchDirectory& scratch, const TechEngine::RememberedScenes& scenes) {
        scratch.makeDirectory("editorSettings");
        TechEngine::MountTable mounts;
        mounts.mount("project", scratch.root());
        TechEngine::FileAccess files{mounts};
        REQUIRE(scenes.save(files, REMEMBERED_SCENES_PATH) == std::error_code{});
    }

    TechEngine::RememberedScenes readRememberedScenes(const ScratchDirectory& scratch) {
        REQUIRE(std::filesystem::is_regular_file(scratch.root() / REMEMBERED_SCENES_FILE));
        TechEngine::MountTable mounts;
        mounts.mount("project", scratch.root());
        const TechEngine::FileAccess files{mounts};
        TechEngine::RememberedScenes scenes;
        REQUIRE(scenes.load(files, REMEMBERED_SCENES_PATH) == std::error_code{});
        return scenes;
    }

    void checkRememberedCamera(const TechEngine::RememberedScenes& scenes, const TechEngine::ResourceId scene, const TechEngine::FlyCameraPose& expected) {
        TechEngine::FlyCameraPose pose;
        REQUIRE(scenes.findCamera(scene, pose));
        CHECK(pose.position == expected.position);
        CHECK(pose.yaw == expected.yaw);
        CHECK(pose.pitch == expected.pitch);
    }

    TechEngine::ResourceId openSceneAtStartup(EditorProbe& editor) {
        TechEngine::EditorSnapshot snapshot;
        REQUIRE(editor.takeSnapshot(snapshot));
        return snapshot.openScene.id;
    }

    std::string largeGltfFile() {
        std::string sceneNodes;
        std::string nodes;
        std::string meshes;
        for (std::size_t i = 0; i < LARGE_SOURCE_MESH_COUNT; i++) {
            const std::string index = std::to_string(i);
            const std::string separator = i == 0 ? "" : ",";
            sceneNodes += separator + index;
            nodes += separator + R"({"mesh":)" + index + "}";
            meshes += separator + R"({"name":"Part)" + index + R"(","primitives":[{"attributes":{"POSITION":1},"indices":0}]})";
        }
        return TechEngineTests::gltfFile(R"("scenes":[{"nodes":[)" + sceneNodes + R"(]}],"nodes":[)" + nodes + R"(],"meshes":[)" + meshes + "]");
    }

    // Goes through the Asset Browser's own menu and dialog. The open folder must hold only the source, as its first tile.
    void createModelInBrowser(EditorProbe& editor) {
        const auto frame = [&editor] {
            editor.showFrame();
        };
        frame();
        ImGui::SetWindowFocus("Asset Browser");
        frame();
        frame();
        const ImGuiWindow* files = TechEngineTests::findChildWindow("##files");
        REQUIRE(files != nullptr);
        const ImVec2 tile = files->DC.CursorStartPos;
        TechEngineTests::clickAt(ImVec2(tile.x + 20.0f, tile.y + 20.0f), ImGuiMouseButton_Right, frame);
        frame();
        REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
        const ImGuiWindow* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        REQUIRE(menu != nullptr);
        const ImVec2 createItem = menu->DC.CursorStartPos;
        TechEngineTests::clickAt(ImVec2(createItem.x + 10.0f, createItem.y + ImGui::GetFontSize() * 0.5f), ImGuiMouseButton_Left, frame);
        frame();
        REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
        ImGuiWindow* dialog = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        REQUIRE(dialog != nullptr);
        ImGui::ActivateItemByID(dialog->GetID("Create"));
        frame();
        frame();
        REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    }

    // The editor indexes the repository's own engine assets, which these tests do not control.
    std::size_t projectRecordCount(const TechEngine::AssetIndex& index) {
        return static_cast<std::size_t>(std::ranges::count_if(index.getRecords(), [&index](const TechEngine::AssetRecord& record) {
            return !index.isEngineOwned(record.path);
        }));
    }
}

TEST_CASE("editor hosts a client", "[editor]") {
    const EditorProbe editor{std::filesystem::path{}, std::filesystem::path{}};

    REQUIRE(editor.loopRole() == TechEngine::Role::Client);
}

TEST_CASE("the editor says its simulation does not tick", "[editor]") {
    const EditorProbe editor{std::filesystem::path{}, std::filesystem::path{}};

    CHECK_FALSE(editor.simulationTicks());
}

TEST_CASE("the editor registers MeshRenderer and Camera", "[editor]") {
    EditorProbe editor{std::filesystem::path{}, std::filesystem::path{}};
    editor.bootstrapSimulation();

    CHECK(editor.registers(TechEngine::componentTypeId<TechEngine::MeshRenderer>()));
    CHECK(editor.registers(TechEngine::componentTypeId<TechEngine::Camera>()));
}

TEST_CASE("the editor registers the three light components", "[editor]") {
    EditorProbe editor{std::filesystem::path{}, std::filesystem::path{}};
    editor.bootstrapSimulation();

    CHECK(editor.registers(TechEngine::componentTypeId<TechEngine::DirectionalLight>()));
    CHECK(editor.registers(TechEngine::componentTypeId<TechEngine::PointLight>()));
    CHECK(editor.registers(TechEngine::componentTypeId<TechEngine::SpotLight>()));
}

TEST_CASE("init mounts the project set", "[editor][os]") {
    ScratchDirectory scratch{"editorBootstrap"};
    writeProjectLayout(scratch);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    CHECK(editor.mounts().hasAlias("project"));
    CHECK(editor.mounts().hasAlias("engine"));
    CHECK(editor.mounts().hasAlias("assets"));
    CHECK_FALSE(editor.mounts().hasAlias("shaders"));
    CHECK(editor.mounts().mountCount() == 4);
}

TEST_CASE("init indexes the project's assets", "[editor][os]") {
    ScratchDirectory scratch{"editorIndexesAssets"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0123456789abcdef};
    TechEngineTests::writeBytes(scratch, "assets/common/level.tescene", TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "scene"));

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    TechEngine::AssetRecord record;
    REQUIRE(editor.getAssetIndex().find(sceneId, record));
    CHECK(record.side == TechEngine::Side::Common);
    CHECK(record.path == "project://assets/common/level.tescene");
}

static void writeEngineForwardSources(const ScratchDirectory& scratch) {
    scratch.writeFile("engine/assets/client/shaders/ForwardCommon.glsl", "// common\n");
    scratch.writeFile("engine/assets/client/shaders/Forward.vert.glsl", "#include \"ForwardCommon.glsl\"\nvoid main() {\n}\n");
    scratch.writeFile("engine/assets/client/shaders/Forward.frag.glsl", "#include \"ForwardCommon.glsl\"\nvoid main() {\n}\n");
}

TEST_CASE("init imports an engine stage pair that has no shader asset as one indexed shader, and nothing for an include", "[editor][shader][engine][os]") {
    ScratchDirectory scratch{"editorEngineShaders"};
    writeProjectLayout(scratch);
    writeEngineForwardSources(scratch);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    const TechEngine::AssetIndex& index = editor.getAssetIndex();
    const auto indexesShaderAt = [&index](const std::string_view path) {
        return std::ranges::any_of(index.getRecords(), [path](const TechEngine::AssetRecord& record) {
            return record.typeTag == TechEngine::SHADER_TYPE_TAG && record.path == path;
        });
    };
    CHECK(indexesShaderAt("engine://assets/client/shaders/Forward.teshader"));
    CHECK(std::filesystem::exists(scratch.root() / "engine" / "assets" / "client" / "shaders" / "Forward.teshader"));
    CHECK_FALSE(std::filesystem::exists(scratch.root() / "engine" / "assets" / "client" / "shaders" / "ForwardCommon.teshader"));
    CHECK(fileCount(scratch.root() / "engine" / "assets" / "client" / "shaders") == 4);
    CHECK(projectRecordCount(index) + 1 == index.getRecords().size());
}

TEST_CASE("init imports an engine compute source, and a later launch re-imports it with the same id once it changed", "[editor][shader][compute][engine][os]") {
    static constexpr std::string_view TILES_SHADER_PATH = "engine://assets/client/shaders/Tiles.teshader";
    ScratchDirectory scratch{"editorEngineComputeShader"};
    writeProjectLayout(scratch);
    scratch.writeFile("engine/assets/client/shaders/Tiles.comp.glsl", "// first\n");
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    std::vector<std::byte> firstBytes;
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        REQUIRE(first.files().read(TILES_SHADER_PATH, firstBytes) == std::error_code{});
        first.shutdown();
    }
    TechEngine::Shader before;
    REQUIRE(before.read(firstBytes) == std::error_code{});
    REQUIRE(before.stages.size() == 1);
    CHECK(before.stages[0].stage == TechEngine::ShaderStage::Compute);
    scratch.writeFile("engine/assets/client/shaders/Tiles.comp.glsl", "// second\n");

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    std::vector<std::byte> secondBytes;
    REQUIRE(second.files().read(TILES_SHADER_PATH, secondBytes) == std::error_code{});
    TechEngine::Shader after;
    REQUIRE(after.read(secondBytes) == std::error_code{});
    CHECK(after.id == before.id);
    REQUIRE(after.stages.size() == 1);
    CHECK(after.stages[0].source == "// second\n");
    TechEngine::AssetRecord record;
    REQUIRE(second.getAssetIndex().find(before.id, record));
    CHECK(record.path == TILES_SHADER_PATH);
    second.shutdown();
}

TEST_CASE("a later launch creates no engine shader and leaves the existing one as it is", "[editor][shader][engine][os]") {
    static constexpr std::string_view FORWARD_SHADER_PATH = "engine://assets/client/shaders/Forward.teshader";
    ScratchDirectory scratch{"editorEngineShadersRelaunch"};
    writeProjectLayout(scratch);
    writeEngineForwardSources(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    const std::filesystem::path shaderFolder = scratch.root() / "engine" / "assets" / "client" / "shaders";

    std::vector<std::byte> forwardBefore;
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        REQUIRE(first.files().read(FORWARD_SHADER_PATH, forwardBefore) == std::error_code{});
        first.shutdown();
    }
    REQUIRE(fileCount(shaderFolder) == 4);

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    std::vector<std::byte> forwardAfter;
    REQUIRE(second.files().read(FORWARD_SHADER_PATH, forwardAfter) == std::error_code{});
    CHECK(forwardAfter == forwardBefore);
    CHECK(fileCount(shaderFolder) == 4);
    second.shutdown();
}

TEST_CASE("a later launch re-imports an engine shader whose sources changed since its asset was written, and keeps its id", "[editor][shader][engine][os]") {
    static constexpr std::string_view FORWARD_SHADER_PATH = "engine://assets/client/shaders/Forward.teshader";
    ScratchDirectory scratch{"editorEngineShadersStale"};
    writeProjectLayout(scratch);
    writeEngineForwardSources(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    const std::filesystem::path shaderFolder = scratch.root() / "engine" / "assets" / "client" / "shaders";

    std::vector<std::byte> forwardBefore;
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        REQUIRE(first.files().read(FORWARD_SHADER_PATH, forwardBefore) == std::error_code{});
        first.shutdown();
    }
    scratch.writeFile("engine/assets/client/shaders/Forward.frag.glsl", "#include \"ForwardCommon.glsl\"\n// changed\nvoid main() {\n}\n");

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    std::vector<std::byte> forwardAfter;
    REQUIRE(second.files().read(FORWARD_SHADER_PATH, forwardAfter) == std::error_code{});
    TechEngine::Shader before;
    TechEngine::Shader after;
    REQUIRE(before.read(forwardBefore) == std::error_code{});
    REQUIRE(after.read(forwardAfter) == std::error_code{});
    CHECK(after.id == before.id);
    const bool fragmentChanged = std::ranges::any_of(after.stages, [](const TechEngine::ShaderStageSource& stage) {
        return stage.stage == TechEngine::ShaderStage::Fragment && stage.source.find("// changed") != std::string::npos;
    });
    CHECK(fragmentChanged);
    CHECK(fileCount(shaderFolder) == 4);
    second.shutdown();
}

TEST_CASE("the startup load replaces a named startup scene that no asset file holds with a new one the editor can save", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorStartupSceneMissing"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId missingId{0x00000000000000aa};
    scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x00000000000000aa\"\n");
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    EditorProbe editor{scratch.root(), exportFolder};
    editor.bootstrap();

    const TechEngine::ResourceId createdId = savedStartupScene(scratch);
    CHECK(createdId.valid());
    CHECK(createdId != missingId);
    CHECK(std::filesystem::is_regular_file(scratch.root() / STARTUP_SCENE_FILE));
    TechEngine::AssetRecord record;
    REQUIRE(editor.getAssetIndex().find(createdId, record));
    CHECK(record.path == STARTUP_SCENE_PATH);
    checkNewScene(editor.scene());
    CHECK(editor.sceneHandle().valid());
    CHECK_FALSE(std::filesystem::exists(exportFolder / "Dev"));
    CHECK_FALSE(editor.shouldClose());

    std::vector<std::byte> before;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, before) == std::error_code{});
    TechEngine::Scene& scene = AppTestAccess::scene(editor);
    const TechEngine::Entity added = scene.createEntity();
    REQUIRE(added.valid());
    scene.getComponent<TechEngine::Name>(added).value = "Added";

    editor.saveScene();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after != before);
    CHECK(savedStartupScene(scratch) == createdId);
    editor.shutdown();
}

TEST_CASE("the startup load creates a startup scene when the project names none", "[editor][window][os]") {
    ScratchDirectory scratch{"editorCreatesStartupScene"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    EditorProbe editor{scratch.root(), exportFolder};
    editor.bootstrap();

    SECTION("it saves the scene's id as the client startup scene") {
        const TechEngine::ResourceId id = savedStartupScene(scratch);
        CHECK(id.valid());
    }

    SECTION("it writes Main Camera and Sun to assets/common through the scene writer") {
        const TechEngine::ResourceId id = savedStartupScene(scratch);
        std::vector<std::byte> bytes;
        REQUIRE(editor.files().read(STARTUP_SCENE_PATH, bytes) == std::error_code{});

        TechEngine::ComponentRegistry registry;
        registerNewSceneComponents(registry);
        TechEngine::Scene scene(registry);
        TechEngine::SceneAsset asset;
        REQUIRE(asset.read(bytes, scene) == std::error_code{});
        CHECK(asset.id == id);

        checkNewScene(scene);
        CHECK(fileCount(scratch.root() / "assets" / "common") == 1);
    }

    SECTION("it writes no mesh") {
        CHECK_FALSE(std::filesystem::exists(scratch.root() / TRIANGLE_MESH_FILE));
        CHECK(fileCount(scratch.root() / "assets" / "client") == 1);
    }

    SECTION("it leaves the scene in the editor's live scene") {
        checkNewScene(editor.scene());
    }

    SECTION("it adds the scene to the id index") {
        const TechEngine::ResourceId id = savedStartupScene(scratch);
        TechEngine::AssetRecord record;
        REQUIRE(editor.getAssetIndex().find(id, record));
        CHECK(record.typeTag == TechEngine::SCENE_TYPE_TAG);
        CHECK(record.side == TechEngine::Side::Common);
        CHECK(record.path == STARTUP_SCENE_PATH);
        CHECK(projectRecordCount(editor.getAssetIndex()) == 2);
    }

    SECTION("the startup load exports nothing") {
        CHECK_FALSE(std::filesystem::exists(exportFolder / "Dev"));
    }

    SECTION("File, Export packs it into the export folder") {
        scratch.writeFile("export/runtime", "runtime");
        editor.exportProject();
        const TechEngine::ResourceId id = savedStartupScene(scratch);
        TechEngine::MountTable exportMounts;
        exportMounts.mount("export", exportFolder);
        const TechEngine::FileAccess exportFiles{exportMounts};
        TechEngine::PackReader common{exportFiles};
        REQUIRE(common.open("export://Dev/assets/common.tepack") == std::error_code{});

        TechEngine::PackEntry entry;
        REQUIRE(common.find(id, entry));
        std::vector<std::byte> packed;
        REQUIRE(common.read(entry, packed) == std::error_code{});
        std::vector<std::byte> onDisk;
        REQUIRE(editor.files().read(STARTUP_SCENE_PATH, onDisk) == std::error_code{});
        CHECK(packed == onDisk);
        CHECK(std::filesystem::exists(exportFolder / "Dev" / "assets" / "client.tepack"));
    }

    editor.shutdown();
}

TEST_CASE("a first launch writes the new scene's own bytes as Startup.tescene and opens it", "[editor][window][os]") {
    ScratchDirectory scratch{"editorStartupSceneIsNewScene"};
    writeProjectLayout(scratch);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    const TechEngine::ResourceId id = savedStartupScene(scratch);
    REQUIRE(id.valid());
    std::vector<std::byte> written;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, written) == std::error_code{});
    std::vector<std::byte> expected;
    editor.writeNewScene(id, expected);
    CHECK(written == expected);

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));
    CHECK(snapshot.openScene.id == id);
    CHECK(snapshot.openScene.path == STARTUP_SCENE_PATH);
    CHECK(snapshot.startupScene == id);
    checkNewScene(editor.scene());
    editor.shutdown();
}

TEST_CASE("File, Export and File, Run export nothing when the simulation refuses the command, and Run stays enabled", "[editor][window][run][os]") {
    ScratchDirectory scratch{"editorRunRefused"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    scratch.writeFile("export/runtime", "runtime");
    EditorProbe editor{scratch.root(), exportFolder};
    editor.bootstrap();
    CHECK(editor.canRun());

    editor.submitExport();
    editor.runProject();

    CHECK(editor.canRun());
    CHECK_FALSE(std::filesystem::exists(exportFolder / "Dev"));
    editor.shutdown();
}

TEST_CASE("a double-click on the open scene sends nothing, and on another scene with no unsaved edits sends the open", "[editor][window][open][os]") {
    ScratchDirectory scratch{"editorOpenScene"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.wakeMainThread();
    editor.mainThreadUpdate();
    const TechEngine::ResourceId startupScene = savedStartupScene(scratch);
    const TechEngineTests::LogCaptureGuard logs;

    editor.requestOpenScene(startupScene, std::string(STARTUP_SCENE_PATH));
    CHECK_FALSE(logs.contains("refused an edit"));

    // The simulation thread is not running, so the open the editor sends is refused and logged.
    editor.requestOpenScene(OTHER_SCENE_ID, std::string(OTHER_SCENE_PATH));
    CHECK(logs.contains("refused an edit"));
    editor.shutdown();
}

TEST_CASE("with unsaved edits a double-click asks first, and the prompt's choices open the scene instead of closing", "[editor][window][open][os]") {
    ScratchDirectory scratch{"editorOpenSceneAsks"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.markEdited();
    const TechEngineTests::LogCaptureGuard logs;

    editor.requestOpenScene(OTHER_SCENE_ID, std::string(OTHER_SCENE_PATH));
    CHECK_FALSE(logs.contains("refused an edit"));

    SECTION("Save sends the save that opens the scene") {
        editor.handleCloseChoice(TechEngine::CloseChoice::Save);

        CHECK(logs.contains("refused an edit"));
    }

    SECTION("Discard sends the open") {
        editor.handleCloseChoice(TechEngine::CloseChoice::Discard);

        CHECK(logs.contains("refused an edit"));
    }

    SECTION("Cancel sends nothing") {
        editor.handleCloseChoice(TechEngine::CloseChoice::Cancel);

        CHECK_FALSE(logs.contains("refused an edit"));
    }

    CHECK_FALSE(editor.stopRequested());
    editor.shutdown();
}

TEST_CASE("a close prompt with no scene to open closes the editor on Discard and saves before closing on Save", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorClosePromptChoices"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    const TechEngineTests::LogCaptureGuard logs;

    SECTION("Discard") {
        editor.handleCloseChoice(TechEngine::CloseChoice::Discard);

        CHECK(editor.stopRequested());
        CHECK_FALSE(logs.contains("refused an edit"));
    }

    SECTION("Save") {
        editor.handleCloseChoice(TechEngine::CloseChoice::Save);

        CHECK_FALSE(editor.stopRequested());
        CHECK(logs.contains("refused an edit"));
    }
    editor.shutdown();
}

TEST_CASE("a close asks first when only an asset is unsaved", "[editor][window][save][os]") {
    static constexpr ImGuiPopupFlags ANY_POPUP = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
    ScratchDirectory scratch{"editorCloseUnsavedAsset"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.publishEdits(editor.scene());
    editor.showFrame();

    editor.handleCloseRequest();
    editor.showFrame();
    CHECK_FALSE(ImGui::IsPopupOpen("", ANY_POPUP));

    editor.markAssetUnsaved(DEV_RENDERER_SETTINGS_ID);
    editor.handleCloseRequest();
    editor.showFrame();
    CHECK(ImGui::IsPopupOpen("", ANY_POPUP));
    CHECK_FALSE(editor.stopRequested());
    editor.shutdown();
}

TEST_CASE("File, Run starts nothing when its export fails", "[editor][window][run][os]") {
    ScratchDirectory scratch{"editorRunExportFails"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0123456789abcdef};
    scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x0123456789abcdef\"\n");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "not a scene"));
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    scratch.writeFile("export/runtime", "runtime");
    EditorProbe editor{scratch.root(), exportFolder};
    editor.bootstrap();

    editor.applyRunCommand();
    editor.pollRuntime();

    CHECK(editor.canRun());
    CHECK_FALSE(std::filesystem::exists(exportFolder / "Dev"));
    editor.shutdown();
}

TEST_CASE("File, Run exports first and stays enabled when the exported runtime fails to start", "[editor][window][run][os]") {
    ScratchDirectory scratch{"editorRunStartFails"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    scratch.writeFile("export/runtime", "runtime");
    EditorProbe editor{scratch.root(), exportFolder};
    editor.bootstrap();

    editor.applyRunCommand();
    editor.pollRuntime();

    CHECK(std::filesystem::exists(exportFolder / "Dev" / "assets" / "common.tepack"));
    CHECK(std::filesystem::exists(exportFolder / "Dev" / "runtime"));
    CHECK(editor.canRun());
    editor.shutdown();
}

#if !defined(_WIN32)
TEST_CASE("File, Run exports, starts the exported runtime and is disabled until it exits", "[editor][window][run][os]") {
    ScratchDirectory scratch{"editorRunStarts"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    // The runtime waits for the test's release file, so it cannot exit before the test sees it running. The 30 second
    // bound ends it even when the test fails first.
    const std::filesystem::path runtime = scratch.writeFile("export/runtime", "#!/bin/sh\ni=0\nwhile [ ! -f release ] && [ $i -lt 3000 ]; do sleep 0.01; i=$((i + 1)); done\necho ran > ranHere.txt\nexit 3\n");
    std::filesystem::permissions(runtime, std::filesystem::perms::owner_all);
    EditorProbe editor{scratch.root(), exportFolder};
    editor.bootstrap();
    REQUIRE_FALSE(std::filesystem::exists(exportFolder / "Dev"));

    editor.applyRunCommand();
    editor.pollRuntime();
    CHECK(std::filesystem::exists(exportFolder / "Dev" / "assets" / "common.tepack"));
    CHECK_FALSE(editor.canRun());
    scratch.writeFile("export/Dev/release", "");

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!editor.canRun() && std::chrono::steady_clock::now() < deadline) {
        editor.pollRuntime();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(editor.canRun());
    CHECK(std::filesystem::exists(exportFolder / "Dev" / "ranHere.txt"));
    editor.shutdown();
}
#endif

TEST_CASE("a later launch finds the saved startup scene and creates nothing", "[editor][window][os]") {
    ScratchDirectory scratch{"editorReusesStartupScene"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    std::vector<std::byte> firstScene;
    std::vector<std::byte> firstManifest;
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        REQUIRE(first.files().read(STARTUP_SCENE_PATH, firstScene) == std::error_code{});
        REQUIRE(first.files().read(MANIFEST_PATH, firstManifest) == std::error_code{});
        first.shutdown();
    }
    const TechEngine::ResourceId firstId = savedStartupScene(scratch);
    REQUIRE(firstId.valid());

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    std::vector<std::byte> secondScene;
    std::vector<std::byte> secondManifest;
    REQUIRE(second.files().read(STARTUP_SCENE_PATH, secondScene) == std::error_code{});
    REQUIRE(second.files().read(MANIFEST_PATH, secondManifest) == std::error_code{});
    CHECK(secondScene == firstScene);
    CHECK(secondManifest == firstManifest);
    CHECK(savedStartupScene(scratch) == firstId);
    CHECK(projectRecordCount(second.getAssetIndex()) == 1);
    CHECK(fileCount(scratch.root() / "assets" / "common") == 1);
    CHECK(fileCount(scratch.root() / "assets" / "client") == 0);
    second.shutdown();
}

TEST_CASE("a later launch opens on the saved startup scene through the cache", "[editor][window][os]") {
    ScratchDirectory scratch{"editorLoadsStartupScene"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        first.shutdown();
    }

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    checkNewScene(second.scene());
    const TechEngine::ResourceHandle<TechEngine::SceneBytes> handle = second.sceneHandle();
    REQUIRE(handle.valid());
    TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
    REQUIRE(second.resources().getState(handle, state));
    CHECK(state == TechEngine::ResourceState::Ready);
    std::uint32_t acquires = 0;
    REQUIRE(second.resources().getAcquireCount(handle, acquires));
    CHECK(acquires == 1);

    second.shutdown();
}

TEST_CASE("a created startup scene is loaded back through the cache, so an asset set has a scene entry", "[editor][window][assets][os]") {
    ScratchDirectory scratch{"editorLoadsCreatedStartupScene"};
    writeProjectLayout(scratch);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    checkNewScene(editor.scene());
    const TechEngine::ResourceHandle<TechEngine::SceneBytes> handle = editor.sceneHandle();
    REQUIRE(handle.valid());
    TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
    REQUIRE(editor.resources().getState(handle, state));
    CHECK(state == TechEngine::ResourceState::Ready);
    std::uint32_t acquires = 0;
    REQUIRE(editor.resources().getAcquireCount(handle, acquires));
    CHECK(acquires == 1);

    editor.shutdown();
}

TEST_CASE("an adopted Startup.tescene that does not load leaves the scene with no cache entry", "[editor][window][assets][os]") {
    ScratchDirectory scratch{"editorAdoptedSceneHasNoEntry"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0fedcba987654322};
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "scene"));

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    CHECK(editor.scene().getRoots().empty());
    CHECK_FALSE(editor.sceneHandle().valid());
    editor.shutdown();
}

TEST_CASE("the startup load holds the renderer settings project.toml names as a Ready entry", "[editor][window][os]") {
    ScratchDirectory scratch{"editorLoadsRendererSettings"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    const TechEngine::ResourceHandle<TechEngine::RendererSettings> handle = editor.rendererSettingsHandle();
    REQUIRE(handle.valid());
    TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
    REQUIRE(editor.resources().getState(handle, state));
    CHECK(state == TechEngine::ResourceState::Ready);
    const TechEngine::RendererSettings* settings = editor.resources().resolve(handle);
    REQUIRE(settings != nullptr);
    CHECK(settings->id == DEV_RENDERER_SETTINGS_ID);
    editor.shutdown();
}

TEST_CASE("the snapshot carries the tonemap and the anti-aliasing of the renderer settings the project names, and says when none are loaded", "[editor][window][os]") {
    ScratchDirectory scratch{"editorSnapshotRendererTonemap"};
    writeProjectLayout(scratch);
    bool settingsNamed = true;

    SECTION("the project names settings that hold Reinhard and MSAA 8x") {
        writeRendererSettings(scratch, TechEngine::Tonemap::Reinhard, TechEngine::AntiAliasing::Msaa8x);
    }

    SECTION("the project names no settings") {
        settingsNamed = false;
    }

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));
    CHECK(snapshot.hasRendererSettings == settingsNamed);
    if (settingsNamed) {
        CHECK(snapshot.rendererTonemap == TechEngine::Tonemap::Reinhard);
        CHECK(snapshot.rendererAntiAliasing == TechEngine::AntiAliasing::Msaa8x);
    }
    editor.shutdown();
}

TEST_CASE("the startup load keeps the editor open, with no renderer settings held, when they are missing or do not load", "[editor][window][os]") {
    TechEngineTests::LogCaptureGuard logs;
    ScratchDirectory scratch{"editorMissingRendererSettings"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch);

    SECTION("project.toml has no entry") {
        scratch.writeFile("project.toml", "name = \"Dev\"\n");
    }

    SECTION("no asset file holds the entry's id") {
        std::filesystem::remove(scratch.root() / DEV_RENDERER_SETTINGS_FILE);
    }

    SECTION("the asset does not parse") {
        TechEngineTests::writeBytes(scratch, DEV_RENDERER_SETTINGS_FILE, TechEngineTests::assetBytes(TechEngine::RENDERER_SETTINGS_KIND, DEV_RENDERER_SETTINGS_ID, "x"));
    }

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.prepare();

    REQUIRE(editor.startupLoad() == std::error_code{});

    CHECK_FALSE(editor.rendererSettingsHandle().valid());
    CHECK_FALSE(editor.shouldClose());
    CHECK(editor.scene().getRoots().size() == 2);
    CHECK(logs.contains("project.toml"));
    editor.shutdown();
}

TEST_CASE("the startup names the engine's shaders in the project's own renderer settings", "[editor][window][settings][os]") {
    ScratchDirectory scratch{"editorRefreshesProjectSettings"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch, TechEngine::Tonemap::Reinhard, TechEngine::AntiAliasing::Msaa8x);
    scratch.writeFile("engine/assets/client/shaders/forward/Forward.vert.glsl", "void main() {\n}\n");
    scratch.writeFile("engine/assets/client/shaders/forward/Forward.frag.glsl", "void main() {\n}\n");
    TechEngine::Tonemap expectedTonemap = TechEngine::Tonemap::Reinhard;
    TechEngine::AntiAliasing expectedAntiAliasing = TechEngine::AntiAliasing::Msaa8x;

    SECTION("a file of the current version keeps its tonemap and its anti-aliasing") {
    }

    SECTION("a file of an older version is written at the current one with the default values, and is indexed") {
        std::vector<std::byte> older;
        TechEngine::Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, static_cast<std::uint16_t>(TechEngine::RENDERER_SETTINGS_KIND.version - 1)});
        writer.write(DEV_RENDERER_SETTINGS_ID.value());
        TechEngineTests::writeBytes(scratch, DEV_RENDERER_SETTINGS_FILE, older);
        expectedTonemap = TechEngine::Tonemap::PbrNeutral;
        expectedAntiAliasing = TechEngine::AntiAliasing::Msaa4x;
    }

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    REQUIRE(editor.rendererSettingsHandle().valid());
    const TechEngine::RendererSettings* settings = editor.resources().resolve(editor.rendererSettingsHandle());
    REQUIRE(settings != nullptr);
    CHECK(settings->id == DEV_RENDERER_SETTINGS_ID);
    CHECK(settings->tonemap == expectedTonemap);
    CHECK(settings->antiAliasing == expectedAntiAliasing);
    TechEngine::AssetRecord forward;
    REQUIRE(editor.getAssetIndex().find(settings->forwardShader.id, forward));
    CHECK(forward.path == "engine://assets/client/shaders/forward/Forward.teshader");
    const std::vector<TechEngine::ListedEntry>& listing = editor.getAssetIndex().getListing();
    const auto listed = std::ranges::find(listing, "project://" + std::string(DEV_RENDERER_SETTINGS_FILE), &TechEngine::ListedEntry::path);
    REQUIRE(listed != listing.end());
    CHECK(listed->kind == TechEngine::ListedKind::Asset);
    CHECK(listed->id == DEV_RENDERER_SETTINGS_ID);
    editor.shutdown();
}

TEST_CASE("a publish carries the selected asset's row, and the shutdown releases what the editor holds for it", "[editor][window][settings][os]") {
    ScratchDirectory scratch{"editorInspectsAsset"};
    writeProjectLayout(scratch);
    writeRendererSettings(scratch, TechEngine::Tonemap::Reinhard);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    editor.selectAsset(DEV_RENDERER_SETTINGS_ID);

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));
    CHECK(snapshot.selectedAssets == std::vector<TechEngine::ResourceId>{DEV_RENDERER_SETTINGS_ID});
    CHECK(snapshot.inspectedAsset.path == "project://" + std::string(DEV_RENDERER_SETTINGS_FILE));
    REQUIRE_FALSE(snapshot.inspectedAsset.fields.empty());
    CHECK(snapshot.inspectedAsset.fields[0].value == TechEngine::FieldValue{static_cast<std::uint8_t>(TechEngine::Tonemap::Reinhard)});

    const TechEngineTests::LogCaptureGuard logs;
    editor.stopSimulation();
    CHECK_FALSE(logs.contains("was not released before cache shutdown"));
    editor.shutdown();
}

TEST_CASE("a named startup scene that does not parse leaves the editor open on an empty scene", "[editor][window][os]") {
    ScratchDirectory scratch{"editorStartupSceneDoesNotParse"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0123456789abcdef};
    scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x0123456789abcdef\"\n");
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "not a scene");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, original);
    std::vector<std::byte> manifestBefore;

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.prepare();
    REQUIRE(editor.files().read(MANIFEST_PATH, manifestBefore) == std::error_code{});
    REQUIRE(editor.startupLoad() == std::error_code{});

    CHECK(editor.scene().getRoots().empty());
    CHECK_FALSE(editor.sceneHandle().valid());
    CHECK(savedStartupScene(scratch) == sceneId);
    CHECK_FALSE(editor.shouldClose());
    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));
    CHECK_FALSE(snapshot.openScene.id.valid());
    CHECK(snapshot.startupScene == sceneId);

    editor.saveScene();

    std::vector<std::byte> manifestAfter;
    REQUIRE(editor.files().read(MANIFEST_PATH, manifestAfter) == std::error_code{});
    CHECK(manifestAfter == manifestBefore);
    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after == original);
    CHECK(fileCount(scratch.root() / "assets" / "common") == 1);
    CHECK(fileCount(scratch.root() / "assets" / "client") == 0);
    editor.shutdown();
}

TEST_CASE("the startup load adopts an indexed Startup.tescene when the project names a scene no asset file holds", "[editor][window][os]") {
    ScratchDirectory scratch{"editorAdoptsForMissingStartupScene"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId existingId{0x0fedcba987654321};
    scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x00000000000000aa\"\n");
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, existingId, "scene");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, original);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after == original);
    CHECK(savedStartupScene(scratch) == existingId);
    CHECK(projectRecordCount(editor.getAssetIndex()) == 1);
    CHECK(editor.scene().getRoots().empty());
    editor.shutdown();
}

TEST_CASE("the startup load creates nothing when the project already names a startup scene", "[editor][window][os]") {
    ScratchDirectory scratch{"editorKeepsNamedStartupScene"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0123456789abcdef};
    scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x0123456789abcdef\"\n");
    TechEngineTests::writeBytes(scratch, "assets/common/level.tescene", TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "scene"));

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    CHECK_FALSE(std::filesystem::exists(scratch.root() / STARTUP_SCENE_FILE));
    CHECK(savedStartupScene(scratch) == sceneId);
    CHECK(projectRecordCount(editor.getAssetIndex()) == 1);
    editor.shutdown();
}

TEST_CASE("the startup load adopts an indexed Startup.tescene when the project names no startup scene", "[editor][window][os]") {
    ScratchDirectory scratch{"editorAdoptsStartupScene"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0fedcba987654321};
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "scene");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, original);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after == original);
    CHECK(savedStartupScene(scratch) == sceneId);
    CHECK(projectRecordCount(editor.getAssetIndex()) == 1);
    CHECK(editor.scene().getRoots().empty());
    editor.shutdown();
}

TEST_CASE("the startup load opens an adopted Startup.tescene with its entities, and a save writes over it", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorOpensAdoptedStartupScene"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0fedcba987654323};
    {
        TechEngine::ComponentRegistry registry;
        registry.registerComponent<TechEngine::Hierarchy>();
        registry.registerComponent<TechEngine::Transform>();
        registry.registerComponent<TechEngine::Name>();
        TechEngine::Scene scene(registry);
        const TechEngine::Entity root = scene.createEntity();
        scene.getComponent<TechEngine::Name>(root).value = "Adopted";
        std::vector<std::byte> bytes;
        TechEngine::SceneAsset{sceneId}.write(scene, bytes);
        TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, bytes);
    }

    {
        EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
        editor.bootstrap();

        CHECK(savedStartupScene(scratch) == sceneId);
        REQUIRE(editor.scene().getRoots().size() == 1);
        CHECK(hasRootNamed(editor.scene(), "Adopted"));
        CHECK(editor.sceneHandle().valid());

        TechEngine::Scene& scene = AppTestAccess::scene(editor);
        scene.getComponent<TechEngine::Name>(scene.getRoots()[0]).value = "Renamed";
        editor.saveScene();
        editor.shutdown();
    }

    EditorProbe later{scratch.root(), scratch.makeDirectory("export")};
    later.bootstrap();

    CHECK(hasRootNamed(later.scene(), "Renamed"));
    CHECK(savedStartupScene(scratch) == sceneId);
    CHECK(fileCount(scratch.root() / "assets" / "common") == 1);
    later.shutdown();
}

TEST_CASE("the startup load does not overwrite a Startup.tescene the index skipped", "[editor][window][os]") {
    ScratchDirectory scratch{"editorKeepsUnindexedStartupScene"};
    writeProjectLayout(scratch);
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, TechEngine::ResourceId(), "scene");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, original);

    TechEngineTests::LogCaptureGuard logs;

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.prepare();
    REQUIRE(editor.startupLoad() == std::error_code{});

    CHECK(logs.contains("is not overwritten and the editor opens on an empty scene"));
    CHECK_FALSE(editor.shouldClose());
    CHECK(editor.scene().getRoots().empty());
    CHECK_FALSE(editor.sceneHandle().valid());
    CHECK_FALSE(savedStartupScene(scratch).valid());
    CHECK(fileCount(scratch.root() / "assets" / "client") == 0);
    CHECK(projectRecordCount(editor.getAssetIndex()) == 0);

    editor.saveScene();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after == original);
    editor.shutdown();
}

TEST_CASE("a new startup scene leaves an indexed Triangle.temesh on disk and references no mesh", "[editor][window][os]") {
    ScratchDirectory scratch{"editorLeavesTriangleMesh"};
    writeProjectLayout(scratch);
    TechEngine::Mesh mesh;
    mesh.id = TechEngine::ResourceId{0x0abcdef012345678};
    mesh.positions = {TechEngine::Vec3(0.0f), TechEngine::Vec3(1.0f, 0.0f, 0.0f), TechEngine::Vec3(0.0f, 1.0f, 0.0f)};
    mesh.indices = {0, 1, 2};
    mesh.slots = {TechEngine::MeshSlot{"Slot 0", 0, 3, TechEngine::ResourceId{}}};
    mesh.updateSlotBounds();
    std::vector<std::byte> original;
    mesh.write(original);
    TechEngineTests::writeBytes(scratch, TRIANGLE_MESH_FILE, original);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(TRIANGLE_MESH_PATH, after) == std::error_code{});
    CHECK(after == original);
    checkNewScene(editor.scene());
    CHECK(savedStartupScene(scratch).valid());
    CHECK(projectRecordCount(editor.getAssetIndex()) == 2);
    CHECK(fileCount(scratch.root() / "assets" / "client") == 1);
    editor.shutdown();
}

TEST_CASE("the snapshot main takes carries the bounds of a placed and selected mesh", "[editor][window][bounds][os]") {
    ScratchDirectory scratch{"editorPublishesBounds"};
    writeProjectLayout(scratch);
    TechEngine::Mesh mesh;
    mesh.id = TechEngine::ResourceId{0x0abcdef012345678};
    mesh.positions = {TechEngine::Vec3(10.0f, 0.0f, 0.0f), TechEngine::Vec3(12.0f, 0.0f, 0.0f), TechEngine::Vec3(10.0f, 4.0f, 0.0f)};
    mesh.indices = {0, 1, 2};
    mesh.slots = {TechEngine::MeshSlot{"Slot 0", 0, 3, TechEngine::ResourceId{}}};
    mesh.updateSlotBounds();
    std::vector<std::byte> bytes;
    mesh.write(bytes);
    TechEngineTests::writeBytes(scratch, TRIANGLE_MESH_FILE, bytes);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    editor.placeAndSelect(std::string(TRIANGLE_MESH_PATH));

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));
    REQUIRE(snapshot.active.valid());
    CHECK(snapshot.subtreeBounds == mesh.getBounds());
    editor.shutdown();
}

TEST_CASE("a Triangle.temesh the index skipped no longer stops the first launch", "[editor][window][os]") {
    ScratchDirectory scratch{"editorIgnoresUnindexedTriangleMesh"};
    writeProjectLayout(scratch);
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::MESH_KIND, TechEngine::ResourceId(), "mesh");
    TechEngineTests::writeBytes(scratch, TRIANGLE_MESH_FILE, original);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.prepare();
    REQUIRE(editor.startupLoad() == std::error_code{});

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(TRIANGLE_MESH_PATH, after) == std::error_code{});
    CHECK(after == original);
    CHECK(std::filesystem::is_regular_file(scratch.root() / STARTUP_SCENE_FILE));
    CHECK(savedStartupScene(scratch).valid());
    CHECK(projectRecordCount(editor.getAssetIndex()) == 1);
    checkNewScene(editor.scene());
    editor.shutdown();
}

TEST_CASE("the startup load creates nothing from a model source in the project", "[editor][window][import][os]") {
    ScratchDirectory scratch{"editorCreatesNothingAtStartup"};
    writeProjectLayout(scratch);
    scratch.writeFile(SPONZA_SOURCE_FILE, TechEngineTests::gltfFile(TechEngineTests::GLTF_PAIR_BODY));
    const std::filesystem::path sourceFolder = scratch.root() / "assets" / "client" / "glTF";

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.waitForImports();

    CHECK(fileCount(sourceFolder) == 1);
    CHECK(projectRecordCount(editor.getAssetIndex()) == 1);
    editor.shutdown();
}

TEST_CASE("closing the editor cancels a create that is still running, and leaves nothing of it", "[editor][window][import][tasks][os]") {
    ScratchDirectory scratch{"editorCloseCancelsCreate"};
    writeProjectLayout(scratch);
    scratch.writeFile(LARGE_SOURCE_FILE, largeGltfFile());
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    AppTestAccess::openCommands(editor);
    createModelInBrowser(editor);
    const TechEngineTests::LogCaptureGuard logs;

    // The create needs far longer than the one call between its start and the close.
    AppTestAccess::applyCommands(editor);
    editor.shutdown();

    CHECK(logs.contains("Import of project://assets/client/Large.gltf was cancelled"));
    CHECK_FALSE(logs.contains("Imported project://assets/client/Large.gltf"));
    CHECK(fileCount(scratch.root() / "assets" / "client") == 1);
}

TEST_CASE("assets/client shadows assets/common", "[editor][os]") {
    ScratchDirectory scratch{"editorAssetsOverlay"};
    writeProjectLayout(scratch);
    scratch.writeFile("assets/common/shared.txt", "common");
    const std::filesystem::path client = scratch.writeFile("assets/client/shared.txt", "client");

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    std::filesystem::path resolved;
    REQUIRE(editor.files().resolve("assets://shared.txt", resolved) == std::error_code{});
    CHECK(resolved == client);
}

TEST_CASE("editor updates through a rate sample and shuts down its client", "[editor][window][os]") {
    ScratchDirectory scratch{"editorLifecycle"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    CHECK(editor.shouldClose());
    editor.bootstrap();
    REQUIRE_FALSE(editor.shouldClose());

    for (int i = 0; i < 8; i++) {
        editor.advanceFrame(0.125);
        CHECK(editor.ticksPerSecond() == (i == 7 ? 60.0 : 0.0));
        CHECK_FALSE(editor.shouldClose());
    }

    editor.shutdown();
    CHECK(editor.shouldClose());
    editor.shutdown();
}

TEST_CASE("each main update builds one ImGui frame of the editor's panels", "[editor][window][imgui][os]") {
    ScratchDirectory scratch{"editorMainUpdate"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    REQUIRE(ImGui::GetCurrentContext() != nullptr);
    const int before = ImGui::GetFrameCount();

    editor.wakeMainThread();
    editor.mainThreadUpdate();
    const int afterFirst = ImGui::GetFrameCount();
    editor.wakeMainThread();
    editor.mainThreadUpdate();
    const int afterSecond = ImGui::GetFrameCount();

    CHECK(afterFirst == before + 1);
    CHECK(afterSecond == before + 2);
    CHECK(ImGui::FindWindowByName("Renderer") != nullptr);
    CHECK_FALSE(editor.shouldClose());
    editor.shutdown();
}

TEST_CASE("the editor holds one ImGui context with both backends from init until shutdown", "[editor][window][imgui][gpu][os]") {
    ScratchDirectory scratch{"editorImGuiLifecycle"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export"), TechEngine::RenderBackend::Gl};
    CHECK(ImGui::GetCurrentContext() == nullptr);
    editor.bootstrap();

    REQUIRE(ImGui::GetCurrentContext() != nullptr);
    const ImGuiIO& io = ImGui::GetIO();
    REQUIRE(io.BackendRendererName != nullptr);
    CHECK(std::string_view{io.BackendRendererName} == "imgui_impl_opengl3");
    REQUIRE(io.BackendPlatformName != nullptr);
    CHECK(std::string_view{io.BackendPlatformName}.starts_with("imgui_impl_glfw"));
    CHECK(io.IniFilename == nullptr);
    CHECK((io.ConfigFlags & ImGuiConfigFlags_DockingEnable) != 0);

    editor.shutdown();
    CHECK(ImGui::GetCurrentContext() == nullptr);
    CHECK(editor.shouldClose());
    editor.shutdown();
    CHECK(ImGui::GetCurrentContext() == nullptr);
}

TEST_CASE("an editor destroyed without shutdown stops its client and releases ImGui for the next one", "[editor][window][imgui][os]") {
    ScratchDirectory scratch{"editorImGuiDestroyed"};
    writeProjectLayout(scratch);
    {
        EditorProbe editor{scratch.root(), scratch.makeDirectory("firstExport")};
        editor.bootstrap();
        REQUIRE(ImGui::GetCurrentContext() != nullptr);
    }
    CHECK(ImGui::GetCurrentContext() == nullptr);

    EditorProbe next{scratch.root(), scratch.makeDirectory("secondExport")};
    next.bootstrap();
    REQUIRE(ImGui::GetCurrentContext() != nullptr);
    REQUIRE(ImGui::GetIO().BackendPlatformName != nullptr);
    CHECK_FALSE(next.shouldClose());
    next.shutdown();
    CHECK(ImGui::GetCurrentContext() == nullptr);
}

TEST_CASE("a saved panel layout is in ImGui before the first frame", "[editor][window][imgui][layout][os]") {
    ScratchDirectory scratch{"editorLoadsPanelLayout"};
    writeProjectLayout(scratch);
    scratch.writeFile(PANEL_LAYOUT_FILE, SAVED_HIERARCHY);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    const std::string_view live = ImGui::SaveIniSettingsToMemory();
    CHECK(contains(live, "[Window][Hierarchy]"));
    CHECK(contains(live, "Pos=10,20"));
    editor.shutdown();
}

TEST_CASE("shutdown writes the panel layout into a new editorSettings folder", "[editor][window][imgui][layout][os]") {
    ScratchDirectory scratch{"editorWritesPanelLayout"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    CHECK_FALSE(std::filesystem::exists(scratch.root() / "editorSettings"));

    editor.shutdown();
    CHECK(std::filesystem::is_regular_file(scratch.root() / "editorSettings" / "layout.ini"));
}

TEST_CASE("shutdown saves the live panel layout over the one it loaded", "[editor][window][imgui][layout][os]") {
    ScratchDirectory scratch{"editorSavesLivePanelLayout"};
    writeProjectLayout(scratch);
    scratch.writeFile(PANEL_LAYOUT_FILE, SAVED_HIERARCHY);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    ImGui::LoadIniSettingsFromMemory(MOVED_INSPECTOR.data(), MOVED_INSPECTOR.size());

    editor.shutdown();
    const std::string saved = readPanelLayout(scratch);
    CHECK(contains(saved, "[Window][Hierarchy]"));
    CHECK(contains(saved, "Pos=10,20"));
    CHECK(contains(saved, "[Window][Inspector]"));
    CHECK(contains(saved, "Pos=30,40"));
}

TEST_CASE("an editor destroyed without shutdown still saves its panel layout", "[editor][window][imgui][layout][os]") {
    ScratchDirectory scratch{"editorDestroyedSavesPanelLayout"};
    writeProjectLayout(scratch);
    {
        EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
        editor.bootstrap();
        ImGui::LoadIniSettingsFromMemory(MOVED_INSPECTOR.data(), MOVED_INSPECTOR.size());
    }

    const std::string saved = readPanelLayout(scratch);
    CHECK(contains(saved, "[Window][Inspector]"));
    CHECK(contains(saved, "Pos=30,40"));
}

static void checkStartupSnapshot(const TechEngine::EditorSnapshot& snapshot, const TechEngine::Scene& scene) {
    checkNewScene(scene);
    const std::vector<TechEngine::Entity> roots = scene.getRoots();
    REQUIRE(snapshot.hierarchy.size() == roots.size());
    for (std::size_t i = 0; i < roots.size(); i++) {
        CHECK(snapshot.hierarchy[i].entity == roots[i]);
        CHECK(snapshot.hierarchy[i].depth == 0);
        CHECK(snapshot.hierarchy[i].childCount == 0);
        CHECK(snapshot.hierarchy[i].name == scene.getComponent<TechEngine::Name>(roots[i]).value);
    }
    CHECK(snapshot.selection.empty());
    CHECK(snapshot.editRevision == snapshot.savedRevision);
}

TEST_CASE("the startup load publishes the scene it creates for main to take once", "[editor][window][os]") {
    ScratchDirectory scratch{"editorPublishesCreatedSnapshot"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));
    checkStartupSnapshot(snapshot, editor.scene());
    CHECK_FALSE(editor.takeSnapshot(snapshot));
    editor.shutdown();
}

TEST_CASE("a later launch publishes the startup scene it loads through the cache", "[editor][window][os]") {
    ScratchDirectory scratch{"editorPublishesLoadedSnapshot"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        first.shutdown();
    }

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(second.takeSnapshot(snapshot));
    checkStartupSnapshot(snapshot, second.scene());
    second.shutdown();
}

TEST_CASE("each publishEdits hands main one snapshot of the live scene", "[editor][window][os]") {
    ScratchDirectory scratch{"editorPublishEdits"};
    writeProjectLayout(scratch);
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    TechEngine::EditorSnapshot startup;
    REQUIRE(editor.takeSnapshot(startup));

    editor.publishEdits(editor.scene());

    TechEngine::EditorSnapshot published;
    REQUIRE(editor.takeSnapshot(published));
    checkStartupSnapshot(published, editor.scene());
    CHECK_FALSE(editor.takeSnapshot(published));
    editor.shutdown();
}

TEST_CASE("the startup snapshot carries the index's listing and revision, with the files the startup load created", "[editor][window][listing][os]") {
    ScratchDirectory scratch{"editorPublishesListing"};
    writeProjectLayout(scratch);
    scratch.writeFile("assets/client/notes.txt", "notes");
    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    TechEngine::EditorSnapshot snapshot;
    REQUIRE(editor.takeSnapshot(snapshot));

    const TechEngine::AssetIndex& index = editor.getAssetIndex();
    CHECK(snapshot.listingRevision == index.getListingRevision());
    CHECK(snapshot.listingRevision > 0);
    REQUIRE(snapshot.listing.size() == index.getListing().size());

    const TechEngine::ResourceId sceneId = savedStartupScene(scratch);
    const auto created = std::ranges::find(snapshot.listing, STARTUP_SCENE_PATH, &TechEngine::ListedEntry::path);
    REQUIRE(created != snapshot.listing.end());
    CHECK(created->kind == TechEngine::ListedKind::Asset);
    CHECK(std::ranges::find(snapshot.listing, TRIANGLE_MESH_PATH, &TechEngine::ListedEntry::path) == snapshot.listing.end());
    const auto scene = std::ranges::find(snapshot.listing, sceneId, &TechEngine::ListedEntry::id);
    REQUIRE(scene != snapshot.listing.end());
    CHECK(scene->path == "project://assets/common/Startup.tescene");
    const auto notes = std::ranges::find(snapshot.listing, std::string_view("project://assets/client/notes.txt"), &TechEngine::ListedEntry::path);
    REQUIRE(notes != snapshot.listing.end());
    CHECK(notes->kind == TechEngine::ListedKind::Other);
    editor.shutdown();
}

class EditorStallProbe : public TechEngine::EditorApp {
public:
    using EditorApp::EditorApp;
    std::atomic<bool> startupLoaded = false;
    std::atomic<bool> mainEntered = false;
    std::atomic<bool> releaseMain = false;
    std::atomic<bool> mainTimedOut = false;

protected:
    std::error_code simulationStartupLoad(TechEngine::Scene& scene) override {
        const std::error_code loadError = EditorApp::simulationStartupLoad(scene);
        startupLoaded.store(true);
        return loadError;
    }

    void mainThreadUpdate() override {
        mainEntered.store(true);
        const auto deadline = m_clock.now() + std::chrono::seconds{5};
        while (!releaseMain.load() && m_clock.now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        if (!releaseMain.load()) {
            mainTimedOut = true;
            requestStop();
            return;
        }
        EditorApp::mainThreadUpdate();
    }
};

TEST_CASE("editor render progresses during a main stall while its simulation stays idle", "[editor][window][integration][os]") {
    ScratchDirectory scratch{"editorThreadedStall"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    EditorStallProbe editor{scratch.root(), makeEngineRoot(scratch.root()), exportFolder, exportFolder / "runtime", TechEngine::RenderBackend::Null};
    std::atomic<bool> rendered = false;
    std::atomic<bool> tickStayed = false;
    std::jthread controller{[&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
        while ((!editor.mainEntered.load() || !editor.startupLoaded.load()) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        const auto before = editor.timingMetrics();
        // A ticking loop would run about 15 Ticks in this window, so a quick render alone proves nothing.
        const auto earliest = std::chrono::steady_clock::now() + std::chrono::milliseconds{250};
        if (editor.mainEntered.load() && editor.startupLoaded.load() && before.renderingActive) {
            while (std::chrono::steady_clock::now() < deadline) {
                const auto after = editor.timingMetrics();
                if (std::chrono::steady_clock::now() >= earliest && after.renderingActive && after.render.frame >= before.render.frame + 3) {
                    rendered = true;
                    tickStayed = after.simulation.tick == before.simulation.tick;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
        }
        editor.releaseMain = true;
        editor.requestStop();
    }};
    const int result = editor.run();
    controller.join();
    CHECK(result == 0);
    CHECK(rendered.load());
    CHECK(tickStayed.load());
    CHECK(editor.timingMetrics().simulation.tick == 0);
    CHECK_FALSE(editor.mainTimedOut.load());
    CHECK_FALSE(editor.timingMetrics().renderingActive);
}

TEST_CASE("a save writes the live scene over the startup scene the editor created, and a later launch opens on it", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorSavesCreatedStartupScene"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    TechEngine::ResourceId createdId;
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        createdId = savedStartupScene(scratch);
        TechEngine::Scene& scene = AppTestAccess::scene(first);
        const TechEngine::Entity added = scene.createEntity();
        REQUIRE(added.valid());
        scene.getComponent<TechEngine::Name>(added).value = "Added";

        first.saveScene();
        first.shutdown();
    }
    REQUIRE(createdId.valid());

    EditorProbe second{scratch.root(), exportFolder};
    second.bootstrap();

    CHECK(second.scene().getRoots().size() == 3);
    CHECK(hasRootNamed(second.scene(), "Added"));
    CHECK(savedStartupScene(scratch) == createdId);
    CHECK(fileCount(scratch.root() / "assets" / "common") == 1);
    second.shutdown();
}

TEST_CASE("a save writes over the startup scene a later launch loaded", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorSavesLoadedStartupScene"};
    writeProjectLayout(scratch);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");
    {
        EditorProbe first{scratch.root(), exportFolder};
        first.bootstrap();
        first.shutdown();
    }
    {
        EditorProbe second{scratch.root(), exportFolder};
        second.bootstrap();
        TechEngine::Scene& scene = AppTestAccess::scene(second);
        TechEngine::Entity camera;
        REQUIRE(findRootNamed(scene, "Main Camera", camera));
        scene.getComponent<TechEngine::Name>(camera).value = "Renamed";

        second.saveScene();
        second.shutdown();
    }

    EditorProbe third{scratch.root(), exportFolder};
    third.bootstrap();

    CHECK(third.scene().getRoots().size() == 2);
    CHECK(hasRootNamed(third.scene(), "Renamed"));
    CHECK(hasRootNamed(third.scene(), "Sun"));
    CHECK_FALSE(hasRootNamed(third.scene(), "Main Camera"));
    CHECK(fileCount(scratch.root() / "assets" / "common") == 1);
    third.shutdown();
}

TEST_CASE("the editor refuses to save over a named startup scene that did not load", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorRefusesSaveOverUnloadedScene"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0123456789abcdef};
    scratch.writeFile("project.toml", "name = \"Dev\"\n\n[export.client]\nstartupScene = \"0x0123456789abcdef\"\n");
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "not a scene");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, original);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    REQUIRE(editor.scene().getRoots().empty());

    editor.saveScene();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after == original);
    editor.shutdown();
}

TEST_CASE("the editor refuses to save over an adopted Startup.tescene that does not load", "[editor][window][save][os]") {
    ScratchDirectory scratch{"editorRefusesSaveOverAdoptedScene"};
    writeProjectLayout(scratch);
    constexpr TechEngine::ResourceId sceneId{0x0fedcba987654321};
    const std::vector<std::byte> original = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, sceneId, "scene");
    TechEngineTests::writeBytes(scratch, STARTUP_SCENE_FILE, original);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    REQUIRE(editor.scene().getRoots().empty());

    editor.saveScene();

    std::vector<std::byte> after;
    REQUIRE(editor.files().read(STARTUP_SCENE_PATH, after) == std::error_code{});
    CHECK(after == original);
    editor.shutdown();
}

TEST_CASE("the editor asks for camera paths and previews what its session holds", "[editor][path][preview]") {
    EditorProbe editor{std::filesystem::path{}, std::filesystem::path{}};

    TechEngine::FrameExtractionOptions stopped;
    editor.describeFrameExtraction(stopped);
    CHECK(stopped.extractsCameraPaths);
    CHECK_FALSE(stopped.preview.active);

    const TechEngine::Entity path{3, 1};
    editor.setCameraPathPreview(TechEngine::CameraPathPreview{.active = true, .path = path, .time = 4.0f});
    TechEngine::FrameExtractionOptions previewing;
    editor.describeFrameExtraction(previewing);
    CHECK(previewing.extractsCameraPaths);
    CHECK(previewing.preview.active);
    CHECK(previewing.preview.path == path);
    CHECK(previewing.preview.time == 4.0f);

    editor.setCameraPathPreview(TechEngine::CameraPathPreview{});
    TechEngine::FrameExtractionOptions ended;
    editor.describeFrameExtraction(ended);
    CHECK_FALSE(ended.preview.active);
}

TEST_CASE("the startup load opens the last opened scene instead of the startup scene, which project.toml keeps", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorReopensLastScene"};
    writeProjectWithScenes(scratch);
    TechEngine::RememberedScenes remembered;
    remembered.setLastOpened(OTHER_SCENE_ID);
    writeRememberedScenes(scratch, remembered);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    CHECK(openSceneAtStartup(editor) == OTHER_SCENE_ID);
    checkNewScene(editor.scene());
    CHECK(savedStartupScene(scratch) == MAIN_SCENE_ID);
    editor.shutdown();
}

TEST_CASE("the startup load opens the startup scene when the last opened one is not there to open", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorLastSceneMissing"};
    writeProjectWithScenes(scratch);
    TechEngine::RememberedScenes remembered;

    SECTION("nothing remembered") {
    }

    SECTION("an id no asset file holds") {
        remembered.setLastOpened(MISSING_SCENE_ID);
        writeRememberedScenes(scratch, remembered);
    }

    SECTION("a scene that is on the server side now") {
        writeSceneFile(scratch, "assets/server/Moved.tescene", MISSING_SCENE_ID);
        remembered.setLastOpened(MISSING_SCENE_ID);
        writeRememberedScenes(scratch, remembered);
    }

    SECTION("a file that is not TOML") {
        scratch.writeFile(REMEMBERED_SCENES_FILE, "lastOpened = ");
    }

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    CHECK(openSceneAtStartup(editor) == MAIN_SCENE_ID);
    checkNewScene(editor.scene());
    editor.shutdown();
}

TEST_CASE("with neither the last opened scene nor a startup scene to open, the first launch's scene is written", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorLastSceneFallback"};
    writeProjectLayout(scratch);
    TechEngine::RememberedScenes remembered;
    remembered.setLastOpened(MISSING_SCENE_ID);
    writeRememberedScenes(scratch, remembered);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    const TechEngine::ResourceId created = savedStartupScene(scratch);
    CHECK(created.valid());
    CHECK(std::filesystem::is_regular_file(scratch.root() / STARTUP_SCENE_FILE));
    editor.showFrame();
    editor.shutdown();
    CHECK(readRememberedScenes(scratch).getLastOpened() == created);
}

TEST_CASE("a last opened scene that no longer loads opens an empty scene and stays the last opened one", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorLastSceneBroken"};
    writeProjectWithScenes(scratch);
    TechEngine::RememberedScenes remembered;
    remembered.setLastOpened(BROKEN_SCENE_ID);
    writeRememberedScenes(scratch, remembered);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();

    CHECK(editor.scene().getRoots().empty());
    CHECK_FALSE(editor.sceneHandle().valid());
    editor.showFrame();
    editor.shutdown();
    CHECK(readRememberedScenes(scratch).getLastOpened() == BROKEN_SCENE_ID);
}

TEST_CASE("each scene gets its own camera back, and a scene with none keeps the view it was opened from", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorSceneCameras"};
    writeProjectWithScenes(scratch);
    constexpr TechEngine::ResourceId NEW_SCENE_ID{0x0BE5CE7E00000004};
    writeSceneFile(scratch, "assets/client/New.tescene", NEW_SCENE_ID);
    const TechEngine::FlyCameraPose mainPose{TechEngine::Vec3(1.0f, 2.0f, 3.0f), 0.5f, -0.25f};
    const TechEngine::FlyCameraPose otherPose{TechEngine::Vec3(-7.0f, 8.0f, -9.0f), 2.5f, 0.75f};
    TechEngine::RememberedScenes remembered;
    remembered.setLastOpened(MAIN_SCENE_ID);
    remembered.setCamera(MAIN_SCENE_ID, mainPose);
    remembered.setCamera(OTHER_SCENE_ID, otherPose);
    writeRememberedScenes(scratch, remembered);
    const std::filesystem::path exportFolder = scratch.makeDirectory("export");

    {
        EditorProbe editor{scratch.root(), exportFolder};
        editor.bootstrap();
        editor.showFrame();

        // Each switch stores the camera the scene was left with, so a pose that was not restored is lost here.
        editor.openScene(OTHER_SCENE_ID);
        const TechEngine::RememberedScenes afterSwitch = readRememberedScenes(scratch);
        CHECK(afterSwitch.getLastOpened() == OTHER_SCENE_ID);
        checkRememberedCamera(afterSwitch, MAIN_SCENE_ID, mainPose);

        editor.openScene(NEW_SCENE_ID);
        TechEngine::FlyCameraPose none;
        CHECK_FALSE(readRememberedScenes(scratch).findCamera(NEW_SCENE_ID, none));
        editor.shutdown();
    }

    const TechEngine::RememberedScenes saved = readRememberedScenes(scratch);
    CHECK(saved.getLastOpened() == NEW_SCENE_ID);
    checkRememberedCamera(saved, MAIN_SCENE_ID, mainPose);
    checkRememberedCamera(saved, OTHER_SCENE_ID, otherPose);
    checkRememberedCamera(saved, NEW_SCENE_ID, otherPose);

    EditorProbe relaunched{scratch.root(), exportFolder};
    relaunched.bootstrap();
    CHECK(openSceneAtStartup(relaunched) == NEW_SCENE_ID);
    relaunched.shutdown();
}

TEST_CASE("an open that fails stores no camera for its scene and keeps the last scene that opened", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorFailedOpenRemembered"};
    writeProjectWithScenes(scratch);
    const TechEngine::FlyCameraPose mainPose{TechEngine::Vec3(4.0f, 5.0f, 6.0f), -1.5f, 0.125f};
    TechEngine::RememberedScenes remembered;
    remembered.setCamera(MAIN_SCENE_ID, mainPose);
    writeRememberedScenes(scratch, remembered);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.showFrame();
    editor.openScene(BROKEN_SCENE_ID);
    editor.shutdown();

    const TechEngine::RememberedScenes saved = readRememberedScenes(scratch);
    CHECK(saved.getLastOpened() == MAIN_SCENE_ID);
    checkRememberedCamera(saved, MAIN_SCENE_ID, mainPose);
    TechEngine::FlyCameraPose none;
    CHECK_FALSE(saved.findCamera(BROKEN_SCENE_ID, none));
}

TEST_CASE("a write drops the camera of a scene the index no longer holds", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorDropsMissingCamera"};
    writeProjectWithScenes(scratch);
    TechEngine::RememberedScenes remembered;
    remembered.setCamera(MISSING_SCENE_ID, TechEngine::FlyCameraPose{});
    remembered.setCamera(OTHER_SCENE_ID, TechEngine::FlyCameraPose{});
    writeRememberedScenes(scratch, remembered);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.showFrame();

    const TechEngine::RememberedScenes saved = readRememberedScenes(scratch);
    TechEngine::FlyCameraPose pose;
    CHECK_FALSE(saved.findCamera(MISSING_SCENE_ID, pose));
    CHECK(saved.findCamera(OTHER_SCENE_ID, pose));
    editor.shutdown();
}

TEST_CASE("an editor that closes before it shows a scene leaves the remembered scenes as they were", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorClosesBeforeFirstFrame"};
    writeProjectWithScenes(scratch);
    const TechEngine::FlyCameraPose otherPose{TechEngine::Vec3(1.5f), 0.5f, 0.5f};
    TechEngine::RememberedScenes remembered;
    remembered.setLastOpened(OTHER_SCENE_ID);
    remembered.setCamera(OTHER_SCENE_ID, otherPose);
    writeRememberedScenes(scratch, remembered);

    EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
    editor.bootstrap();
    editor.shutdown();

    const TechEngine::RememberedScenes saved = readRememberedScenes(scratch);
    CHECK(saved.getLastOpened() == OTHER_SCENE_ID);
    checkRememberedCamera(saved, OTHER_SCENE_ID, otherPose);
}

TEST_CASE("an editor destroyed without shutdown still saves the open scene and its camera", "[editor][window][remembered][os]") {
    ScratchDirectory scratch{"editorDestroyedSavesScenes"};
    writeProjectWithScenes(scratch);
    {
        EditorProbe editor{scratch.root(), scratch.makeDirectory("export")};
        editor.bootstrap();
        editor.showFrame();
        TechEngine::FlyCameraPose none;
        REQUIRE_FALSE(readRememberedScenes(scratch).findCamera(MAIN_SCENE_ID, none));
    }

    const TechEngine::RememberedScenes saved = readRememberedScenes(scratch);
    CHECK(saved.getLastOpened() == MAIN_SCENE_ID);
    checkRememberedCamera(saved, MAIN_SCENE_ID, TechEngine::FlyCamera{}.getPose());
}
