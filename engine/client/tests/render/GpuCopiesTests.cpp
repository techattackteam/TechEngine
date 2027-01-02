#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <render/GeometryBuffers.hpp>
#include <render/GpuCopies.hpp>
#include <render/MaterialBuffer.hpp>
#include <render/device/GlRenderDevice.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/NullRenderDevice.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/buffer/Buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using TechEngine::ClientError;
using TechEngine::FinishedUpload;
using TechEngine::FramePacket;
using TechEngine::GeometryRange;
using TechEngine::GpuCopies;
using TechEngine::GpuCopy;
using TechEngine::GpuMaterial;
using TechEngine::GpuMeshSlot;
using TechEngine::Material;
using TechEngine::Mesh;
using TechEngine::MeshSlot;
using TechEngine::PacketInstance;
using TechEngine::RendererSettings;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceSlotId;
using TechEngine::ResourceUploadKind;
using TechEngine::ResourceUploadRecord;
using TechEngine::Shader;
using TechEngine::Texture;
using TechEngine::TextureFormat;
using TechEngine::Vec3;
using TechEngine::Vec4;

static constexpr ResourceId MESH_ID{0x5001};
static constexpr ResourceId MATERIAL_ID{0x5002};
static constexpr ResourceId TEXTURE_ID{0x5003};
static constexpr ResourceId UNRELATED_ID{0x5999};

static constexpr ResourceSlotId MESH_SLOT{1, 0};
static constexpr ResourceSlotId MATERIAL_SLOT{2, 0};
static constexpr ResourceSlotId TEXTURE_SLOT{3, 0};
static constexpr ResourceSlotId SECOND_MESH_SLOT{4, 0};
static constexpr ResourceSlotId SECOND_MATERIAL_SLOT{5, 0};
static constexpr ResourceSlotId SECOND_TEXTURE_SLOT{6, 0};

static constexpr ResourceId SECOND_TEXTURE_ID{0x5004};
static constexpr ResourceId SECOND_MATERIAL_ID{0x5005};

static constexpr std::size_t BASE_COLOR_INPUT = 0;
static constexpr std::size_t PACKED_ORM_INPUT = 1;
static constexpr std::size_t NORMAL_INPUT = 2;
static constexpr std::size_t EMISSIVE_INPUT = 3;

static constexpr std::uint64_t FIRST_FRAME = 1;

static constexpr std::array<const FramePacket*, 2> NO_PACKETS{};

static ResourceUploadRecord uploadOf(const ResourceSlotId slot, const TechEngine::StringId typeTag, const ResourceId id, const void* payload, const std::uint64_t token, std::vector<ResourceSlotId> dependencies = {}) {
    ResourceUploadRecord record;
    record.kind = ResourceUploadKind::Upload;
    record.slot = slot;
    record.typeTag = typeTag;
    record.id = id;
    record.payload = payload;
    record.dependencies = std::move(dependencies);
    record.token = token;
    return record;
}

template<typename Body>
static bool runOnContext(TechEngine::Window& window, Body&& body) {
    bool loaded = false;
    {
        std::jthread worker([&] {
            window.makeContextCurrent();
            const TechEngine::GlProcLoader loader = window.processLoader();
            loaded = loader != nullptr && gladLoadGL(loader) != 0 && GLAD_GL_VERSION_4_6 != 0 && GLAD_GL_ARB_bindless_texture != 0;
            if (loaded) {
                body();
            }
            window.releaseContext();
        });
    }
    return loaded;
}

static Texture makeTexture(const TextureFormat format, const std::uint32_t width, const std::uint32_t height) {
    Texture texture;
    texture.format = format;
    texture.width = width;
    texture.height = height;
    const std::uint32_t levels = Texture::mipCount(width, height);
    for (std::uint32_t level = 0; level < levels; level++) {
        texture.mips.emplace_back(static_cast<std::size_t>(Texture::mipByteSize(format, width, height, level)));
    }
    return texture;
}

static std::uint64_t handleAt(const GpuMaterial& record, const std::size_t input) {
    return static_cast<std::uint64_t>(record.textureHandles[input * 2]) | (static_cast<std::uint64_t>(record.textureHandles[input * 2 + 1]) << 32U);
}

static ResourceUploadRecord releaseOf(const ResourceSlotId slot, const TechEngine::StringId typeTag, const ResourceId id) {
    ResourceUploadRecord record;
    record.kind = ResourceUploadKind::Release;
    record.slot = slot;
    record.typeTag = typeTag;
    record.id = id;
    return record;
}

TEST_CASE("an upload stores a copy under its slot with its id label and dependency slots, and reports its slot and token", "[client][render][upload]") {
    GpuCopies copies;
    const Mesh mesh{};
    const std::vector<ResourceUploadRecord> records{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 7, {MATERIAL_SLOT})};
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    REQUIRE(finished == std::vector<FinishedUpload>{FinishedUpload{MESH_SLOT, 7}});
    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->typeTag == TechEngine::MESH_TYPE_TAG);
    REQUIRE(copy->id == MESH_ID);
    REQUIRE(copy->dependencies == std::vector<ResourceSlotId>{MATERIAL_SLOT});
    REQUIRE_FALSE(copy->released);
}

TEST_CASE("a dependency is found through the upload's slot and the label through its id, never through the payload's ids", "[client][render][upload][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "GpuCopies dependency test") == std::error_code{});

    std::error_code initializeError;
    bool materialFound = false;
    ResourceId materialId;
    std::vector<ResourceSlotId> materialDependencies;
    bool textureFound = false;
    ResourceId textureId;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runOnContext(window, [&] {
        TechEngine::GlRenderDevice device;
        GpuCopies copies;
        initializeError = copies.initialize(device);
        const Texture texture = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        Material material;
        material.id = UNRELATED_ID;
        material.baseColorTexture.id = UNRELATED_ID;
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 1, {TEXTURE_SLOT}),
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &texture, 2),
        };
        std::vector<FinishedUpload> finished;

        copies.apply(records, FIRST_FRAME, finished);

        const GpuCopy* materialCopy = copies.findCopy(MATERIAL_SLOT);
        materialFound = materialCopy != nullptr;
        if (materialFound) {
            materialId = materialCopy->id;
            materialDependencies = materialCopy->dependencies;
        }
        const GpuCopy* textureCopy = materialFound && !materialDependencies.empty() ? copies.findCopy(materialDependencies[0]) : nullptr;
        textureFound = textureCopy != nullptr;
        if (textureFound) {
            textureId = textureCopy->id;
        }
        copies.shutdown();
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(loaded);
    REQUIRE(initializeError == std::error_code{});
    REQUIRE(materialFound);
    REQUIRE(materialId == MATERIAL_ID);
    REQUIRE(materialDependencies == std::vector<ResourceSlotId>{TEXTURE_SLOT});
    REQUIRE(textureFound);
    REQUIRE(textureId == TEXTURE_ID);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("tokens are reported in record order, one per upload and none for a release", "[client][render][upload]") {
    GpuCopies copies;
    const Mesh mesh{};
    const Mesh secondMesh{};
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 4),
        releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID),
        uploadOf(SECOND_MESH_SLOT, TechEngine::MESH_TYPE_TAG, UNRELATED_ID, &secondMesh, 9),
    };
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    REQUIRE(finished == std::vector<FinishedUpload>{FinishedUpload{MESH_SLOT, 4}, FinishedUpload{SECOND_MESH_SLOT, 9}});
}

TEST_CASE("a second upload to the same slot replaces the copy and reports its own slot and token", "[client][render][upload]") {
    GpuCopies copies;
    const Mesh first{};
    const Mesh second{};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> load{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &first, 1, {MATERIAL_SLOT})};
    copies.apply(load, FIRST_FRAME, finished);

    const std::vector<ResourceUploadRecord> reload{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &second, 2, {TEXTURE_SLOT})};
    copies.apply(reload, FIRST_FRAME, finished);

    REQUIRE(finished == std::vector<FinishedUpload>{FinishedUpload{MESH_SLOT, 1}, FinishedUpload{MESH_SLOT, 2}});
    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->dependencies == std::vector<ResourceSlotId>{TEXTURE_SLOT});
}

TEST_CASE("a release marks the copy released and keeps it", "[client][render][upload]") {
    GpuCopies copies;
    const Mesh mesh{};
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1),
        releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID),
    };
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->released);
    REQUIRE(copy->id == MESH_ID);
}

TEST_CASE("a reused slot index with a new generation is a separate copy from the released one", "[client][render][upload]") {
    GpuCopies copies;
    const Mesh released{};
    const Mesh reused{};
    const ResourceSlotId reusedSlot{MESH_SLOT.index, MESH_SLOT.generation + 1};
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &released, 1),
        releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID),
        uploadOf(reusedSlot, TechEngine::MESH_TYPE_TAG, UNRELATED_ID, &reused, 2),
    };
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    const GpuCopy* oldCopy = copies.findCopy(MESH_SLOT);
    const GpuCopy* newCopy = copies.findCopy(reusedSlot);
    REQUIRE(oldCopy != nullptr);
    REQUIRE(newCopy != nullptr);
    REQUIRE(oldCopy->released);
    REQUIRE(oldCopy->id == MESH_ID);
    REQUIRE_FALSE(newCopy->released);
    REQUIRE(newCopy->id == UNRELATED_ID);
}

