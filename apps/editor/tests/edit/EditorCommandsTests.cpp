#include <TechEngine/app/App.hpp>
#include <TechEngine/app/SimulationError.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/import/ModelImporter.hpp>
#include <assets/import/TextureImporter.hpp>
#include <assets/index/AssetIndex.hpp>
#include <edit/EditorCommands.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/assets/CreateFolderCommand.hpp>
#include <edit/assets/CreateMaterialCommand.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/scene/CameraPathCommands.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <project/Project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

using TechEngine::EditorCommands;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::FieldValue;
using TechEngineTests::findComponentRow;

static constexpr std::chrono::seconds COMMAND_TIMEOUT{5};

struct CommandsProbeComponent {
    static constexpr std::string_view tag = "Tests.CommandsProbeComponent";

    std::uint32_t value = 0;

    template<typename Archive>
    friend void visit(Archive& archive, CommandsProbeComponent& component) {
        archive.field("value", component.value);
    }
};

class CommandsAppProbe : public TechEngine::App {
private:
    std::mutex m_mutex;
    std::condition_variable m_published;
    EditorSnapshot m_latest;
    int m_publishes = 0;

public:
    // Touched by the commands on the simulation thread, and by the test only after run() returns.
    TechEngine::EditSession session;
    TechEngine::AssetIndex assets;
    TechEngine::AssetEditor assetEditor{session, m_resources, assets, m_files};
    TechEngine::Project project;
    TechEngine::BackgroundTasks tasks{m_jobs, [] {
                                      }};
    std::atomic<bool> startupLoaded = false;

    CommandsAppProbe() : App(TechEngine::Role::DedicatedServer) {
    }

    TechEngine::ComponentRegistry& getRegistry() {
        return m_registry;
    }

    TechEngine::FileAccess& getFiles() {
        return m_files;
    }

    TechEngine::ResourceCache& getResources() {
        return m_resources;
    }

    TechEngine::ResourceHandle<TechEngine::SceneBytes>& getSceneHandle() {
        return m_sceneHandle;
    }

    void mountProject(const std::filesystem::path& root) {
        m_mounts.mount("project", root);
    }

    bool isStopRequested() const {
        return stopRequested();
    }

    bool waitForPublishes(const int count, EditorSnapshot& out) {
        std::unique_lock lock{m_mutex};
        const bool reached = m_published.wait_for(lock, COMMAND_TIMEOUT, [this, count] {
            return m_publishes >= count;
        });
        out = m_latest;
        return reached;
    }

protected:
    void init() override {
    }

    void configureSimulation() override {
        m_registry.registerComponent<CommandsProbeComponent>(CommandsProbeComponent::tag);
    }

    bool simulationTicks() const override {
        return false;
    }

    std::error_code simulationStartupLoad(TechEngine::Scene&) override {
        startupLoaded = true;
        return {};
    }

    void publishEdits(const TechEngine::Scene& scene) override {
        EditorSnapshot snapshot;
        session.buildSnapshot(scene, m_registry, snapshot);
        {
            const std::lock_guard lock{m_mutex};
            m_latest = std::move(snapshot);
            m_publishes++;
        }
        m_published.notify_all();
    }
};

