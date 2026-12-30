#include <TechEngine/app/App.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/MemoryAssetSource.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/project/OpenSceneCommand.hpp>
#include <edit/project/SaveSceneCommand.hpp>
#include <edit/scene/AssetEditHarness.hpp>
#include <edit/scene/HierarchyCommands.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::FieldValue;
using TechEngine::Mesh;
using TechEngine::MeshRenderer;
using TechEngine::Name;
using TechEngine::OpenSceneCommand;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceState;
using TechEngine::SaveSceneCommand;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngine::SceneBytes;
using TechEngine::SceneFile;
using TechEngine::Transform;

static constexpr ResourceId FIRST_SCENE_ID{0x0BE5CE7E00000001};
static constexpr ResourceId SECOND_SCENE_ID{0x0BE5CE7E00000002};
static constexpr ResourceId BROKEN_SCENE_ID{0x0BE5CE7E0000000B};
static constexpr ResourceId UNINDEXED_SCENE_ID{0x0BE5CE7E0000000C};
static constexpr ResourceId SHARED_MESH_ID{0x0BE53E5400000001};
static constexpr ResourceId FIRST_ONLY_MESH_ID{0x0BE53E5400000002};
static constexpr std::string_view FIRST_SCENE_PATH = "project://First.tescene";
static constexpr std::string_view SECOND_SCENE_PATH = "project://Second.tescene";
static constexpr std::string_view FIRST_SHARED_ROOT = "First shared";
static constexpr std::string_view FIRST_ONLY_ROOT = "First only";
static constexpr std::string_view SECOND_SHARED_ROOT = "Second shared";

struct NamedMeshRoot {
    std::string_view name;
    ResourceId mesh;
};

static std::vector<std::byte> meshBytes(const ResourceId id) {
    Mesh mesh;
    mesh.id = id;
    mesh.positions = {TechEngine::Vec3(-0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.0f, 0.5f, 0.0f)};
    mesh.indices = {0, 1, 2};
    mesh.slots = {TechEngine::MeshSlot{"Slot 0", 0, 3, ResourceId{}}};
    mesh.updateSlotBounds();
    std::vector<std::byte> bytes;
    mesh.write(bytes);
    return bytes;
}

static std::vector<std::byte> sceneBytes(const ResourceId id, const std::vector<NamedMeshRoot>& roots) {
    TechEngine::ComponentRegistry registry;
    TechEngineTests::registerAssetEditComponents(registry);
    Scene source(registry);
    for (const NamedMeshRoot& root: roots) {
        const Entity entity = source.createEntity();
        REQUIRE(entity.valid());
        source.getComponent<Name>(entity).value = std::string(root.name);
        source.addComponent<MeshRenderer>(entity, MeshRenderer{AssetRef<Mesh>{root.mesh, {}}});
    }
    std::vector<std::byte> bytes;
    SceneAsset{id}.write(source, bytes);
    return bytes;
}

static Entity findRoot(const Scene& scene, const std::string_view name) {
    for (const Entity root: scene.getRoots()) {
        if (scene.getComponent<Name>(root).value == name) {
            return root;
        }
    }
    return {};
}

static std::vector<std::string> getRootNames(const Scene& scene) {
    std::vector<std::string> names;
    for (const Entity root: scene.getRoots()) {
        names.push_back(scene.getComponent<Name>(root).value);
    }
    return names;
}

class OpenAppProbe final : public TechEngine::App {
public:
    OpenAppProbe() : App(TechEngine::Role::DedicatedServer) {
    }

    bool isStopRequested() const {
        return stopRequested();
    }

protected:
    void init() override {
    }
};

// Two scenes that share one mesh, the first also holding a mesh of its own, and a scene whose bytes do not parse.
// Nothing is open until a test opens a scene.
class OpenFixture {
private:
    TechEngine::ComponentRegistry m_registry;

public:
    Scene scene{TechEngineTests::registerAssetEditComponents(m_registry)};
    TechEngine::EditSession session;
    TechEngine::JobSystem jobs;
    TechEngineTests::MemoryAssetSource source;
    TechEngine::ResourceCache cache{jobs};
    TechEngine::AssetIndex index;
    ResourceHandle<SceneBytes> sceneHandle;
    TechEngine::MountTable mounts;
    TechEngine::FileAccess files{mounts};
    TechEngine::AssetEditor assetEditor{session, cache, index, files};
    OpenAppProbe app;

