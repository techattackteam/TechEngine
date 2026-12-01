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
using TechEngine::UpAxis;
using TechEngine::Writer;

static constexpr ResourceId SHADER_ASSET_ID{0x7368647200000001};

static Shader makeShader() {
    Shader shader;
    shader.id = SHADER_ASSET_ID;
    shader.importBlock = ImportBlock{"assets/client/Shaders/Forward.glsl", 0, "", ImportSettings{1.0F, UpAxis::Y}};
    shader.includePaths = {"assets/client/Shaders/Common.glsl", "assets/client/Shaders/Lighting/Lobes.glsl"};
    shader.source = "#version 460 core\nlayout(location = 0) in vec3 position;\nvoid main() {\n    gl_Position = vec4(position, 1.0);\n}\n";
    return shader;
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

TEST_CASE("a shader with includes writes and reads back equal", "[core][shader]") {
    const Shader written = makeShader();
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("a shader with no includes and an empty source writes and reads back equal", "[core][shader]") {
    Shader written = makeShader();
    written.includePaths.clear();
    written.source.clear();
    Shader loaded = makeShader();

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("a shader's source keeps every byte, a NUL and bytes above 0x7F included", "[core][shader]") {
    Shader written = makeShader();
    written.source = std::string("// caf\xC3\xA9\n\0\x7F\xFF\n", 13);
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded.source == written.source);
    CHECK(loaded.source.size() == 13);
}

TEST_CASE("a shader keeps the order of its include paths", "[core][shader]") {
    Shader written = makeShader();
    written.includePaths = {"assets/client/Z.glsl", "assets/client/A.glsl", "assets/client/M.glsl"};
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded.includePaths == written.includePaths);
}

TEST_CASE("a shader of 1 MiB writes and reads back equal", "[core][shader]") {
    Shader written = makeShader();
    written.source.assign(std::size_t{1} << 20, 'x');
    Shader loaded;

    REQUIRE(loaded.read(writeShader(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("read rejects bytes that break the container and leaves the shader untouched", "[core][shader]") {
    std::vector<std::byte> bytes;
    std::error_code expected;

    SECTION("bytes after the source") {
        bytes = writeShader(makeShader());
        bytes.push_back(std::byte{0});
        expected = ReadError::Malformed;
    }

    SECTION("bytes cut inside the source") {
        bytes = writeShader(makeShader());
        bytes.resize(bytes.size() - 1);
        expected = ReadError::Truncated;
    }

    SECTION("bytes cut inside the include paths") {
        Shader shader = makeShader();
        shader.source.clear();
        std::vector<std::byte> full = writeShader(shader);
        full.resize(full.size() - sizeof(std::uint32_t) - 1);
        bytes = std::move(full);
        expected = ReadError::Truncated;
    }

    SECTION("an include count larger than the bytes left, refused before it allocates") {
        std::vector<std::byte> huge;
        Writer writer{huge};
        writer.writeHeader(TechEngine::SHADER_KIND);
        writer.write(SHADER_ASSET_ID.value());
        ImportBlock{}.write(writer);
        writer.write(std::uint32_t{0xFFFFFFFF});
        writer.write(std::string_view{"x"});
        bytes = std::move(huge);
        expected = ReadError::Truncated;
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
