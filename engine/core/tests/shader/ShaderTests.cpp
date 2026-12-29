#include <TechEngine/core/assets/ImportBlock.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/testing/MemoryAssetSource.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using TechEngine::ImportBlock;
using TechEngine::ImportSettings;
using TechEngine::ReadError;
using TechEngine::ResourceCache;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceState;
using TechEngine::Shader;
using TechEngine::ShaderStage;
using TechEngine::ShaderStageSource;
using TechEngine::UpAxis;
using TechEngine::Writer;

static constexpr ResourceId SHADER_ASSET_ID{0x7368647200000001};

static Shader makeShader() {
    Shader shader;
    shader.id = SHADER_ASSET_ID;
    shader.importBlock = ImportBlock{"assets/client/Shaders/Forward.vert.glsl", 0, "", ImportSettings{1.0F, UpAxis::Y}};
    shader.stages.push_back(ShaderStageSource{
        ShaderStage::Vertex,
        "assets/client/Shaders/Forward.vert.glsl",
        {"assets/client/Shaders/Common.glsl", "assets/client/Shaders/Lighting/Lobes.glsl"},
        "layout(location = 0) in vec3 position;\nvoid main() {\n    gl_Position = vec4(position, 1.0);\n}\n",
    });
    shader.stages.push_back(ShaderStageSource{
        ShaderStage::Fragment,
        "assets/client/Shaders/Forward.frag.glsl",
        {"assets/client/Shaders/Common.glsl"},
        "out vec4 color;\nvoid main() {\n    color = vec4(1.0);\n}\n",
    });
    return shader;
}

static Shader makeComputeShader() {
    Shader shader;
    shader.id = SHADER_ASSET_ID;
    shader.importBlock = ImportBlock{"assets/client/Shaders/Tiles.comp.glsl", 0, "", ImportSettings{1.0F, UpAxis::Y}};
    shader.stages.push_back(ShaderStageSource{
        ShaderStage::Compute,
        "assets/client/Shaders/Tiles.comp.glsl",
        {"assets/client/Shaders/Common.glsl"},
        "layout(local_size_x = 8) in;\nvoid main() {\n}\n",
    });
    return shader;
}

// Writes stage values as they are, including orders and values that write itself never produces.
static std::vector<std::byte> writeStageValues(const std::vector<std::uint8_t>& stageValues) {
    std::vector<std::byte> bytes;
    Writer writer{bytes};
    ImportBlock{}.writeAssetPrologue(writer, TechEngine::SHADER_KIND, SHADER_ASSET_ID);
    writer.write(static_cast<std::uint32_t>(stageValues.size()));
    for (const std::uint8_t value: stageValues) {
        writer.write(value);
        writer.write(std::string_view{"assets/client/A.glsl"});
        writer.write(std::uint32_t{0});
        writer.write(std::string_view{"void main() {}\n"});
    }
    return bytes;
}

static std::vector<std::byte> writeShader(const Shader& shader) {
    std::vector<std::byte> bytes;
    shader.write(bytes);
    return bytes;
}

class ShaderLoadHarness {
public:
    TechEngine::JobSystem jobs;
    TechEngineTests::MemoryAssetSource source;
    ResourceCache cache{jobs};

    ShaderLoadHarness() {
        cache.setSource(source);
        cache.registerLoader<Shader>(TechEngine::SHADER_KIND, TechEngine::SHADER_TYPE_TAG, &Shader::loadPayload);
    }
};