    OpenFixture() {
        cache.registerLoader<SceneBytes>(TechEngine::SCENE_KIND, TechEngine::SCENE_TYPE_TAG, &SceneBytes::loadPayload);
        cache.registerLoader<Mesh>(TechEngine::MESH_KIND, TechEngine::MESH_TYPE_TAG, &Mesh::loadPayload);
        cache.registerLoader<TechEngine::Material>(TechEngine::MATERIAL_KIND, TechEngine::MATERIAL_TYPE_TAG, &TechEngine::Material::loadPayload);
        cache.closeLoaders();
        cache.setSource(source);

        addAsset(SHARED_MESH_ID, TechEngine::MESH_TYPE_TAG, TechEngine::Side::Client, "project://Shared.temesh", meshBytes(SHARED_MESH_ID));
        addAsset(FIRST_ONLY_MESH_ID, TechEngine::MESH_TYPE_TAG, TechEngine::Side::Client, "project://FirstOnly.temesh", meshBytes(FIRST_ONLY_MESH_ID));
        addAsset(FIRST_SCENE_ID, TechEngine::SCENE_TYPE_TAG, TechEngine::Side::Common, FIRST_SCENE_PATH, sceneBytes(FIRST_SCENE_ID, {{FIRST_SHARED_ROOT, SHARED_MESH_ID}, {FIRST_ONLY_ROOT, FIRST_ONLY_MESH_ID}}));
        addAsset(SECOND_SCENE_ID, TechEngine::SCENE_TYPE_TAG, TechEngine::Side::Common, SECOND_SCENE_PATH, sceneBytes(SECOND_SCENE_ID, {{SECOND_SHARED_ROOT, SHARED_MESH_ID}}));
        addAsset(BROKEN_SCENE_ID, TechEngine::SCENE_TYPE_TAG, TechEngine::Side::Common, "project://Broken.tescene", TechEngineTests::assetBytes(TechEngine::SCENE_KIND, BROKEN_SCENE_ID, "x"));
    }

    ~OpenFixture() {
        if (sceneHandle.valid()) {
            cache.release(sceneHandle);
        }
        cache.drainFrees();
    }

    OpenFixture(const OpenFixture&) = delete;

    OpenFixture& operator=(const OpenFixture&) = delete;

    const TechEngine::ComponentRegistry& getRegistry() const {
        return m_registry;
    }

    std::error_code open(const ResourceId id) {
        return OpenSceneCommand{session, cache, sceneHandle, index, id}.open(scene);
    }

    std::unique_ptr<OpenSceneCommand> makeOpen(const ResourceId id) {
        return std::make_unique<OpenSceneCommand>(session, cache, sceneHandle, index, id);
    }

    ResourceHandle<Mesh> meshOf(const std::string_view root) const {
        const Entity entity = findRoot(scene, root);
        REQUIRE(scene.contains(entity));
        return scene.getComponent<MeshRenderer>(entity).mesh.handle;
    }

    EditorSnapshot snapshot() const {
        EditorSnapshot out;
        session.buildSnapshot(scene, m_registry, out);
        return out;
    }

private:
    void addAsset(const ResourceId id, const TechEngine::StringId type, const TechEngine::Side side, const std::string_view path, std::vector<std::byte> bytes) {
        TechEngine::AssetRecord record;
        record.id = id;
        record.typeTag = type;
        record.side = side;
        record.path = std::string(path);
        index.add(std::move(record));
        source.addAsset(id, std::move(bytes));
    }
};

