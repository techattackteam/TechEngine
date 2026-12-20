#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/assets/CreateSceneCommand.hpp>

#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::AssetIndex;
using TechEngine::AssetRecord;
using TechEngine::CreateSceneCommand;
using TechEngine::ListedEntry;
using TechEngine::SceneCreateRequest;
using TechEngineTests::ScratchDirectory;

static constexpr std::string_view SCENE_ASSETS_ROOT = "project://assets";
static constexpr std::string_view CLIENT_FOLDER = "project://assets/client";
static constexpr std::string_view COMMON_FOLDER = "project://assets/common";
static constexpr std::string_view SERVER_FOLDER = "project://assets/server";
static const TechEngine::Vec3 CAMERA_FORWARD = TechEngine::Vec3(0.0f, 0.0f, -1.0f);

static void registerSceneComponents(TechEngine::ComponentRegistry& registry) {
    registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
    registry.registerComponent<TechEngine::Transform>(TechEngine::Transform::tag);
    registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
    registry.registerComponent<TechEngine::MeshRenderer>(TechEngine::MeshRenderer::tag);
    registry.registerComponent<TechEngine::Camera, &TechEngine::Camera::main>(TechEngine::Camera::tag);
    registry.registerComponent<TechEngine::DirectionalLight, &TechEngine::DirectionalLight::sun>(TechEngine::DirectionalLight::tag);
}

class SceneScratch {
public:
    AssetIndex index;

    explicit SceneScratch(const std::string_view name) : m_scratch(name), m_files(m_mounts) {
        m_scratch.makeDirectory("assets/common");
        m_scratch.makeDirectory("assets/client");
        m_scratch.makeDirectory("assets/server");
        m_mounts.mount("project", m_scratch.root());
        registerSceneComponents(m_registry);
    }

    const ScratchDirectory& scratch() const {
        return m_scratch;
    }

    TechEngine::FileAccess& files() {
        return m_files;
    }

    const TechEngine::Scene& liveScene() const {
        return m_scene;
    }

    void buildIndex() {
        REQUIRE(index.build(m_files, SCENE_ASSETS_ROOT) == std::error_code{});
    }

    void create(const std::string_view folder, const std::string_view name) {
        SceneCreateRequest request;
        request.folder = std::string(folder);
        request.name = std::string(name);
        CreateSceneCommand command{m_files, index, m_registry, std::move(request)};
        command.apply(m_scene);
    }

    std::size_t sceneCount() const {
        return static_cast<std::size_t>(std::ranges::count(index.getRecords(), TechEngine::SCENE_TYPE_TAG, &AssetRecord::typeTag));
    }

    bool findByPath(const std::string_view path, AssetRecord& out) const {
        const auto found = std::ranges::find(index.getRecords(), path, &AssetRecord::path);
        if (found == index.getRecords().end()) {
            return false;
        }
        out = *found;
        return true;
    }

private:
    ScratchDirectory m_scratch;
    TechEngine::MountTable m_mounts;
    TechEngine::FileAccess m_files;

    TechEngine::ComponentRegistry m_registry;
    TechEngine::Scene m_scene{m_registry};
};

static std::string under(const std::string_view folder, const std::string_view relative) {
    return std::string(folder) + "/" + std::string(relative);
}

static bool isListed(const AssetIndex& index, const std::string_view path) {
    return std::ranges::find(index.getListing(), path, &ListedEntry::path) != index.getListing().end();
}

static bool findRootNamed(const TechEngine::Scene& scene, const std::string_view name, TechEngine::Entity& out) {
    for (const TechEngine::Entity root: scene.getRoots()) {
        if (scene.getComponent<TechEngine::Name>(root).value == name) {
            out = root;
            return true;
        }
    }
    return false;
}

static TechEngine::Vec3 forwardOf(const TechEngine::Scene& scene, const TechEngine::Entity entity) {
    return scene.getComponent<TechEngine::Transform>(entity).getLocal().rotation * CAMERA_FORWARD;
}

