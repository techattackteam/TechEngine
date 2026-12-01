#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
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
#include <system_error>
#include <utility>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::ReadError;
using TechEngine::RendererSettings;
using TechEngine::ResourceCache;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceState;
using TechEngine::Shader;
using TechEngine::Writer;

static constexpr ResourceId SETTINGS_ID{0x7265736500000001};
static constexpr ResourceId VERTEX_SHADER_ID{0x7265736500000002};
static constexpr ResourceId FRAGMENT_SHADER_ID{0x7265736500000003};

static RendererSettings makeSettings() {
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    settings.forwardVertexShader = AssetRef<Shader>{VERTEX_SHADER_ID, {}};
    settings.forwardFragmentShader = AssetRef<Shader>{FRAGMENT_SHADER_ID, {}};
    return settings;
}

static std::vector<std::byte> writeSettings(const RendererSettings& settings) {
    std::vector<std::byte> bytes;
    settings.write(bytes);
    return bytes;
}

static std::vector<std::byte> writeShaderNamed(const ResourceId id) {
    Shader shader;
    shader.id = id;
    shader.source = "#version 460 core\nvoid main() {}\n";
    std::vector<std::byte> bytes;
    shader.write(bytes);
    return bytes;
}

class RendererSettingsLoadHarness {
public:
    TechEngine::JobSystem jobs;
    TechEngineTests::MemoryAssetSource source;
    ResourceCache cache{jobs};

    RendererSettingsLoadHarness() {
        cache.setSource(source);
        cache.registerLoader<RendererSettings>(TechEngine::RENDERER_SETTINGS_KIND, TechEngine::RENDERER_SETTINGS_TYPE_TAG, &RendererSettings::loadPayload);
        cache.registerLoader<Shader>(TechEngine::SHADER_KIND, TechEngine::SHADER_TYPE_TAG, &Shader::loadPayload);
    }
};

TEST_CASE("renderer settings naming both shaders write and read back equal", "[core][renderer]") {
    const RendererSettings written = makeSettings();
    RendererSettings loaded;

    REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("renderer settings naming no shaders write and read back equal", "[core][renderer]") {
    RendererSettings written;
    written.id = SETTINGS_ID;
    RendererSettings loaded = makeSettings();

    REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("renderer settings keep the vertex and fragment shaders in their own fields", "[core][renderer]") {
    RendererSettings written = makeSettings();
    written.forwardVertexShader.id = FRAGMENT_SHADER_ID;
    written.forwardFragmentShader.id = VERTEX_SHADER_ID;
    RendererSettings loaded;

    REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

    CHECK(loaded.forwardVertexShader.id == FRAGMENT_SHADER_ID);
    CHECK(loaded.forwardFragmentShader.id == VERTEX_SHADER_ID);
}

TEST_CASE("read rejects renderer settings bytes that break the container and leaves the settings untouched", "[core][renderer]") {
    std::vector<std::byte> bytes;
    std::error_code expected;

    SECTION("bytes after the last shader") {
        bytes = writeSettings(makeSettings());
        bytes.push_back(std::byte{0});
        expected = ReadError::Malformed;
    }

    SECTION("bytes cut inside the fragment shader's id") {
        bytes = writeSettings(makeSettings());
        bytes.resize(bytes.size() - 1);
        expected = ReadError::Truncated;
    }

    SECTION("bytes cut right after the id") {
        std::vector<std::byte> cut;
        Writer writer{cut};
        writer.writeHeader(TechEngine::RENDERER_SETTINGS_KIND);
        writer.write(SETTINGS_ID.value());
        bytes = std::move(cut);
        expected = ReadError::Truncated;
    }

    SECTION("a version 0 settings asset") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 0});
        writer.write(SETTINGS_ID.value());
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a newer settings version") {
        std::vector<std::byte> newer;
        Writer writer{newer};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, static_cast<std::uint16_t>(TechEngine::RENDERER_SETTINGS_KIND.version + 1)});
        writer.write(SETTINGS_ID.value());
        bytes = std::move(newer);
        expected = ReadError::BadVersion;
    }

    SECTION("another asset kind's magic") {
        std::vector<std::byte> texture;
        Writer writer{texture};
        writer.writeHeader(TechEngine::TEXTURE_KIND);
        writer.write(SETTINGS_ID.value());
        bytes = std::move(texture);
        expected = ReadError::BadMagic;
    }

    RendererSettings loaded;
    REQUIRE(loaded.read(bytes) == expected);
    CHECK(loaded == RendererSettings{});
}