TEST_CASE("an open replaces the scene, and a mesh both scenes use is not loaded again", "[editor][edit][open]") {
    OpenFixture fixture;
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    const ResourceHandle<Mesh> shared = fixture.meshOf(FIRST_SHARED_ROOT);
    const ResourceHandle<Mesh> firstOnly = fixture.meshOf(FIRST_ONLY_ROOT);
    const ResourceHandle<SceneBytes> firstHandle = fixture.sceneHandle;

    REQUIRE(fixture.open(SECOND_SCENE_ID) == std::error_code{});

    CHECK(getRootNames(fixture.scene) == std::vector<std::string>{std::string(SECOND_SHARED_ROOT)});
    CHECK(fixture.meshOf(SECOND_SHARED_ROOT) == shared);
    ResourceState state = ResourceState::Pending;
    REQUIRE(fixture.cache.getState(shared, state));
    CHECK(state == ResourceState::Ready);
    CHECK_FALSE(fixture.cache.getState(firstOnly, state));
    CHECK_FALSE(fixture.cache.getState(firstHandle, state));

    std::uint32_t acquires = 0;
    REQUIRE(fixture.cache.getAcquireCount(fixture.sceneHandle, acquires));
    CHECK(acquires == 1);
    SceneFile file;
    REQUIRE(fixture.session.getSceneFile(file));
    CHECK(file.id == SECOND_SCENE_ID);
    CHECK(file.path == SECOND_SCENE_PATH);
}

TEST_CASE("opening the open scene changes nothing", "[editor][edit][open]") {
    OpenFixture fixture;
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    const Entity root = findRoot(fixture.scene, FIRST_SHARED_ROOT);
    fixture.session.recordSceneChange();
    const EditorSnapshot before = fixture.snapshot();
    const ResourceHandle<SceneBytes> handle = fixture.sceneHandle;

    CHECK(fixture.open(FIRST_SCENE_ID) == std::error_code{});

    CHECK(fixture.scene.contains(root));
    CHECK(fixture.sceneHandle == handle);
    const EditorSnapshot after = fixture.snapshot();
    CHECK(after.editRevision == before.editRevision);
    CHECK(after.savedRevision == before.savedRevision);
    CHECK(after.hasUnsavedEdits());
    CHECK(after.sceneRevision == before.sceneRevision);
    std::uint32_t acquires = 0;
    REQUIRE(fixture.cache.getAcquireCount(fixture.sceneHandle, acquires));
    CHECK(acquires == 1);
}

TEST_CASE("a failed open leaves an empty scene, releases the old one, and a save is refused", "[editor][edit][open][save]") {
    OpenFixture fixture;
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    const ResourceHandle<Mesh> firstOnly = fixture.meshOf(FIRST_ONLY_ROOT);

    CHECK(fixture.open(BROKEN_SCENE_ID) != std::error_code{});

    CHECK(fixture.scene.getRoots().empty());
    CHECK_FALSE(fixture.sceneHandle.valid());
    ResourceState state = ResourceState::Pending;
    CHECK_FALSE(fixture.cache.getState(firstOnly, state));
    SceneFile file;
    CHECK_FALSE(fixture.session.getSceneFile(file));
    CHECK(fixture.snapshot().openScene.path.empty());

    fixture.session.recordSceneChange();
    const EditorSnapshot edited = fixture.snapshot();
    SaveSceneCommand save{fixture.session, fixture.files, fixture.assetEditor, fixture.app, TechEngine::AfterSave::KeepOpen};
    save.apply(fixture.scene);
    CHECK(fixture.snapshot().savedRevision == edited.savedRevision);
    CHECK(fixture.snapshot().hasUnsavedEdits());
}

TEST_CASE("an open command that fails logs the scene it could not open", "[editor][edit][open]") {
    const TechEngineTests::LogCaptureGuard logs;
    OpenFixture fixture;
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});

    OpenSceneCommand command{fixture.session, fixture.cache, fixture.sceneHandle, fixture.index, BROKEN_SCENE_ID};
    command.apply(fixture.scene);

    CHECK(fixture.scene.getRoots().empty());
    CHECK(logs.contains("does not open"));
}

TEST_CASE("a scene the index does not hold opens, but with no scene file, so it cannot be saved", "[editor][edit][open]") {
    const TechEngineTests::LogCaptureGuard logs;
    OpenFixture fixture;
    fixture.source.addAsset(UNINDEXED_SCENE_ID, sceneBytes(UNINDEXED_SCENE_ID, {{"Unindexed", SHARED_MESH_ID}}));

    REQUIRE(fixture.open(UNINDEXED_SCENE_ID) == std::error_code{});

    CHECK(getRootNames(fixture.scene) == std::vector<std::string>{"Unindexed"});
    SceneFile file;
    CHECK_FALSE(fixture.session.getSceneFile(file));
    CHECK(logs.contains("not in the asset index"));
}