TEST_CASE("a mesh with no vertices uploads before initialize and its copy holds no geometry", "[client][render][upload]") {
    GpuCopies copies;
    const Mesh mesh{};
    const std::vector<ResourceUploadRecord> records{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 3)};
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    REQUIRE(finished == std::vector<FinishedUpload>{FinishedUpload{MESH_SLOT, 3}});
    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->geometry == GeometryRange{});
}

TEST_CASE("a mesh's copy keeps each slot's index range and finds its default material through the upload's slots", "[client][render][upload]") {
    GpuCopies copies;
    Mesh mesh;
    mesh.slots = {
        MeshSlot{"first", 0, 6, MATERIAL_ID},
        MeshSlot{"second", 6, 3, ResourceId{}},
        MeshSlot{"third", 9, 12, UNRELATED_ID},
    };
    const std::vector<ResourceUploadRecord> records{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1, {MATERIAL_SLOT, SECOND_MATERIAL_SLOT})};
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE(
        copy->meshSlots == std::vector<GpuMeshSlot>{
                               GpuMeshSlot{0, 6, MATERIAL_SLOT},
                               GpuMeshSlot{6, 3, ResourceSlotId{}},
                               GpuMeshSlot{9, 12, SECOND_MATERIAL_SLOT},
                           });
}

TEST_CASE("a slot that never had an upload has no copy", "[client][render][upload]") {
    GpuCopies copies;

    REQUIRE(copies.findCopy(MESH_SLOT) == nullptr);
    REQUIRE(copies.findCopy(ResourceSlotId{}) == nullptr);
}

static constexpr ResourceId SETTINGS_ID{0x5101};
static constexpr ResourceId FORWARD_SHADER_ID{0x5102};
static constexpr ResourceId SHAPE_SHADER_ID{0x5103};
static constexpr ResourceId GRID_SHADER_ID{0x5104};
static constexpr ResourceId FINAL_SHADER_ID{0x5105};
static constexpr ResourceId DFG_SHADER_ID{0x5106};
static constexpr ResourceId SKY_SHADER_ID{0x5107};
static constexpr ResourceId SKY_CUBE_SHADER_ID{0x5108};
static constexpr ResourceId SKY_PREFILTER_SHADER_ID{0x5109};
static constexpr ResourceId SKY_SH_SHADER_ID{0x510a};
static constexpr ResourceId LIGHT_TILES_SHADER_ID{0x510b};
static constexpr ResourceId INSTANCE_WORLDS_SHADER_ID{0x510c};

static constexpr ResourceSlotId SETTINGS_SLOT{11, 0};
static constexpr ResourceSlotId FORWARD_SHADER_SLOT{12, 0};
static constexpr ResourceSlotId SHAPE_SHADER_SLOT{13, 0};
static constexpr ResourceSlotId GRID_SHADER_SLOT{14, 0};
static constexpr ResourceSlotId FINAL_SHADER_SLOT{15, 0};
static constexpr ResourceSlotId DFG_SHADER_SLOT{16, 0};
static constexpr ResourceSlotId SKY_SHADER_SLOT{17, 0};
static constexpr ResourceSlotId SKY_CUBE_SHADER_SLOT{18, 0};
static constexpr ResourceSlotId SKY_PREFILTER_SHADER_SLOT{19, 0};
static constexpr ResourceSlotId SKY_SH_SHADER_SLOT{20, 0};
static constexpr ResourceSlotId LIGHT_TILES_SHADER_SLOT{21, 0};
static constexpr ResourceSlotId INSTANCE_WORLDS_SHADER_SLOT{22, 0};

static Shader shaderWithStages(const std::string& vertexSource, const std::string& fragmentSource) {
    Shader shader;
    shader.id = FORWARD_SHADER_ID;
    shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Vertex, "assets/client/Forward.vert.glsl", {}, vertexSource});
    shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Fragment, "assets/client/Forward.frag.glsl", {}, fragmentSource});
    return shader;
}

TEST_CASE("a shader's copy keeps each stage's source text after the upload is reported", "[client][render][upload][shader]") {
    GpuCopies copies;
    std::vector<FinishedUpload> finished;
    {
        const Shader shader = shaderWithStages("// vertex\nvoid main() {}", "// fragment\nvoid main() {}");
        const std::vector<ResourceUploadRecord> records{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &shader, 4)};

        copies.apply(records, FIRST_FRAME, finished);
    }

    REQUIRE(finished == std::vector<FinishedUpload>{FinishedUpload{FORWARD_SHADER_SLOT, 4}});
    const GpuCopy* copy = copies.findCopy(FORWARD_SHADER_SLOT);
    REQUIRE(copy != nullptr);
    CHECK(copy->typeTag == TechEngine::SHADER_TYPE_TAG);
    CHECK(copy->vertexShaderSource == "// vertex\nvoid main() {}");
    CHECK(copy->fragmentShaderSource == "// fragment\nvoid main() {}");
}

TEST_CASE("a shader with only one stage leaves the other stages' sources empty in its copy", "[client][render][upload][shader]") {
    GpuCopies copies;
    Shader shader = shaderWithStages("// vertex", "// fragment");
    std::string expectedVertex;
    std::string expectedFragment;
    std::string expectedCompute;

    SECTION("only the vertex stage") {
        shader.stages.erase(shader.stages.begin() + 1);
        expectedVertex = "// vertex";
    }

    SECTION("only the fragment stage") {
        shader.stages.erase(shader.stages.begin());
        expectedFragment = "// fragment";
    }

    SECTION("only the compute stage") {
        shader.stages = {TechEngine::ShaderStageSource{TechEngine::ShaderStage::Compute, "assets/client/Tiles.comp.glsl", {}, "// compute"}};
        expectedCompute = "// compute";
    }

    std::vector<FinishedUpload> finished;
    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &shader, 1)}, FIRST_FRAME, finished);

    const GpuCopy* copy = copies.findCopy(FORWARD_SHADER_SLOT);
    REQUIRE(copy != nullptr);
    CHECK(copy->vertexShaderSource == expectedVertex);
    CHECK(copy->fragmentShaderSource == expectedFragment);
    CHECK(copy->computeShaderSource == expectedCompute);
}

TEST_CASE("a shader reload replaces both stage sources its copy keeps", "[client][render][upload][shader]") {
    GpuCopies copies;
    const Shader first = shaderWithStages("// first vertex", "// first fragment");
    const Shader second = shaderWithStages("// second vertex", "// second fragment");
    std::vector<FinishedUpload> finished;

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &first, 1)}, FIRST_FRAME, finished);
    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &second, 2)}, FIRST_FRAME + 1, finished);

    const GpuCopy* copy = copies.findCopy(FORWARD_SHADER_SLOT);
    REQUIRE(copy != nullptr);
    CHECK(copy->vertexShaderSource == "// second vertex");
    CHECK(copy->fragmentShaderSource == "// second fragment");
}

TEST_CASE("a renderer settings copy finds its forward, shape, grid, final, DFG, sky, sky cube, sky prefilter, sky SH, light tiles and instance worlds shaders through the upload's slots, in that order, and keeps its tonemap and anti-aliasing", "[client][render][upload][shader]") {
    GpuCopies copies;
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    settings.forwardShader = TechEngine::AssetRef<Shader>{FORWARD_SHADER_ID, {}};
    settings.shapeShader = TechEngine::AssetRef<Shader>{SHAPE_SHADER_ID, {}};
    settings.gridShader = TechEngine::AssetRef<Shader>{GRID_SHADER_ID, {}};
    settings.finalShader = TechEngine::AssetRef<Shader>{FINAL_SHADER_ID, {}};
    settings.dfgShader = TechEngine::AssetRef<Shader>{DFG_SHADER_ID, {}};
    settings.skyShader = TechEngine::AssetRef<Shader>{SKY_SHADER_ID, {}};
    settings.skyCubeShader = TechEngine::AssetRef<Shader>{SKY_CUBE_SHADER_ID, {}};
    settings.skyPrefilterShader = TechEngine::AssetRef<Shader>{SKY_PREFILTER_SHADER_ID, {}};
    settings.skyShShader = TechEngine::AssetRef<Shader>{SKY_SH_SHADER_ID, {}};
    settings.lightTilesShader = TechEngine::AssetRef<Shader>{LIGHT_TILES_SHADER_ID, {}};
    settings.instanceWorldsShader = TechEngine::AssetRef<Shader>{INSTANCE_WORLDS_SHADER_ID, {}};
    settings.tonemap = TechEngine::Tonemap::AcesFitted;
    settings.antiAliasing = TechEngine::AntiAliasing::Msaa8x;
    const std::vector<ResourceUploadRecord> records{uploadOf(
        SETTINGS_SLOT,
        TechEngine::RENDERER_SETTINGS_TYPE_TAG,
        SETTINGS_ID,
        &settings,
        9,
        {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT, GRID_SHADER_SLOT, FINAL_SHADER_SLOT, DFG_SHADER_SLOT, SKY_SHADER_SLOT, SKY_CUBE_SHADER_SLOT, SKY_PREFILTER_SHADER_SLOT, SKY_SH_SHADER_SLOT, LIGHT_TILES_SHADER_SLOT, INSTANCE_WORLDS_SHADER_SLOT})};
    std::vector<FinishedUpload> finished;

    copies.apply(records, FIRST_FRAME, finished);

    REQUIRE(finished == std::vector<FinishedUpload>{FinishedUpload{SETTINGS_SLOT, 9}});
    const GpuCopy* copy = copies.findCopy(SETTINGS_SLOT);
    REQUIRE(copy != nullptr);
    CHECK(copy->typeTag == TechEngine::RENDERER_SETTINGS_TYPE_TAG);
    CHECK(copy->forwardShader == FORWARD_SHADER_SLOT);
    CHECK(copy->shapeShader == SHAPE_SHADER_SLOT);
    CHECK(copy->gridShader == GRID_SHADER_SLOT);
    CHECK(copy->finalShader == FINAL_SHADER_SLOT);
    CHECK(copy->dfgShader == DFG_SHADER_SLOT);
    CHECK(copy->skyShader == SKY_SHADER_SLOT);
    CHECK(copy->skyCubeShader == SKY_CUBE_SHADER_SLOT);
    CHECK(copy->skyPrefilterShader == SKY_PREFILTER_SHADER_SLOT);
    CHECK(copy->skyShShader == SKY_SH_SHADER_SLOT);
    CHECK(copy->lightTilesShader == LIGHT_TILES_SHADER_SLOT);
    CHECK(copy->instanceWorldsShader == INSTANCE_WORLDS_SHADER_SLOT);
    CHECK(copy->tonemap == TechEngine::Tonemap::AcesFitted);
    CHECK(copy->antiAliasing == TechEngine::AntiAliasing::Msaa8x);
}

