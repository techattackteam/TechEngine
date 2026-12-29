#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/files/FileError.hpp>

#include <assets/index/AssetPaths.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <string>
#include <system_error>
#include <vector>

using TechEngine::AssetPaths;
using TechEngine::FileError;
using TechEngine::ShaderStage;
using TechEngine::Side;

TEST_CASE("a name is valid unless a file name cannot hold it", "[editor][assets][paths]") {
    CHECK(AssetPaths::isValidName("Material"));
    CHECK(AssetPaths::isValidName("Red Brick"));
    CHECK(AssetPaths::isValidName("Old.Brick"));
    CHECK(AssetPaths::isValidName("Brick_2"));
    CHECK(AssetPaths::isValidName(".hidden"));

    CHECK_FALSE(AssetPaths::isValidName(""));
    CHECK_FALSE(AssetPaths::isValidName("Walls/Brick"));
    CHECK_FALSE(AssetPaths::isValidName("Walls\\Brick"));
    CHECK_FALSE(AssetPaths::isValidName("C:Brick"));
    CHECK_FALSE(AssetPaths::isValidName("Brick*"));
    CHECK_FALSE(AssetPaths::isValidName("Brick?"));
    CHECK_FALSE(AssetPaths::isValidName("\"Brick\""));
    CHECK_FALSE(AssetPaths::isValidName("<Brick>"));
    CHECK_FALSE(AssetPaths::isValidName("Brick|Wall"));
    CHECK_FALSE(AssetPaths::isValidName("Brick\t"));
    CHECK_FALSE(AssetPaths::isValidName(std::string("Bri\0ck", 6)));
    CHECK_FALSE(AssetPaths::isValidName("Brick."));
    CHECK_FALSE(AssetPaths::isValidName("Brick "));
    CHECK_FALSE(AssetPaths::isValidName("."));
    CHECK_FALSE(AssetPaths::isValidName(".."));
}

TEST_CASE("a name is the last part of a path with its extension kept", "[editor][assets][paths]") {
    CHECK(AssetPaths::nameOf("project://assets/client/Sponza.gltf") == "Sponza.gltf");
    CHECK(AssetPaths::nameOf("project://assets/client/Sponza") == "Sponza");
    CHECK(AssetPaths::nameOf("project://assets/v1.2/Crate") == "Crate");
    CHECK(AssetPaths::nameOf("Sky.hdr") == "Sky.hdr");
    CHECK(AssetPaths::nameOf("project://assets/client/") == "");
    CHECK(AssetPaths::nameOf("") == "");
}

TEST_CASE("a stem is the last part of a path without its extension", "[editor][assets][paths]") {
    CHECK(AssetPaths::stemOf("project://assets/client/Sponza.gltf") == "Sponza");
    CHECK(AssetPaths::stemOf("project://assets/client/Old.Town.fbx") == "Old.Town");
    CHECK(AssetPaths::stemOf("project://assets/v1.2/Crate") == "Crate");
    CHECK(AssetPaths::stemOf("project://assets/client/.hidden") == ".hidden");
    CHECK(AssetPaths::stemOf("Sky.hdr") == "Sky");
    CHECK(AssetPaths::stemOf("project://assets/client/") == "");
    CHECK(AssetPaths::stemOf("") == "");
}

TEST_CASE("a path's folder is everything before its last slash", "[editor][assets][paths]") {
    CHECK(AssetPaths::folderOf("project://assets/client/Sponza.gltf") == "project://assets/client");
    CHECK(AssetPaths::folderOf("project://assets/v1.2/Crate") == "project://assets/v1.2");
    CHECK(AssetPaths::folderOf("Sky.hdr") == "");
    CHECK(AssetPaths::folderOf("") == "");
}

TEST_CASE("a path is at or under a root when it is the root or sits below one of its slashes", "[editor][assets][paths]") {
    CHECK(AssetPaths::isAtOrUnder("project://assets/common", "project://assets/common"));
    CHECK(AssetPaths::isAtOrUnder("project://assets/common/Kart", "project://assets/common"));
    CHECK(AssetPaths::isAtOrUnder("project://assets/common/Kart/Kart.temodel", "project://assets/common"));

    CHECK_FALSE(AssetPaths::isAtOrUnder("project://assets/common-old", "project://assets/common"));
    CHECK_FALSE(AssetPaths::isAtOrUnder("project://assets/commonKart.temodel", "project://assets/common"));
    CHECK_FALSE(AssetPaths::isAtOrUnder("project://assets", "project://assets/common"));
    CHECK_FALSE(AssetPaths::isAtOrUnder("engine://assets/common", "project://assets/common"));
    CHECK_FALSE(AssetPaths::isAtOrUnder("", "project://assets"));
}

TEST_CASE("joining puts one slash between a folder and a name, and none after an empty folder", "[editor][assets][paths]") {
    CHECK(AssetPaths::join("project://assets/client", "Brick") == "project://assets/client/Brick");
    CHECK(AssetPaths::join("", "Brick") == "Brick");
    CHECK(AssetPaths::join(AssetPaths::folderOf("project://assets/client/Sky.hdr"), "Dusk") == "project://assets/client/Dusk");
}