static void checkNewScene(const TechEngine::Scene& scene) {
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
    CHECK_FALSE(scene.hasComponent<TechEngine::DirectionalLight>(camera));

    TechEngine::Entity sun;
    REQUIRE(findRootNamed(scene, "Sun", sun));
    REQUIRE(scene.hasComponent<TechEngine::DirectionalLight>(sun));
    CHECK(scene.getComponent<TechEngine::DirectionalLight>(sun).sun);
    CHECK_FALSE(scene.hasComponent<TechEngine::Camera>(sun));
}

static void readScene(TechEngine::FileAccess& files, const std::string_view path, TechEngine::Scene& out, TechEngine::ResourceId& id) {
    std::vector<std::byte> bytes;
    REQUIRE(files.read(path, bytes) == std::error_code{});
    TechEngine::SceneAsset asset;
    REQUIRE(asset.read(bytes, out) == std::error_code{});
    id = asset.id;
}

TEST_CASE("a scene's output path is its folder, its name, the suffix and the scene extension", "[editor][edit][scene]") {
    CHECK(CreateSceneCommand::outputPath(CLIENT_FOLDER, "New Scene", 0) == under(CLIENT_FOLDER, "New Scene.tescene"));
    CHECK(CreateSceneCommand::outputPath(CLIENT_FOLDER, "New Scene", 1) == under(CLIENT_FOLDER, "New Scene_1.tescene"));
    CHECK(CreateSceneCommand::outputPath(CLIENT_FOLDER, "Old.Level", 2) == under(CLIENT_FOLDER, "Old.Level_2.tescene"));
    CHECK(CreateSceneCommand::outputPath(under(COMMON_FOLDER, "Levels/Arena"), "Arena", 0) == under(COMMON_FOLDER, "Levels/Arena/Arena.tescene"));
}

TEST_CASE("the new scene holds Main Camera, set back and looking at the origin, and Sun, tilted down", "[editor][edit][scene]") {
    TechEngine::ComponentRegistry registry;
    registerSceneComponents(registry);
    constexpr TechEngine::ResourceId id{0x05CE4E0000000001};
    std::vector<std::byte> bytes;

    CreateSceneCommand::writeNewScene(registry, id, bytes);

    TechEngine::Scene scene(registry);
    TechEngine::SceneAsset asset;
    REQUIRE(asset.read(bytes, scene) == std::error_code{});
    CHECK(asset.id == id);
    checkNewScene(scene);

    TechEngine::Entity camera;
    REQUIRE(findRootNamed(scene, "Main Camera", camera));
    const TechEngine::Vec3 cameraPosition = scene.getComponent<TechEngine::Transform>(camera).getLocal().position;
    REQUIRE(glm::length(cameraPosition) > 0.0f);
    CHECK(glm::dot(forwardOf(scene, camera), glm::normalize(-cameraPosition)) > 0.999f);

    TechEngine::Entity sun;
    REQUIRE(findRootNamed(scene, "Sun", sun));
    CHECK(forwardOf(scene, sun).y < 0.0f);

    SECTION("the same id writes the same bytes") {
        std::vector<std::byte> again;
        CreateSceneCommand::writeNewScene(registry, id, again);
        CHECK(again == bytes);
    }
}

TEST_CASE("a created scene is written at its name, indexed and listed at once, under a new id, and the open scene is left as it was", "[editor][edit][scene][os]") {
    SceneScratch env{"sceneCreates"};
    env.buildIndex();
    const std::uint64_t revision = env.index.getListingRevision();

    env.create(CLIENT_FOLDER, "New Scene");

    AssetRecord record;
    REQUIRE(env.findByPath(under(CLIENT_FOLDER, "New Scene.tescene"), record));
    CHECK(record.typeTag == TechEngine::SCENE_TYPE_TAG);
    CHECK(record.side == TechEngine::Side::Client);
    CHECK(record.id.valid());
    CHECK(isListed(env.index, under(CLIENT_FOLDER, "New Scene.tescene")));
    CHECK(env.index.getListingRevision() == revision + 1);
    CHECK(env.liveScene().getRoots().empty());

    TechEngine::ComponentRegistry readRegistry;
    registerSceneComponents(readRegistry);
    TechEngine::Scene written(readRegistry);
    TechEngine::ResourceId writtenId;
    readScene(env.files(), under(CLIENT_FOLDER, "New Scene.tescene"), written, writtenId);
    CHECK(writtenId == record.id);
    checkNewScene(written);
}