TEST_CASE("renderer settings with no forward shader find the shaders they name in the upload's first slots", "[client][render][upload][shader]") {
    GpuCopies copies;
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    settings.shapeShader = TechEngine::AssetRef<Shader>{SHAPE_SHADER_ID, {}};
    settings.gridShader = TechEngine::AssetRef<Shader>{GRID_SHADER_ID, {}};
    std::vector<FinishedUpload> finished;

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, 1, {SHAPE_SHADER_SLOT, GRID_SHADER_SLOT})}, FIRST_FRAME, finished);

    const GpuCopy* copy = copies.findCopy(SETTINGS_SLOT);
    REQUIRE(copy != nullptr);
    CHECK(copy->forwardShader == ResourceSlotId{});
    CHECK(copy->shapeShader == SHAPE_SHADER_SLOT);
    CHECK(copy->gridShader == GRID_SHADER_SLOT);
}

TEST_CASE("renderer settings naming no shader upload with null slots", "[client][render][upload][shader]") {
    GpuCopies copies;
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    std::vector<FinishedUpload> finished;

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, 1)}, FIRST_FRAME, finished);

    const GpuCopy* copy = copies.findCopy(SETTINGS_SLOT);
    REQUIRE(copy != nullptr);
    CHECK(copy->forwardShader == ResourceSlotId{});
    CHECK(copy->shapeShader == ResourceSlotId{});
    CHECK(copy->gridShader == ResourceSlotId{});
    CHECK(copy->finalShader == ResourceSlotId{});
    CHECK(copy->dfgShader == ResourceSlotId{});
    CHECK(copy->skyShader == ResourceSlotId{});
    CHECK(copy->skyCubeShader == ResourceSlotId{});
    CHECK(copy->skyPrefilterShader == ResourceSlotId{});
    CHECK(copy->skyShShader == ResourceSlotId{});
    CHECK(copy->lightTilesShader == ResourceSlotId{});
    CHECK(copy->instanceWorldsShader == ResourceSlotId{});
    CHECK(copy->tonemap == TechEngine::Tonemap::PbrNeutral);
    CHECK(copy->antiAliasing == TechEngine::AntiAliasing::Msaa4x);
}

TEST_CASE("a shader upload and the first renderer settings upload raise the shader generation, and a release does not", "[client][render][upload][shader]") {
    GpuCopies copies;
    Shader shader;
    shader.id = FORWARD_SHADER_ID;
    const Shader reloaded = shaderWithStages("// reloaded vertex", "// reloaded fragment");
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    std::vector<FinishedUpload> finished;
    REQUIRE(copies.getShaderGeneration() == 0);

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &shader, 1)}, FIRST_FRAME, finished);
    const std::uint64_t afterShader = copies.getShaderGeneration();
    CHECK(afterShader > 0);

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, 2)}, FIRST_FRAME, finished);
    const std::uint64_t afterSettings = copies.getShaderGeneration();
    CHECK(afterSettings > afterShader);

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &reloaded, 3)}, FIRST_FRAME + 1, finished);
    const std::uint64_t afterReload = copies.getShaderGeneration();
    CHECK(afterReload > afterSettings);

    copies.apply(std::vector<ResourceUploadRecord>{releaseOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID), releaseOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID)}, FIRST_FRAME + 2, finished);
    CHECK(copies.getShaderGeneration() == afterReload);
}

TEST_CASE("a renderer settings upload raises the shader generation only when it names other shaders than the copy it replaces", "[client][render][upload][shader]") {
    GpuCopies copies;
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    settings.forwardShader = TechEngine::AssetRef<Shader>{FORWARD_SHADER_ID, {}};
    settings.shapeShader = TechEngine::AssetRef<Shader>{SHAPE_SHADER_ID, {}};
    std::vector<FinishedUpload> finished;
    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, 1, {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT})}, FIRST_FRAME, finished);
    const std::uint64_t before = copies.getShaderGeneration();
    REQUIRE(before > 0);
    RendererSettings edited = settings;
    edited.tonemap = TechEngine::Tonemap::Reinhard;
    edited.antiAliasing = TechEngine::AntiAliasing::Off;

    SECTION("the same shaders with a new tonemap and anti-aliasing") {
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &edited, 2, {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT})}, FIRST_FRAME + 1, finished);

        CHECK(copies.getShaderGeneration() == before);
        const GpuCopy* copy = copies.findRendererSettings();
        REQUIRE(copy != nullptr);
        CHECK(copy->tonemap == TechEngine::Tonemap::Reinhard);
        CHECK(copy->antiAliasing == TechEngine::AntiAliasing::Off);
        CHECK(copy->forwardShader == FORWARD_SHADER_SLOT);
    }

    SECTION("another shader in the last field") {
        edited.instanceWorldsShader = TechEngine::AssetRef<Shader>{INSTANCE_WORLDS_SHADER_ID, {}};
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &edited, 2, {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT, INSTANCE_WORLDS_SHADER_SLOT})}, FIRST_FRAME + 1, finished);

        CHECK(copies.getShaderGeneration() > before);
    }

    SECTION("one shader fewer") {
        edited.shapeShader = {};
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &edited, 2, {FORWARD_SHADER_SLOT})}, FIRST_FRAME + 1, finished);

        CHECK(copies.getShaderGeneration() > before);
    }
}

TEST_CASE("findRendererSettings finds the renderer settings copy that is not released", "[client][render][upload][shader]") {
    static constexpr ResourceSlotId SECOND_SETTINGS_SLOT{14, 0};
    static constexpr ResourceId SECOND_SETTINGS_ID{0x5104};
    GpuCopies copies;
    Shader shader;
    shader.id = FORWARD_SHADER_ID;
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    RendererSettings secondSettings;
    secondSettings.id = SECOND_SETTINGS_ID;
    std::vector<FinishedUpload> finished;
    CHECK(copies.findRendererSettings() == nullptr);

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &shader, 1)}, FIRST_FRAME, finished);
    CHECK(copies.findRendererSettings() == nullptr);

    copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, 2)}, FIRST_FRAME, finished);
    const GpuCopy* found = copies.findRendererSettings();
    REQUIRE(found != nullptr);
    CHECK(found == copies.findCopy(SETTINGS_SLOT));
    CHECK(found->id == SETTINGS_ID);

    SECTION("a reload in the same slot is found in place of the copy it replaced") {
        RendererSettings reloaded = settings;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &reloaded, 3)}, FIRST_FRAME + 1, finished);

        CHECK(copies.findRendererSettings() == copies.findCopy(SETTINGS_SLOT));
    }

    SECTION("a released copy is not found") {
        copies.apply(std::vector<ResourceUploadRecord>{releaseOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID)}, FIRST_FRAME + 1, finished);

        CHECK(copies.findCopy(SETTINGS_SLOT) != nullptr);
        CHECK(copies.findRendererSettings() == nullptr);
    }

    SECTION("a new settings copy in another slot is found once the old one is released") {
        const std::vector<ResourceUploadRecord> records{
            releaseOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID),
            uploadOf(SECOND_SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SECOND_SETTINGS_ID, &secondSettings, 3),
        };
        copies.apply(records, FIRST_FRAME + 1, finished);

        const GpuCopy* second = copies.findRendererSettings();
        REQUIRE(second != nullptr);
        CHECK(second->id == SECOND_SETTINGS_ID);
    }
}

static PacketInstance instanceOf(const ResourceSlotId mesh) {
    PacketInstance instance;
    instance.mesh = ResourceHandle<Mesh>{mesh.index, mesh.generation};
    return instance;
}

static FramePacket packetDrawing(const ResourceSlotId mesh) {
    FramePacket packet;
    packet.instances.push_back(instanceOf(mesh));
    return packet;
}

