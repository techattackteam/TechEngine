#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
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

#include <serialization/FieldRecorder.hpp>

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
using TechEngine::ShaderStage;
using TechEngine::ShaderStageSource;
using TechEngine::Writer;
using TechEngineTests::FieldRecorder;
using TechEngineTests::RecordedField;

static constexpr ResourceId SETTINGS_ID{0x7265736500000001};
static constexpr ResourceId FORWARD_SHADER_ID{0x7265736500000002};
static constexpr ResourceId SHAPE_SHADER_ID{0x7265736500000003};
static constexpr ResourceId GRID_SHADER_ID{0x7265736500000004};
static constexpr ResourceId FINAL_SHADER_ID{0x7265736500000005};
static constexpr ResourceId DFG_SHADER_ID{0x7265736500000006};
static constexpr ResourceId SKY_SHADER_ID{0x7265736500000007};
static constexpr ResourceId SKY_CUBE_SHADER_ID{0x7265736500000008};
static constexpr ResourceId SKY_PREFILTER_SHADER_ID{0x7265736500000009};
static constexpr ResourceId SKY_SH_SHADER_ID{0x726573650000000a};

// Not the default tonemap or anti-aliasing, so a round trip that drops either fails.
static RendererSettings makeSettings() {
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    settings.forwardShader = AssetRef<Shader>{FORWARD_SHADER_ID, {}};
    settings.shapeShader = AssetRef<Shader>{SHAPE_SHADER_ID, {}};
    settings.gridShader = AssetRef<Shader>{GRID_SHADER_ID, {}};
    settings.finalShader = AssetRef<Shader>{FINAL_SHADER_ID, {}};
    settings.dfgShader = AssetRef<Shader>{DFG_SHADER_ID, {}};
    settings.skyShader = AssetRef<Shader>{SKY_SHADER_ID, {}};
    settings.skyCubeShader = AssetRef<Shader>{SKY_CUBE_SHADER_ID, {}};
    settings.skyPrefilterShader = AssetRef<Shader>{SKY_PREFILTER_SHADER_ID, {}};
    settings.skyShShader = AssetRef<Shader>{SKY_SH_SHADER_ID, {}};
    settings.tonemap = TechEngine::Tonemap::Reinhard;
    settings.antiAliasing = TechEngine::AntiAliasing::Msaa8x;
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
    shader.stages.push_back(ShaderStageSource{ShaderStage::Vertex, "assets/client/Forward.vert.glsl", {}, "void main() {}\n"});
    shader.stages.push_back(ShaderStageSource{ShaderStage::Fragment, "assets/client/Forward.frag.glsl", {}, "void main() {}\n"});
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

TEST_CASE("renderer settings naming a forward, a shape, a grid, a final, a DFG, a sky, a sky cube, a sky prefilter and a sky SH shader, a tonemap and an anti-aliasing write and read back equal", "[core][renderer]") {
    const RendererSettings written = makeSettings();
    RendererSettings loaded;

    REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("each tonemap writes and reads back as itself", "[core][renderer]") {
    for (const TechEngine::Tonemap tonemap: {TechEngine::Tonemap::PbrNeutral, TechEngine::Tonemap::Reinhard, TechEngine::Tonemap::AcesFitted, TechEngine::Tonemap::None}) {
        RendererSettings written = makeSettings();
        written.tonemap = tonemap;
        RendererSettings loaded;

        REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

        CHECK(loaded.tonemap == tonemap);
    }
}

TEST_CASE("each anti-aliasing value writes and reads back as itself, and new settings start at MSAA 4x", "[core][renderer]") {
    CHECK(RendererSettings{}.antiAliasing == TechEngine::AntiAliasing::Msaa4x);
    for (const TechEngine::AntiAliasing antiAliasing: {TechEngine::AntiAliasing::Off, TechEngine::AntiAliasing::Msaa2x, TechEngine::AntiAliasing::Msaa4x, TechEngine::AntiAliasing::Msaa8x}) {
        RendererSettings written = makeSettings();
        written.antiAliasing = antiAliasing;
        RendererSettings loaded;

        REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

        CHECK(loaded.antiAliasing == antiAliasing);
    }
}

TEST_CASE("renderer settings naming no shader write and read back equal", "[core][renderer]") {
    RendererSettings written;
    written.id = SETTINGS_ID;
    RendererSettings loaded = makeSettings();

    REQUIRE(loaded.read(writeSettings(written)) == std::error_code{});

    CHECK(loaded == written);
}

TEST_CASE("read rejects renderer settings bytes that break the container and leaves the settings untouched", "[core][renderer]") {
    std::vector<std::byte> bytes;
    std::error_code expected;

    SECTION("bytes after the anti-aliasing") {
        bytes = writeSettings(makeSettings());
        bytes.push_back(std::byte{0});
        expected = ReadError::Malformed;
    }

    SECTION("bytes cut before the anti-aliasing") {
        bytes = writeSettings(makeSettings());
        bytes.resize(bytes.size() - 1);
        expected = ReadError::Truncated;
    }

    SECTION("bytes cut before the tonemap") {
        bytes = writeSettings(makeSettings());
        bytes.resize(bytes.size() - 2);
        expected = ReadError::Truncated;
    }

    SECTION("bytes cut inside the sky SH shader") {
        bytes = writeSettings(makeSettings());
        bytes.resize(bytes.size() - 3);
        expected = ReadError::Truncated;
    }

    SECTION("a tonemap past the last curve") {
        bytes = writeSettings(makeSettings());
        bytes[bytes.size() - 2] = std::byte{TechEngine::TONEMAP_COUNT};
        expected = ReadError::Malformed;
    }

    SECTION("an anti-aliasing past the last value") {
        bytes = writeSettings(makeSettings());
        bytes.back() = std::byte{TechEngine::ANTI_ALIASING_COUNT};
        expected = ReadError::Malformed;
    }

    SECTION("a version 7 settings asset, which held no anti-aliasing") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 7});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        writer.write(SHAPE_SHADER_ID.value());
        writer.write(GRID_SHADER_ID.value());
        writer.write(FINAL_SHADER_ID.value());
        writer.write(DFG_SHADER_ID.value());
        writer.write(SKY_SHADER_ID.value());
        writer.write(SKY_CUBE_SHADER_ID.value());
        writer.write(SKY_PREFILTER_SHADER_ID.value());
        writer.write(SKY_SH_SHADER_ID.value());
        writer.write(static_cast<std::uint8_t>(TechEngine::Tonemap::PbrNeutral));
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a version 6 settings asset, which named no sky cube, sky prefilter or sky SH shader") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 6});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        writer.write(SHAPE_SHADER_ID.value());
        writer.write(GRID_SHADER_ID.value());
        writer.write(FINAL_SHADER_ID.value());
        writer.write(DFG_SHADER_ID.value());
        writer.write(SKY_SHADER_ID.value());
        writer.write(static_cast<std::uint8_t>(TechEngine::Tonemap::PbrNeutral));
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a version 5 settings asset, which named no sky shader") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 5});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        writer.write(SHAPE_SHADER_ID.value());
        writer.write(GRID_SHADER_ID.value());
        writer.write(FINAL_SHADER_ID.value());
        writer.write(DFG_SHADER_ID.value());
        writer.write(static_cast<std::uint8_t>(TechEngine::Tonemap::PbrNeutral));
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a version 4 settings asset, which named no DFG shader") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 4});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        writer.write(SHAPE_SHADER_ID.value());
        writer.write(GRID_SHADER_ID.value());
        writer.write(FINAL_SHADER_ID.value());
        writer.write(static_cast<std::uint8_t>(TechEngine::Tonemap::PbrNeutral));
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a version 3 settings asset, which named no final shader and no tonemap") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 3});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        writer.write(SHAPE_SHADER_ID.value());
        writer.write(GRID_SHADER_ID.value());
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("bytes cut right after the id") {
        std::vector<std::byte> cut;
        Writer writer{cut};
        writer.writeHeader(TechEngine::RENDERER_SETTINGS_KIND);
        writer.write(SETTINGS_ID.value());
        bytes = std::move(cut);
        expected = ReadError::Truncated;
    }

    SECTION("a version 2 settings asset, which named only a forward shader") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 2});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        bytes = std::move(older);
        expected = ReadError::BadVersion;
    }

    SECTION("a version 1 settings asset, which named a vertex and a fragment shader") {
        std::vector<std::byte> older;
        Writer writer{older};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::RENDERER_SETTINGS_KIND.magic, 1});
        writer.write(SETTINGS_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        writer.write(FORWARD_SHADER_ID.value());
        bytes = std::move(older);
        expected = ReadError::BadVersion;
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

TEST_CASE("the renderer settings loader names its forward, shape, grid, final, DFG, sky, sky cube, sky prefilter and sky SH shaders, in that order", "[core][renderer][resources]") {
    const RendererSettings written = makeSettings();
    RendererSettings payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7265736500000099}};

    REQUIRE(RendererSettings::loadPayload(writeSettings(written), &payload, dependencies) == std::error_code{});

    CHECK(payload == written);
    CHECK(dependencies == std::vector<ResourceId>{FORWARD_SHADER_ID, SHAPE_SHADER_ID, GRID_SHADER_ID, FINAL_SHADER_ID, DFG_SHADER_ID, SKY_SHADER_ID, SKY_CUBE_SHADER_ID, SKY_PREFILTER_SHADER_ID, SKY_SH_SHADER_ID});
}