TEST_CASE("a suffix of 0 adds nothing, and any other suffix is appended after an underscore", "[editor][assets][paths]") {
    CHECK(AssetPaths::withSuffix("Brick", 0) == "Brick");
    CHECK(AssetPaths::withSuffix("Brick", 1) == "Brick_1");
    CHECK(AssetPaths::withSuffix("Brick", 12) == "Brick_12");
    CHECK(AssetPaths::withSuffix("Brick_1", 1) == "Brick_1_1");
    CHECK(AssetPaths::withSuffix("Old.Brick", 2) == "Old.Brick_2");
}

TEST_CASE("an extension is the file name's part from its last dot, in lower case", "[editor][assets][paths]") {
    CHECK(AssetPaths::lowerExtensionOf("project://assets/client/Forward.glsl") == ".glsl");
    CHECK(AssetPaths::lowerExtensionOf("project://assets/client/Forward.GLSL") == ".glsl");
    CHECK(AssetPaths::lowerExtensionOf("project://assets/client/Sky.Final.HDR") == ".hdr");
    CHECK(AssetPaths::lowerExtensionOf("Sky.hdr") == ".hdr");
    CHECK(AssetPaths::lowerExtensionOf("project://assets/v1.2/Crate") == "");
    CHECK(AssetPaths::lowerExtensionOf("project://assets/client/Crate") == "");
    CHECK(AssetPaths::lowerExtensionOf("") == "");
}

TEST_CASE("a side is the folder right under assets/, and only the three side names count", "[editor][assets][paths]") {
    Side side = Side::Common;
    REQUIRE(AssetPaths::sideOf("assets/client/Shaders/Forward.glsl", side));
    CHECK(side == Side::Client);
    REQUIRE(AssetPaths::sideOf("assets/server/Rules.tescene", side));
    CHECK(side == Side::Server);
    REQUIRE(AssetPaths::sideOf("assets/common/Sky.hdr", side));
    CHECK(side == Side::Common);

    side = Side::Server;
    CHECK_FALSE(AssetPaths::sideOf("assets/Sky.hdr", side));
    CHECK_FALSE(AssetPaths::sideOf("assets/client", side));
    CHECK_FALSE(AssetPaths::sideOf("assets/Client/Sky.hdr", side));
    CHECK_FALSE(AssetPaths::sideOf("assets/shared/Sky.hdr", side));
    CHECK_FALSE(AssetPaths::sideOf("Shaders/client/Forward.glsl", side));
    CHECK_FALSE(AssetPaths::sideOf("project://assets/client/Sky.hdr", side));
    CHECK_FALSE(AssetPaths::sideOf("", side));
    CHECK(side == Side::Server);
}

TEST_CASE("a side folder is assets/ and the side's name, and empty off the sides", "[editor][assets][paths]") {
    CHECK(AssetPaths::sideFolderOf("assets/client/Shaders/Forward.glsl") == "assets/client");
    CHECK(AssetPaths::sideFolderOf("assets/common/Sky.hdr") == "assets/common");
    CHECK(AssetPaths::sideFolderOf("assets/server/Rules/Kart.tescene") == "assets/server");
    CHECK(AssetPaths::sideFolderOf("assets/Sky.hdr") == "");
    CHECK(AssetPaths::sideFolderOf("assets/shared/Sky.hdr") == "");
    CHECK(AssetPaths::sideFolderOf("") == "");
}

TEST_CASE("a file beside a source takes the source's stem or a typed name, then the suffix and the extension", "[editor][assets][paths]") {
    CHECK(AssetPaths::besideSource("project://assets/client/Sky.hdr", "", 0, ".tetexture") == "project://assets/client/Sky.tetexture");
    CHECK(AssetPaths::besideSource("project://assets/client/Sky.hdr", "", 2, ".tetexture") == "project://assets/client/Sky_2.tetexture");
    CHECK(AssetPaths::besideSource("engine://assets/client/Forward.glsl", "Opaque", 1, ".teshader") == "engine://assets/client/Opaque_1.teshader");
    CHECK(AssetPaths::besideSource("Forward.glsl", "", 0, ".teshader") == "Forward.teshader");
}

TEST_CASE("a shader source's stage is the extension before .glsl, in any case", "[editor][assets][paths][shader]") {
    ShaderStage stage = ShaderStage::Fragment;
    REQUIRE(AssetPaths::shaderStageOf("engine://assets/client/shaders/Forward.vert.glsl", stage));
    CHECK(stage == ShaderStage::Vertex);
    REQUIRE(AssetPaths::shaderStageOf("assets/client/Forward.frag.glsl", stage));
    CHECK(stage == ShaderStage::Fragment);
    REQUIRE(AssetPaths::shaderStageOf("assets/client/Forward.VERT.GLSL", stage));
    CHECK(stage == ShaderStage::Vertex);
    REQUIRE(AssetPaths::shaderStageOf("assets/client/My.Forward.frag.glsl", stage));
    CHECK(stage == ShaderStage::Fragment);
    REQUIRE(AssetPaths::shaderStageOf("assets/client/Tiles.comp.glsl", stage));
    CHECK(stage == ShaderStage::Compute);

    ShaderStage untouched = ShaderStage::Fragment;
    CHECK_FALSE(AssetPaths::shaderStageOf("assets/client/ForwardCommon.glsl", untouched));
    CHECK_FALSE(AssetPaths::shaderStageOf("assets/client/Forward.lit.glsl", untouched));
    CHECK_FALSE(AssetPaths::shaderStageOf("assets/client/Forward.vert", untouched));
    CHECK_FALSE(AssetPaths::shaderStageOf("assets/client/Forward.vert.txt", untouched));
    CHECK_FALSE(AssetPaths::shaderStageOf("assets/client.vert/Forward.glsl", untouched));
    CHECK_FALSE(AssetPaths::shaderStageOf("", untouched));
    CHECK(untouched == ShaderStage::Fragment);
}