TEST_CASE("a released copy that neither packet names is retired, and is dropped only once its stamped frame finishes", "[client][render][upload][drop]") {
    GpuCopies copies;
    const Mesh mesh{};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> load{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1)};
    copies.apply(load, FIRST_FRAME, finished);
    copies.retireUnreachable(NO_PACKETS, FIRST_FRAME);
    const std::vector<ResourceUploadRecord> release{releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID)};

    copies.apply(release, 3, finished);
    copies.retireUnreachable(NO_PACKETS, 3);

    REQUIRE(copies.findCopy(MESH_SLOT) == nullptr);
    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(0);
    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(1);
    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(2);
    REQUIRE(copies.getRetiredCount() == 0);
}

TEST_CASE("a released copy stays while either packet in the history draws it, and retires the first frame neither does", "[client][render][upload][drop]") {
    GpuCopies copies;
    const Mesh mesh{};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1),
        releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID),
    };
    copies.apply(records, FIRST_FRAME, finished);
    const FramePacket drawing = packetDrawing(MESH_SLOT);
    const FramePacket empty;
    std::array<const FramePacket*, 2> packets{};
    SECTION("drawn by the current packet") {
        packets = {nullptr, &drawing};
    }
    SECTION("named by the previous packet only") {
        packets = {&drawing, &empty};
    }

    copies.retireUnreachable(packets, 2);

    const GpuCopy* kept = copies.findCopy(MESH_SLOT);
    REQUIRE(kept != nullptr);
    REQUIRE(kept->released);
    REQUIRE(copies.getRetiredCount() == 0);

    copies.retireUnreachable(std::array<const FramePacket*, 2>{&empty, &empty}, 3);

    REQUIRE(copies.findCopy(MESH_SLOT) == nullptr);
    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(1);
    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(2);
    REQUIRE(copies.getRetiredCount() == 0);
}

TEST_CASE("a copy that is not released is never retired, even when no packet names it", "[client][render][upload][drop]") {
    GpuCopies copies;
    const Mesh mesh{};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> load{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1)};
    copies.apply(load, FIRST_FRAME, finished);

    for (std::uint64_t frame = FIRST_FRAME; frame <= 4; frame++) {
        copies.retireUnreachable(NO_PACKETS, frame);
        copies.dropFinished(frame);
    }

    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE_FALSE(copy->released);
    REQUIRE(copies.getRetiredCount() == 0);
}

TEST_CASE("a packet that draws a reused slot's new generation does not keep the released old one", "[client][render][upload][drop]") {
    GpuCopies copies;
    const Mesh released{};
    const Mesh reused{};
    const ResourceSlotId reusedSlot{MESH_SLOT.index, MESH_SLOT.generation + 1};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &released, 1),
        releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID),
        uploadOf(reusedSlot, TechEngine::MESH_TYPE_TAG, UNRELATED_ID, &reused, 2),
    };
    copies.apply(records, FIRST_FRAME, finished);
    const FramePacket drawing = packetDrawing(reusedSlot);

    copies.retireUnreachable(std::array<const FramePacket*, 2>{nullptr, &drawing}, 2);

    REQUIRE(copies.findCopy(MESH_SLOT) == nullptr);
    REQUIRE(copies.findCopy(reusedSlot) != nullptr);
    REQUIRE(copies.getRetiredCount() == 1);
}

TEST_CASE("a reload retires the old copy at once, stamped with the frame before the one being drawn", "[client][render][upload][drop]") {
    GpuCopies copies;
    const Mesh first{};
    const Mesh second{};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> load{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &first, 1, {MATERIAL_SLOT})};
    copies.apply(load, FIRST_FRAME, finished);
    const std::vector<ResourceUploadRecord> reload{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &second, 2, {TEXTURE_SLOT})};

    copies.apply(reload, 4, finished);

    REQUIRE(copies.getRetiredCount() == 1);
    const GpuCopy* copy = copies.findCopy(MESH_SLOT);
    REQUIRE(copy != nullptr);
    REQUIRE_FALSE(copy->released);
    REQUIRE(copy->dependencies == std::vector<ResourceSlotId>{TEXTURE_SLOT});
    copies.dropFinished(2);
    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(3);
    REQUIRE(copies.getRetiredCount() == 0);
    REQUIRE(copies.findCopy(MESH_SLOT) != nullptr);
}

TEST_CASE("a copy reloaded before the first frame is drawn can be dropped at once", "[client][render][upload][drop]") {
    GpuCopies copies;
    const Mesh first{};
    const Mesh second{};
    std::vector<FinishedUpload> finished;
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &first, 1),
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &second, 2),
    };

    copies.apply(records, FIRST_FRAME, finished);

    REQUIRE(copies.getRetiredCount() == 1);
    copies.dropFinished(0);
    REQUIRE(copies.getRetiredCount() == 0);
}

// The body runs on the context's thread, so it records what it sees and the case asserts afterwards.
template<typename Body>
static void runWithCopies(const char* title, Body&& body) {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, title) == std::error_code{});
    std::error_code initializeError;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runOnContext(window, [&] {
        TechEngine::GlRenderDevice device;
        GpuCopies copies;
        initializeError = copies.initialize(device);
        if (!initializeError) {
            body(device, copies);
        }
        copies.shutdown();
        device.shutdown();
        error = glGetError();
    });
    REQUIRE(loaded);
    REQUIRE(initializeError == std::error_code{});
    CHECK(error == GL_NO_ERROR);
}

static Material makeMaterial() {
    Material material;
    material.shadingModel = TechEngine::MaterialShadingModel::Unlit;
    material.alphaCutoff = 0.25F;
    material.baseColorFactor = Vec4{0.5F, 0.25F, 1.0F, 0.75F};
    material.occlusionStrength = 0.875F;
    material.roughnessFactor = 0.375F;
    material.metallicFactor = 0.625F;
    material.normalScale = 1.5F;
    material.emissiveFactor = Vec3{2.0F, 3.0F, 4.0F};
    material.specular = 0.25F;
    return material;
}

TEST_CASE("a texture uploads in its file's format with every mip, and is made resident once", "[client][render][upload][window][gpu]") {
    static constexpr std::array<TextureFormat, 4> FORMATS{TextureFormat::Bc7Srgb, TextureFormat::Bc7Unorm, TextureFormat::Bc5Unorm, TextureFormat::Rgb9E5};
    std::array<bool, FORMATS.size()> created{};
    std::array<bool, FORMATS.size()> resident{};
    runWithCopies("GpuCopies texture formats test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        std::vector<Texture> textures;
        for (const TextureFormat format: FORMATS) {
            textures.push_back(makeTexture(format, 8, 4));
        }
        std::vector<ResourceUploadRecord> records;
        for (std::size_t i = 0; i < textures.size(); i++) {
            records.push_back(uploadOf(ResourceSlotId{static_cast<std::uint32_t>(10 + i), 0}, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &textures[i], i + 1));
        }
        std::vector<FinishedUpload> finished;

        copies.apply(records, FIRST_FRAME, finished);

        for (std::size_t i = 0; i < records.size(); i++) {
            const GpuCopy* copy = copies.findCopy(records[i].slot);
            created[i] = copy != nullptr && copy->texture.valid();
            const std::uint64_t handle = created[i] ? device.getBindlessHandle(copy->texture) : 0;
            resident[i] = handle != 0 && glIsTextureHandleResidentARB(handle) == GL_TRUE;
        }
    });

    for (std::size_t i = 0; i < FORMATS.size(); i++) {
        CHECK(created[i]);
        CHECK(resident[i]);
    }
}

TEST_CASE("each material writes its 96-byte record with the handles of the inputs it names, and an empty input stays zero", "[client][render][upload][window][gpu]") {
    Material material = makeMaterial();
    material.occlusionRoughnessMetallicTexture.id = TEXTURE_ID;
    material.emissiveTexture.id = SECOND_TEXTURE_ID;
    bool found = false;
    std::uint32_t recordIndex = TechEngine::DEFAULT_MATERIAL_RECORD;
    GpuMaterial record;
    std::uint64_t packedHandle = 0;
    std::uint64_t emissiveHandle = 0;
    runWithCopies("GpuCopies material record test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        const Texture packed = makeTexture(TextureFormat::Bc7Unorm, 4, 4);
        const Texture emissive = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> textures{
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &packed, 1),
            uploadOf(SECOND_TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SECOND_TEXTURE_ID, &emissive, 2),
        };
        copies.apply(textures, FIRST_FRAME, finished);
        const std::vector<ResourceUploadRecord> materials{uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 3, {TEXTURE_SLOT, SECOND_TEXTURE_SLOT})};

        copies.apply(materials, FIRST_FRAME, finished);

        const GpuCopy* materialCopy = copies.findCopy(MATERIAL_SLOT);
        found = materialCopy != nullptr;
        if (found) {
            recordIndex = materialCopy->materialRecord;
            record = copies.getMaterials().getRecord(recordIndex);
        }
        packedHandle = device.getBindlessHandle(copies.findCopy(TEXTURE_SLOT)->texture);
        emissiveHandle = device.getBindlessHandle(copies.findCopy(SECOND_TEXTURE_SLOT)->texture);
    });

    REQUIRE(found);
    CHECK(recordIndex != TechEngine::DEFAULT_MATERIAL_RECORD);
    CHECK(record.albedo == material.baseColorFactor);
    CHECK(record.emissiveFactor == material.emissiveFactor);
    CHECK(record.alphaCutoff == material.alphaCutoff);
    CHECK(record.occlusionStrength == material.occlusionStrength);
    CHECK(record.roughnessFactor == material.roughnessFactor);
    CHECK(record.metallicFactor == material.metallicFactor);
    CHECK(record.normalScale == material.normalScale);
    CHECK(record.shadingModel == static_cast<std::uint32_t>(TechEngine::MaterialShadingModel::Unlit));
    CHECK(record.specular == material.specular);
    CHECK(packedHandle != 0);
    CHECK(emissiveHandle != 0);
    CHECK(handleAt(record, BASE_COLOR_INPUT) == 0);
    CHECK(handleAt(record, PACKED_ORM_INPUT) == packedHandle);
    CHECK(handleAt(record, NORMAL_INPUT) == 0);
    CHECK(handleAt(record, EMISSIVE_INPUT) == emissiveHandle);
}