TEST_CASE("the renderer settings loader leaves out a shader that is not set and keeps the others in order", "[core][renderer][resources]") {
    RendererSettings written = makeSettings();
    written.forwardShader = {};
    RendererSettings payload;
    std::vector<ResourceId> dependencies;

    REQUIRE(RendererSettings::loadPayload(writeSettings(written), &payload, dependencies) == std::error_code{});

    CHECK(dependencies == std::vector<ResourceId>{SHAPE_SHADER_ID, GRID_SHADER_ID, FINAL_SHADER_ID, DFG_SHADER_ID, SKY_SHADER_ID, SKY_CUBE_SHADER_ID, SKY_PREFILTER_SHADER_ID, SKY_SH_SHADER_ID});
}

TEST_CASE("the renderer settings loader names no dependency when no shader is set", "[core][renderer][resources]") {
    RendererSettings written = makeSettings();
    written.forwardShader = {};
    written.shapeShader = {};
    written.gridShader = {};
    written.finalShader = {};
    written.dfgShader = {};
    written.skyShader = {};
    written.skyCubeShader = {};
    written.skyPrefilterShader = {};
    written.skyShShader = {};
    RendererSettings payload;
    std::vector<ResourceId> dependencies{ResourceId{0x7265736500000099}};

    REQUIRE(RendererSettings::loadPayload(writeSettings(written), &payload, dependencies) == std::error_code{});

    CHECK(dependencies.empty());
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
    harness.source.addAsset(FORWARD_SHADER_ID, writeShaderNamed(FORWARD_SHADER_ID));
    harness.source.addAsset(SHAPE_SHADER_ID, writeShaderNamed(SHAPE_SHADER_ID));
    harness.source.addAsset(GRID_SHADER_ID, writeShaderNamed(GRID_SHADER_ID));
    harness.source.addAsset(FINAL_SHADER_ID, writeShaderNamed(FINAL_SHADER_ID));
    harness.source.addAsset(DFG_SHADER_ID, writeShaderNamed(DFG_SHADER_ID));
    harness.source.addAsset(SKY_SHADER_ID, writeShaderNamed(SKY_SHADER_ID));
    harness.source.addAsset(SKY_CUBE_SHADER_ID, writeShaderNamed(SKY_CUBE_SHADER_ID));
    harness.source.addAsset(SKY_PREFILTER_SHADER_ID, writeShaderNamed(SKY_PREFILTER_SHADER_ID));
    harness.source.addAsset(SKY_SH_SHADER_ID, writeShaderNamed(SKY_SH_SHADER_ID));
    ResourceHandle<RendererSettings> handle;

    REQUIRE(harness.cache.request(SETTINGS_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    REQUIRE(state == ResourceState::Ready);
    const RendererSettings* settings = harness.cache.resolve(handle);
    REQUIRE(settings != nullptr);
    CHECK(settings->id == SETTINGS_ID);
    CHECK(settings->forwardShader.id == FORWARD_SHADER_ID);
    CHECK(settings->shapeShader.id == SHAPE_SHADER_ID);
    CHECK(settings->gridShader.id == GRID_SHADER_ID);
    CHECK(settings->finalShader.id == FINAL_SHADER_ID);
    CHECK(settings->dfgShader.id == DFG_SHADER_ID);
    CHECK(settings->skyShader.id == SKY_SHADER_ID);
    CHECK(settings->skyCubeShader.id == SKY_CUBE_SHADER_ID);
    CHECK(settings->skyPrefilterShader.id == SKY_PREFILTER_SHADER_ID);
    CHECK(settings->skyShShader.id == SKY_SH_SHADER_ID);
    CHECK(settings->tonemap == TechEngine::Tonemap::Reinhard);
    CHECK(settings->antiAliasing == TechEngine::AntiAliasing::Msaa8x);

    harness.cache.release(handle);
}

TEST_CASE("a shader the renderer settings name that does not load fails the loading phase and its own entry, not the settings'", "[core][renderer][resources]") {
    RendererSettingsLoadHarness harness;
    harness.source.addAsset(SETTINGS_ID, writeSettings(makeSettings()));
    std::vector<std::byte> broken = writeShaderNamed(FORWARD_SHADER_ID);
    broken.resize(broken.size() - 1);
    harness.source.addAsset(FORWARD_SHADER_ID, std::move(broken));
    harness.source.addAsset(SHAPE_SHADER_ID, writeShaderNamed(SHAPE_SHADER_ID));
    harness.source.addAsset(GRID_SHADER_ID, writeShaderNamed(GRID_SHADER_ID));
    harness.source.addAsset(FINAL_SHADER_ID, writeShaderNamed(FINAL_SHADER_ID));
    harness.source.addAsset(DFG_SHADER_ID, writeShaderNamed(DFG_SHADER_ID));
    harness.source.addAsset(SKY_SHADER_ID, writeShaderNamed(SKY_SHADER_ID));
    harness.source.addAsset(SKY_CUBE_SHADER_ID, writeShaderNamed(SKY_CUBE_SHADER_ID));
    harness.source.addAsset(SKY_PREFILTER_SHADER_ID, writeShaderNamed(SKY_PREFILTER_SHADER_ID));
    harness.source.addAsset(SKY_SH_SHADER_ID, writeShaderNamed(SKY_SH_SHADER_ID));
    ResourceHandle<RendererSettings> handle;

    REQUIRE(harness.cache.request(SETTINGS_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);

    ResourceState settingsState = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, settingsState));
    CHECK(settingsState == ResourceState::Ready);

    ResourceHandle<Shader> shader;
    REQUIRE(harness.cache.request(FORWARD_SHADER_ID, shader) == std::error_code{});
    ResourceState shaderState = ResourceState::Pending;
    REQUIRE(harness.cache.getState(shader, shaderState));
    CHECK(shaderState == ResourceState::Failed);
    CHECK(harness.cache.resolve(shader) == nullptr);

    harness.cache.release(shader);
    harness.cache.release(handle);
}

TEST_CASE("renderer settings' visit lists the tonemap and the anti-aliasing and no shader, and changes nothing", "[core][renderer][visit]") {
    RendererSettings settings = makeSettings();
    FieldRecorder recorder;

    visit(recorder, settings);

    CHECK(recorder.fields == std::vector<RecordedField>{{"tonemap", "uint8"}, {"antiAliasing", "uint8"}});
    CHECK(settings == makeSettings());
}

TEST_CASE("a value written through the renderer settings' visit is stored, and an unknown one gives the default", "[core][renderer][visit]") {
    RendererSettings settings = makeSettings();
    RendererSettings expected = makeSettings();
    FieldRecorder recorder;

    SECTION("a known tonemap") {
        recorder.writeName = "tonemap";
        recorder.writeValue = 2.0;
        expected.tonemap = TechEngine::Tonemap::AcesFitted;
    }

    SECTION("an unknown tonemap") {
        recorder.writeName = "tonemap";
        recorder.writeValue = 4.0;
        expected.tonemap = TechEngine::Tonemap::PbrNeutral;
    }

    SECTION("an unknown anti-aliasing") {
        recorder.writeName = "antiAliasing";
        recorder.writeValue = 4.0;
        expected.antiAliasing = TechEngine::AntiAliasing::Msaa4x;
    }

    visit(recorder, settings);

    CHECK(settings == expected);
}