TEST_CASE("the renderer settings loader names its shaders as dependencies, the vertex shader first", "[core][renderer][resources]") {
    const RendererSettings written = makeSettings();
    RendererSettings payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7265736500000099}};

    REQUIRE(RendererSettings::loadPayload(writeSettings(written), &payload, dependencies) == std::error_code{});

    CHECK(payload == written);
    CHECK(dependencies == std::vector<ResourceId>{VERTEX_SHADER_ID, FRAGMENT_SHADER_ID});
}

TEST_CASE("the renderer settings loader names only the shaders that are set", "[core][renderer][resources]") {
    RendererSettings written = makeSettings();
    std::vector<ResourceId> expected;

    SECTION("neither") {
        written.forwardVertexShader = {};
        written.forwardFragmentShader = {};
    }

    SECTION("the fragment shader only") {
        written.forwardVertexShader = {};
        expected = {FRAGMENT_SHADER_ID};
    }

    SECTION("the vertex shader only") {
        written.forwardFragmentShader = {};
        expected = {VERTEX_SHADER_ID};
    }

    RendererSettings payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7265736500000099}};
    REQUIRE(RendererSettings::loadPayload(writeSettings(written), &payload, dependencies) == std::error_code{});

    CHECK(dependencies == expected);
}

TEST_CASE("the renderer settings loader names no dependencies when its bytes are refused", "[core][renderer][resources]") {
    std::vector<std::byte> bytes = writeSettings(makeSettings());
    bytes.push_back(std::byte{0});
    RendererSettings payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7265736500000099}};

    REQUIRE(RendererSettings::loadPayload(bytes, &payload, dependencies) == ReadError::Malformed);

    CHECK(dependencies.empty());
}

TEST_CASE("a cache loads renderer settings together with the shaders they name", "[core][renderer][resources]") {
    RendererSettingsLoadHarness harness;
    const RendererSettings written = makeSettings();
    harness.source.addAsset(SETTINGS_ID, writeSettings(written));
    harness.source.addAsset(VERTEX_SHADER_ID, writeShaderNamed(VERTEX_SHADER_ID));
    harness.source.addAsset(FRAGMENT_SHADER_ID, writeShaderNamed(FRAGMENT_SHADER_ID));
    ResourceHandle<RendererSettings> handle;

    REQUIRE(harness.cache.request(SETTINGS_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    REQUIRE(state == ResourceState::Ready);
    const RendererSettings* settings = harness.cache.resolve(handle);
    REQUIRE(settings != nullptr);
    CHECK(settings->id == SETTINGS_ID);
    CHECK(settings->forwardVertexShader.id == VERTEX_SHADER_ID);
    CHECK(settings->forwardFragmentShader.id == FRAGMENT_SHADER_ID);

    harness.cache.release(handle);
}

TEST_CASE("a shader the renderer settings name that does not load fails the loading phase and its own entry, not the settings'", "[core][renderer][resources]") {
    RendererSettingsLoadHarness harness;
    harness.source.addAsset(SETTINGS_ID, writeSettings(makeSettings()));
    harness.source.addAsset(VERTEX_SHADER_ID, writeShaderNamed(VERTEX_SHADER_ID));
    std::vector<std::byte> broken = writeShaderNamed(FRAGMENT_SHADER_ID);
    broken.resize(broken.size() - 1);
    harness.source.addAsset(FRAGMENT_SHADER_ID, std::move(broken));
    ResourceHandle<RendererSettings> handle;

    REQUIRE(harness.cache.request(SETTINGS_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);

    ResourceState settingsState = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, settingsState));
    CHECK(settingsState == ResourceState::Ready);

    ResourceHandle<Shader> fragment;
    REQUIRE(harness.cache.request(FRAGMENT_SHADER_ID, fragment) == std::error_code{});
    ResourceState fragmentState = ResourceState::Pending;
    REQUIRE(harness.cache.getState(fragment, fragmentState));
    CHECK(fragmentState == ResourceState::Failed);
    CHECK(harness.cache.resolve(fragment) == nullptr);

    harness.cache.release(fragment);
    harness.cache.release(handle);
}