TEST_CASE("a material uploaded before its texture gets the texture's handle when the texture arrives", "[client][render][upload][window][gpu]") {
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    GpuMaterial record;
    std::uint64_t textureHandle = 0;
    runWithCopies("GpuCopies late texture test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        const Texture texture = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 1, {TEXTURE_SLOT}),
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &texture, 2),
        };
        std::vector<FinishedUpload> finished;

        copies.apply(records, FIRST_FRAME, finished);

        record = copies.getMaterials().getRecord(copies.findCopy(MATERIAL_SLOT)->materialRecord);
        textureHandle = device.getBindlessHandle(copies.findCopy(TEXTURE_SLOT)->texture);
    });

    CHECK(textureHandle != 0);
    CHECK(handleAt(record, BASE_COLOR_INPUT) == textureHandle);
    CHECK(handleAt(record, PACKED_ORM_INPUT) == 0);
}

TEST_CASE("a texture reload rewrites every material that names it with the new handle, and leaves the others alone", "[client][render][upload][window][gpu]") {
    Material reloadedUser = makeMaterial();
    reloadedUser.baseColorTexture.id = TEXTURE_ID;
    reloadedUser.emissiveTexture.id = TEXTURE_ID;
    Material otherUser = makeMaterial();
    otherUser.baseColorTexture.id = SECOND_TEXTURE_ID;
    std::uint64_t oldHandle = 0;
    std::uint64_t newHandle = 0;
    std::uint64_t otherHandle = 0;
    GpuMaterial reloadedRecord;
    GpuMaterial otherRecord;
    runWithCopies("GpuCopies texture reload test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        const Texture other = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        const Texture reloaded = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> load{
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1),
            uploadOf(SECOND_TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SECOND_TEXTURE_ID, &other, 2),
            uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &reloadedUser, 3, {TEXTURE_SLOT, TEXTURE_SLOT}),
            uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &otherUser, 4, {SECOND_TEXTURE_SLOT}),
        };
        copies.apply(load, FIRST_FRAME, finished);
        oldHandle = device.getBindlessHandle(copies.findCopy(TEXTURE_SLOT)->texture);
        otherHandle = device.getBindlessHandle(copies.findCopy(SECOND_TEXTURE_SLOT)->texture);
        const std::vector<ResourceUploadRecord> reload{uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &reloaded, 5)};

        copies.apply(reload, FIRST_FRAME, finished);

        newHandle = device.getBindlessHandle(copies.findCopy(TEXTURE_SLOT)->texture);
        reloadedRecord = copies.getMaterials().getRecord(copies.findCopy(MATERIAL_SLOT)->materialRecord);
        otherRecord = copies.getMaterials().getRecord(copies.findCopy(SECOND_MATERIAL_SLOT)->materialRecord);
    });

    CHECK(newHandle != 0);
    CHECK(newHandle != oldHandle);
    CHECK(handleAt(reloadedRecord, BASE_COLOR_INPUT) == newHandle);
    CHECK(handleAt(reloadedRecord, EMISSIVE_INPUT) == newHandle);
    CHECK(handleAt(reloadedRecord, PACKED_ORM_INPUT) == 0);
    CHECK(handleAt(otherRecord, BASE_COLOR_INPUT) == otherHandle);
}

TEST_CASE("record 0 holds the default material from initialize, and no material is given it", "[client][render][upload][window][gpu]") {
    const Material material = makeMaterial();
    GpuMaterial defaultRecord;
    std::uint32_t materialRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    bool bufferCreated = false;
    runWithCopies("GpuCopies default material test", [&](TechEngine::IRenderDevice&, GpuCopies& copies) {
        bufferCreated = copies.getMaterials().getBuffer().valid();
        const std::vector<ResourceUploadRecord> records{uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 1)};
        std::vector<FinishedUpload> finished;

        copies.apply(records, FIRST_FRAME, finished);

        defaultRecord = copies.getMaterials().getRecord(TechEngine::DEFAULT_MATERIAL_RECORD);
        materialRecord = copies.findCopy(MATERIAL_SLOT)->materialRecord;
    });

    CHECK(bufferCreated);
    CHECK(defaultRecord == TechEngine::MaterialBuffer::getDefaultMaterial());
    CHECK(defaultRecord.albedo == Vec4{1.0F, 1.0F, 1.0F, 1.0F});
    CHECK(defaultRecord.roughnessFactor == 1.0F);
    CHECK(defaultRecord.metallicFactor == 0.0F);
    CHECK(materialRecord != TechEngine::DEFAULT_MATERIAL_RECORD);
}

TEST_CASE("a material reload keeps its record and writes the new values over it", "[client][render][upload][window][gpu]") {
    const Material first = makeMaterial();
    Material reloaded = makeMaterial();
    reloaded.baseColorFactor = Vec4{0.0F, 1.0F, 0.0F, 1.0F};
    reloaded.roughnessFactor = 0.125F;
    std::uint32_t firstRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    std::uint32_t reloadedRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    std::uint32_t nextRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    GpuMaterial record;
    runWithCopies("GpuCopies material reload test", [&](TechEngine::IRenderDevice&, GpuCopies& copies) {
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> load{uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &first, 1)};
        copies.apply(load, FIRST_FRAME, finished);
        firstRecord = copies.findCopy(MATERIAL_SLOT)->materialRecord;
        const std::vector<ResourceUploadRecord> reload{uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &reloaded, 2)};

        copies.apply(reload, FIRST_FRAME, finished);
        const std::vector<ResourceUploadRecord> another{uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &first, 3)};
        copies.apply(another, FIRST_FRAME, finished);

        reloadedRecord = copies.findCopy(MATERIAL_SLOT)->materialRecord;
        nextRecord = copies.findCopy(SECOND_MATERIAL_SLOT)->materialRecord;
        record = copies.getMaterials().getRecord(reloadedRecord);
    });

    CHECK(firstRecord != TechEngine::DEFAULT_MATERIAL_RECORD);
    CHECK(reloadedRecord == firstRecord);
    CHECK(nextRecord == firstRecord + 1);
    CHECK(record.albedo == reloaded.baseColorFactor);
    CHECK(record.roughnessFactor == reloaded.roughnessFactor);
}

static Mesh makeTriangle() {
    Mesh mesh;
    mesh.positions = {Vec3{0.0F, 0.0F, 0.0F}, Vec3{1.0F, 0.0F, 0.0F}, Vec3{0.0F, 1.0F, 0.0F}};
    mesh.indices = {0, 1, 2};
    return mesh;
}

TEST_CASE("a dropped mesh frees its range, so the next mesh of the same size is placed there", "[client][render][upload][drop][window][gpu]") {
    const Mesh triangle = makeTriangle();
    static constexpr ResourceSlotId EARLY_SLOT{7, 0};
    static constexpr ResourceSlotId LATE_SLOT{8, 0};
    GeometryRange dropped;
    GeometryRange kept;
    GeometryRange beforeDrop;
    GeometryRange afterDrop;
    runWithCopies("GpuCopies mesh drop test", [&](TechEngine::IRenderDevice&, GpuCopies& copies) {
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> load{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &triangle, 1),
            uploadOf(SECOND_MESH_SLOT, TechEngine::MESH_TYPE_TAG, UNRELATED_ID, &triangle, 2),
        };
        copies.apply(load, FIRST_FRAME, finished);
        dropped = copies.findCopy(MESH_SLOT)->geometry;
        kept = copies.findCopy(SECOND_MESH_SLOT)->geometry;
        const std::vector<ResourceUploadRecord> release{releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID)};
        copies.apply(release, 2, finished);
        copies.retireUnreachable(NO_PACKETS, 2);

        const std::vector<ResourceUploadRecord> early{uploadOf(EARLY_SLOT, TechEngine::MESH_TYPE_TAG, UNRELATED_ID, &triangle, 3)};
        copies.apply(early, 2, finished);
        beforeDrop = copies.findCopy(EARLY_SLOT)->geometry;
        copies.dropFinished(1);
        const std::vector<ResourceUploadRecord> late{uploadOf(LATE_SLOT, TechEngine::MESH_TYPE_TAG, UNRELATED_ID, &triangle, 4)};
        copies.apply(late, 2, finished);
        afterDrop = copies.findCopy(LATE_SLOT)->geometry;
    });

    CHECK(dropped.vertexCount == 3);
    CHECK(kept.baseVertex != dropped.baseVertex);
    CHECK(beforeDrop.baseVertex != dropped.baseVertex);
    CHECK(afterDrop == dropped);
}