TEST_CASE("a scene whose name is taken takes the first free suffix, and each create has its own id", "[editor][edit][scene][os]") {
    SceneScratch env{"sceneTakesNextName"};
    env.buildIndex();

    env.create(CLIENT_FOLDER, "New Scene");
    env.create(CLIENT_FOLDER, "New Scene");
    env.create(CLIENT_FOLDER, "New Scene");

    AssetRecord first;
    AssetRecord second;
    AssetRecord third;
    REQUIRE(env.findByPath(under(CLIENT_FOLDER, "New Scene.tescene"), first));
    REQUIRE(env.findByPath(under(CLIENT_FOLDER, "New Scene_1.tescene"), second));
    REQUIRE(env.findByPath(under(CLIENT_FOLDER, "New Scene_2.tescene"), third));
    CHECK(first.id != second.id);
    CHECK(second.id != third.id);
    CHECK(first.id != third.id);
    CHECK(env.sceneCount() == 3);

    SECTION("a gap is filled first") {
        std::filesystem::remove(env.scratch().root() / "assets" / "client" / "New Scene_1.tescene");

        env.create(CLIENT_FOLDER, "New Scene");

        AssetRecord refilled;
        REQUIRE(env.findByPath(under(CLIENT_FOLDER, "New Scene_1.tescene"), refilled));
        CHECK(refilled.id != second.id);
        CHECK_FALSE(std::filesystem::exists(env.scratch().root() / "assets" / "client" / "New Scene_3.tescene"));
    }
}

TEST_CASE("a file that is not a scene still takes the name, and is left as it was", "[editor][edit][scene][os]") {
    SceneScratch env{"sceneSkipsForeignFile"};
    env.scratch().writeFile("assets/client/New Scene.tescene", "not a scene");
    env.buildIndex();

    env.create(CLIENT_FOLDER, "New Scene");

    AssetRecord record;
    REQUIRE(env.findByPath(under(CLIENT_FOLDER, "New Scene_1.tescene"), record));
    CHECK(record.typeTag == TechEngine::SCENE_TYPE_TAG);
    std::vector<std::byte> bytes;
    REQUIRE(env.files().read(under(CLIENT_FOLDER, "New Scene.tescene"), bytes) == std::error_code{});
    CHECK(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == "not a scene");
}

TEST_CASE("a scene created in a common subfolder is indexed with its side", "[editor][edit][scene][os]") {
    SceneScratch env{"sceneInCommonSubfolder"};
    env.scratch().makeDirectory("assets/common/Levels");
    env.buildIndex();

    env.create(under(COMMON_FOLDER, "Levels"), "Arena");

    AssetRecord record;
    REQUIRE(env.findByPath(under(COMMON_FOLDER, "Levels/Arena.tescene"), record));
    CHECK(record.side == TechEngine::Side::Common);
}

TEST_CASE("an invalid scene name writes nothing and leaves the listing as it was", "[editor][edit][scene][os]") {
    SceneScratch env{"sceneRefusesName"};
    env.buildIndex();
    const std::uint64_t revision = env.index.getListingRevision();

    env.create(CLIENT_FOLDER, "");
    env.create(CLIENT_FOLDER, "Levels/Arena");
    env.create(CLIENT_FOLDER, "Arena.");

    CHECK(env.sceneCount() == 0);
    CHECK(env.index.getListingRevision() == revision);
    CHECK(std::filesystem::is_empty(env.scratch().root() / "assets" / "client"));
}

TEST_CASE("a scene in a server folder writes nothing and leaves the listing as it was", "[editor][edit][scene][os]") {
    SceneScratch env{"sceneRefusesServer"};
    env.scratch().makeDirectory("assets/server/Levels");
    env.buildIndex();
    const std::uint64_t revision = env.index.getListingRevision();

    env.create(SERVER_FOLDER, "New Scene");
    env.create(under(SERVER_FOLDER, "Levels"), "New Scene");

    CHECK(env.sceneCount() == 0);
    CHECK(env.index.getListingRevision() == revision);
    CHECK_FALSE(std::filesystem::exists(env.scratch().root() / "assets" / "server" / "New Scene.tescene"));
    CHECK(std::filesystem::is_empty(env.scratch().root() / "assets" / "server" / "Levels"));
}
