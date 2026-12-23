#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/camera/FlyCamera.hpp>
#include <edit/session/RememberedScenes.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::FlyCameraPose;
using TechEngine::ProjectError;
using TechEngine::RememberedScenes;
using TechEngine::ResourceId;
using TechEngine::Vec3;

static constexpr std::string_view SCENES_PATH = "project://scenes.toml";
static constexpr ResourceId FIRST_ID{0x0000000000000001};
static constexpr ResourceId SECOND_ID{0xfedcba9876543210};
static constexpr ResourceId THIRD_ID{0x5ce7e00000000003};

class RememberedScenesFixture {
public:
    TechEngineTests::ScratchDirectory scratch;
    TechEngine::MountTable mounts;
    TechEngine::FileAccess files{mounts};

    explicit RememberedScenesFixture(const std::string_view name) : scratch(name) {
        mounts.mount("project", scratch.root());
    }

    std::vector<std::byte> fileBytes() const {
        std::vector<std::byte> bytes;
        REQUIRE(files.read(SCENES_PATH, bytes) == std::error_code{});
        return bytes;
    }
};

static void checkCamera(const RememberedScenes& scenes, const ResourceId scene, const FlyCameraPose& expected) {
    FlyCameraPose pose;
    REQUIRE(scenes.findCamera(scene, pose));
    CHECK(pose.position == expected.position);
    CHECK(pose.yaw == expected.yaw);
    CHECK(pose.pitch == expected.pitch);
}

static TechEngine::AssetRecord sceneRecord(const ResourceId id) {
    return TechEngine::AssetRecord{id, TechEngine::SCENE_TYPE_TAG, TechEngine::Side::Common, "project://assets/common/Scene.tescene"};
}

TEST_CASE("the last opened scene and several cameras come back from the file exactly", "[editor][edit][remembered][os]") {
    const RememberedScenesFixture fixture{"rememberedRoundTrip"};
    TechEngine::FileAccess files{fixture.mounts};
    constexpr float LARGEST = std::numeric_limits<float>::max();
    constexpr float SMALLEST = std::numeric_limits<float>::denorm_min();
    const FlyCameraPose ordinary{Vec3(0.1f, -2.7f, 5.3f), 1.0f / 3.0f, -0.17453292f};
    const FlyCameraPose extreme{Vec3(LARGEST, -LARGEST, SMALLEST), 1234.5678f, 0.0f};
    RememberedScenes saved;
    saved.setLastOpened(SECOND_ID);
    saved.setCamera(FIRST_ID, ordinary);
    saved.setCamera(SECOND_ID, extreme);
    saved.setCamera(THIRD_ID, FlyCameraPose{});

    REQUIRE(saved.save(files, SCENES_PATH) == std::error_code{});
    RememberedScenes loaded;
    REQUIRE(loaded.load(files, SCENES_PATH) == std::error_code{});

    CHECK(loaded.getLastOpened() == SECOND_ID);
    checkCamera(loaded, FIRST_ID, ordinary);
    checkCamera(loaded, SECOND_ID, extreme);
    checkCamera(loaded, THIRD_ID, FlyCameraPose{});
}

TEST_CASE("a missing file and an empty one both load as nothing remembered, over what was held", "[editor][edit][remembered][os]") {
    const RememberedScenesFixture fixture{"rememberedMissing"};
    RememberedScenes scenes;
    scenes.setLastOpened(FIRST_ID);
    scenes.setCamera(FIRST_ID, FlyCameraPose{});

    SECTION("missing") {
    }

    SECTION("empty") {
        fixture.scratch.writeFile("scenes.toml", "");
    }

    SECTION("saved with nothing in it") {
        TechEngine::FileAccess files{fixture.mounts};
        REQUIRE(RememberedScenes{}.save(files, SCENES_PATH) == std::error_code{});
    }

    REQUIRE(scenes.load(fixture.files, SCENES_PATH) == std::error_code{});

    CHECK_FALSE(scenes.getLastOpened().valid());
    FlyCameraPose pose;
    CHECK_FALSE(scenes.findCamera(FIRST_ID, pose));
}