TEST_CASE("a mesh's default material and that material's texture stay while a packet draws the mesh, and retire with it", "[client][render][upload][drop][window][gpu]") {
    Mesh mesh;
    mesh.slots = {MeshSlot{"slot", 0, 0, MATERIAL_ID}};
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    const Material later = makeMaterial();
    bool chainKept = false;
    bool chainGone = false;
    std::size_t retiredWhileDrawn = 99;
    std::size_t retiredAfter = 0;
    std::size_t liveBeforeDrop = 0;
    std::size_t liveAfterDrop = 0;
    std::uint32_t droppedRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    std::uint32_t reusedRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    runWithCopies("GpuCopies dependency drop test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        const Texture texture = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> load{
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &texture, 1),
            uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {TEXTURE_SLOT}),
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 3, {MATERIAL_SLOT}),
        };
        copies.apply(load, FIRST_FRAME, finished);
        droppedRecord = copies.findCopy(MATERIAL_SLOT)->materialRecord;
        const std::vector<ResourceUploadRecord> releases{
            releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID),
            releaseOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID),
            releaseOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID),
        };
        copies.apply(releases, 2, finished);
        const FramePacket drawing = packetDrawing(MESH_SLOT);

        copies.retireUnreachable(std::array<const FramePacket*, 2>{nullptr, &drawing}, 2);

        chainKept = copies.findCopy(MESH_SLOT) != nullptr && copies.findCopy(MATERIAL_SLOT) != nullptr && copies.findCopy(TEXTURE_SLOT) != nullptr;
        retiredWhileDrawn = copies.getRetiredCount();
        copies.retireUnreachable(NO_PACKETS, 3);
        chainGone = copies.findCopy(MESH_SLOT) == nullptr && copies.findCopy(MATERIAL_SLOT) == nullptr && copies.findCopy(TEXTURE_SLOT) == nullptr;
        retiredAfter = copies.getRetiredCount();
        liveBeforeDrop = device.getLiveObjectCount();
        copies.dropFinished(2);
        liveAfterDrop = device.getLiveObjectCount();
        const std::vector<ResourceUploadRecord> another{uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &later, 4)};
        copies.apply(another, 3, finished);
        reusedRecord = copies.findCopy(SECOND_MATERIAL_SLOT)->materialRecord;
    });

    CHECK(chainKept);
    CHECK(retiredWhileDrawn == 0);
    CHECK(chainGone);
    CHECK(retiredAfter == 3);
    CHECK(liveAfterDrop == liveBeforeDrop - 1);
    CHECK(droppedRecord != TechEngine::DEFAULT_MATERIAL_RECORD);
    CHECK(reusedRecord == droppedRecord);
}

TEST_CASE("a texture reload destroys the old texture only once the frame before the reload has finished", "[client][render][upload][drop][window][gpu]") {
    std::size_t afterLoad = 0;
    std::size_t afterReload = 0;
    std::size_t afterEarlyDrop = 0;
    std::size_t afterDrop = 0;
    runWithCopies("GpuCopies texture drop test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        const Texture reloaded = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> load{uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1)};
        copies.apply(load, FIRST_FRAME, finished);
        afterLoad = device.getLiveObjectCount();
        const std::vector<ResourceUploadRecord> reload{uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &reloaded, 2)};

        copies.apply(reload, 3, finished);

        afterReload = device.getLiveObjectCount();
        copies.dropFinished(1);
        afterEarlyDrop = device.getLiveObjectCount();
        copies.dropFinished(2);
        afterDrop = device.getLiveObjectCount();
    });

    CHECK(afterReload == afterLoad + 1);
    CHECK(afterEarlyDrop == afterReload);
    CHECK(afterDrop == afterLoad);
}

TEST_CASE("dropping a material reload's old copy leaves the record the new copy kept", "[client][render][upload][drop][window][gpu]") {
    const Material first = makeMaterial();
    Material reloaded = makeMaterial();
    reloaded.baseColorFactor = Vec4{0.0F, 1.0F, 0.0F, 1.0F};
    std::uint32_t keptRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    std::uint32_t nextRecord = TechEngine::DEFAULT_MATERIAL_RECORD;
    std::size_t retiredAfterDrop = 99;
    GpuMaterial record;
    runWithCopies("GpuCopies material drop test", [&](TechEngine::IRenderDevice&, GpuCopies& copies) {
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> load{uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &first, 1)};
        copies.apply(load, FIRST_FRAME, finished);
        const std::vector<ResourceUploadRecord> reload{uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &reloaded, 2)};
        copies.apply(reload, 2, finished);
        keptRecord = copies.findCopy(MATERIAL_SLOT)->materialRecord;

        copies.dropFinished(1);

        retiredAfterDrop = copies.getRetiredCount();
        const std::vector<ResourceUploadRecord> another{uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &first, 3)};
        copies.apply(another, 2, finished);
        nextRecord = copies.findCopy(SECOND_MATERIAL_SLOT)->materialRecord;
        record = copies.getMaterials().getRecord(keptRecord);
    });

    CHECK(retiredAfterDrop == 0);
    CHECK(keptRecord != TechEngine::DEFAULT_MATERIAL_RECORD);
    CHECK(nextRecord != keptRecord);
    CHECK(record.albedo == reloaded.baseColorFactor);
}

TEST_CASE("shutdown destroys the textures of retired copies too", "[client][render][upload][drop][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "GpuCopies retired shutdown test") == std::error_code{});
    std::error_code initializeError;
    std::size_t retired = 0;
    std::size_t liveAfterShutdown = 99;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runOnContext(window, [&] {
        TechEngine::GlRenderDevice device;
        GpuCopies copies;
        initializeError = copies.initialize(device);
        const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        const Texture reloaded = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        std::vector<FinishedUpload> finished;
        const std::vector<ResourceUploadRecord> records{
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1),
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &reloaded, 2),
        };
        copies.apply(records, FIRST_FRAME, finished);
        retired = copies.getRetiredCount();

        copies.shutdown();

        liveAfterShutdown = device.getLiveObjectCount();
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(loaded);
    REQUIRE(initializeError == std::error_code{});
    CHECK(retired == 1);
    CHECK(liveAfterShutdown == 0);
    CHECK(error == GL_NO_ERROR);
}

struct HeadlessCopies {
    TechEngine::NullRenderDevice device;
    GpuCopies copies;
    std::vector<FinishedUpload> finished;

    HeadlessCopies() {
        REQUIRE(copies.initialize(device) == std::error_code{});
    }

    ~HeadlessCopies() {
        copies.shutdown();
        device.shutdown();
    }

    HeadlessCopies(const HeadlessCopies&) = delete;

    HeadlessCopies& operator=(const HeadlessCopies&) = delete;

    void apply(const ResourceUploadRecord& record, const std::uint64_t frame) {
        copies.apply(std::vector<ResourceUploadRecord>{record}, frame, finished);
    }

    // Takes every record that is left, so the next new material has to grow the buffer.
    void fillMaterialBuffer(const Material& material, const std::uint32_t recordsUsed) {
        std::vector<ResourceUploadRecord> records;
        for (std::uint32_t record = recordsUsed + 1; record < TechEngine::MATERIAL_BUFFER_INITIAL_CAPACITY; record++) {
            records.push_back(uploadOf(ResourceSlotId{1000 + record, 0}, TechEngine::MATERIAL_TYPE_TAG, UNRELATED_ID, &material, 1000 + record));
        }
        copies.apply(records, FIRST_FRAME, finished);
        finished.clear();
    }

    std::uint64_t textureHandle(const ResourceSlotId slot) const {
        const GpuCopy* copy = copies.findCopy(slot);
        REQUIRE(copy != nullptr);
        REQUIRE(copy->texture.valid());
        return device.getBindlessHandle(copy->texture);
    }

    GpuMaterial materialRecord(const ResourceSlotId slot) const {
        const GpuCopy* copy = copies.findCopy(slot);
        REQUIRE(copy != nullptr);
        REQUIRE(copy->materialRecord != TechEngine::DEFAULT_MATERIAL_RECORD);
        return copies.getMaterials().getRecord(copy->materialRecord);
    }
};

TEST_CASE("a mesh or a material upload raises the draw generation, a reload included, and no other upload or release does", "[client][render][upload]") {
    HeadlessCopies headless;
    const Mesh mesh;
    const Material material = makeMaterial();
    const Texture texture = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    const Shader shader = shaderWithStages("vertex", "fragment");
    RendererSettings settings;
    settings.id = SETTINGS_ID;
    std::uint64_t last = headless.copies.getDrawGeneration();
    const auto raises = [&](const ResourceUploadRecord& record) {
        headless.apply(record, FIRST_FRAME);
        const std::uint64_t before = std::exchange(last, headless.copies.getDrawGeneration());
        return last > before;
    };

    CHECK(raises(uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1)));
    CHECK(raises(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2)));
    CHECK(raises(uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 3)));
    CHECK(raises(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 4)));
    CHECK_FALSE(raises(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &texture, 5)));
    CHECK_FALSE(raises(uploadOf(FORWARD_SHADER_SLOT, TechEngine::SHADER_TYPE_TAG, FORWARD_SHADER_ID, &shader, 6)));
    CHECK_FALSE(raises(uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, 7)));
    CHECK_FALSE(raises(releaseOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID)));
}