TEST_CASE("a shader with a vertex and a fragment stage, each with includes, writes and reads back equal", "[core][shader]") {
    const Shader written = makeShader();
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("a shader with one stage, no includes and an empty source writes and reads back equal", "[core][shader]") {
    Shader written = makeShader();
    written.stages.resize(1);
    written.stages[0].includePaths.clear();
    written.stages[0].source.clear();
    Shader loaded = makeShader();

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("a shader whose only stage is compute writes and reads back equal", "[core][shader]") {
    const Shader written = makeComputeShader();
    Shader loaded = makeShader();

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
    REQUIRE(loaded.findStage(ShaderStage::Compute) != nullptr);
    CHECK(loaded.findStage(ShaderStage::Compute)->sourcePath == "assets/client/Shaders/Tiles.comp.glsl");
    CHECK(loaded.findStage(ShaderStage::Vertex) == nullptr);
    CHECK(loaded.findStage(ShaderStage::Fragment) == nullptr);
}

TEST_CASE("read refuses compute beside another stage and leaves the shader as it was", "[core][shader]") {
    std::vector<std::uint8_t> stageValues;

    SECTION("a vertex stage") {
        stageValues = {0, 2};
    }

    SECTION("a fragment stage") {
        stageValues = {1, 2};
    }

    SECTION("both") {
        stageValues = {0, 1, 2};
    }

    SECTION("a second compute stage") {
        stageValues = {2, 2};
    }

    Shader loaded = makeShader();
    REQUIRE(loaded.read(writeStageValues(stageValues)) == ReadError::Malformed);
    CHECK(loaded == makeShader());
}

TEST_CASE("a shader's source keeps every byte, a NUL and bytes above 0x7F included", "[core][shader]") {
    Shader written = makeShader();
    written.stages[1].source = std::string("// caf\xC3\xA9\n\0\x7F\xFF\n", 13);
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    REQUIRE(loaded.stages.size() == 2);
    CHECK(loaded.stages[1].source == written.stages[1].source);
    CHECK(loaded.stages[1].source.size() == 13);
}

TEST_CASE("a shader keeps the order of each stage's include paths", "[core][shader]") {
    Shader written = makeShader();
    written.stages[0].includePaths = {"assets/client/Z.glsl", "assets/client/A.glsl", "assets/client/M.glsl"};
    written.stages[1].includePaths = {"assets/client/M.glsl", "assets/client/Z.glsl"};
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    REQUIRE(loaded.stages.size() == 2);
    CHECK(loaded.stages[0].includePaths == written.stages[0].includePaths);
    CHECK(loaded.stages[1].includePaths == written.stages[1].includePaths);
}

TEST_CASE("findStage finds each stage the shader holds and nothing else", "[core][shader]") {
    Shader shader = makeShader();

    REQUIRE(shader.findStage(ShaderStage::Vertex) != nullptr);
    CHECK(shader.findStage(ShaderStage::Vertex)->sourcePath == "assets/client/Shaders/Forward.vert.glsl");
    REQUIRE(shader.findStage(ShaderStage::Fragment) != nullptr);
    CHECK(shader.findStage(ShaderStage::Fragment)->sourcePath == "assets/client/Shaders/Forward.frag.glsl");
    CHECK(shader.findStage(ShaderStage::Compute) == nullptr);

    shader.stages.resize(1);
    CHECK(shader.findStage(ShaderStage::Fragment) == nullptr);
    CHECK(Shader{}.findStage(ShaderStage::Vertex) == nullptr);
}

TEST_CASE("a shader of 1 MiB writes and reads back equal", "[core][shader]") {
    Shader written = makeShader();
    written.stages[0].source.assign(std::size_t{1} << 20, 'x');
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("read rejects bytes that break the container and leaves the shader untouched", "[core][shader]") {
    std::vector<std::byte> bytes;
    std::error_code expected;

    SECTION("bytes after the last stage") {
        bytes = writeShader(makeShader());
        bytes.push_back(std::byte{0});
        expected = ReadError::Malformed;
    }

    SECTION("bytes cut inside the last stage's source") {
        bytes = writeShader(makeShader());
        bytes.resize(bytes.size() - 1);
        expected = ReadError::Truncated;
    }

    SECTION("bytes cut inside the last stage's include paths") {
        Shader shader = makeShader();
        shader.stages[1].source.clear();
        std::vector<std::byte> full = writeShader(shader);
        full.resize(full.size() - sizeof(std::uint32_t) - 1);
        bytes = std::move(full);
        expected = ReadError::Truncated;
    }

    SECTION("an include count larger than the bytes left, refused before it allocates") {
        std::vector<std::byte> huge;
        Writer writer{huge};
        ImportBlock{}.writeAssetPrologue(writer, TechEngine::SHADER_KIND, SHADER_ASSET_ID);
        writer.write(std::uint32_t{1});
        writer.write(std::uint8_t{0});
        writer.write(std::string_view{"assets/client/A.glsl"});
        writer.write(std::uint32_t{0xFFFFFFFF});
        writer.write(std::string_view{"x"});
        bytes = std::move(huge);
        expected = ReadError::Truncated;
    }

    SECTION("no stages") {
        bytes = writeStageValues({});
        expected = ReadError::Malformed;
    }

    SECTION("more stages than there are") {
        bytes = writeStageValues({0, 1, 2, 2});
        expected = ReadError::Malformed;
    }

    SECTION("an unknown stage") {
        bytes = writeStageValues({3});
        expected = ReadError::Malformed;
    }

    SECTION("the same stage twice") {
        bytes = writeStageValues({0, 0});
        expected = ReadError::Malformed;
    }

    SECTION("the stages out of order") {
        bytes = writeStageValues({1, 0});
        expected = ReadError::Malformed;
    }

    SECTION("a version 1 shader, which held one source and no stages") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::SHADER_KIND.magic, 1});
        writer.write(SHADER_ASSET_ID.value());
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a version 0 shader") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::SHADER_KIND.magic, 0});
        writer.write(SHADER_ASSET_ID.value());
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a newer shader version") {
        std::vector<std::byte> newer;
        Writer writer{newer};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::SHADER_KIND.magic, static_cast<std::uint16_t>(TechEngine::SHADER_KIND.version + 1)});
        writer.write(SHADER_ASSET_ID.value());
        bytes = std::move(newer);
        expected = ReadError::BadVersion;
    }

    SECTION("another asset kind's magic") {
        std::vector<std::byte> texture;
        Writer writer{texture};
        writer.writeHeader(TechEngine::TEXTURE_KIND);
        writer.write(SHADER_ASSET_ID.value());
        bytes = std::move(texture);
        expected = ReadError::BadMagic;
    }

    Shader loaded;
    REQUIRE(loaded.read(bytes) == expected);
    CHECK(loaded == Shader{});
}