TEST_CASE("a scene has one camera, the last one set, and an unknown scene leaves the caller's pose alone", "[editor][edit][remembered]") {
    RememberedScenes scenes;
    const FlyCameraPose old{Vec3(1.0f), 0.1f, 0.2f};
    const FlyCameraPose newer{Vec3(2.0f), 0.3f, 0.4f};
    scenes.setCamera(FIRST_ID, old);
    scenes.setCamera(SECOND_ID, old);

    scenes.setCamera(FIRST_ID, newer);

    checkCamera(scenes, FIRST_ID, newer);
    checkCamera(scenes, SECOND_ID, old);
    FlyCameraPose untouched = newer;
    CHECK_FALSE(scenes.findCamera(THIRD_ID, untouched));
    CHECK(untouched.position == newer.position);
    CHECK(untouched.yaw == newer.yaw);
    CHECK(untouched.pitch == newer.pitch);
}

TEST_CASE("dropping the missing cameras keeps the indexed scenes' and the last opened id", "[editor][edit][remembered]") {
    RememberedScenes scenes;
    const FlyCameraPose pose{Vec3(3.0f), 0.5f, 0.6f};
    scenes.setLastOpened(SECOND_ID);
    scenes.setCamera(FIRST_ID, pose);
    scenes.setCamera(SECOND_ID, pose);
    scenes.setCamera(THIRD_ID, pose);

    scenes.dropMissingCameras({sceneRecord(THIRD_ID), sceneRecord(FIRST_ID)});

    checkCamera(scenes, FIRST_ID, pose);
    checkCamera(scenes, THIRD_ID, pose);
    FlyCameraPose dropped;
    CHECK_FALSE(scenes.findCamera(SECOND_ID, dropped));
    CHECK(scenes.getLastOpened() == SECOND_ID);

    scenes.dropMissingCameras({});

    CHECK_FALSE(scenes.findCamera(FIRST_ID, dropped));
    CHECK_FALSE(scenes.findCamera(THIRD_ID, dropped));
}

TEST_CASE("a camera written by hand with whole numbers loads", "[editor][edit][remembered][os]") {
    const RememberedScenesFixture fixture{"rememberedIntegers"};
    fixture.scratch.writeFile("scenes.toml", "[cameras.0x0000000000000001]\nposition = [1, -2, 3]\nyaw = 1\npitch = 0\n");
    RememberedScenes scenes;

    REQUIRE(scenes.load(fixture.files, SCENES_PATH) == std::error_code{});

    CHECK_FALSE(scenes.getLastOpened().valid());
    checkCamera(scenes, FIRST_ID, FlyCameraPose{Vec3(1.0f, -2.0f, 3.0f), 1.0f, 0.0f});
}

TEST_CASE("a file that is not TOML is refused and leaves what was held", "[editor][edit][remembered][os]") {
    const RememberedScenesFixture fixture{"rememberedNotToml"};
    fixture.scratch.writeFile("scenes.toml", "lastOpened = \n[[[");
    RememberedScenes scenes;
    scenes.setLastOpened(FIRST_ID);

    CHECK(scenes.load(fixture.files, SCENES_PATH) == ProjectError::ParseFailed);

    CHECK(scenes.getLastOpened() == FIRST_ID);
}