TEST_CASE("a texture replacement that fails keeps the old texture and every binding to it, reports its token, and a later one still replaces it", "[client][render][upload][replace]") {
    HeadlessCopies headless;
    const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    const Texture refused = makeTexture(TextureFormat::Bc7Srgb, 16, 16);
    const Texture replacement = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1), FIRST_FRAME);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {TEXTURE_SLOT}), FIRST_FRAME);
    const std::uint64_t firstHandle = headless.textureHandle(TEXTURE_SLOT);
    const std::size_t liveObjects = headless.device.getLiveObjectCount();
    REQUIRE(firstHandle != 0);

    headless.device.failNextTexture(ClientError::GpuAllocationFailed);
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &refused, 3), 3);
    CHECK(headless.copies.getRetiredCount() == 0);
    headless.copies.dropFinished(3);

    CHECK(headless.finished.back() == FinishedUpload{TEXTURE_SLOT, 3});
    CHECK(headless.device.getLiveObjectCount() == liveObjects);
    CHECK(headless.textureHandle(TEXTURE_SLOT) == firstHandle);
    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->textureHeight == 4);
    CHECK(handleAt(headless.materialRecord(MATERIAL_SLOT), BASE_COLOR_INPUT) == firstHandle);

    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &replacement, 4), 4);

    const std::uint64_t replacementHandle = headless.textureHandle(TEXTURE_SLOT);
    CHECK(replacementHandle != firstHandle);
    CHECK(handleAt(headless.materialRecord(MATERIAL_SLOT), BASE_COLOR_INPUT) == replacementHandle);
    CHECK(headless.copies.getRetiredCount() == 1);
    headless.copies.dropFinished(3);
    CHECK(headless.device.getLiveObjectCount() == liveObjects);
}

TEST_CASE("a texture whose first upload fails still gets a copy, reports its token and can be replaced", "[client][render][upload][replace]") {
    HeadlessCopies headless;
    Texture broken = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    broken.width = 0;
    const Texture replacement = makeTexture(TextureFormat::Bc7Srgb, 4, 4);

    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &broken, 1), FIRST_FRAME);

    const GpuCopy* copy = headless.copies.findCopy(TEXTURE_SLOT);
    REQUIRE(copy != nullptr);
    CHECK_FALSE(copy->texture.valid());
    CHECK(headless.finished == std::vector<FinishedUpload>{FinishedUpload{TEXTURE_SLOT, 1}});

    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &replacement, 2), 2);

    CHECK(headless.textureHandle(TEXTURE_SLOT) != 0);
}

TEST_CASE("a live material takes an edit and keeps its record while the material buffer cannot grow", "[client][render][upload][replace]") {
    HeadlessCopies headless;
    const Material material = makeMaterial();
    Material edited = makeMaterial();
    edited.baseColorFactor = Vec4{0.0F, 1.0F, 0.0F, 1.0F};
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 1), FIRST_FRAME);
    headless.fillMaterialBuffer(material, 1);
    const std::uint32_t liveRecord = headless.copies.findCopy(MATERIAL_SLOT)->materialRecord;
    const TechEngine::BufferHandle buffer = headless.copies.getMaterials().getBuffer();
    const std::size_t bufferSize = headless.copies.getMaterials().getBufferSize();
    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &material, 2), 2);
    REQUIRE(headless.copies.findCopy(SECOND_MATERIAL_SLOT)->materialRecord == TechEngine::DEFAULT_MATERIAL_RECORD);

    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &edited, 3), 3);
    headless.copies.dropFinished(3);

    CHECK(headless.finished.back() == FinishedUpload{MATERIAL_SLOT, 3});
    CHECK(headless.copies.findCopy(MATERIAL_SLOT)->materialRecord == liveRecord);
    CHECK(headless.materialRecord(MATERIAL_SLOT).albedo == edited.baseColorFactor);
    CHECK(headless.copies.getMaterials().getBuffer() == buffer);
    CHECK(headless.copies.getMaterials().getBufferSize() == bufferSize);

    headless.device.failNextBuffer({});
    headless.apply(uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &material, 4), 4);

    const std::uint32_t recoveredRecord = headless.copies.findCopy(SECOND_MATERIAL_SLOT)->materialRecord;
    CHECK(recoveredRecord != TechEngine::DEFAULT_MATERIAL_RECORD);
    CHECK(recoveredRecord != liveRecord);
    CHECK(headless.copies.getMaterials().getBufferSize() == 2 * bufferSize);
    CHECK(headless.materialRecord(MATERIAL_SLOT).albedo == edited.baseColorFactor);
}

TEST_CASE("a texture replacement reaches a live material while the material buffer cannot grow", "[client][render][upload][replace]") {
    HeadlessCopies headless;
    const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    const Texture replacement = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
    const Material filler = makeMaterial();
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1), FIRST_FRAME);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {TEXTURE_SLOT}), FIRST_FRAME);
    headless.fillMaterialBuffer(filler, 1);
    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &filler, 3), 2);

    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &replacement, 4), 3);

    CHECK(handleAt(headless.materialRecord(MATERIAL_SLOT), BASE_COLOR_INPUT) == headless.textureHandle(TEXTURE_SLOT));
    // The forced failure is still armed, so the replacement never tried to grow the buffer.
    TechEngine::BufferHandle probe;
    CHECK(headless.device.createBuffer({16, TechEngine::BufferUsage::Dynamic}, probe) == ClientError::InvalidRenderDescription);
}

TEST_CASE("a material replacement that fails keeps the copy it would have replaced, and a later one succeeds", "[client][render][upload][replace]") {
    HeadlessCopies headless;
    const Material filler = makeMaterial();
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    headless.fillMaterialBuffer(filler, 0);
    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 1, {TEXTURE_SLOT}), 2);

    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {SECOND_TEXTURE_SLOT}), 3);

    CHECK(headless.finished == std::vector<FinishedUpload>{FinishedUpload{MATERIAL_SLOT, 1}, FinishedUpload{MATERIAL_SLOT, 2}});
    CHECK(headless.copies.getRetiredCount() == 0);
    CHECK(headless.copies.findCopy(MATERIAL_SLOT)->dependencies == std::vector<ResourceSlotId>{TEXTURE_SLOT});
    CHECK(headless.copies.findCopy(MATERIAL_SLOT)->textureSlots[BASE_COLOR_INPUT] == TEXTURE_SLOT);
    CHECK(headless.copies.findCopy(MATERIAL_SLOT)->materialRecord == TechEngine::DEFAULT_MATERIAL_RECORD);

    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 3, {SECOND_TEXTURE_SLOT}), 4);

    CHECK(headless.copies.findCopy(MATERIAL_SLOT)->dependencies == std::vector<ResourceSlotId>{SECOND_TEXTURE_SLOT});
    CHECK(headless.materialRecord(MATERIAL_SLOT).albedo == material.baseColorFactor);
}

TEST_CASE("a mesh replacement that fails keeps the old geometry range and slots", "[client][render][upload][replace]") {
    HeadlessCopies headless;
    Mesh first = makeTriangle();
    first.slots = {MeshSlot{"first", 0, 3, MATERIAL_ID}};
    // Too large for a block that exists, so it needs new buffers, and those fail.
    Mesh oversized = makeTriangle();
    oversized.positions.resize(static_cast<std::size_t>(TechEngine::GEOMETRY_BLOCK_CAPACITY.vertices) + 1);
    headless.apply(uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &first, 1, {MATERIAL_SLOT}), FIRST_FRAME);
    const GeometryRange range = headless.copies.findCopy(MESH_SLOT)->geometry;
    REQUIRE(range.vertexCount == 3);

    headless.device.failNextBuffer(ClientError::InvalidRenderDescription);
    headless.apply(uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &oversized, 2), 2);
    headless.copies.dropFinished(2);

    CHECK(headless.finished.back() == FinishedUpload{MESH_SLOT, 2});
    CHECK(headless.copies.getRetiredCount() == 0);
    CHECK(headless.copies.findCopy(MESH_SLOT)->geometry == range);
    CHECK(headless.copies.findCopy(MESH_SLOT)->meshSlots == std::vector<GpuMeshSlot>{GpuMeshSlot{0, 3, MATERIAL_SLOT}});
}

TEST_CASE("a sampler change keeps the texture, uploads no pixels and gives every material that names it the new handle", "[client][render][upload][replace][sampler]") {
    HeadlessCopies headless;
    const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    Texture edited = first;
    edited.sampler.wrapU = TechEngine::TextureWrap::Mirror;
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1), FIRST_FRAME);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {TEXTURE_SLOT}), FIRST_FRAME);
    headless.apply(uploadOf(SECOND_MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, SECOND_MATERIAL_ID, &material, 3, {TEXTURE_SLOT}), FIRST_FRAME);
    const TechEngine::TextureHandle texture = headless.copies.findCopy(TEXTURE_SLOT)->texture;
    const std::uint64_t firstHandle = headless.textureHandle(TEXTURE_SLOT);
    const std::size_t uploads = headless.device.getPixelUploadCount();
    const std::size_t liveObjects = headless.device.getLiveObjectCount();
    REQUIRE(uploads > 0);

    ResourceUploadRecord edit = uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &edited, 4);
    edit.isSamePixels = true;
    headless.apply(edit, 3);

    const std::uint64_t editedHandle = headless.textureHandle(TEXTURE_SLOT);
    CHECK(headless.finished.back() == FinishedUpload{TEXTURE_SLOT, 4});
    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->texture == texture);
    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->textureHeight == 4);
    CHECK(headless.device.getPixelUploadCount() == uploads);
    CHECK(editedHandle != firstHandle);
    CHECK(handleAt(headless.materialRecord(MATERIAL_SLOT), BASE_COLOR_INPUT) == editedHandle);
    CHECK(handleAt(headless.materialRecord(SECOND_MATERIAL_SLOT), BASE_COLOR_INPUT) == editedHandle);

    headless.copies.dropFinished(3);
    CHECK(headless.device.getLiveObjectCount() == liveObjects);
    CHECK(headless.textureHandle(TEXTURE_SLOT) == editedHandle);
}