TEST_CASE("the shader loader reads the payload and names no dependencies", "[core][shader][resources]") {
    const Shader written = makeShader();
    Shader payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7368647200000003}};

    REQUIRE(Shader::loadPayload(writeShader(written), &payload, dependencies) == std::error_code{});

    CHECK(payload == written);
    CHECK(dependencies.empty());
}

TEST_CASE("the shader loader names no dependencies when its bytes are refused", "[core][shader][resources]") {
    std::vector<std::byte> bytes = writeShader(makeShader());
    bytes.push_back(std::byte{0});
    Shader payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7368647200000003}};

    REQUIRE(Shader::loadPayload(bytes, &payload, dependencies) == ReadError::Malformed);

    CHECK(dependencies.empty());
}

TEST_CASE("a cache with the shader loader registered loads a written shader back", "[core][shader][resources]") {
    ShaderLoadHarness harness;
    const Shader written = makeShader();
    harness.source.addAsset(SHADER_ASSET_ID, writeShader(written));
    ResourceHandle<Shader> handle;

    REQUIRE(harness.cache.request(SHADER_ASSET_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    REQUIRE(state == ResourceState::Ready);
    const Shader* shader = harness.cache.resolve(handle);
    REQUIRE(shader != nullptr);
    CHECK(*shader == written);

    harness.cache.release(handle);
}

TEST_CASE("a cache fails the entry of a shader whose bytes are malformed", "[core][shader][resources]") {
    ShaderLoadHarness harness;
    std::vector<std::byte> bytes = writeShader(makeShader());
    bytes.resize(bytes.size() - 1);
    harness.source.addAsset(SHADER_ASSET_ID, std::move(bytes));
    ResourceHandle<Shader> handle;

    REQUIRE(harness.cache.request(SHADER_ASSET_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    CHECK(state == ResourceState::Failed);
    CHECK(harness.cache.resolve(handle) == nullptr);

    harness.cache.release(handle);
}
