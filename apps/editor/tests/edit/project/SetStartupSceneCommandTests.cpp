#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <edit/project/SetStartupSceneCommand.hpp>
#include <edit/session/EditTestScene.hpp>
#include <project/Project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::PROJECT_MANIFEST_PATH;
using TechEngine::ResourceId;
using TechEngine::Role;
using TechEngineTests::assetBytes;
using TechEngineTests::writeBytes;

static constexpr ResourceId FIRST_SCENE_ID{0x57A2700000000001};
static constexpr ResourceId COMMON_SCENE_ID{0x57A2700000000002};
static constexpr ResourceId CLIENT_SCENE_ID{0x57A2700000000003};
static constexpr ResourceId SERVER_SCENE_ID{0x57A2700000000004};
static constexpr ResourceId MESH_ID{0x57A2700000000005};
static constexpr ResourceId UNINDEXED_ID{0x57A2700000000006};
static constexpr ResourceId SETTINGS_ID{0x57A2700000000007};
static constexpr std::string_view MANIFEST = "name = \"Startup\"\n\n[export.client]\nstartupScene = \"0x57a2700000000001\"\n\n[settings]\nrenderer = \"0x57a2700000000007\"\n";

class StartupSceneFixture {
public:
    TechEngineTests::ScratchDirectory scratch;
    TechEngine::MountTable mounts;
    TechEngine::FileAccess files{mounts};
    TechEngine::AssetIndex index;
    TechEngine::Project project;
    TechEngineTests::EditTestScene edit;

    explicit StartupSceneFixture(const std::string_view name) : scratch(name) {
        mounts.mount("project", scratch.root());
        writeBytes(scratch, "assets/common/First.tescene", assetBytes(TechEngine::SCENE_KIND, FIRST_SCENE_ID, "scene"));
        writeBytes(scratch, "assets/common/Second.tescene", assetBytes(TechEngine::SCENE_KIND, COMMON_SCENE_ID, "scene"));
        writeBytes(scratch, "assets/client/Menu.tescene", assetBytes(TechEngine::SCENE_KIND, CLIENT_SCENE_ID, "scene"));
        writeBytes(scratch, "assets/server/Arena.tescene", assetBytes(TechEngine::SCENE_KIND, SERVER_SCENE_ID, "scene"));
        writeBytes(scratch, "assets/client/Crate.temesh", assetBytes(TechEngine::MESH_KIND, MESH_ID, "mesh"));
        scratch.writeFile("project.toml", MANIFEST);
        REQUIRE(project.load(files, PROJECT_MANIFEST_PATH) == std::error_code{});
        REQUIRE(index.build(files, "project://assets") == std::error_code{});
    }

    void setStartupScene(const ResourceId id) {
        TechEngine::SetStartupSceneCommand command{project, files, index, id};
        command.apply(edit.scene);
    }

    ResourceId startupScene() const {
        return project.getExportStartupScene(Role::Client);
    }

    TechEngine::Project reload() const {
        TechEngine::Project reloaded;
        REQUIRE(reloaded.load(files, PROJECT_MANIFEST_PATH) == std::error_code{});
        return reloaded;
    }

    std::vector<std::byte> manifestBytes() const {
        std::vector<std::byte> bytes;
        REQUIRE(files.read(PROJECT_MANIFEST_PATH, bytes) == std::error_code{});
        return bytes;
    }
};

static bool logged(const TechEngineTests::LogCaptureGuard& logs, const TechEngine::Level level) {
    return std::ranges::any_of(logs.getRecords(), [level](const TechEngine::StoredLogRecord& record) {
        return record.level == level;
    });
}

TEST_CASE("setting the startup scene writes its id to project.toml, keeps the rest of it, and edits no scene", "[editor][edit][startup][os]") {
    StartupSceneFixture fixture{"setStartupScene"};
    ResourceId id;

    SECTION("a common scene") {
        id = COMMON_SCENE_ID;
    }

    SECTION("a client scene") {
        id = CLIENT_SCENE_ID;
    }

    fixture.setStartupScene(id);

    CHECK(fixture.startupScene() == id);
    const TechEngine::Project reloaded = fixture.reload();
    CHECK(reloaded.getExportStartupScene(Role::Client) == id);
    CHECK(reloaded.name() == "Startup");
    CHECK(reloaded.getSystemSettings(TechEngine::RENDERER_SETTINGS_SYSTEM) == SETTINGS_ID);
    CHECK_FALSE(fixture.edit.session.hasUnsavedEdits());
}

TEST_CASE("a failed save keeps the old startup scene in the project and in project.toml, and a later set succeeds", "[editor][edit][startup][os]") {
    StartupSceneFixture fixture{"setStartupSceneFailedSave"};
    const std::vector<std::byte> before = fixture.manifestBytes();
    // A folder where the write puts its temporary file makes it fail with project.toml still in place.
    const std::filesystem::path blocker = fixture.scratch.makeDirectory("project.toml.tewrite");
    {
        const TechEngineTests::LogCaptureGuard logs;

        fixture.setStartupScene(COMMON_SCENE_ID);

        CHECK(logged(logs, TechEngine::Level::Error));
    }
    CHECK(fixture.startupScene() == FIRST_SCENE_ID);
    CHECK(fixture.manifestBytes() == before);

    REQUIRE(std::filesystem::remove(blocker));
    fixture.setStartupScene(COMMON_SCENE_ID);

    CHECK(fixture.startupScene() == COMMON_SCENE_ID);
    CHECK(fixture.reload().getExportStartupScene(Role::Client) == COMMON_SCENE_ID);
}

TEST_CASE("an id that is not an indexed client or common scene is refused, and project.toml is not written", "[editor][edit][startup][os]") {
    StartupSceneFixture fixture{"setStartupSceneRefused"};
    const std::vector<std::byte> before = fixture.manifestBytes();
    const TechEngineTests::LogCaptureGuard logs;

    SECTION("a server scene") {
        fixture.setStartupScene(SERVER_SCENE_ID);
    }

    SECTION("an asset of another type") {
        fixture.setStartupScene(MESH_ID);
    }

    SECTION("an id no file holds") {
        fixture.setStartupScene(UNINDEXED_ID);
    }

    SECTION("a null id") {
        fixture.setStartupScene(ResourceId{});
    }

    CHECK(fixture.startupScene() == FIRST_SCENE_ID);
    CHECK(fixture.manifestBytes() == before);
    CHECK(logged(logs, TechEngine::Level::Warn));
}