TEST_CASE("a select or a field edit queued with an entity of the old scene changes nothing after the open", "[editor][edit][open]") {
    OpenFixture fixture;
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    const Entity old = findRoot(fixture.scene, FIRST_SHARED_ROOT);
    REQUIRE(fixture.open(SECOND_SCENE_ID) == std::error_code{});
    const Entity current = findRoot(fixture.scene, SECOND_SHARED_ROOT);
    const float currentX = fixture.scene.getComponent<Transform>(current).getLocal().position.x;
    const EditorSnapshot opened = fixture.snapshot();
    REQUIRE_FALSE(fixture.scene.contains(old));

    SECTION("a select") {
        TechEngine::SelectEntityCommand select{fixture.session, {old}, old, opened.selectionSequence + 1};
        select.apply(fixture.scene);

        CHECK(fixture.session.getSelection().empty());
        CHECK_FALSE(fixture.session.getActive().valid());
    }

    SECTION("a field edit") {
        TechEngine::SetFieldCommand setField{fixture.session, fixture.getRegistry(), {old}, TechEngine::componentTypeId<Transform>(), TechEngineTests::TRANSFORM_POSITION_X_FIELD, FieldValue{5.0f}};
        setField.apply(fixture.scene);

        CHECK(fixture.scene.getComponent<Transform>(current).getLocal().position.x == currentX);
        CHECK(fixture.snapshot().editRevision == opened.editRevision);
        CHECK(fixture.session.getRecords().empty());
    }
}

TEST_CASE("a save with an open target whose write fails keeps the old scene and its edits", "[editor][edit][open][save]") {
    OpenFixture fixture;
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    fixture.session.recordSceneChange();
    const EditorSnapshot edited = fixture.snapshot();

    SaveSceneCommand save{fixture.session, fixture.files, fixture.assetEditor, fixture.app, fixture.makeOpen(SECOND_SCENE_ID)};
    save.apply(fixture.scene);

    CHECK(fixture.scene.contains(findRoot(fixture.scene, FIRST_SHARED_ROOT)));
    const EditorSnapshot after = fixture.snapshot();
    CHECK(after.openScene.id == FIRST_SCENE_ID);
    CHECK(after.hasUnsavedEdits());
    CHECK(after.editRevision == edited.editRevision);
    CHECK(after.sceneRevision == edited.sceneRevision);
}

TEST_CASE("a save with an open target writes the scene, then opens the target", "[editor][edit][open][save][os]") {
    OpenFixture fixture;
    const TechEngineTests::ScratchDirectory scratch{"openSceneAfterSave"};
    fixture.mounts.mount("project", scratch.root());
    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    fixture.session.recordSceneChange();
    const EditorSnapshot edited = fixture.snapshot();

    SaveSceneCommand save{fixture.session, fixture.files, fixture.assetEditor, fixture.app, fixture.makeOpen(SECOND_SCENE_ID)};
    save.apply(fixture.scene);

    CHECK(std::filesystem::exists(scratch.root() / "First.tescene"));
    CHECK(getRootNames(fixture.scene) == std::vector<std::string>{std::string(SECOND_SHARED_ROOT)});
    const EditorSnapshot after = fixture.snapshot();
    CHECK(after.openScene.id == SECOND_SCENE_ID);
    CHECK_FALSE(after.hasUnsavedEdits());
    CHECK(after.sceneRevision == edited.sceneRevision + 1);
    CHECK_FALSE(fixture.app.isStopRequested());
}

TEST_CASE("each open raises the scene revision, a failed one too, but opening the open scene does not", "[editor][edit][open]") {
    OpenFixture fixture;
    const std::uint64_t start = fixture.snapshot().sceneRevision;

    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    CHECK(fixture.snapshot().sceneRevision == start + 1);

    REQUIRE(fixture.open(FIRST_SCENE_ID) == std::error_code{});
    CHECK(fixture.snapshot().sceneRevision == start + 1);

    REQUIRE(fixture.open(SECOND_SCENE_ID) == std::error_code{});
    CHECK(fixture.snapshot().sceneRevision == start + 2);

    REQUIRE(fixture.open(BROKEN_SCENE_ID) != std::error_code{});
    CHECK(fixture.snapshot().sceneRevision == start + 3);
    CHECK(fixture.snapshot().openScene.path.empty());
}