TEST_CASE("a sampler change on a slot with no valid texture uploads the pixels", "[client][render][upload][replace][sampler]") {
    HeadlessCopies headless;
    Texture broken = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    broken.width = 0;
    const Texture edited = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &broken, 1), FIRST_FRAME);
    const std::size_t uploads = headless.device.getPixelUploadCount();

    ResourceUploadRecord edit = uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &edited, 2);
    edit.isSamePixels = true;
    headless.apply(edit, 2);

    CHECK(headless.textureHandle(TEXTURE_SLOT) != 0);
    CHECK(headless.device.getPixelUploadCount() == uploads + edited.mips.size());
}

TEST_CASE("a sampler change after a failed texture replacement uploads the new pixels, and the next one uploads none", "[client][render][upload][replace][sampler]") {
    HeadlessCopies headless;
    const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    const Texture replacement = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
    Texture edited = replacement;
    edited.sampler.wrapU = TechEngine::TextureWrap::Mirror;
    Texture editedAgain = replacement;
    editedAgain.sampler.wrapU = TechEngine::TextureWrap::Clamp;
    Material material = makeMaterial();
    material.baseColorTexture.id = TEXTURE_ID;
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1), FIRST_FRAME);
    headless.apply(uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {TEXTURE_SLOT}), FIRST_FRAME);
    const TechEngine::TextureHandle firstTexture = headless.copies.findCopy(TEXTURE_SLOT)->texture;
    const std::size_t liveObjects = headless.device.getLiveObjectCount();
    headless.device.failNextTexture(ClientError::GpuAllocationFailed);
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &replacement, 3), 2);
    REQUIRE(headless.copies.findCopy(TEXTURE_SLOT)->texture == firstTexture);
    const std::size_t uploads = headless.device.getPixelUploadCount();

    ResourceUploadRecord edit = uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &edited, 4);
    edit.isSamePixels = true;
    headless.apply(edit, 3);

    const TechEngine::TextureHandle recovered = headless.copies.findCopy(TEXTURE_SLOT)->texture;
    CHECK(headless.finished.back() == FinishedUpload{TEXTURE_SLOT, 4});
    CHECK(recovered != firstTexture);
    CHECK(headless.device.getPixelUploadCount() == uploads + replacement.mips.size());
    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->textureHeight == 8);
    CHECK(handleAt(headless.materialRecord(MATERIAL_SLOT), BASE_COLOR_INPUT) == headless.textureHandle(TEXTURE_SLOT));
    CHECK(headless.copies.getRetiredCount() == 1);
    headless.copies.dropFinished(2);
    CHECK(headless.device.getLiveObjectCount() == liveObjects);

    const std::size_t recoveredUploads = headless.device.getPixelUploadCount();
    const std::uint64_t recoveredHandle = headless.textureHandle(TEXTURE_SLOT);
    ResourceUploadRecord nextEdit = uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &editedAgain, 5);
    nextEdit.isSamePixels = true;
    headless.apply(nextEdit, 4);

    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->texture == recovered);
    CHECK(headless.device.getPixelUploadCount() == recoveredUploads);
    CHECK(headless.textureHandle(TEXTURE_SLOT) != recoveredHandle);
    CHECK(handleAt(headless.materialRecord(MATERIAL_SLOT), BASE_COLOR_INPUT) == headless.textureHandle(TEXTURE_SLOT));
}

TEST_CASE("a sampler change that fails after a failed texture replacement keeps the old texture, and the one after it still uploads the pixels", "[client][render][upload][replace][sampler]") {
    HeadlessCopies headless;
    const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
    const Texture replacement = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1), FIRST_FRAME);
    const TechEngine::TextureHandle firstTexture = headless.copies.findCopy(TEXTURE_SLOT)->texture;
    const std::uint64_t firstHandle = headless.textureHandle(TEXTURE_SLOT);
    const std::size_t uploads = headless.device.getPixelUploadCount();
    headless.device.failNextTexture(ClientError::GpuAllocationFailed);
    headless.apply(uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &replacement, 2), 2);

    Texture edited = replacement;
    edited.sampler.wrapU = TechEngine::TextureWrap::Mirror;
    ResourceUploadRecord edit = uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &edited, 3);
    edit.isSamePixels = true;
    headless.device.failNextTexture(ClientError::GpuAllocationFailed);
    headless.apply(edit, 3);

    CHECK(headless.finished.back() == FinishedUpload{TEXTURE_SLOT, 3});
    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->texture == firstTexture);
    CHECK(headless.textureHandle(TEXTURE_SLOT) == firstHandle);
    CHECK(headless.copies.getRetiredCount() == 0);
    CHECK(headless.device.getPixelUploadCount() == uploads);

    edit.token = 4;
    headless.apply(edit, 4);

    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->texture != firstTexture);
    CHECK(headless.copies.findCopy(TEXTURE_SLOT)->textureHeight == 8);
    CHECK(headless.device.getPixelUploadCount() == uploads + replacement.mips.size());
}

TEST_CASE("a texture replacement the GL device refuses keeps the old texture resident and bound, and a later one replaces it", "[client][render][upload][replace][window][gpu]") {
    std::uint64_t firstHandle = 0;
    std::uint64_t keptHandle = 0;
    std::uint64_t keptMaterialHandle = 0;
    std::uint64_t replacedHandle = 0;
    std::uint64_t replacedMaterialHandle = 0;
    bool keptIsResident = false;
    std::size_t liveBefore = 0;
    std::size_t liveAfterRefusal = 0;
    std::size_t retiredAfterRefusal = 99;
    std::vector<FinishedUpload> finished;
    runWithCopies("GpuCopies refused replacement test", [&](TechEngine::IRenderDevice& device, GpuCopies& copies) {
        int maxSize = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
        const Texture first = makeTexture(TextureFormat::Bc7Srgb, 4, 4);
        const Texture tooWide = makeTexture(TextureFormat::Bc7Srgb, static_cast<std::uint32_t>(maxSize) + 4, 4);
        const Texture replacement = makeTexture(TextureFormat::Bc7Srgb, 8, 8);
        Material material = makeMaterial();
        material.baseColorTexture.id = TEXTURE_ID;
        const auto bindlessHandle = [&] {
            const GpuCopy* copy = copies.findCopy(TEXTURE_SLOT);
            return copy != nullptr && copy->texture.valid() ? device.getBindlessHandle(copy->texture) : std::uint64_t{0};
        };
        const auto materialHandle = [&] {
            const GpuCopy* copy = copies.findCopy(MATERIAL_SLOT);
            return copy != nullptr ? handleAt(copies.getMaterials().getRecord(copy->materialRecord), BASE_COLOR_INPUT) : std::uint64_t{0};
        };
        const std::vector<ResourceUploadRecord> load{
            uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &first, 1),
            uploadOf(MATERIAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, MATERIAL_ID, &material, 2, {TEXTURE_SLOT}),
        };
        copies.apply(load, FIRST_FRAME, finished);
        firstHandle = bindlessHandle();
        liveBefore = device.getLiveObjectCount();

        const std::vector<ResourceUploadRecord> refused{uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &tooWide, 3)};
        copies.apply(refused, 2, finished);
        keptHandle = bindlessHandle();
        keptMaterialHandle = materialHandle();
        keptIsResident = keptHandle != 0 && glIsTextureHandleResidentARB(keptHandle) == GL_TRUE;
        liveAfterRefusal = device.getLiveObjectCount();
        retiredAfterRefusal = copies.getRetiredCount();

        const std::vector<ResourceUploadRecord> reload{uploadOf(TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, TEXTURE_ID, &replacement, 4)};
        copies.apply(reload, 3, finished);
        replacedHandle = bindlessHandle();
        replacedMaterialHandle = materialHandle();
    });

    CHECK(finished == std::vector<FinishedUpload>{FinishedUpload{TEXTURE_SLOT, 1}, FinishedUpload{MATERIAL_SLOT, 2}, FinishedUpload{TEXTURE_SLOT, 3}, FinishedUpload{TEXTURE_SLOT, 4}});
    REQUIRE(firstHandle != 0);
    CHECK(keptHandle == firstHandle);
    CHECK(keptMaterialHandle == firstHandle);
    CHECK(keptIsResident);
    CHECK(liveAfterRefusal == liveBefore);
    CHECK(retiredAfterRefusal == 0);
    CHECK(replacedHandle != 0);
    CHECK(replacedHandle != firstHandle);
    CHECK(replacedMaterialHandle == replacedHandle);
}