TEST_CASE("a shader's name is its stage source's name without the stage, or the stem of a name with no stage", "[editor][assets][paths][shader]") {
    CHECK(AssetPaths::shaderNameOf("engine://assets/client/shaders/Forward.vert.glsl") == "Forward");
    CHECK(AssetPaths::shaderNameOf("assets/client/Forward.frag.glsl") == "Forward");
    CHECK(AssetPaths::shaderNameOf("assets/client/My.Forward.frag.glsl") == "My.Forward");
    CHECK(AssetPaths::shaderNameOf("assets/client/Tiles.comp.glsl") == "Tiles");
    CHECK(AssetPaths::shaderNameOf("assets/client/ForwardCommon.glsl") == "ForwardCommon");
    CHECK(AssetPaths::shaderNameOf("assets/client/Forward.lit.glsl") == "Forward.lit");
}

TEST_CASE("each stage's source sits beside a stage source under the same name, and a stage source is its own", "[editor][assets][paths][shader]") {
    CHECK(AssetPaths::shaderStageSourceOf("engine://assets/client/shaders/Forward.vert.glsl", ShaderStage::Fragment) == "engine://assets/client/shaders/Forward.frag.glsl");
    CHECK(AssetPaths::shaderStageSourceOf("assets/client/Forward.frag.glsl", ShaderStage::Vertex) == "assets/client/Forward.vert.glsl");
    CHECK(AssetPaths::shaderStageSourceOf("assets/client/Forward.vert.glsl", ShaderStage::Vertex) == "assets/client/Forward.vert.glsl");
    CHECK(AssetPaths::shaderStageSourceOf("assets/client/Forward.VERT.GLSL", ShaderStage::Vertex) == "assets/client/Forward.VERT.GLSL");
    CHECK(AssetPaths::shaderStageSourceOf("assets/client/Forward.VERT.GLSL", ShaderStage::Fragment) == "assets/client/Forward.frag.glsl");
    CHECK(AssetPaths::shaderStageSourceOf("Forward.vert.glsl", ShaderStage::Fragment) == "Forward.frag.glsl");
    CHECK(AssetPaths::shaderStageSourceOf("assets/client/Tiles.comp.glsl", ShaderStage::Compute) == "assets/client/Tiles.comp.glsl");
    CHECK(AssetPaths::shaderStageSourceOf("assets/client/Tiles.comp.glsl", ShaderStage::Vertex) == "assets/client/Tiles.vert.glsl");
}

TEST_CASE("the claim takes the first candidate the create does not find taken", "[editor][assets][paths]") {
    std::set<std::string> taken = {"Brick", "Brick_1", "Brick_3"};
    std::vector<std::string> tried;
    const auto candidate = [](const std::uint32_t suffix) {
        return AssetPaths::withSuffix("Brick", suffix);
    };
    const auto create = [&taken, &tried](const std::string& path) -> std::error_code {
        tried.push_back(path);
        if (taken.contains(path)) {
            return FileError::AlreadyExists;
        }
        taken.insert(path);
        return {};
    };
    std::string claimed;

    REQUIRE(AssetPaths::claimFirstFree(candidate, create, claimed) == std::error_code{});

    CHECK(claimed == "Brick_2");
    CHECK(tried == std::vector<std::string>{"Brick", "Brick_1", "Brick_2"});

    SECTION("the next claim moves past the name it just took") {
        std::string next;
        REQUIRE(AssetPaths::claimFirstFree(candidate, create, next) == std::error_code{});
        CHECK(next == "Brick_4");
    }
}

TEST_CASE("the claim stops at the first error that is not AlreadyExists and leaves out as it was", "[editor][assets][paths]") {
    int calls = 0;
    const auto candidate = [](const std::uint32_t suffix) {
        return AssetPaths::withSuffix("Brick", suffix);
    };
    const auto create = [&calls](const std::string&) -> std::error_code {
        calls++;
        if (calls == 1) {
            return FileError::AlreadyExists;
        }
        return FileError::IoError;
    };
    std::string claimed = "untouched";

    CHECK(AssetPaths::claimFirstFree(candidate, create, claimed) == FileError::IoError);

    CHECK(claimed == "untouched");
    CHECK(calls == 2);
}