TEST_CASE("a file with a wrong value anywhere is refused whole and leaves what was held", "[editor][edit][remembered][os]") {
    const std::string wrong = GENERATE(
        "lastOpened = 1",
        "lastOpened = \"fedcba9876543210\"",
        "lastOpened = \"0xfedcba987654321\"",
        "lastOpened = \"0xfedcba987654321g\"",
        "cameras = 3",
        "[cameras.notAnId]\nposition = [0.0, 0.0, 0.0]\nyaw = 0.0\npitch = 0.0",
        "[cameras]\n0x0000000000000002 = 3",
        "[cameras.0x0000000000000002]\nyaw = 0.0\npitch = 0.0",
        "[cameras.0x0000000000000002]\nposition = [0.0, 0.0]\nyaw = 0.0\npitch = 0.0",
        "[cameras.0x0000000000000002]\nposition = [0.0, \"up\", 0.0]\nyaw = 0.0\npitch = 0.0",
        "[cameras.0x0000000000000002]\nposition = [0.0, 0.0, 0.0]\npitch = 0.0",
        "[cameras.0x0000000000000002]\nposition = [0.0, 0.0, 0.0]\nyaw = 0.0",
        "[cameras.0x0000000000000002]\nposition = [nan, 0.0, 0.0]\nyaw = 0.0\npitch = 0.0",
        "[cameras.0x0000000000000002]\nposition = [0.0, 0.0, 0.0]\nyaw = -inf\npitch = 0.0",
        "[cameras.0x0000000000000002]\nposition = [0.0, 0.0, 1e39]\nyaw = 0.0\npitch = 0.0");
    CAPTURE(wrong);
    const RememberedScenesFixture fixture{"rememberedWrongSchema"};
    // A correct camera sorted before the wrong one, so a load that kept what it had read so far would show it.
    const std::string correct = "\n[cameras.0x0000000000000001]\nposition = [9.0, 9.0, 9.0]\nyaw = 0.0\npitch = 0.0\n";
    const bool addsCorrect = wrong.starts_with("[cameras.");
    fixture.scratch.writeFile("scenes.toml", addsCorrect ? wrong + correct : wrong);
    const FlyCameraPose held{Vec3(4.0f), 0.7f, 0.8f};
    RememberedScenes scenes;
    scenes.setLastOpened(THIRD_ID);
    scenes.setCamera(FIRST_ID, held);

    CHECK(scenes.load(fixture.files, SCENES_PATH) == ProjectError::SchemaInvalid);

    CHECK(scenes.getLastOpened() == THIRD_ID);
    checkCamera(scenes, FIRST_ID, held);
}

TEST_CASE("a path that cannot be read as a file returns that error and leaves what was held", "[editor][edit][remembered][os]") {
    const RememberedScenesFixture fixture{"rememberedUnreadable"};
    fixture.scratch.makeDirectory("scenes.toml");
    RememberedScenes scenes;
    scenes.setLastOpened(FIRST_ID);

    CHECK(scenes.load(fixture.files, SCENES_PATH) == TechEngine::FileError::IsADirectory);

    CHECK(scenes.getLastOpened() == FIRST_ID);
}

TEST_CASE("a failed save returns its error and keeps the file from before, and a later save replaces it", "[editor][edit][remembered][os]") {
    RememberedScenesFixture fixture{"rememberedFailedSave"};
    RememberedScenes scenes;
    scenes.setLastOpened(FIRST_ID);
    REQUIRE(scenes.save(fixture.files, SCENES_PATH) == std::error_code{});
    const std::vector<std::byte> before = fixture.fileBytes();
    // A folder where the write puts its temporary file makes it fail with scenes.toml still in place.
    const std::filesystem::path blocker = fixture.scratch.makeDirectory("scenes.toml.tewrite");
    scenes.setLastOpened(SECOND_ID);

    const std::error_code failedSave = scenes.save(fixture.files, SCENES_PATH);

    CHECK(failedSave);
    CHECK(fixture.fileBytes() == before);
    REQUIRE(std::filesystem::remove(blocker));
    REQUIRE(scenes.save(fixture.files, SCENES_PATH) == std::error_code{});
    RememberedScenes loaded;
    REQUIRE(loaded.load(fixture.files, SCENES_PATH) == std::error_code{});
    CHECK(loaded.getLastOpened() == SECOND_ID);
}