static bool waitForStartup(const CommandsAppProbe& app) {
    const auto deadline = std::chrono::steady_clock::now() + COMMAND_TIMEOUT;
    while (!app.startupLoaded.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    return app.startupLoaded.load();
}

TEST_CASE("every sender method reaches the live scene through the running simulation", "[editor][edit][commands][integration]") {
    CommandsAppProbe app;
    EditorCommands commands{app, app.session, app.getRegistry(), app.getFiles(), app.getResources(), app.getSceneHandle(), app.assets, app.project, app.tasks, app.assetEditor};
    bool startedInTime = false;
    std::vector<bool> stepsInTime;
    std::vector<EditorSnapshot> steps;

    std::jthread controller{[&] {
        startedInTime = waitForStartup(app);
        int expected = 0;
        const auto step = [&] {
            expected++;
            EditorSnapshot snapshot;
            stepsInTime.push_back(app.waitForPublishes(expected, snapshot));
            steps.push_back(snapshot);
            return snapshot;
        };
        if (startedInTime) {
            commands.create(Entity{});
            const EditorSnapshot created = step();
            const Entity parent = created.hierarchy.empty() ? Entity{} : created.hierarchy[0].entity;

            commands.create(parent);
            const EditorSnapshot withChild = step();
            const Entity child = withChild.hierarchy.size() < 2 ? Entity{} : withChild.hierarchy[1].entity;

            commands.rename({child}, "Renamed");
            step();
            commands.select({child}, child, 1);
            step();
            commands.setField({child}, TechEngine::componentTypeId<TechEngine::Transform>(), 0, FieldValue{2.0f});
            step();
            commands.addComponent({child}, TechEngine::componentTypeId<CommandsProbeComponent>());
            step();
            commands.removeComponent({child}, TechEngine::componentTypeId<CommandsProbeComponent>());
            step();
            commands.reparent({child}, Entity{}, 0);
            step();
            commands.destroy({parent});
            step();
            commands.setRotationAxis({child}, child, TechEngine::Transform::fromEulerDegrees(TechEngine::Vec3(0.0f, 45.0f, 0.0f)), 1, 45.0f);
            step();
            commands.setCameraPathPreview(TechEngine::CameraPathPreview{.active = true, .path = child, .time = 1.5f});
            step();
            commands.selectAssets({TechEngine::ResourceId{0xA5}}, 2);
            step();
        }
        app.requestStop();
    }};
    REQUIRE(app.run() == 0);
    controller.join();

    REQUIRE(startedInTime);
    REQUIRE(steps.size() == 12);
    CHECK(std::ranges::all_of(stepsInTime, [](const bool inTime) {
        return inTime;
    }));

    const TechEngine::ComponentTypeId transformType = TechEngine::componentTypeId<TechEngine::Transform>();
    const TechEngine::ComponentTypeId probeType = TechEngine::componentTypeId<CommandsProbeComponent>();
    REQUIRE(steps[0].hierarchy.size() == 1);
    const Entity parent = steps[0].hierarchy[0].entity;
    REQUIRE(steps[1].hierarchy.size() == 2);
    CHECK(steps[1].hierarchy[0].childCount == 1);
    const Entity child = steps[1].hierarchy[1].entity;
    CHECK(steps[1].hierarchy[1].depth == 1);
    REQUIRE(steps[2].hierarchy.size() == 2);
    CHECK(steps[2].hierarchy[1].name == "Renamed");
    CHECK(steps[3].selection == std::vector<Entity>{child});
    CHECK(steps[3].active == child);
    CHECK(steps[3].selectionSequence == 1);
    CHECK(steps[3].editRevision == steps[2].editRevision);
    CHECK(findComponentRow(steps[3], transformType) != nullptr);

    const TechEngine::ComponentRow* edited = findComponentRow(steps[4], transformType);
    REQUIRE(edited != nullptr);
    REQUIRE_FALSE(edited->fields.empty());
    CHECK(edited->fields[0].value == FieldValue{2.0f});
    CHECK(steps[4].editRevision > steps[3].editRevision);
    CHECK(findComponentRow(steps[5], probeType) != nullptr);
    CHECK(findComponentRow(steps[6], probeType) == nullptr);

    CHECK(steps[7].hierarchy.size() == 2);
    CHECK(std::ranges::all_of(steps[7].hierarchy, [](const TechEngine::HierarchyRow& row) {
        return row.depth == 0;
    }));

    REQUIRE(steps[8].hierarchy.size() == 1);
    CHECK(steps[8].hierarchy[0].entity == child);
    CHECK(steps[8].hierarchy[0].name == "Renamed");
    CHECK(steps[8].selection == std::vector<Entity>{child});
    CHECK(steps[8].active == child);

    const TechEngine::ComponentRow* rotated = findComponentRow(steps[9], transformType);
    REQUIRE(rotated != nullptr);
    REQUIRE(rotated->fields.size() == 10);
    const TechEngine::Quat expected = TechEngine::Transform::fromEulerDegrees(TechEngine::Vec3(0.0f, 45.0f, 0.0f));
    CHECK(rotated->fields[3].value == FieldValue{expected.w});
    CHECK(rotated->fields[4].value == FieldValue{expected.x});
    CHECK(rotated->fields[5].value == FieldValue{expected.y});
    CHECK(rotated->fields[6].value == FieldValue{expected.z});
    CHECK(steps[9].editRevision > steps[8].editRevision);
    CHECK(steps[10].editRevision == steps[9].editRevision);
    CHECK(steps[11].selectedAssets == std::vector<TechEngine::ResourceId>{TechEngine::ResourceId{0xA5}});
    CHECK(steps[11].selection.empty());
    CHECK(steps[11].selectionSequence == 2);
    const TechEngine::CameraPathPreview& preview = app.session.getCameraPathPreview();
    CHECK(preview.active);
    CHECK(preview.path == child);
    CHECK(preview.time == 1.5f);
    const TechEngine::Scene& scene = TechEngineTests::AppTestAccess::scene(app);
    CHECK_FALSE(scene.contains(parent));
    CHECK(scene.contains(child));
}

TEST_CASE("a sender on an app that is not running applies nothing and logs the refusal", "[editor][edit][commands]") {
    const TechEngineTests::LogCaptureGuard logs;
    CommandsAppProbe app;
    EditorCommands commands{app, app.session, app.getRegistry(), app.getFiles(), app.getResources(), app.getSceneHandle(), app.assets, app.project, app.tasks, app.assetEditor};

    commands.create(Entity{});
    commands.destroy({Entity{0, 0}});
    commands.reparent({Entity{0, 0}}, Entity{}, 0);
    commands.rename({Entity{0, 0}}, "Name");
    commands.select({Entity{0, 0}}, Entity{0, 0}, 1);
    commands.selectAssets({TechEngine::ResourceId{0xA5}}, 1);
    commands.editAssetField(TechEngine::ResourceId{0xA5}, 0, FieldValue{1.0f});
    commands.setField({Entity{0, 0}}, TechEngine::ComponentTypeId{}, 0, FieldValue{1.0f});
    commands.setRotationAxis({Entity{0, 0}}, Entity{0, 0}, TechEngine::Quat(1.0f, 0.0f, 0.0f, 0.0f), 0, 1.0f);
    commands.addComponent({Entity{0, 0}}, TechEngine::ComponentTypeId{});
    commands.removeComponent({Entity{0, 0}}, TechEngine::ComponentTypeId{});
    commands.placeModel("project://assets/client/Kart/Kart.temodel", Entity{});
    commands.refreshAssets();
    commands.reloadShaders();
    TechEngine::ModelImportRequest model;
    model.sourcePath = "project://assets/client/Kart.gltf";
    commands.createModel(model);
    TechEngine::SkyImportRequest sky;
    sky.sourcePath = "project://assets/client/Sky.hdr";
    commands.createSky(sky);
    TechEngine::MaterialCreateRequest material;
    material.folder = "project://assets/client";
    material.name = "Material";
    commands.createMaterial(material);
    TechEngine::FolderCreateRequest folder;
    folder.folder = "project://assets/client";
    folder.name = "Walls";
    commands.createFolder(folder);
    commands.setCameraPathPreview(TechEngine::CameraPathPreview{.active = true, .path = Entity{0, 0}, .time = 1.0f});
    commands.addCameraPathKey(Entity{0, 0}, 1.0f, TechEngine::CameraPathSample{});
    commands.updateCameraPathKey(Entity{0, 0}, TechEngine::CameraPathSample{});
    commands.distributeCameraPathTimes(Entity{0, 0}, TechEngine::CameraPathTiming::Speed, 1.0f);
    commands.save();
    commands.saveAndClose();

    CHECK(TechEngineTests::AppTestAccess::scene(app).getRoots().empty());
    std::vector<TechEngine::BackgroundTask> started;
    app.tasks.copy(started);
    CHECK(started.empty());
    const auto refusals = std::ranges::count_if(logs.getMessages(), [](const std::string& message) {
        return message.find("refused an edit") != std::string::npos;
    });
    CHECK(refusals == 24);
    CHECK_FALSE(app.session.getCameraPathPreview().active);
}

TEST_CASE("every sender method returns the queue's refusal to its caller", "[editor][edit][commands]") {
    const TechEngineTests::LogCaptureGuard logs;
    CommandsAppProbe app;
    EditorCommands commands{app, app.session, app.getRegistry(), app.getFiles(), app.getResources(), app.getSceneHandle(), app.assets, app.project, app.tasks, app.assetEditor};
    TechEngine::ModelImportRequest model;
    model.sourcePath = "project://assets/client/Kart.gltf";
    TechEngine::SkyImportRequest sky;
    sky.sourcePath = "project://assets/client/Sky.hdr";
    TechEngine::MaterialCreateRequest material;
    material.folder = "project://assets/client";
    material.name = "Material";
    TechEngine::FolderCreateRequest folder;
    folder.folder = "project://assets/client";
    folder.name = "Walls";

    const std::vector<std::error_code> results{
        commands.create(Entity{}),
        commands.destroy({Entity{0, 0}}),
        commands.reparent({Entity{0, 0}}, Entity{}, 0),
        commands.rename({Entity{0, 0}}, "Name"),
        commands.select({Entity{0, 0}}, Entity{0, 0}, 1),
        commands.selectAssets({TechEngine::ResourceId{0xA5}}, 1),
        commands.editAssetField(TechEngine::ResourceId{0xA5}, 0, FieldValue{1.0f}),
        commands.setField({Entity{0, 0}}, TechEngine::ComponentTypeId{}, 0, FieldValue{1.0f}),
        commands.setAssetField({Entity{0, 0}}, TechEngine::ComponentTypeId{}, 0, TechEngine::ResourceId{}),
        commands.setRotationAxis({Entity{0, 0}}, Entity{0, 0}, TechEngine::Quat(1.0f, 0.0f, 0.0f, 0.0f), 0, 1.0f),
        commands.setWorldAxis({Entity{0, 0}}, Entity{0, 0}, TechEngine::Quat(1.0f, 0.0f, 0.0f, 0.0f), TechEngine::TransformPart::Position, 0, 1.0f),
        commands.gizmoEdit({Entity{0, 0}}, Entity{0, 0}, TechEngine::Mat4(1.0f), 1),
        commands.addComponent({Entity{0, 0}}, TechEngine::ComponentTypeId{}),
        commands.removeComponent({Entity{0, 0}}, TechEngine::ComponentTypeId{}),
        commands.placeModel("project://assets/client/Kart/Kart.temodel", Entity{}),
        commands.refreshAssets(),
        commands.reloadShaders(),
        commands.createModel(model),
        commands.createSky(sky),
        commands.createMaterial(material),
        commands.createFolder(folder),
        commands.setCameraPathPreview(TechEngine::CameraPathPreview{.active = true, .path = Entity{0, 0}, .time = 1.0f}),
        commands.addCameraPathKey(Entity{0, 0}, 1.0f, TechEngine::CameraPathSample{}),
        commands.updateCameraPathKey(Entity{0, 0}, TechEngine::CameraPathSample{}),
        commands.distributeCameraPathTimes(Entity{0, 0}, TechEngine::CameraPathTiming::Speed, 1.0f),
        commands.previewDelete({"project://assets/client/Kart.gltf"}, 1),
        commands.deleteAssets({"project://assets/client/Kart.gltf"}),
        commands.save(),
        commands.saveAndClose(),
        commands.openScene(TechEngine::ResourceId{0x5C}),
        commands.saveAndOpen(TechEngine::ResourceId{0x5C}),
        commands.setStartupScene(TechEngine::ResourceId{0x5C}),
    };

    CHECK(std::ranges::all_of(results, [](const std::error_code& result) {
        return result == TechEngine::SimulationError::CommandQueueClosed;
    }));
    CHECK(TechEngineTests::AppTestAccess::scene(app).getRoots().empty());
}

TEST_CASE("save and save and close reach the live scene through the running simulation", "[editor][edit][commands][save][integration][os]") {
    const TechEngineTests::ScratchDirectory scratch{"editorCommandsSave"};
    constexpr TechEngine::ResourceId sceneId{0x5a5a5a5a00000002};
    constexpr std::string_view scenePath = "project://Saved.tescene";
    CommandsAppProbe app;
    app.mountProject(scratch.root());
    app.session.setSceneFile({sceneId, std::string(scenePath)});
    EditorCommands commands{app, app.session, app.getRegistry(), app.getFiles(), app.getResources(), app.getSceneHandle(), app.assets, app.project, app.tasks, app.assetEditor};
    bool startedInTime = false;
    std::vector<bool> stepsInTime;
    std::vector<EditorSnapshot> steps;
    bool stoppedAfterSave = true;
    bool stoppedAfterSaveAndClose = false;

    std::jthread controller{[&] {
        startedInTime = waitForStartup(app);
        int expected = 0;
        const auto step = [&] {
            expected++;
            EditorSnapshot snapshot;
            stepsInTime.push_back(app.waitForPublishes(expected, snapshot));
            steps.push_back(snapshot);
        };
        if (startedInTime) {
            commands.create(Entity{});
            step();
            commands.save();
            step();
            stoppedAfterSave = app.isStopRequested();
            commands.create(Entity{});
            step();
            commands.saveAndClose();
            step();
            stoppedAfterSaveAndClose = app.isStopRequested();
        }
        app.requestStop();
    }};
    REQUIRE(app.run() == 0);
    controller.join();

    REQUIRE(startedInTime);
    REQUIRE(steps.size() == 4);
    CHECK(std::ranges::all_of(stepsInTime, [](const bool inTime) {
        return inTime;
    }));
    CHECK(steps[0].hasUnsavedEdits());
    CHECK_FALSE(steps[1].hasUnsavedEdits());
    CHECK(steps[1].savedRevision == steps[0].editRevision);
    CHECK_FALSE(stoppedAfterSave);
    CHECK(steps[2].hasUnsavedEdits());
    CHECK_FALSE(steps[3].hasUnsavedEdits());
    CHECK(stoppedAfterSaveAndClose);

    std::vector<std::byte> bytes;
    REQUIRE(app.getFiles().read(scenePath, bytes) == std::error_code{});
    std::vector<std::byte> expectedBytes;
    TechEngine::SceneAsset{sceneId}.write(TechEngineTests::AppTestAccess::scene(app), expectedBytes);
    CHECK(bytes == expectedBytes);
    CHECK(TechEngineTests::AppTestAccess::scene(app).getRoots().size() == 2);
}
