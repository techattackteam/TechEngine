#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/time/Clock.hpp>
#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/client/render/LightCountRamp.hpp>
#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <render/FramePacketPool.hpp>
#include <render/FrameRenderer.hpp>
#include <render/FrameView.hpp>
#include <render/GpuCopies.hpp>
#include <render/LightBins.hpp>
#include <render/LightList.hpp>
#include <render/PacketHistory.hpp>
#include <render/ViewTargets.hpp>
#include <render/device/GlRenderDevice.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/NullRenderDevice.hpp>
#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/buffer/Buffer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using TechEngine::FramePacket;
using TechEngine::FrameView;
using TechEngine::Mat4;
using TechEngine::Material;
using TechEngine::MaterialAlphaMode;
using TechEngine::Mesh;
using TechEngine::MeshSlot;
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

enum class FrameShaderFailure { VertexCompile, FragmentCompile, Link };

static PFNGLSHADERSOURCEPROC g_originalShaderSource = nullptr;
static FrameShaderFailure g_shaderFailure = FrameShaderFailure::VertexCompile;

static void GLAD_API_PTR failingShaderSource(unsigned int shader, int count, const char* const* source, const int* length) {
    int type = 0;
    glGetShaderiv(shader, GL_SHADER_TYPE, &type);
    const char* replacement = nullptr;
    if ((g_shaderFailure == FrameShaderFailure::VertexCompile && type == GL_VERTEX_SHADER) || (g_shaderFailure == FrameShaderFailure::FragmentCompile && type == GL_FRAGMENT_SHADER)) {
        replacement = "#version 460 core\ninvalid shader source";
    } else if (g_shaderFailure == FrameShaderFailure::Link && type == GL_VERTEX_SHADER) {
        replacement = "#version 460 core\nout vec3 mismatch; void main() { mismatch = vec3(1.0); gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }";
    } else if (g_shaderFailure == FrameShaderFailure::Link && type == GL_FRAGMENT_SHADER) {
        replacement = "#version 450 core\nin vec4 mismatch; out vec4 color; void main() { color = mismatch; }";
    }
    if (replacement != nullptr) {
        g_originalShaderSource(shader, 1, &replacement, nullptr);
    } else {
        g_originalShaderSource(shader, count, source, length);
    }
}

struct FrameShaderFailureScope {
    explicit FrameShaderFailureScope(FrameShaderFailure failure) {
        g_shaderFailure = failure;
        g_originalShaderSource = glad_glShaderSource;
        glad_glShaderSource = failingShaderSource;
    }

    ~FrameShaderFailureScope() {
        glad_glShaderSource = g_originalShaderSource;
    }
};

static constexpr int IMAGE_SIZE = 64;
using Image = std::array<std::byte, static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE * 4>;

static constexpr std::uint64_t FIRST_FRAME = 1;

static constexpr ResourceSlotId MESH_SLOT{1, 0};
static constexpr ResourceSlotId GREEN_SLOT{2, 0};
static constexpr ResourceSlotId DISCARDED_CUTOUT_SLOT{3, 0};
static constexpr ResourceSlotId KEPT_CUTOUT_SLOT{4, 0};
static constexpr ResourceId MESH_ID{0x6001};
static constexpr ResourceId GREEN_ID{0x6002};
static constexpr ResourceId DISCARDED_CUTOUT_ID{0x6003};
static constexpr ResourceId KEPT_CUTOUT_ID{0x6004};
static constexpr ResourceSlotId UNLIT_GREEN_SLOT{5, 0};
static constexpr ResourceId UNLIT_GREEN_ID{0x6005};

static constexpr ResourceSlotId SETTINGS_SLOT{20, 0};
static constexpr ResourceSlotId FORWARD_SHADER_SLOT{21, 0};
static constexpr ResourceSlotId SHAPE_SHADER_SLOT{22, 0};
static constexpr ResourceSlotId GRID_SHADER_SLOT{23, 0};
static constexpr ResourceSlotId FINAL_SHADER_SLOT{24, 0};
static constexpr ResourceSlotId DFG_SHADER_SLOT{25, 0};
static constexpr ResourceSlotId SKY_SHADER_SLOT{26, 0};
static constexpr ResourceSlotId SKY_CUBE_SHADER_SLOT{27, 0};
static constexpr ResourceSlotId SKY_PREFILTER_SHADER_SLOT{28, 0};
static constexpr ResourceSlotId SKY_SH_SHADER_SLOT{29, 0};
static constexpr ResourceSlotId LIGHT_TILES_SHADER_SLOT{30, 0};
static constexpr ResourceSlotId INSTANCE_WORLDS_SHADER_SLOT{31, 0};
static constexpr ResourceId SETTINGS_ID{0x6101};

static constexpr const char* FORWARD_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/forward/Forward.teshader";
static constexpr const char* SHAPE_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/editor/Shape.teshader";
static constexpr const char* GRID_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/editor/Grid.teshader";
static constexpr const char* FINAL_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/image/Final.teshader";
static constexpr const char* DFG_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/lighting/Dfg.teshader";
static constexpr const char* SKY_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/sky/Sky.teshader";
static constexpr const char* SKY_CUBE_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/sky/SkyCube.teshader";
static constexpr const char* SKY_PREFILTER_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/sky/SkyPrefilter.teshader";
static constexpr const char* SKY_SH_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/sky/SkySh.teshader";
static constexpr const char* LIGHT_TILES_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/lighting/LightTiles.teshader";
static constexpr const char* INSTANCE_WORLDS_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/forward/InstanceWorlds.teshader";

static constexpr std::uint64_t VIEW_TOKEN = TechEngine::VIEW_TEXTURE_TOKEN_BIT | 1;
static constexpr std::uint64_t SECOND_VIEW_TOKEN = TechEngine::VIEW_TEXTURE_TOKEN_BIT | 2;

static constexpr std::string_view BLUE_FRAGMENT_SOURCE = "out vec4 outColor;\nvoid main() {\n    outColor = vec4(0.0, 0.0, 1.0, 1.0);\n}\n";

static constexpr std::array<float, 4> RED_CLEAR{1.0F, 0.0F, 0.0F, 1.0F};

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

// Each face is wound counter-clockwise as seen from the origin, so a camera there fills the image with front faces whichever axis is its forward.
static void addInwardFace(Mesh& mesh, const Vec3& forward, const Vec3& up) {
    constexpr float HALF_SIZE = 3.0f;
    const Vec3 right = glm::cross(forward, up);
    const Vec3 center = forward * HALF_SIZE;
    const auto base = static_cast<std::uint32_t>(mesh.positions.size());
    mesh.positions.push_back(center + (-right - up) * HALF_SIZE);
    mesh.positions.push_back(center + (right - up) * HALF_SIZE);
    mesh.positions.push_back(center + (right + up) * HALF_SIZE);
    mesh.positions.push_back(center + (-right + up) * HALF_SIZE);
    mesh.normals.insert(mesh.normals.end(), 4, -forward);
    for (const std::uint32_t corner: {0U, 1U, 2U, 0U, 2U, 3U}) {
        mesh.indices.push_back(base + corner);
    }
}

static Mesh makeInwardCube(const ResourceId defaultMaterial) {
    Mesh mesh;
    mesh.id = MESH_ID;
    addInwardFace(mesh, Vec3{0.0f, 0.0f, -1.0f}, Vec3{0.0f, 1.0f, 0.0f});
    addInwardFace(mesh, Vec3{0.0f, 0.0f, 1.0f}, Vec3{0.0f, 1.0f, 0.0f});
    addInwardFace(mesh, Vec3{-1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    addInwardFace(mesh, Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    addInwardFace(mesh, Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, -1.0f});
    addInwardFace(mesh, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f});
    mesh.slots.push_back(MeshSlot{"cube", 0, static_cast<std::uint32_t>(mesh.indices.size()), defaultMaterial});
    return mesh;
}

static Material makeMaterial(const ResourceId id, const Vec4& baseColorFactor, const MaterialAlphaMode alphaMode = MaterialAlphaMode::Opaque, const float alphaCutoff = 0.5f) {
    Material material;
    material.id = id;
    material.baseColorFactor = baseColorFactor;
    material.alphaMode = alphaMode;
    material.alphaCutoff = alphaCutoff;
    return material;
}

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

static bool readEngineShader(const char* path, Shader& out) {
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file) {
        return false;
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(file.tellg()));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        return false;
    }
    const std::error_code readError = out.read(bytes);
    return !readError;
}

struct RendererShaders {
    Shader forward;
    Shader shape;
    Shader grid;
    Shader finalPass;
    Shader dfg;
    Shader sky;
    Shader skyCube;
    Shader skyPrefilter;
    Shader skySh;
    Shader lightTiles;
    Shader instanceWorlds;
    RendererSettings settings;
};

static bool readRendererShaders(RendererShaders& out) {
    const bool forwardRead = readEngineShader(FORWARD_SHADER_PATH, out.forward);
    const bool shapeRead = readEngineShader(SHAPE_SHADER_PATH, out.shape);
    const bool gridRead = readEngineShader(GRID_SHADER_PATH, out.grid);
    const bool finalRead = readEngineShader(FINAL_SHADER_PATH, out.finalPass);
    const bool dfgRead = readEngineShader(DFG_SHADER_PATH, out.dfg);
    const bool skyRead = readEngineShader(SKY_SHADER_PATH, out.sky);
    const bool skyCubeRead = readEngineShader(SKY_CUBE_SHADER_PATH, out.skyCube);
    const bool skyPrefilterRead = readEngineShader(SKY_PREFILTER_SHADER_PATH, out.skyPrefilter);
    const bool skyShRead = readEngineShader(SKY_SH_SHADER_PATH, out.skySh);
    const bool lightTilesRead = readEngineShader(LIGHT_TILES_SHADER_PATH, out.lightTiles);
    const bool instanceWorldsRead = readEngineShader(INSTANCE_WORLDS_SHADER_PATH, out.instanceWorlds);
    out.settings.id = SETTINGS_ID;
    out.settings.forwardShader = TechEngine::AssetRef<Shader>{out.forward.id, {}};
    out.settings.shapeShader = TechEngine::AssetRef<Shader>{out.shape.id, {}};
    out.settings.gridShader = TechEngine::AssetRef<Shader>{out.grid.id, {}};
    out.settings.finalShader = TechEngine::AssetRef<Shader>{out.finalPass.id, {}};
    out.settings.dfgShader = TechEngine::AssetRef<Shader>{out.dfg.id, {}};
    out.settings.skyShader = TechEngine::AssetRef<Shader>{out.sky.id, {}};
    out.settings.skyCubeShader = TechEngine::AssetRef<Shader>{out.skyCube.id, {}};
    out.settings.skyPrefilterShader = TechEngine::AssetRef<Shader>{out.skyPrefilter.id, {}};
    out.settings.skyShShader = TechEngine::AssetRef<Shader>{out.skySh.id, {}};
    out.settings.lightTilesShader = TechEngine::AssetRef<Shader>{out.lightTiles.id, {}};
    out.settings.instanceWorldsShader = TechEngine::AssetRef<Shader>{out.instanceWorlds.id, {}};
    return forwardRead && shapeRead && gridRead && finalRead && dfgRead && skyRead && skyCubeRead && skyPrefilterRead && skyShRead && lightTilesRead && instanceWorldsRead;
}

static ResourceUploadRecord settingsUpload(const RendererShaders& shaders, const std::uint64_t token) {
    return uploadOf(
        SETTINGS_SLOT,
        TechEngine::RENDERER_SETTINGS_TYPE_TAG,
        SETTINGS_ID,
        &shaders.settings,
        token,
        {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT, GRID_SHADER_SLOT, FINAL_SHADER_SLOT, DFG_SHADER_SLOT, SKY_SHADER_SLOT, SKY_CUBE_SHADER_SLOT, SKY_PREFILTER_SHADER_SLOT, SKY_SH_SHADER_SLOT, LIGHT_TILES_SHADER_SLOT, INSTANCE_WORLDS_SHADER_SLOT});
}

static ResourceUploadRecord shaderUpload(const ResourceSlotId slot, const Shader& shader, const std::uint64_t token) {
    return uploadOf(slot, TechEngine::SHADER_TYPE_TAG, shader.id, &shader, token);
}

// The material goes to GREEN_SLOT, whatever its colour.
static void uploadMeshAndMaterial(TechEngine::GpuCopies& copies, const Mesh& mesh, const Material& material) {
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &mesh, 1),
        uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &material, 2),
    };
    std::vector<TechEngine::FinishedUpload> finished;
    copies.apply(records, FIRST_FRAME, finished);
}

static ResourceHandle<Material> materialHandle(const ResourceSlotId slot) {
    return ResourceHandle<Material>{slot.index, slot.generation};
}

// The renderer knows a packet by its sequence, so a case that changes a packet it already prepared gives it a new one.
static std::uint64_t nextPacketSequence() {
    static std::uint64_t sequence = 0;
    sequence++;
    return sequence;
}

// For a view with no previous packet, and more than any case's instances.
static const std::vector<std::uint32_t> NO_MATCHES(256, TechEngine::NO_PREVIOUS_INSTANCE);

// The view points into packet, so both stay where the caller declared them.
static void fillFrame(FramePacket& packet, FrameView& view, const Mat4& world, const std::vector<ResourceHandle<Material>>& materials, const bool hasCamera) {
    packet.sequence = nextPacketSequence();
    packet.instances.clear();
    packet.materials = materials;
    packet.instanceWorlds = {world};
    packet.instances.push_back(TechEngine::PacketInstance{
        .mesh = ResourceHandle<Mesh>{MESH_SLOT.index, MESH_SLOT.generation},
        .firstMaterial = 0,
        .materialCount = static_cast<std::uint32_t>(materials.size()),
    });
    view = FrameView{};
    view.packet = &packet;
    view.previousInstances = NO_MATCHES;
    view.clearColor = RED_CLEAR;
    view.hasCamera = hasCamera;
    view.camera.settings.verticalFieldOfView = 90.0f;
    view.camera.settings.nearPlane = 0.1f;
    view.camera.settings.farPlane = 10.0f;
}

// Unlit, so the image holds the base colour as it is, with no exposure and no tonemap.
static void drawOnce(TechEngine::FrameRenderer& renderer, const FrameView& view, const TechEngine::GpuCopies& copies, const TechEngine::ViewTarget& target, const TechEngine::RenderExtent& extent) {
    renderer.prepare(view, copies);
    const TechEngine::PacketCamera* camera = view.hasCamera ? &view.camera : nullptr;
    renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = extent, .camera = camera, .viewMode = TechEngine::ViewMode::Unlit});
}

static TechEngine::ViewRequest requestOf(const std::uint64_t token, const int width, const int height) {
    TechEngine::ViewRequest request;
    request.token = token;
    request.width = width;
    request.height = height;
    request.visible = true;
    return request;
}

static std::size_t countPixels(const Image& image, const unsigned char red, const unsigned char green, const unsigned char blue, const int width = IMAGE_SIZE, const int height = IMAGE_SIZE) {
    std::size_t count = 0;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const std::size_t i = (static_cast<std::size_t>(y) * IMAGE_SIZE + static_cast<std::size_t>(x)) * 4;
            const auto channel = [&](const std::size_t at) {
                return static_cast<unsigned char>(image[at]);
            };
            if (channel(i) == red && channel(i + 1) == green && channel(i + 2) == blue && channel(i + 3) == 255) {
                count++;
            }
        }
    }
    return count;
}

static std::array<unsigned char, 4> pixelAt(const Image& image, const int x, const int y) {
    const std::size_t i = (static_cast<std::size_t>(y) * IMAGE_SIZE + static_cast<std::size_t>(x)) * 4;
    return {static_cast<unsigned char>(image[i]), static_cast<unsigned char>(image[i + 1]), static_cast<unsigned char>(image[i + 2]), static_cast<unsigned char>(image[i + 3])};
}

static constexpr std::uint64_t FIRST_SHADER_TOKEN = 101;

// Requires that the run started and left no GL error.
// A multisampled image cannot be read back, so a case that reads the view's hdrColor needs Off.
template<typename Body>
static void runForward(const char* title, Body&& body, const bool uploadShaders = true, const TechEngine::AntiAliasing antiAliasing = TechEngine::AntiAliasing::Off) {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    RendererShaders shaders;
    const bool shadersRead = !uploadShaders || readRendererShaders(shaders);
    INFO(
        "The engine's shaders are read from " << FORWARD_SHADER_PATH << ", " << SHAPE_SHADER_PATH << ", " << GRID_SHADER_PATH << ", " << FINAL_SHADER_PATH << ", " << DFG_SHADER_PATH << ", " << SKY_SHADER_PATH << ", " << SKY_CUBE_SHADER_PATH << ", " << SKY_PREFILTER_SHADER_PATH
                                              << ", " << SKY_SH_SHADER_PATH << ", " << LIGHT_TILES_SHADER_PATH << " and " << INSTANCE_WORLDS_SHADER_PATH);
    REQUIRE(shadersRead);
    REQUIRE(window.open(320, 240, title) == std::error_code{});
    bool initialized = false;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runOnContext(window, [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::GpuCopies copies;
        TechEngine::FrameRenderer renderer;
        TechEngine::ViewTargets targets;
        const std::error_code copiesError = copies.initialize(device);
        targets.initialize(device);
        const std::error_code targetsError = targets.update(std::vector<TechEngine::ViewRequest>{requestOf(VIEW_TOKEN, IMAGE_SIZE, IMAGE_SIZE)}, antiAliasing);
        const TechEngine::ViewTarget* target = targets.findTarget(VIEW_TOKEN);
        initialized = !copiesError && !targetsError && target != nullptr;
        if (initialized) {
            renderer.initialize(device);
            if (uploadShaders) {
                const std::vector<ResourceUploadRecord> records{
                    settingsUpload(shaders, FIRST_SHADER_TOKEN),
                    shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, FIRST_SHADER_TOKEN + 1),
                    shaderUpload(SHAPE_SHADER_SLOT, shaders.shape, FIRST_SHADER_TOKEN + 2),
                    shaderUpload(GRID_SHADER_SLOT, shaders.grid, FIRST_SHADER_TOKEN + 3),
                    shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, FIRST_SHADER_TOKEN + 4),
                    shaderUpload(DFG_SHADER_SLOT, shaders.dfg, FIRST_SHADER_TOKEN + 5),
                    shaderUpload(SKY_SHADER_SLOT, shaders.sky, FIRST_SHADER_TOKEN + 6),
                    shaderUpload(SKY_CUBE_SHADER_SLOT, shaders.skyCube, FIRST_SHADER_TOKEN + 7),
                    shaderUpload(SKY_PREFILTER_SHADER_SLOT, shaders.skyPrefilter, FIRST_SHADER_TOKEN + 8),
                    shaderUpload(SKY_SH_SHADER_SLOT, shaders.skySh, FIRST_SHADER_TOKEN + 9),
                    shaderUpload(LIGHT_TILES_SHADER_SLOT, shaders.lightTiles, FIRST_SHADER_TOKEN + 10),
                    shaderUpload(INSTANCE_WORLDS_SHADER_SLOT, shaders.instanceWorlds, FIRST_SHADER_TOKEN + 11),
                };
                std::vector<TechEngine::FinishedUpload> finished;
                copies.apply(records, FIRST_FRAME, finished);
            }
            body(device, copies, renderer, target->displayColor, *target);
        }
        renderer.shutdown();
        targets.shutdown();
        copies.shutdown();
        device.shutdown();
        error = glGetError();
    });
    REQUIRE(loaded);
    REQUIRE(initialized);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("a forward shader that fails to compile or link builds no program and the pass only clears, and the next shader upload builds it", "[client][render][window][gpu]") {
    FrameShaderFailure failure = FrameShaderFailure::VertexCompile;
    SECTION("Vertex compilation fails") {
        failure = FrameShaderFailure::VertexCompile;
    }
    SECTION("Fragment compilation fails") {
        failure = FrameShaderFailure::FragmentCompile;
    }
    SECTION("Shader interfaces fail to link") {
        failure = FrameShaderFailure::Link;
    }

    Image failed{};
    Image rebuilt{};
    std::size_t liveBeforeBuild = 0;
    std::size_t liveAfterFailure = 0;
    std::size_t liveAfterShutdown = 0;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    runForward(
        "Shader failure test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
            const std::vector<ResourceUploadRecord> records{
                uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
                uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
                settingsUpload(shaders, 3),
                shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 4),
                shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, 5),
            };
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(records, FIRST_FRAME, finished);

            const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            liveBeforeBuild = device.getLiveObjectCount();
            {
                const FrameShaderFailureScope failureScope{failure};
                drawOnce(renderer, view, copies, target, full);
            }
            device.readTexture(color, 0, 0, failed);
            liveAfterFailure = device.getLiveObjectCount();

            copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 6), shaderUpload(INSTANCE_WORLDS_SHADER_SLOT, shaders.instanceWorlds, 7)}, FIRST_FRAME + 1, finished);
            drawOnce(renderer, view, copies, target, full);
            device.readTexture(color, 0, 0, rebuilt);

            renderer.shutdown();
            liveAfterShutdown = device.getLiveObjectCount();
        },
        false);

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(failed, 255, 0, 0) == total);
    CHECK(liveAfterFailure == liveBeforeBuild);
    CHECK(countPixels(rebuilt, 0, 255, 0) == total);
    CHECK(liveAfterShutdown == liveBeforeBuild);
}

TEST_CASE("the forward pass only clears until the renderer settings and their shader have both arrived, in either order", "[client][render][window][gpu]") {
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    std::vector<std::vector<ResourceUploadRecord>> arrivals;

    SECTION("the settings first, then the shader") {
        arrivals.push_back({settingsUpload(shaders, 3)});
        arrivals.push_back({shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 4)});
    }

    SECTION("the shader first, then the settings") {
        arrivals.push_back({shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 3)});
        arrivals.push_back({settingsUpload(shaders, 4)});
    }

    Image beforeAny{};
    std::vector<Image> afterEach(arrivals.size());
    runForward(
        "Shader arrival test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
            // The final and the instance worlds shaders arrive first, so the arrivals below are what each step waits on.
            const std::vector<ResourceUploadRecord> records{
                uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
                uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
                shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, 10),
                shaderUpload(INSTANCE_WORLDS_SHADER_SLOT, shaders.instanceWorlds, 11),
            };
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(records, FIRST_FRAME, finished);

            const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            drawOnce(renderer, view, copies, target, full);
            device.readTexture(color, 0, 0, beforeAny);

            for (std::size_t i = 0; i < arrivals.size(); i++) {
                copies.apply(arrivals[i], FIRST_FRAME + 1 + i, finished);
                drawOnce(renderer, view, copies, target, full);
                device.readTexture(color, 0, 0, afterEach[i]);
            }
        },
        false);

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(beforeAny, 255, 0, 0) == total);
    for (std::size_t i = 0; i + 1 < afterEach.size(); i++) {
        CHECK(countPixels(afterEach[i], 255, 0, 0) == total);
    }
    CHECK(countPixels(afterEach.back(), 0, 255, 0) == total);
}

TEST_CASE("a new upload of a forward shader rebuilds the programs from its source and frees the ones it replaces", "[client][render][window][gpu]") {
    Image before{};
    Image after{};
    std::size_t liveBefore = 0;
    std::size_t liveAfter = 0;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    Shader blue = shaders.forward;
    for (TechEngine::ShaderStageSource& stage: blue.stages) {
        if (stage.stage == TechEngine::ShaderStage::Fragment) {
            stage.source = std::string(BLUE_FRAGMENT_SOURCE);
        }
    }
    runForward("Shader rebuild test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, before);
        liveBefore = device.getLiveObjectCount();

        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, blue, 3)}, FIRST_FRAME + 1, finished);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, after);
        liveAfter = device.getLiveObjectCount();
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(before, 0, 255, 0) == total);
    CHECK(countPixels(after, 0, 0, 255) == total);
    CHECK(liveAfter == liveBefore);
}

TEST_CASE("a forward shader reload that fails to compile or link keeps the previous programs, so the pass draws as before and leaks nothing", "[client][render][window][gpu]") {
    FrameShaderFailure failure = FrameShaderFailure::VertexCompile;
    SECTION("Vertex compilation fails") {
        failure = FrameShaderFailure::VertexCompile;
    }
    SECTION("Fragment compilation fails") {
        failure = FrameShaderFailure::FragmentCompile;
    }
    SECTION("Shader interfaces fail to link") {
        failure = FrameShaderFailure::Link;
    }

    Image before{};
    Image kept{};
    Image rebuilt{};
    std::size_t liveBefore = 0;
    std::size_t liveAfterFailure = 0;
    std::size_t liveAfterRebuild = 0;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    Shader blue = shaders.forward;
    for (TechEngine::ShaderStageSource& stage: blue.stages) {
        if (stage.stage == TechEngine::ShaderStage::Fragment) {
            stage.source = std::string(BLUE_FRAGMENT_SOURCE);
        }
    }
    runForward("Shader reload failure test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, before);
        liveBefore = device.getLiveObjectCount();

        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, blue, 3)}, FIRST_FRAME + 1, finished);
        {
            const FrameShaderFailureScope failureScope{failure};
            drawOnce(renderer, view, copies, target, full);
        }
        device.readTexture(color, 0, 0, kept);
        liveAfterFailure = device.getLiveObjectCount();

        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, blue, 4)}, FIRST_FRAME + 2, finished);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, rebuilt);
        liveAfterRebuild = device.getLiveObjectCount();
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(before, 0, 255, 0) == total);
    CHECK(countPixels(kept, 0, 255, 0) == total);
    CHECK(liveAfterFailure == liveBefore);
    CHECK(countPixels(rebuilt, 0, 0, 255) == total);
    CHECK(liveAfterRebuild == liveBefore);
}

TEST_CASE("the forward pass draws base color times its factor through the main camera, and only clears without one", "[client][render][window][gpu]") {
    constexpr int SMALL_WIDTH = 32;
    constexpr int SMALL_HEIGHT = 48;
    Image noCamera{};
    Image drawn{};
    Image repeated{};
    Image small{};
    Image minimized{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Forward pass test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, false);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, noCamera);

        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, drawn);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, repeated);

        FrameView clearOnly;
        FramePacket clearPacket;
        fillFrame(clearPacket, clearOnly, Mat4(1.0f), {}, false);
        drawOnce(renderer, clearOnly, copies, target, full);
        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{SMALL_WIDTH, SMALL_HEIGHT});
        device.readTexture(color, 0, 0, small);

        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{0, SMALL_HEIGHT});
        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{SMALL_WIDTH, 0});
        device.readTexture(color, 0, 0, minimized);
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t smallArea = static_cast<std::size_t>(SMALL_WIDTH) * SMALL_HEIGHT;
    CHECK(countPixels(noCamera, 255, 0, 0) == total);
    CHECK(countPixels(drawn, 0, 255, 0) == total);
    const bool repeatedMatches = repeated == drawn;
    CHECK(repeatedMatches);
    CHECK(countPixels(small, 0, 255, 0, SMALL_WIDTH, SMALL_HEIGHT) == smallArea);
    CHECK(countPixels(small, 255, 0, 0) == total - smallArea);
    const bool minimizedMatches = minimized == small;
    CHECK(minimizedMatches);
}

TEST_CASE("a mirrored instance of a single-sided mesh is drawn, not culled", "[client][render][window][gpu]") {
    Image mirrored{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Mirrored instance test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, glm::scale(Mat4(1.0f), Vec3{-1.0f, 1.0f, 1.0f}), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE});
        device.readTexture(color, 0, 0, mirrored);
    });

    CHECK(countPixels(mirrored, 0, 255, 0) == static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE);
}

TEST_CASE("a cut-out material drops a texel whose alpha is under its cutoff and keeps one over it, in a data view too, in a single-sample view and at MSAA 4x", "[client][render][window][gpu]") {
    TechEngine::AntiAliasing antiAliasing = TechEngine::AntiAliasing::Off;
    SECTION("Off") {
        antiAliasing = TechEngine::AntiAliasing::Off;
    }
    SECTION("MSAA 4x") {
        antiAliasing = TechEngine::AntiAliasing::Msaa4x;
    }

    Image discarded{};
    Image kept{};
    Image discardedNormals{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material under = makeMaterial(DISCARDED_CUTOUT_ID, Vec4{0.0f, 1.0f, 0.0f, 0.2f}, MaterialAlphaMode::Cutout, 0.5f);
    const Material over = makeMaterial(KEPT_CUTOUT_ID, Vec4{0.0f, 1.0f, 0.0f, 0.75f}, MaterialAlphaMode::Cutout, 0.5f);
    const auto body = [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(DISCARDED_CUTOUT_SLOT, TechEngine::MATERIAL_TYPE_TAG, DISCARDED_CUTOUT_ID, &under, 2),
            uploadOf(KEPT_CUTOUT_SLOT, TechEngine::MATERIAL_TYPE_TAG, KEPT_CUTOUT_ID, &over, 3),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(DISCARDED_CUTOUT_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, discarded);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Normals});
        device.readTexture(color, 0, 0, discardedNormals);
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(KEPT_CUTOUT_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, kept);
    };
    runForward("Cut-out test", body, true, antiAliasing);

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(discarded, 255, 0, 0) == total);
    CHECK(countPixels(discardedNormals, 255, 0, 0) == total);
    CHECK(countPixels(kept, 0, 255, 0) == total);
}

TEST_CASE("a null slot material draws record 0's white, and a slot past the instance's materials draws the mesh slot's default", "[client][render][window][gpu]") {
    Image nullMaterial{};
    Image meshDefault{};
    const Mesh cube = makeInwardCube(GREEN_ID);
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Slot fallback test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 1),
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 2, {GREEN_SLOT}),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {ResourceHandle<Material>{}}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, nullMaterial);
        fillFrame(packet, view, Mat4(1.0f), {}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, 0, 0, meshDefault);
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(nullMaterial, 255, 255, 255) == total);
    CHECK(countPixels(meshDefault, 0, 255, 0) == total);
}

TEST_CASE("one prepared frame draws each view through its own camera and size, and a view with no camera only clears", "[client][render][window][gpu]") {
    constexpr int SMALL_WIDTH = 32;
    constexpr int SMALL_HEIGHT = 48;
    Image first{};
    Image firstAfterSecond{};
    Image second{};
    Image clipped{};
    Image cleared{};
    bool secondTargetCreated = false;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Two views test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        TechEngine::ViewTargets secondTargets;
        secondTargets.initialize(device);
        const std::error_code secondError = secondTargets.update(std::vector<TechEngine::ViewRequest>{requestOf(SECOND_VIEW_TOKEN, IMAGE_SIZE, IMAGE_SIZE)}, TechEngine::AntiAliasing::Off);
        const TechEngine::ViewTarget* secondTarget = secondTargets.findTarget(SECOND_VIEW_TOKEN);
        secondTargetCreated = !secondError && secondTarget != nullptr;
        if (!secondTargetCreated) {
            secondTargets.shutdown();
            return;
        }
        const TechEngine::TextureHandle secondColor = secondTarget->displayColor;

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        TechEngine::PacketCamera shortSighted = view.camera;
        shortSighted.settings.farPlane = 1.0f;
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, first);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = secondTarget, .extent = TechEngine::RenderExtent{SMALL_WIDTH, SMALL_HEIGHT}, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(secondColor, 0, 0, second);
        device.readTexture(color, 0, 0, firstAfterSecond);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = secondTarget, .extent = full, .camera = &shortSighted, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(secondColor, 0, 0, clipped);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = secondTarget, .extent = full, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(secondColor, 0, 0, cleared);

        secondTargets.shutdown();
    });

    REQUIRE(secondTargetCreated);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t smallArea = static_cast<std::size_t>(SMALL_WIDTH) * SMALL_HEIGHT;
    CHECK(countPixels(first, 0, 255, 0) == total);
    const bool firstKept = firstAfterSecond == first;
    CHECK(firstKept);
    CHECK(countPixels(second, 0, 255, 0, SMALL_WIDTH, SMALL_HEIGHT) == smallArea);
    CHECK(countPixels(clipped, 255, 0, 0) == total);
    CHECK(countPixels(cleared, 255, 0, 0) == total);
}

TEST_CASE("the stats record counts a known packet's draw commands, instances, triangles and lights, the sun and the light buffer's but no other directional light, and the views that drew it", "[client][render][window][gpu]") {
    TechEngine::RenderStats prepared;
    TechEngine::RenderStats drawn;
    TechEngine::RenderStats noPacket;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Render stats test", [&](TechEngine::IRenderDevice&, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        const TechEngine::PacketInstance greenCube = packet.instances[0];
        TechEngine::PacketInstance defaultCube = greenCube;
        defaultCube.materialCount = 0;
        packet.instances = {greenCube, greenCube, defaultCube};
        packet.instanceWorlds.resize(3, Mat4(1.0f));
        packet.directionalLights.resize(2);
        packet.hasSun = true;
        packet.sunIndex = 1;
        packet.pointLights.resize(2);
        packet.spotLights.resize(1);
        view.directionalLightWorlds.resize(2, Mat4(1.0f));
        view.pointLightWorlds.resize(2, Mat4(1.0f));
        view.spotLightWorlds.resize(1, Mat4(1.0f));

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        renderer.prepare(view, copies);
        prepared = renderer.getStats();
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera});
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full});
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera});
        drawn = renderer.getStats();

        FrameView empty;
        empty.clearColor = RED_CLEAR;
        drawOnce(renderer, empty, copies, target, full);
        noPacket = renderer.getStats();
    });

    const std::uint64_t cubeTriangles = cube.indices.size() / 3;
    CHECK(prepared.drawCommands == 2);
    CHECK(prepared.instances == 3);
    CHECK(prepared.triangles == 3 * cubeTriangles);
    CHECK(prepared.lights == 4);
    CHECK(prepared.views == 0);
    CHECK(drawn.views == 2);
    CHECK(drawn.drawCommands == prepared.drawCommands);
    CHECK(drawn.instances == prepared.instances);
    CHECK(drawn.triangles == prepared.triangles);
    CHECK(drawn.lights == prepared.lights);
    CHECK(noPacket.views == 0);
    CHECK(noPacket.drawCommands == 0);
    CHECK(noPacket.instances == 0);
    CHECK(noPacket.triangles == 0);
    CHECK(noPacket.lights == 0);
}

// The grid fades out over a fraction of the far plane, so a near one would fade it before the camera's height.
static constexpr float GRID_TEST_FAR_PLANE = 100.0f;

static Mat4 lookingDownFrom(const float height) {
    return glm::translate(Mat4(1.0f), Vec3{0.0f, height, 0.0f}) * glm::rotate(Mat4(1.0f), glm::radians(-90.0f), Vec3{1.0f, 0.0f, 0.0f});
}

// The view points into packet, so both stay where the caller declared them.
static void fillGridFrame(FramePacket& packet, FrameView& view) {
    view = FrameView{};
    view.packet = &packet;
    view.clearColor = RED_CLEAR;
    view.hasCamera = true;
    view.camera.world = lookingDownFrom(5.0f);
    view.camera.settings.verticalFieldOfView = 90.0f;
    view.camera.settings.nearPlane = 0.1f;
    view.camera.settings.farPlane = GRID_TEST_FAR_PLANE;
}

TEST_CASE("a view whose record asks for the grid draws it over the frame, and a view that does not only clears", "[client][render][window][gpu][grid]") {
    Image withGrid{};
    Image withoutGrid{};
    runForward("Grid pass test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .drawGrid = true, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withGrid);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withoutGrid);
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(withGrid, 255, 0, 0) < total);
    CHECK(countPixels(withoutGrid, 255, 0, 0) == total);
}

TEST_CASE("the grid is depth-tested, so a mesh between it and the camera hides it", "[client][render][window][gpu][grid]") {
    Image withGrid{};
    Image withoutGrid{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Grid depth test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        // Half a metre above the grid, a cube 3 metres wide whose inward faces show their floor and walls to a camera above it.
        const Mat4 world = glm::translate(Mat4(1.0f), Vec3{0.0f, 2.0f, 0.0f}) * glm::scale(Mat4(1.0f), Vec3{0.5f});
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, world, {materialHandle(GREEN_SLOT)}, true);
        view.camera.world = lookingDownFrom(8.0f);
        view.camera.settings.farPlane = GRID_TEST_FAR_PLANE;
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .drawGrid = true, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withGrid);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withoutGrid);
    });

    const std::size_t greenWithout = countPixels(withoutGrid, 0, 255, 0);
    CHECK(greenWithout > 0);
    CHECK(countPixels(withGrid, 0, 255, 0) == greenWithout);
    CHECK(countPixels(withGrid, 255, 0, 0) < countPixels(withoutGrid, 255, 0, 0));
}

TEST_CASE("a grid shader that fails to compile builds no grid pass and leaks nothing, and the next shader upload builds it", "[client][render][window][gpu][grid]") {
    Image failed{};
    Image rebuilt{};
    std::size_t liveBeforeBuild = 0;
    std::size_t liveAfterFailure = 0;
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    runForward(
        "Grid failure test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(std::vector<ResourceUploadRecord>{settingsUpload(shaders, 1), shaderUpload(GRID_SHADER_SLOT, shaders.grid, 2), shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, 3)}, FIRST_FRAME, finished);

            FramePacket packet;
            FrameView view;
            fillGridFrame(packet, view);
            const TechEngine::ViewDraw gridView{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .drawGrid = true, .viewMode = TechEngine::ViewMode::Unlit};

            liveBeforeBuild = device.getLiveObjectCount();
            {
                const FrameShaderFailureScope failureScope{FrameShaderFailure::FragmentCompile};
                renderer.prepare(view, copies);
            }
            renderer.draw(view, copies, gridView);
            device.readTexture(color, 0, 0, failed);
            liveAfterFailure = device.getLiveObjectCount();

            copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(GRID_SHADER_SLOT, shaders.grid, 4)}, FIRST_FRAME + 1, finished);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, gridView);
            device.readTexture(color, 0, 0, rebuilt);
        },
        false);

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(failed, 255, 0, 0) == total);
    CHECK(liveAfterFailure == liveBeforeBuild);
    CHECK(countPixels(rebuilt, 255, 0, 0) < total);
}

TEST_CASE("a grid shader reload that fails to compile keeps the previous grid pass, so the view draws it as before", "[client][render][window][gpu][grid]") {
    Image before{};
    Image kept{};
    std::size_t liveBefore = 0;
    std::size_t liveAfterFailure = 0;
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    runForward(
        "Grid reload failure test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(std::vector<ResourceUploadRecord>{settingsUpload(shaders, 1), shaderUpload(GRID_SHADER_SLOT, shaders.grid, 2), shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, 3)}, FIRST_FRAME, finished);

            FramePacket packet;
            FrameView view;
            fillGridFrame(packet, view);
            const TechEngine::ViewDraw gridView{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .drawGrid = true, .viewMode = TechEngine::ViewMode::Unlit};

            renderer.prepare(view, copies);
            renderer.draw(view, copies, gridView);
            device.readTexture(color, 0, 0, before);
            liveBefore = device.getLiveObjectCount();

            copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(GRID_SHADER_SLOT, shaders.grid, 4)}, FIRST_FRAME + 1, finished);
            {
                const FrameShaderFailureScope failureScope{FrameShaderFailure::FragmentCompile};
                renderer.prepare(view, copies);
            }
            renderer.draw(view, copies, gridView);
            device.readTexture(color, 0, 0, kept);
            liveAfterFailure = device.getLiveObjectCount();
        },
        false);

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(before, 255, 0, 0) < total);
    CHECK(kept == before);
    CHECK(liveAfterFailure == liveBefore);
}

TEST_CASE("a view whose record asks for shapes draws the packet's visualizers, the selected ones brighter, and a view that does not only clears", "[client][render][window][gpu][visualizers]") {
    Image withShapes{};
    Image withSelection{};
    Image withoutShapes{};
    const TechEngine::Entity light{3, 0};
    runForward("Visualizer test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        FramePacket packet;
        TechEngine::PacketLight<TechEngine::PointLight> point;
        point.entity = light;
        point.world = glm::translate(Mat4(1.0f), Vec3{0.0f, 0.0f, -5.0f});
        point.light.range = 2.0f;
        packet.pointLights.push_back(point);
        FrameView view;
        view.packet = &packet;
        view.pointLightWorlds = {point.world};
        view.clearColor = RED_CLEAR;
        view.hasCamera = true;
        view.camera.settings.verticalFieldOfView = 90.0f;
        view.camera.settings.nearPlane = 0.1f;
        view.camera.settings.farPlane = 10.0f;
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        const std::vector<TechEngine::Entity> selection{light};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .drawShapes = true, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withShapes);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .drawShapes = true, .selection = selection, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withSelection);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .selection = selection, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, withoutShapes);
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t plainLines = total - countPixels(withShapes, 255, 0, 0);
    CHECK(plainLines > 0);
    CHECK(total - countPixels(withSelection, 255, 0, 0) == plainLines);
    const bool selectionChangedColour = withSelection != withShapes;
    CHECK(selectionChangedColour);
    CHECK(countPixels(withoutShapes, 255, 0, 0) == total);
}

// The sRGB encode of a linear value, as an Rgba8 channel.
static int srgbByte(const float linear) {
    const float clamped = std::clamp(linear, 0.0f, 1.0f);
    const float encoded = clamped <= 0.0031308f ? 12.92f * clamped : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(std::lround(encoded * 255.0f));
}

static bool isNear(const unsigned char actual, const int expected) {
    return std::abs(static_cast<int>(actual) - expected) <= 1;
}

TEST_CASE("the exposure is 1 / 1.2 at EV100 0, halves with each step, and is 1 / (1.2 * 2^15) at 15", "[client][render]") {
    CHECK(TechEngine::FrameRenderer::getExposure(0.0f) == Catch::Approx(1.0 / 1.2));
    CHECK(TechEngine::FrameRenderer::getExposure(15.0f) == Catch::Approx(1.0 / (1.2 * 32768.0)));
    CHECK(TechEngine::FrameRenderer::getExposure(1.0f) == Catch::Approx(TechEngine::FrameRenderer::getExposure(0.0f) / 2.0));
    CHECK(TechEngine::FrameRenderer::getExposure(-1.0f) == Catch::Approx(2.0 / 1.2));
}

static void addSun(FramePacket& packet, FrameView& view, const Mat4& world, const float illuminance) {
    TechEngine::DirectionalLight light;
    light.illuminance = illuminance;
    packet.directionalLights.push_back(TechEngine::PacketLight<TechEngine::DirectionalLight>{.world = world, .light = light});
    view.directionalLightWorlds.push_back(world);
    packet.hasSun = true;
    packet.sunIndex = static_cast<std::uint32_t>(packet.directionalLights.size() - 1);
}

TEST_CASE("a view in Unlit draws the base colour, a view in Lit lights a lit material only through the sun and draws an unlit material's base colour times the exposure, and a view that names no mode draws Lit", "[client][render][window][gpu][viewmodes]") {
    Image unnamed{};
    Image litWithoutSun{};
    Image unlit{};
    Image unlitMaterialInLit{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    Material unlitGreen = makeMaterial(UNLIT_GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    unlitGreen.shadingModel = TechEngine::MaterialShadingModel::Unlit;
    runForward("Lit and unlit view mode test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
            uploadOf(UNLIT_GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, UNLIT_GREEN_ID, &unlitGreen, 3),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        const float halfExposure = std::log2(1.0f / (1.2f * 0.5f));
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        view.camera.settings.exposure = halfExposure;
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera});
        device.readTexture(color, 0, 0, unnamed);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
        device.readTexture(color, 0, 0, litWithoutSun);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, unlit);

        FramePacket sunPacket;
        FrameView sunView;
        fillFrame(sunPacket, sunView, Mat4(1.0f), {materialHandle(UNLIT_GREEN_SLOT)}, true);
        addSun(sunPacket, sunView, Mat4(1.0f), 100000.0f);
        sunView.camera.settings.exposure = halfExposure;
        renderer.prepare(sunView, copies);
        renderer.draw(sunView, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &sunView.camera, .viewMode = TechEngine::ViewMode::Lit});
        device.readTexture(color, 0, 0, unlitMaterialInLit);
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(unlit, 0, 255, 0) == total);
    CHECK(countPixels(litWithoutSun, 0, 0, 0) == total);
    const bool unnamedIsLit = unnamed == litWithoutSun;
    CHECK(unnamedIsLit);
    // PBR Neutral leaves a colour whose brightest channel is under 0.76 as it is, so a half green stays half green.
    const std::array<unsigned char, 4> centre = pixelAt(unlitMaterialInLit, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    CHECK(centre[0] == 0);
    CHECK(isNear(centre[1], srgbByte(0.5f)));
    CHECK(centre[2] == 0);
}

TEST_CASE("the sun lights a face it shines on head-on more than one it grazes, and leaves a face it shines on from behind black", "[client][render][window][gpu][lit]") {
    Image headOn{};
    Image grazing{};
    Image behind{};
    const Mesh cube = makeInwardCube(ResourceId{});
    Material matte = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    matte.metallicFactor = 0.0f;
    matte.roughnessFactor = 1.0f;
    runForward("Sun direction test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, matte);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        // The camera looks down -Z at the face whose normal is +Z, and a sun with no turn shines down -Z onto it.
        const auto drawUnder = [&](const float yawDegrees, Image& out) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            addSun(packet, view, glm::rotate(Mat4(1.0f), glm::radians(yawDegrees), Vec3{0.0f, 1.0f, 0.0f}), std::numbers::pi_v<float>);
            view.camera.settings.exposure = std::log2(1.0f / 1.2f);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
            device.readTexture(color, 0, 0, out);
        };
        drawUnder(0.0f, headOn);
        drawUnder(75.0f, grazing);
        drawUnder(180.0f, behind);
    });

    const std::array<unsigned char, 4> headOnCentre = pixelAt(headOn, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    const std::array<unsigned char, 4> grazingCentre = pixelAt(grazing, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    const std::array<unsigned char, 4> behindCentre = pixelAt(behind, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    CHECK(headOnCentre[1] > grazingCentre[1]);
    CHECK(grazingCentre[1] > 0);
    const bool behindIsBlack = behindCentre == std::array<unsigned char, 4>{0, 0, 0, 255};
    CHECK(behindIsBlack);
}

TEST_CASE("a mirror metal reflecting a bright sun head-on writes the half-float maximum into the image, and no pixel holds infinity", "[client][render][window][gpu][lit]") {
    static constexpr float HALF_FLOAT_MAX = 65504.0f;
    std::vector<float> image(static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE * 4);
    const Mesh cube = makeInwardCube(ResourceId{});
    Material mirror = makeMaterial(GREEN_ID, Vec4{1.0f, 1.0f, 1.0f, 1.0f});
    mirror.metallicFactor = 1.0f;
    mirror.roughnessFactor = 0.0f;
    runForward("Half-float clamp test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, mirror);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        addSun(packet, view, Mat4(1.0f), 150000.0f);
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
        device.readTexture(target.hdrColor, 0, 0, std::as_writable_bytes(std::span{image}));
    });

    std::size_t overflowing = 0;
    for (const float value: image) {
        if (!std::isfinite(value) || value > HALF_FLOAT_MAX) {
            overflowing++;
        }
    }
    CHECK(overflowing == 0);
    const std::size_t centre = (static_cast<std::size_t>(IMAGE_SIZE / 2) * IMAGE_SIZE + IMAGE_SIZE / 2) * 4;
    CHECK(image[centre] == HALF_FLOAT_MAX);
}

static void addPointLight(FramePacket& packet, FrameView& view, const Mat4& world, const float luminousPower, const float range) {
    TechEngine::PointLight light;
    light.luminousPower = luminousPower;
    light.range = range;
    packet.pointLights.push_back(TechEngine::PacketLight<TechEngine::PointLight>{.world = world, .light = light});
    view.pointLightWorlds.push_back(world);
}

static void addSpotLight(FramePacket& packet, FrameView& view, const Mat4& world, const float luminousPower, const float outerConeAngle) {
    TechEngine::SpotLight light;
    light.luminousPower = luminousPower;
    light.innerConeAngle = 0.0f;
    light.outerConeAngle = outerConeAngle;
    packet.spotLights.push_back(TechEngine::PacketLight<TechEngine::SpotLight>{.world = world, .light = light});
    view.spotLightWorlds.push_back(world);
}

TEST_CASE("a point light lights the face in front of it only within its range, and a spot light only inside its cone", "[client][render][window][gpu][lit]") {
    Image pointInRange{};
    Image pointOutOfRange{};
    Image narrowSpot{};
    Image spotTurnedAway{};
    const Mesh cube = makeInwardCube(ResourceId{});
    Material matte = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    matte.metallicFactor = 0.0f;
    matte.roughnessFactor = 1.0f;
    // At the face 1 m away this gives an illuminance of pi lux, which a matte white face shows near 1 at an exposure of 1.
    const float luminousPower = 4.0f * std::numbers::pi_v<float> * std::numbers::pi_v<float>;
    runForward("Local light test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, matte);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        // The camera sits at the centre of the cube and looks down -Z at the face 1 m away, as the lights do.
        const auto drawWith = [&](const auto& addLights, Image& out) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            addLights(packet, view);
            view.camera.settings.exposure = std::log2(1.0f / 1.2f);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
            device.readTexture(color, 0, 0, out);
        };
        drawWith(
            [&](FramePacket& packet, FrameView& view) {
                addPointLight(packet, view, Mat4(1.0f), luminousPower, 10.0f);
            },
            pointInRange);
        drawWith(
            [&](FramePacket& packet, FrameView& view) {
                addPointLight(packet, view, Mat4(1.0f), luminousPower, 0.5f);
            },
            pointOutOfRange);
        drawWith(
            [&](FramePacket& packet, FrameView& view) {
                addSpotLight(packet, view, Mat4(1.0f), luminousPower, 20.0f);
            },
            narrowSpot);
        drawWith(
            [&](FramePacket& packet, FrameView& view) {
                addSpotLight(packet, view, glm::rotate(Mat4(1.0f), glm::radians(180.0f), Vec3{0.0f, 1.0f, 0.0f}), luminousPower, 45.0f);
            },
            spotTurnedAway);
    });

    const std::array<unsigned char, 4> black{0, 0, 0, 255};
    CHECK(pixelAt(pointInRange, IMAGE_SIZE / 2, IMAGE_SIZE / 2)[1] > 0);
    const bool outOfRangeIsBlack = pixelAt(pointOutOfRange, IMAGE_SIZE / 2, IMAGE_SIZE / 2) == black;
    CHECK(outOfRangeIsBlack);
    CHECK(pixelAt(narrowSpot, IMAGE_SIZE / 2, IMAGE_SIZE / 2)[1] > 0);
    // The image's left edge is 45 degrees off the axis, outside a 20 degree cone.
    const bool edgeOutsideConeIsBlack = pixelAt(narrowSpot, 0, IMAGE_SIZE / 2) == black;
    CHECK(edgeOutsideConeIsBlack);
    const bool turnedAwayIsBlack = pixelAt(spotTurnedAway, IMAGE_SIZE / 2, IMAGE_SIZE / 2) == black;
    CHECK(turnedAwayIsBlack);
}

static constexpr int DFG_TABLE_SIZE = 128;
// The table is a Monte Carlo estimate stored in half floats, so it matches the integral to within its sampling noise.
static constexpr double DFG_TOLERANCE = 0.02;

struct DfgTexel {
    double scale = 0.0;
    double bias = 0.0;
    double diffuse = 0.0;
};

static double ggxDistribution(const double NoH, const double alpha) {
    const double alpha2 = alpha * alpha;
    const double denominator = NoH * NoH * (alpha2 - 1.0) + 1.0;
    return alpha2 / (std::numbers::pi * denominator * denominator);
}

static double smithVisibility(const double NoV, const double NoL, const double alpha) {
    const double alpha2 = alpha * alpha;
    const double viewTerm = NoL * std::sqrt(NoV * NoV * (1.0 - alpha2) + alpha2);
    const double lightTerm = NoV * std::sqrt(NoL * NoL * (1.0 - alpha2) + alpha2);
    return 0.5 / (viewTerm + lightTerm);
}

static double chanGloss(const double alpha) {
    return std::clamp(std::log2(2.0 / (alpha * alpha) - 1.0) / 18.0, 0.0, 1.0);
}

static double chanDiffuse(const double NoV, const double NoL, const double NoH, const double LoH, const double gloss) {
    const double rough = LoH + std::pow(1.0 - LoH, 5.0);
    const double smooth = std::lerp(1.0, 0.25, std::pow(1.0 - NoL, 5.0)) * std::lerp(1.0, 0.25, std::pow(1.0 - NoV, 5.0));
    const double blend = std::clamp(2.2 * gloss - 0.5, 0.0, 1.0);
    const double retroScale = 34.5 * gloss * gloss - 59.0 * gloss + 24.5;
    const double retroFalloff = std::max(73.2 * gloss - 21.2, 8.9);
    return std::lerp(rough, smooth, blend) + retroScale * std::exp2(-retroFalloff * std::sqrt(NoH)) * LoH;
}

// A plain grid over the hemisphere, not importance sampling, so a mistake shared with the shader's estimator cannot pass.
static DfgTexel integrateDfg(const double NoV, const double roughness) {
    constexpr int THETA_STEPS = 1024;
    constexpr int PHI_STEPS = 256;
    const double alpha = roughness * roughness;
    const double gloss = chanGloss(alpha);
    const glm::dvec3 view{std::sqrt(1.0 - NoV * NoV), 0.0, NoV};
    const double thetaStep = std::numbers::pi / 2.0 / THETA_STEPS;
    const double phiStep = 2.0 * std::numbers::pi / PHI_STEPS;
    DfgTexel texel;
    for (int t = 0; t < THETA_STEPS; t++) {
        const double theta = (t + 0.5) * thetaStep;
        const double solidAngle = std::sin(theta) * thetaStep * phiStep;
        for (int p = 0; p < PHI_STEPS; p++) {
            const double phi = (p + 0.5) * phiStep;
            const glm::dvec3 direction{std::sin(theta) * std::cos(phi), std::sin(theta) * std::sin(phi), std::cos(theta)};

            // The specular, with direction as the half vector, around which the lobe is centred.
            const double VoH = glm::dot(view, direction);
            const glm::dvec3 reflected = 2.0 * VoH * direction - view;
            if (VoH > 0.0 && reflected.z > 0.0) {
                const double reflectedNoL = reflected.z;
                const double fresnel = std::pow(1.0 - VoH, 5.0);
                // A half vector's solid angle maps to 4 VoH times as much solid angle of the light direction.
                const double weight = ggxDistribution(direction.z, alpha) * smithVisibility(NoV, reflectedNoL, alpha) * reflectedNoL * 4.0 * VoH * solidAngle;
                texel.scale += weight * (1.0 - fresnel);
                texel.bias += weight * fresnel;
            }

            // The diffuse, with direction as the light.
            const double NoL = direction.z;
            const glm::dvec3 halfVector = glm::normalize(direction + view);
            texel.diffuse += chanDiffuse(NoV, NoL, halfVector.z, glm::dot(direction, halfVector), gloss) * NoL * solidAngle / std::numbers::pi;
        }
    }
    return texel;
}

TEST_CASE("the DFG table holds the specular's scale and bias and Chan's diffuse, each matching a grid integral over the hemisphere", "[client][render][window][gpu][dfg]") {
    std::vector<float> table(static_cast<std::size_t>(DFG_TABLE_SIZE) * DFG_TABLE_SIZE * 4);
    bool tableMade = false;
    runForward("DFG table test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        renderer.prepare(FrameView{}, copies);
        const TechEngine::TextureHandle dfg = renderer.getDfgTable();
        tableMade = dfg.valid();
        if (tableMade) {
            device.readTexture(dfg, 0, 0, std::as_writable_bytes(std::span{table}));
        }
    });

    REQUIRE(tableMade);

    std::size_t outsideOne = 0;
    for (std::size_t texel = 0; texel < table.size(); texel += 4) {
        const float ess = table[texel] + table[texel + 1];
        if (!(ess > 0.0f && ess <= 1.0f + static_cast<float>(DFG_TOLERANCE))) {
            outsideOne++;
        }
    }
    CHECK(outsideOne == 0);

    // A texel's value belongs to its centre.
    for (const int row: {38, 76, 127}) {
        for (const int column: {31, 63, 115}) {
            const double NoV = (column + 0.5) / DFG_TABLE_SIZE;
            const double roughness = (row + 0.5) / DFG_TABLE_SIZE;
            const DfgTexel expected = integrateDfg(NoV, roughness);
            const std::size_t at = (static_cast<std::size_t>(row) * DFG_TABLE_SIZE + static_cast<std::size_t>(column)) * 4;
            INFO("NoV " << NoV << ", roughness " << roughness);
            CHECK(table[at] == Catch::Approx(expected.scale).margin(DFG_TOLERANCE));
            CHECK(table[at + 1] == Catch::Approx(expected.bias).margin(DFG_TOLERANCE));
            CHECK(table[at + 2] == Catch::Approx(expected.diffuse).margin(DFG_TOLERANCE));
        }
    }
}

TEST_CASE("a view in Wireframe draws only its triangles' edges over the clear colour, and the next Unlit view fills them again", "[client][render][window][gpu][viewmodes]") {
    Image wireframe{};
    Image unlitAfter{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Wireframe view mode test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Wireframe});
        device.readTexture(color, 0, 0, wireframe);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, unlitAfter);
    });

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t edges = countPixels(wireframe, 0, 255, 0);
    CHECK(edges > 0);
    CHECK(edges + countPixels(wireframe, 255, 0, 0) == total);
    // The face in front of the camera splits along the diagonal through the image's centre, so this pixel is inside a triangle.
    const std::array<unsigned char, 4> inside = pixelAt(wireframe, IMAGE_SIZE / 4, IMAGE_SIZE / 2);
    CHECK(inside == std::array<unsigned char, 4>{255, 0, 0, 255});
    CHECK(countPixels(unlitAfter, 0, 255, 0) == total);
}

TEST_CASE("a view in Normals colours each surface by its world normal, not by its material", "[client][render][window][gpu][viewmodes]") {
    Image facingBack{};
    Image facingRight{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Normals view mode test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, green);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Normals});
        device.readTexture(color, 0, 0, facingBack);

        TechEngine::PacketCamera turnedRight = view.camera;
        turnedRight.world = glm::rotate(Mat4(1.0f), glm::radians(-90.0f), Vec3{0.0f, 1.0f, 0.0f});
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &turnedRight, .viewMode = TechEngine::ViewMode::Normals});
        device.readTexture(color, 0, 0, facingRight);
    });

    CHECK(countPixels(facingBack, 0, 255, 0) == 0);
    CHECK(countPixels(facingBack, 255, 0, 0) == 0);

    const std::array<unsigned char, 4> back = pixelAt(facingBack, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    CHECK(back[0] == back[1]);
    CHECK(back[0] > 0);
    CHECK(back[0] < 255);
    CHECK(back[2] == 255);

    const std::array<unsigned char, 4> right = pixelAt(facingRight, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    CHECK(right[0] == 0);
    CHECK(right[1] == right[2]);
    CHECK(right[1] > 0);
    CHECK(right[1] < 255);
}

using LinearColor = std::array<float, 3>;

static LinearColor pbrNeutral(LinearColor color) {
    constexpr float START_COMPRESSION = 0.8f - 0.04f;
    constexpr float DESATURATION = 0.15f;
    const float lowest = std::min({color[0], color[1], color[2]});
    const float offset = lowest < 0.08f ? lowest - 6.25f * lowest * lowest : 0.04f;
    for (float& channel: color) {
        channel -= offset;
    }
    const float peak = std::max({color[0], color[1], color[2]});
    if (peak < START_COMPRESSION) {
        return color;
    }
    const float remaining = 1.0f - START_COMPRESSION;
    const float newPeak = 1.0f - remaining * remaining / (peak + remaining - START_COMPRESSION);
    const float toGrey = 1.0f - 1.0f / (DESATURATION * (peak - newPeak) + 1.0f);
    for (float& channel: color) {
        channel = channel * newPeak / peak * (1.0f - toGrey) + newPeak * toGrey;
    }
    return color;
}

static LinearColor reinhardOnLuminance(LinearColor color) {
    const float luminance = 0.2126f * color[0] + 0.7152f * color[1] + 0.0722f * color[2];
    for (float& channel: color) {
        channel /= 1.0f + luminance;
    }
    return color;
}

// Narkowicz's fit as he published it, with no 0.6 scale on its input.
static LinearColor acesFitted(LinearColor color) {
    for (float& channel: color) {
        channel = std::clamp(channel * (2.51f * channel + 0.03f) / (channel * (2.43f * channel + 0.59f) + 0.14f), 0.0f, 1.0f);
    }
    return color;
}

static bool showsColor(const Image& image, const LinearColor& expected) {
    const std::array<unsigned char, 4> centre = pixelAt(image, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    return isNear(centre[0], srgbByte(expected[0])) && isNear(centre[1], srgbByte(expected[1])) && isNear(centre[2], srgbByte(expected[2])) && centre[3] == 255;
}

TEST_CASE("the final pass writes a Lit view through the settings' tonemap or the view's override and then the sRGB encode, and any other mode through the encode alone", "[client][render][window][gpu][tonemap]") {
    // The clear is never exposed, so these reach the final pass as they are: one under the knee, one near 1, one far past it.
    static constexpr std::array<float, 4> HDR_CLEAR{0.18f, 0.9f, 6.0f, 1.0f};
    static constexpr LinearColor HDR_COLOR{HDR_CLEAR[0], HDR_CLEAR[1], HDR_CLEAR[2]};
    Image fromSettings{};
    Image neutral{};
    Image reinhard{};
    Image aces{};
    Image noCurve{};
    Image unlit{};
    Image fromChangedSettings{};
    RendererShaders shaders;
    REQUIRE(readRendererShaders(shaders));
    RendererShaders changed = shaders;
    changed.settings.tonemap = TechEngine::Tonemap::AcesFitted;
    runForward(
        "Final pass test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(std::vector<ResourceUploadRecord>{settingsUpload(shaders, 1), shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 2), shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, 3)}, FIRST_FRAME, finished);

            FramePacket packet;
            FrameView view;
            fillGridFrame(packet, view);
            view.clearColor = HDR_CLEAR;
            const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
            const auto drawLit = [&](const bool overrides, const TechEngine::Tonemap tonemap, Image& out) {
                renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .overridesTonemap = overrides, .tonemap = tonemap});
                device.readTexture(color, 0, 0, out);
            };

            renderer.prepare(view, copies);
            drawLit(false, TechEngine::Tonemap::Reinhard, fromSettings);
            drawLit(true, TechEngine::Tonemap::PbrNeutral, neutral);
            drawLit(true, TechEngine::Tonemap::Reinhard, reinhard);
            drawLit(true, TechEngine::Tonemap::AcesFitted, aces);
            drawLit(true, TechEngine::Tonemap::None, noCurve);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit, .overridesTonemap = true, .tonemap = TechEngine::Tonemap::Reinhard});
            device.readTexture(color, 0, 0, unlit);

            copies.apply(
                std::vector<ResourceUploadRecord>{uploadOf(
                    SETTINGS_SLOT,
                    TechEngine::RENDERER_SETTINGS_TYPE_TAG,
                    SETTINGS_ID,
                    &changed.settings,
                    4,
                    {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT, GRID_SHADER_SLOT, FINAL_SHADER_SLOT, DFG_SHADER_SLOT, SKY_SHADER_SLOT, SKY_CUBE_SHADER_SLOT, SKY_PREFILTER_SHADER_SLOT, SKY_SH_SHADER_SLOT, LIGHT_TILES_SHADER_SLOT, INSTANCE_WORLDS_SHADER_SLOT})},
                FIRST_FRAME + 1,
                finished);
            renderer.prepare(view, copies);
            drawLit(false, TechEngine::Tonemap::Reinhard, fromChangedSettings);
        },
        false);

    CHECK(showsColor(neutral, pbrNeutral(HDR_COLOR)));
    CHECK(showsColor(reinhard, reinhardOnLuminance(HDR_COLOR)));
    CHECK(showsColor(aces, acesFitted(HDR_COLOR)));
    CHECK(showsColor(noCurve, HDR_COLOR));
    const bool settingsTonemapIsNeutral = fromSettings == neutral;
    CHECK(settingsTonemapIsNeutral);
    CHECK(showsColor(unlit, HDR_COLOR));
    const bool changedSettingsTonemapIsAces = fromChangedSettings == aces;
    CHECK(changedSettingsTonemapIsAces);
}

TEST_CASE("the renderer hands on its settings' anti-aliasing from the prepare that sees their upload, and starts and ends at MSAA 4x", "[client][render]") {
    TechEngine::NullRenderDevice device;
    TechEngine::GpuCopies copies;
    TechEngine::FrameRenderer renderer;
    REQUIRE(copies.initialize(device) == std::error_code{});
    renderer.initialize(device);
    CHECK(renderer.getAntiAliasing() == TechEngine::AntiAliasing::Msaa4x);

    RendererSettings settings;
    settings.id = SETTINGS_ID;
    std::uint64_t token = 1;
    for (const TechEngine::AntiAliasing antiAliasing: {TechEngine::AntiAliasing::Off, TechEngine::AntiAliasing::Msaa8x, TechEngine::AntiAliasing::Msaa2x}) {
        settings.antiAliasing = antiAliasing;
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &settings, token)}, token, finished);
        renderer.prepare(FrameView{}, copies);
        CHECK(renderer.getAntiAliasing() == antiAliasing);
        token++;
    }

    renderer.shutdown();
    CHECK(renderer.getAntiAliasing() == TechEngine::AntiAliasing::Msaa4x);
    copies.shutdown();
    device.shutdown();
}

// Each face keeps one of its two triangles, so whichever face the camera looks at has a diagonal edge from corner to corner.
static Mesh makeInwardTriangles() {
    Mesh mesh = makeInwardCube(ResourceId{});
    std::vector<std::uint32_t> kept;
    for (std::size_t i = 0; i < mesh.indices.size(); i += 6) {
        kept.insert(kept.end(), {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]});
    }
    mesh.indices = std::move(kept);
    mesh.slots[0].indexCount = static_cast<std::uint32_t>(mesh.indices.size());
    return mesh;
}

// The pixels whose bytes are the sRGB encode of a linear mix, with `covered` of the pixel's four samples on the surface.
static std::size_t countMixedPixels(const Image& image, const LinearColor& surface, const LinearColor& background, const int covered) {
    const float weight = static_cast<float>(covered) / 4.0f;
    std::size_t count = 0;
    for (int y = 0; y < IMAGE_SIZE; y++) {
        for (int x = 0; x < IMAGE_SIZE; x++) {
            const std::array<unsigned char, 4> pixel = pixelAt(image, x, y);
            bool matches = pixel[3] == 255;
            for (std::size_t channel = 0; channel < surface.size(); channel++) {
                matches = matches && isNear(pixel[channel], srgbByte(surface[channel] * weight + background[channel] * (1.0f - weight)));
            }
            if (matches) {
                count++;
            }
        }
    }
    return count;
}

TEST_CASE("a triangle's edge resolves to the average of its samples at MSAA 4x, encoded after the average, where Off gives only the two colours", "[client][render][window][gpu][msaa]") {
    const Mesh triangles = makeInwardTriangles();
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const auto drawEdge = [&](const TechEngine::AntiAliasing antiAliasing, Image& out) {
        const auto body = [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
            uploadMeshAndMaterial(copies, triangles, green);
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE});
            device.readTexture(color, 0, 0, out);
        };
        runForward("Edge test", body, true, antiAliasing);
    };
    Image off{};
    Image multisampled{};
    drawEdge(TechEngine::AntiAliasing::Off, off);
    drawEdge(TechEngine::AntiAliasing::Msaa4x, multisampled);

    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(off, 0, 255, 0) > 0);
    CHECK(countPixels(off, 255, 0, 0) > 0);
    CHECK(countPixels(off, 0, 255, 0) + countPixels(off, 255, 0, 0) == total);

    constexpr LinearColor GREEN{0.0f, 1.0f, 0.0f};
    constexpr LinearColor RED{1.0f, 0.0f, 0.0f};
    const std::size_t flat = countMixedPixels(multisampled, GREEN, RED, 0) + countMixedPixels(multisampled, GREEN, RED, 4);
    const std::size_t edge = countMixedPixels(multisampled, GREEN, RED, 1) + countMixedPixels(multisampled, GREEN, RED, 2) + countMixedPixels(multisampled, GREEN, RED, 3);
    CHECK(edge > 0);
    CHECK(flat + edge == total);
}

TEST_CASE("a Lit view at MSAA 4x applies the curve to each sample before it averages them, so a bright background keeps a smooth edge", "[client][render][window][gpu][msaa][tonemap]") {
    // Reinhard takes 4 to 0.8. Averaging first would give an edge of 0.5, 0.67 or 0.75, none of them a quarter step of 0.8.
    static constexpr std::array<float, 4> BRIGHT_CLEAR{4.0f, 4.0f, 4.0f, 1.0f};
    Image image{};
    const Mesh triangles = makeInwardTriangles();
    Material black = makeMaterial(UNLIT_GREEN_ID, Vec4{0.0f, 0.0f, 0.0f, 1.0f});
    black.shadingModel = TechEngine::MaterialShadingModel::Unlit;
    const auto body = [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &triangles, 1),
            uploadOf(UNLIT_GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, UNLIT_GREEN_ID, &black, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(UNLIT_GREEN_SLOT)}, true);
        view.clearColor = BRIGHT_CLEAR;
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .overridesTonemap = true, .tonemap = TechEngine::Tonemap::Reinhard});
        device.readTexture(color, 0, 0, image);
    };
    runForward("Tonemapped edge test", body, true, TechEngine::AntiAliasing::Msaa4x);

    constexpr LinearColor SURFACE{0.0f, 0.0f, 0.0f};
    const LinearColor background = reinhardOnLuminance({BRIGHT_CLEAR[0], BRIGHT_CLEAR[1], BRIGHT_CLEAR[2]});
    const std::size_t flat = countMixedPixels(image, SURFACE, background, 0) + countMixedPixels(image, SURFACE, background, 4);
    const std::size_t edge = countMixedPixels(image, SURFACE, background, 1) + countMixedPixels(image, SURFACE, background, 2) + countMixedPixels(image, SURFACE, background, 3);
    CHECK(edge > 0);
    CHECK(flat + edge == static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE);
}

static constexpr ResourceSlotId SKY_IMAGE_SLOT{60, 0};
static constexpr ResourceId SKY_IMAGE_ID{0x6201};

// RGB9E5: at the shared exponent 16 a mantissa of 256 is 1.0, and each step of the exponent doubles it.
static std::uint32_t packSkyTexel(const std::uint32_t red, const std::uint32_t green, const std::uint32_t blue, const std::uint32_t exponent = 16) {
    return red | (green << 9) | (blue << 18) | (exponent << 27);
}

// Row 0 is the image's top, which equirectUv gives to +Y.
static Texture skyTexture(const ResourceId id, const std::uint32_t width, const std::uint32_t height, const std::span<const std::uint32_t> texels) {
    Texture texture;
    texture.id = id;
    texture.format = TextureFormat::Rgb9E5;
    texture.width = width;
    texture.height = height;
    texture.sampler = TechEngine::TextureSampler{TechEngine::TextureWrap::Repeat, TechEngine::TextureWrap::Clamp, TechEngine::TextureFilter::Linear};
    std::vector<std::byte> level(texels.size() * 4);
    for (std::size_t i = 0; i < level.size(); i++) {
        level[i] = static_cast<std::byte>((texels[i / 4] >> (8 * (i % 4))) & 0xFF);
    }
    texture.mips.push_back(std::move(level));
    return texture;
}

static Texture solidSkyTexture(const ResourceId id, const std::uint32_t red, const std::uint32_t green, const std::uint32_t blue) {
    const std::array<std::uint32_t, 1> texel{packSkyTexel(red, green, blue)};
    return skyTexture(id, 1, 1, texel);
}

TEST_CASE("a Lit view draws its sky light's image behind the scene, scaled by the intensity and the exposure, and any other view keeps the clear colour", "[client][render][window][gpu][sky]") {
    const Texture sky = solidSkyTexture(SKY_IMAGE_ID, 128, 64, 256);
    Image drawn{};
    Image unlit{};
    Image noCamera{};
    Image noBackground{};
    Image noImage{};
    Image noSkyLight{};
    runForward("Sky test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 1)}, FIRST_FRAME, finished);

        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        const ResourceHandle<Texture> image{SKY_IMAGE_SLOT.index, SKY_IMAGE_SLOT.generation};
        packet.hasSkyLight = true;
        // 1.2 cancels the exposure at EV100 0, so the image reaches the final pass unscaled.
        packet.skyLight.intensity = 1.2f;
        packet.skyLight.image = TechEngine::AssetRef<Texture>{SKY_IMAGE_ID, image};
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        const auto drawView = [&](const TechEngine::PacketCamera* camera, const TechEngine::ViewMode mode, Image& out) {
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = camera, .viewMode = mode, .overridesTonemap = true, .tonemap = TechEngine::Tonemap::None});
            device.readTexture(color, 0, 0, out);
        };

        renderer.prepare(view, copies);
        drawView(&view.camera, TechEngine::ViewMode::Lit, drawn);
        drawView(&view.camera, TechEngine::ViewMode::Unlit, unlit);
        drawView(nullptr, TechEngine::ViewMode::Lit, noCamera);
        packet.skyLight.drawAsBackground = false;
        drawView(&view.camera, TechEngine::ViewMode::Lit, noBackground);
        packet.skyLight.drawAsBackground = true;
        packet.skyLight.image.handle = ResourceHandle<Texture>{SKY_IMAGE_SLOT.index + 1, SKY_IMAGE_SLOT.generation};
        drawView(&view.camera, TechEngine::ViewMode::Lit, noImage);
        packet.skyLight.image.handle = image;
        packet.hasSkyLight = false;
        drawView(&view.camera, TechEngine::ViewMode::Lit, noSkyLight);
    });

    CHECK(showsColor(drawn, LinearColor{0.5f, 0.25f, 1.0f}));
    CHECK(pixelAt(drawn, 0, 0) == pixelAt(drawn, IMAGE_SIZE / 2, IMAGE_SIZE / 2));
    CHECK(pixelAt(drawn, IMAGE_SIZE - 1, IMAGE_SIZE - 1) == pixelAt(drawn, IMAGE_SIZE / 2, IMAGE_SIZE / 2));
    const LinearColor clear{RED_CLEAR[0], RED_CLEAR[1], RED_CLEAR[2]};
    CHECK(showsColor(unlit, clear));
    CHECK(showsColor(noCamera, clear));
    CHECK(showsColor(noBackground, clear));
    CHECK(showsColor(noImage, clear));
    CHECK(showsColor(noSkyLight, clear));
}

static bool showsDataAt(const Image& image, const int x, const int y, const LinearColor& expected) {
    const std::array<unsigned char, 4> pixel = pixelAt(image, x, y);
    const auto byteOf = [](const float value) {
        return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    return isNear(pixel[0], byteOf(expected[0])) && isNear(pixel[1], byteOf(expected[1])) && isNear(pixel[2], byteOf(expected[2])) && pixel[3] == 255;
}

static bool showsData(const Image& image, const LinearColor& expected) {
    return showsDataAt(image, IMAGE_SIZE / 2, IMAGE_SIZE / 2, expected);
}

using Block = std::array<std::byte, 16>;

static Texture solidTexture(const ResourceId id, const TextureFormat format, const Block& block) {
    Texture texture;
    texture.id = id;
    texture.format = format;
    texture.width = 4;
    texture.height = 4;
    const std::uint32_t levels = Texture::mipCount(texture.width, texture.height);
    for (std::uint32_t level = 0; level < levels; level++) {
        texture.mips.emplace_back(block.begin(), block.end());
    }
    return texture;
}

static Block solidBc5Block(const std::uint8_t red, const std::uint8_t green) {
    Block block{};
    block[0] = std::byte{red};
    block[1] = std::byte{red};
    block[8] = std::byte{green};
    block[9] = std::byte{green};
    return block;
}

static void writeBits(Block& block, std::uint32_t& position, const std::uint32_t value, const std::uint32_t count) {
    for (std::uint32_t i = 0; i < count; i++) {
        if (((value >> i) & 1U) != 0) {
            block[position / 8] |= std::byte{static_cast<std::uint8_t>(1U << (position % 8))};
        }
        position++;
    }
}

// Mode 6 keeps 7 bits a channel and one shared low bit an endpoint, set to 1 here, so every channel must be odd.
static Block solidBc7Block(const std::array<std::uint8_t, 4>& rgba) {
    Block block{};
    std::uint32_t position = 0;
    writeBits(block, position, 1U << 6, 7);
    for (const std::uint8_t channel: rgba) {
        writeBits(block, position, channel >> 1U, 7);
        writeBits(block, position, channel >> 1U, 7);
    }
    writeBits(block, position, 1, 1);
    writeBits(block, position, 1, 1);
    return block;
}

static constexpr ResourceSlotId FACTORS_SLOT{40, 0};
static constexpr ResourceSlotId PACKED_SLOT{41, 0};
static constexpr ResourceSlotId PACKED_NO_STRENGTH_SLOT{42, 0};
static constexpr ResourceSlotId PACKED_TEXTURE_SLOT{43, 0};
static constexpr ResourceId FACTORS_ID{0x6201};
static constexpr ResourceId PACKED_ID{0x6202};
static constexpr ResourceId PACKED_NO_STRENGTH_ID{0x6203};
static constexpr ResourceId PACKED_TEXTURE_ID{0x6204};

template<typename Body>
static void runMaterialViews(const char* title, const std::vector<ResourceUploadRecord>& textures, const std::vector<ResourceUploadRecord>& materials, const Mesh& cube, Body&& body, const TechEngine::AntiAliasing antiAliasing = TechEngine::AntiAliasing::Off) {
    const auto drawViews = [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1)}, FIRST_FRAME, finished);
        copies.apply(textures, FIRST_FRAME, finished);
        copies.apply(materials, FIRST_FRAME, finished);
        const auto drawIn = [&](const ResourceSlotId material, const Mat4& world, const TechEngine::ViewMode mode, Image& out) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, world, {materialHandle(material)}, true);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .viewMode = mode});
            device.readTexture(color, 0, 0, out);
        };
        body(drawIn);
    };
    runForward(title, drawViews, true, antiAliasing);
}

TEST_CASE("the Roughness, Metallic and Occlusion views show the material's factor as a grey whose byte is the value, and Occlusion shows white with no packed map whatever its strength", "[client][render][window][gpu][viewmodes]") {
    Image roughness{};
    Image metallic{};
    Image occlusion{};
    const Mesh cube = makeInwardCube(ResourceId{});
    Material factors = makeMaterial(FACTORS_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    factors.roughnessFactor = 0.25f;
    factors.metallicFactor = 0.75f;
    factors.occlusionStrength = 0.5f;
    runMaterialViews("Material factor view test", {}, {uploadOf(FACTORS_SLOT, TechEngine::MATERIAL_TYPE_TAG, FACTORS_ID, &factors, 2)}, cube, [&](const auto& drawIn) {
        drawIn(FACTORS_SLOT, Mat4(1.0f), TechEngine::ViewMode::Roughness, roughness);
        drawIn(FACTORS_SLOT, Mat4(1.0f), TechEngine::ViewMode::Metallic, metallic);
        drawIn(FACTORS_SLOT, Mat4(1.0f), TechEngine::ViewMode::Occlusion, occlusion);
    });

    CHECK(showsData(roughness, {0.25f, 0.25f, 0.25f}));
    CHECK(showsData(metallic, {0.75f, 0.75f, 0.75f}));
    CHECK(showsData(occlusion, {1.0f, 1.0f, 1.0f}));
}

TEST_CASE("the Depth view shows the distance along the view on a log scale from the camera to the far plane, the same across a wall that faces the camera and whatever the material", "[client][render][window][gpu][viewmodes]") {
    // The cube's walls are 3 m from the camera at a scale of 1, and fillFrame's far plane is at 10 m.
    constexpr std::array<float, 3> SCALES{1.0f / 3.0f, 1.0f, 3.0f};
    std::array<Image, SCALES.size()> images{};
    Image otherMaterial{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const Material black = makeMaterial(FACTORS_ID, Vec4{0.0f, 0.0f, 0.0f, 1.0f});
    const std::vector<ResourceUploadRecord> materials{
        uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        uploadOf(FACTORS_SLOT, TechEngine::MATERIAL_TYPE_TAG, FACTORS_ID, &black, 3),
    };
    runMaterialViews("Depth view mode test", {}, materials, cube, [&](const auto& drawIn) {
        for (std::size_t i = 0; i < SCALES.size(); i++) {
            drawIn(GREEN_SLOT, glm::scale(Mat4(1.0f), Vec3{SCALES[i], SCALES[i], SCALES[i]}), TechEngine::ViewMode::Depth, images[i]);
        }
        drawIn(FACTORS_SLOT, Mat4(1.0f), TechEngine::ViewMode::Depth, otherMaterial);
    });

    for (std::size_t i = 0; i < SCALES.size(); i++) {
        CAPTURE(SCALES[i]);
        const float expected = std::log2(1.0f + 3.0f * SCALES[i]) / std::log2(1.0f + 10.0f);
        CHECK(showsData(images[i], {expected, expected, expected}));
        CHECK(isNear(pixelAt(images[i], 0, 0)[0], pixelAt(images[i], IMAGE_SIZE / 2, IMAGE_SIZE / 2)[0]));
    }
    const bool ignoresMaterial = otherMaterial == images[1];
    CHECK(ignoresMaterial);
}

TEST_CASE("the packed map's green and blue scale roughness and metallic by their factors, and its red sets occlusion through the strength, so a strength of 0 leaves it white", "[client][render][window][gpu][viewmodes]") {
    constexpr std::uint8_t OCCLUSION_BYTE = 63;
    constexpr std::uint8_t ROUGHNESS_BYTE = 191;
    constexpr std::uint8_t METALLIC_BYTE = 127;
    Image roughness{};
    Image metallic{};
    Image occlusion{};
    Image noStrength{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Texture packedMap = solidTexture(PACKED_TEXTURE_ID, TextureFormat::Bc7Unorm, solidBc7Block({OCCLUSION_BYTE, ROUGHNESS_BYTE, METALLIC_BYTE, 255}));
    Material packed = makeMaterial(PACKED_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    packed.roughnessFactor = 0.5f;
    packed.metallicFactor = 1.0f;
    packed.occlusionStrength = 0.5f;
    packed.occlusionRoughnessMetallicTexture.id = PACKED_TEXTURE_ID;
    Material noStrengthMaterial = packed;
    noStrengthMaterial.id = PACKED_NO_STRENGTH_ID;
    noStrengthMaterial.occlusionStrength = 0.0f;
    const std::vector<ResourceUploadRecord> textures{uploadOf(PACKED_TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, PACKED_TEXTURE_ID, &packedMap, 2)};
    const std::vector<ResourceUploadRecord> materials{
        uploadOf(PACKED_SLOT, TechEngine::MATERIAL_TYPE_TAG, PACKED_ID, &packed, 3, {PACKED_TEXTURE_SLOT}),
        uploadOf(PACKED_NO_STRENGTH_SLOT, TechEngine::MATERIAL_TYPE_TAG, PACKED_NO_STRENGTH_ID, &noStrengthMaterial, 4, {PACKED_TEXTURE_SLOT}),
    };
    runMaterialViews("Packed map view test", textures, materials, cube, [&](const auto& drawIn) {
        drawIn(PACKED_SLOT, Mat4(1.0f), TechEngine::ViewMode::Roughness, roughness);
        drawIn(PACKED_SLOT, Mat4(1.0f), TechEngine::ViewMode::Metallic, metallic);
        drawIn(PACKED_SLOT, Mat4(1.0f), TechEngine::ViewMode::Occlusion, occlusion);
        drawIn(PACKED_NO_STRENGTH_SLOT, Mat4(1.0f), TechEngine::ViewMode::Occlusion, noStrength);
    });

    const float expectedRoughness = 0.5f * ROUGHNESS_BYTE / 255.0f;
    const float expectedMetallic = 1.0f * METALLIC_BYTE / 255.0f;
    const float expectedOcclusion = 1.0f + 0.5f * (OCCLUSION_BYTE / 255.0f - 1.0f);
    CHECK(showsData(roughness, {expectedRoughness, expectedRoughness, expectedRoughness}));
    CHECK(showsData(metallic, {expectedMetallic, expectedMetallic, expectedMetallic}));
    CHECK(showsData(occlusion, {expectedOcclusion, expectedOcclusion, expectedOcclusion}));
    CHECK(showsData(noStrength, {1.0f, 1.0f, 1.0f}));
}

static constexpr ResourceSlotId GRADIENT_CUTOUT_SLOT{45, 0};
static constexpr ResourceSlotId GRADIENT_MAP_SLOT{46, 0};
static constexpr ResourceId GRADIENT_CUTOUT_ID{0x6205};
static constexpr ResourceId GRADIENT_MAP_ID{0x6206};

// Mode 6, white, whose alpha climbs from 0 to 1 across the block's four columns.
static Block alphaGradientBc7Block() {
    Block block{};
    std::uint32_t position = 0;
    writeBits(block, position, 1U << 6, 7);
    for (int endpoint = 0; endpoint < 6; endpoint++) {
        writeBits(block, position, 127, 7);
    }
    writeBits(block, position, 0, 7);
    writeBits(block, position, 127, 7);
    writeBits(block, position, 0, 1);
    writeBits(block, position, 1, 1);
    // The first texel's index has no top bit, because it is always 0.
    for (std::uint32_t texel = 0; texel < 16; texel++) {
        writeBits(block, position, (texel % 4) * 5, texel == 0 ? 3 : 4);
    }
    return block;
}

TEST_CASE("a cut-out whose alpha crosses its cutoff smoothly has a hard edge at Off and one blended pixel a row at MSAA 4x", "[client][render][window][gpu][msaa]") {
    // Texel 1 to texel 2 climbs from 21/64 to 43/64 over 16 pixels, so this cutoff is the alpha at the centre of column 32.
    constexpr float CUTOFF = 0.5f + 0.5f / 16.0f * (22.0f / 64.0f);
    Mesh cube = makeInwardCube(ResourceId{});
    for (std::size_t face = 0; face < cube.positions.size() / 4; face++) {
        cube.uv0.insert(cube.uv0.end(), {TechEngine::Vec2{0.0f, 0.0f}, TechEngine::Vec2{1.0f, 0.0f}, TechEngine::Vec2{1.0f, 1.0f}, TechEngine::Vec2{0.0f, 1.0f}});
    }
    Texture gradient = solidTexture(GRADIENT_MAP_ID, TextureFormat::Bc7Unorm, alphaGradientBc7Block());
    gradient.sampler.wrapU = TechEngine::TextureWrap::Clamp;
    Material cutout = makeMaterial(GRADIENT_CUTOUT_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f}, MaterialAlphaMode::Cutout, CUTOFF);
    cutout.baseColorTexture.id = GRADIENT_MAP_ID;
    const std::vector<ResourceUploadRecord> textures{uploadOf(GRADIENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, GRADIENT_MAP_ID, &gradient, 2)};
    const std::vector<ResourceUploadRecord> materials{uploadOf(GRADIENT_CUTOUT_SLOT, TechEngine::MATERIAL_TYPE_TAG, GRADIENT_CUTOUT_ID, &cutout, 3, {GRADIENT_MAP_SLOT})};

    // Blended means both colours show; the surface alone has no red and the background alone no green.
    const auto countBlended = [&](const TechEngine::AntiAliasing antiAliasing, Image& out) {
        runMaterialViews(
            "Cut-out edge test",
            textures,
            materials,
            cube,
            [&](const auto& drawIn) {
                drawIn(GRADIENT_CUTOUT_SLOT, Mat4(1.0f), TechEngine::ViewMode::Unlit, out);
            },
            antiAliasing);
        std::size_t blended = 0;
        for (int y = 0; y < IMAGE_SIZE; y++) {
            for (int x = 0; x < IMAGE_SIZE; x++) {
                const std::array<unsigned char, 4> pixel = pixelAt(out, x, y);
                if (pixel[0] > 0 && pixel[1] > 0) {
                    blended++;
                }
            }
        }
        return blended;
    };
    Image off{};
    Image multisampled{};
    const std::size_t blendedOff = countBlended(TechEngine::AntiAliasing::Off, off);
    const std::size_t blendedMultisampled = countBlended(TechEngine::AntiAliasing::Msaa4x, multisampled);

    CHECK(blendedOff == 0);
    CHECK(blendedMultisampled >= static_cast<std::size_t>(IMAGE_SIZE) / 2);
    CHECK(blendedMultisampled <= static_cast<std::size_t>(IMAGE_SIZE) * 2);
    for (const Image* image: {&off, &multisampled}) {
        CHECK(pixelAt(*image, 16, IMAGE_SIZE / 2)[1] == 0);
        CHECK(pixelAt(*image, 48, IMAGE_SIZE / 2)[0] == 0);
    }
}

static constexpr ResourceSlotId FLAT_NORMAL_SLOT{50, 0};
static constexpr ResourceSlotId TANGENT_NORMAL_SLOT{51, 0};
static constexpr ResourceSlotId BITANGENT_NORMAL_SLOT{52, 0};
static constexpr ResourceSlotId UNSCALED_NORMAL_SLOT{53, 0};
static constexpr ResourceSlotId FLAT_MAP_SLOT{54, 0};
static constexpr ResourceSlotId TANGENT_MAP_SLOT{55, 0};
static constexpr ResourceSlotId BITANGENT_MAP_SLOT{56, 0};
static constexpr ResourceSlotId HALF_TANGENT_MAP_SLOT{57, 0};
static constexpr ResourceId FLAT_NORMAL_ID{0x6301};
static constexpr ResourceId TANGENT_NORMAL_ID{0x6302};
static constexpr ResourceId BITANGENT_NORMAL_ID{0x6303};
static constexpr ResourceId UNSCALED_NORMAL_ID{0x6304};
static constexpr ResourceId FLAT_MAP_ID{0x6305};
static constexpr ResourceId TANGENT_MAP_ID{0x6306};
static constexpr ResourceId BITANGENT_MAP_ID{0x6307};
static constexpr ResourceId HALF_TANGENT_MAP_ID{0x6308};

static Material normalMapped(const ResourceId id, const ResourceId map, const float scale) {
    Material material = makeMaterial(id, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    material.normalTexture.id = map;
    material.normalScale = scale;
    return material;
}

// The inward cube has no tangents, so its upload gives every vertex +X with a sign of +1, and the face in front of the camera
// has a normal of +Z: X in the map turns toward +X and Y toward +Y.
TEST_CASE("the Normals view shows the mapped normal: X turns it toward the tangent and Y toward the bitangent, a flat map or a scale of 0 leaves the vertex normal, and a mirrored instance turns X with the mirror but keeps Y", "[client][render][window][gpu][viewmodes]") {
    Image flat{};
    Image towardTangent{};
    Image towardBitangent{};
    Image unscaled{};
    Image mirroredTangent{};
    Image mirroredBitangent{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Texture flatMap = solidTexture(FLAT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(128, 128));
    const Texture tangentMap = solidTexture(TANGENT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(255, 128));
    const Texture bitangentMap = solidTexture(BITANGENT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(128, 255));
    // A fully tilted texel rebuilds Z as 0, so only a half tilt still has a normal left once a scale of 0 removes X.
    const Texture halfTangentMap = solidTexture(HALF_TANGENT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(191, 128));
    const Material flatMaterial = normalMapped(FLAT_NORMAL_ID, FLAT_MAP_ID, 1.0f);
    const Material tangentMaterial = normalMapped(TANGENT_NORMAL_ID, TANGENT_MAP_ID, 1.0f);
    const Material bitangentMaterial = normalMapped(BITANGENT_NORMAL_ID, BITANGENT_MAP_ID, 1.0f);
    const Material unscaledMaterial = normalMapped(UNSCALED_NORMAL_ID, HALF_TANGENT_MAP_ID, 0.0f);
    const std::vector<ResourceUploadRecord> textures{
        uploadOf(FLAT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, FLAT_MAP_ID, &flatMap, 2),
        uploadOf(TANGENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, TANGENT_MAP_ID, &tangentMap, 3),
        uploadOf(BITANGENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, BITANGENT_MAP_ID, &bitangentMap, 4),
        uploadOf(HALF_TANGENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, HALF_TANGENT_MAP_ID, &halfTangentMap, 5),
    };
    const std::vector<ResourceUploadRecord> materials{
        uploadOf(FLAT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, FLAT_NORMAL_ID, &flatMaterial, 6, {FLAT_MAP_SLOT}),
        uploadOf(TANGENT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, TANGENT_NORMAL_ID, &tangentMaterial, 7, {TANGENT_MAP_SLOT}),
        uploadOf(BITANGENT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, BITANGENT_NORMAL_ID, &bitangentMaterial, 8, {BITANGENT_MAP_SLOT}),
        uploadOf(UNSCALED_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, UNSCALED_NORMAL_ID, &unscaledMaterial, 9, {HALF_TANGENT_MAP_SLOT}),
    };
    const Mat4 mirror = glm::scale(Mat4(1.0f), Vec3{-1.0f, 1.0f, 1.0f});
    runMaterialViews("Normal map view test", textures, materials, cube, [&](const auto& drawIn) {
        drawIn(FLAT_NORMAL_SLOT, Mat4(1.0f), TechEngine::ViewMode::Normals, flat);
        drawIn(TANGENT_NORMAL_SLOT, Mat4(1.0f), TechEngine::ViewMode::Normals, towardTangent);
        drawIn(BITANGENT_NORMAL_SLOT, Mat4(1.0f), TechEngine::ViewMode::Normals, towardBitangent);
        drawIn(UNSCALED_NORMAL_SLOT, Mat4(1.0f), TechEngine::ViewMode::Normals, unscaled);
        drawIn(TANGENT_NORMAL_SLOT, mirror, TechEngine::ViewMode::Normals, mirroredTangent);
        drawIn(BITANGENT_NORMAL_SLOT, mirror, TechEngine::ViewMode::Normals, mirroredBitangent);
    });

    CHECK(showsData(flat, {0.5f, 0.5f, 1.0f}));
    CHECK(showsData(towardTangent, {1.0f, 0.5f, 0.5f}));
    CHECK(showsData(towardBitangent, {0.5f, 1.0f, 0.5f}));
    CHECK(showsData(unscaled, {0.5f, 0.5f, 1.0f}));
    CHECK(showsData(mirroredTangent, {0.0f, 0.5f, 0.5f}));
    CHECK(showsData(mirroredBitangent, {0.5f, 1.0f, 0.5f}));
}

static constexpr ResourceSlotId DOUBLE_SIDED_SLOT{58, 0};
static constexpr ResourceId DOUBLE_SIDED_ID{0x6309};

// Pushed back 6, the inward cube's +Z face sits 3 in front of the camera and shows its back, whose stored normal points away.
TEST_CASE("a double-sided material's normal faces the camera from either side of a face, on a mirrored instance too", "[client][render][window][gpu][viewmodes]") {
    Image frontSide{};
    Image backSide{};
    Image mirroredFrontSide{};
    Image mirroredBackSide{};
    const Mesh cube = makeInwardCube(ResourceId{});
    Material doubleSided = makeMaterial(DOUBLE_SIDED_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    doubleSided.doubleSided = true;
    const Mat4 mirror = glm::scale(Mat4(1.0f), Vec3{-1.0f, 1.0f, 1.0f});
    const Mat4 pushedBack = glm::translate(Mat4(1.0f), Vec3{0.0f, 0.0f, -6.0f});
    runMaterialViews("Double-sided normal test", {}, {uploadOf(DOUBLE_SIDED_SLOT, TechEngine::MATERIAL_TYPE_TAG, DOUBLE_SIDED_ID, &doubleSided, 2)}, cube, [&](const auto& drawIn) {
        drawIn(DOUBLE_SIDED_SLOT, Mat4(1.0f), TechEngine::ViewMode::Normals, frontSide);
        drawIn(DOUBLE_SIDED_SLOT, pushedBack, TechEngine::ViewMode::Normals, backSide);
        drawIn(DOUBLE_SIDED_SLOT, mirror, TechEngine::ViewMode::Normals, mirroredFrontSide);
        drawIn(DOUBLE_SIDED_SLOT, pushedBack * mirror, TechEngine::ViewMode::Normals, mirroredBackSide);
    });

    CHECK(showsData(frontSide, {0.5f, 0.5f, 1.0f}));
    CHECK(showsData(backSide, {0.5f, 0.5f, 1.0f}));
    CHECK(showsData(mirroredFrontSide, {0.5f, 0.5f, 1.0f}));
    CHECK(showsData(mirroredBackSide, {0.5f, 0.5f, 1.0f}));
}

static constexpr ResourceSlotId SECOND_SKY_IMAGE_SLOT{61, 0};
static constexpr ResourceId SECOND_SKY_IMAGE_ID{0x6210};
static constexpr int SKY_CUBE_SIZE = 256;
static constexpr int SKY_SH_COEFFICIENT_COUNT = 9;
static constexpr int SKY_SH_UP_COEFFICIENT = 2;
static constexpr float SH_Y00 = 0.282095f;
static constexpr float SH_Y1 = 0.488603f;
// The cosine lobe's convolution of bands 0 and 1.
static constexpr double SH_BAND0_CONVOLUTION = std::numbers::pi;
static constexpr double SH_BAND1_CONVOLUTION = 2.0 * std::numbers::pi / 3.0;
// The coefficients are a sum over a 16 x 16 cube stored in half floats.
static constexpr double SH_TOLERANCE = 0.03;
// The cube's mips are importance sampled and the DFG table is a Monte Carlo estimate, both in half floats.
static constexpr double AMBIENT_TOLERANCE = 0.03;

using SkyCoefficients = std::array<float, static_cast<std::size_t>(SKY_SH_COEFFICIENT_COUNT) * 4>;

static void addSkyLight(FramePacket& packet, const ResourceSlotId slot, const ResourceId id, const float intensity) {
    packet.hasSkyLight = true;
    packet.skyLight.image = TechEngine::AssetRef<Texture>{id, ResourceHandle<Texture>{slot.index, slot.generation}};
    packet.skyLight.intensity = intensity;
    packet.skyLight.drawAsBackground = false;
}

// False when the sky was not baked.
static bool readSkyCoefficients(const char* title, const Texture& sky, SkyCoefficients& out) {
    bool baked = false;
    runForward(title, [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, sky.id, &sky, 1)}, FIRST_FRAME, finished);
        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        addSkyLight(packet, SKY_IMAGE_SLOT, sky.id, 1.0f);
        renderer.prepare(view, copies);
        const TechEngine::TextureHandle irradiance = renderer.getSkyIrradiance();
        baked = irradiance.valid();
        if (baked) {
            device.readTexture(irradiance, 0, 0, std::as_writable_bytes(std::span{out}));
        }
    });
    return baked;
}

TEST_CASE("the SH of a uniform sky holds only the constant term, the radiance times 4 pi Y00 convolved with the cosine lobe", "[client][render][window][gpu][sky][sh]") {
    const Texture sky = solidSkyTexture(SKY_IMAGE_ID, 128, 128, 128);
    SkyCoefficients coefficients{};
    const bool baked = readSkyCoefficients("Uniform sky SH test", sky, coefficients);

    REQUIRE(baked);
    const double constant = SH_BAND0_CONVOLUTION * 0.5 * 4.0 * std::numbers::pi * SH_Y00;
    for (std::size_t channel = 0; channel < 3; channel++) {
        INFO("channel " << channel);
        CHECK(coefficients[channel] == Catch::Approx(constant).margin(SH_TOLERANCE));
        for (std::size_t coefficient = 1; coefficient < SKY_SH_COEFFICIENT_COUNT; coefficient++) {
            INFO("coefficient " << coefficient);
            CHECK(coefficients[coefficient * 4 + channel] == Catch::Approx(0.0).margin(SH_TOLERANCE));
        }
    }
}

TEST_CASE("the SH of a sky lit only from above holds its linear term in L10, the engine's up axis, and nothing in the other linear or quadratic terms", "[client][render][window][gpu][sky][sh]") {
    constexpr std::uint32_t WIDTH = 4;
    constexpr std::uint32_t HEIGHT = 64;
    std::vector<std::uint32_t> texels(static_cast<std::size_t>(WIDTH) * HEIGHT, packSkyTexel(0, 0, 0));
    std::fill(texels.begin(), texels.begin() + static_cast<std::ptrdiff_t>(WIDTH * HEIGHT / 2), packSkyTexel(256, 256, 256));
    const Texture sky = skyTexture(SKY_IMAGE_ID, WIDTH, HEIGHT, texels);
    SkyCoefficients coefficients{};
    const bool baked = readSkyCoefficients("Upper sky SH test", sky, coefficients);

    REQUIRE(baked);
    // A radiance of 1 over the upper hemisphere: its solid angle is 2 pi and the integral of y over it is pi. The
    // integral of 3y^2 - 1 over it is 0, so L20 holds nothing either.
    const double constant = SH_BAND0_CONVOLUTION * 2.0 * std::numbers::pi * SH_Y00;
    const double up = SH_BAND1_CONVOLUTION * std::numbers::pi * SH_Y1;
    for (std::size_t channel = 0; channel < 3; channel++) {
        INFO("channel " << channel);
        CHECK(coefficients[channel] == Catch::Approx(constant).margin(SH_TOLERANCE));
        CHECK(coefficients[SKY_SH_UP_COEFFICIENT * 4 + channel] == Catch::Approx(up).margin(SH_TOLERANCE));
        for (const std::size_t coefficient: {1, 3, 4, 5, 6, 7, 8}) {
            INFO("coefficient " << coefficient);
            CHECK(coefficients[coefficient * 4 + channel] == Catch::Approx(0.0).margin(SH_TOLERANCE));
        }
    }
}

TEST_CASE("the sky cube's first level holds, at the centre of each face, the colour the image holds along that face's axis", "[client][render][window][gpu][sky]") {
    constexpr std::uint32_t WIDTH = 8;
    constexpr std::uint32_t HEIGHT = 4;
    const std::uint32_t up = packSkyTexel(256, 0, 0);
    const std::uint32_t down = packSkyTexel(0, 256, 0);
    const std::uint32_t negativeX = packSkyTexel(0, 0, 256);
    const std::uint32_t negativeZ = packSkyTexel(256, 256, 0);
    const std::uint32_t positiveX = packSkyTexel(0, 256, 256);
    const std::uint32_t positiveZ = packSkyTexel(256, 0, 256);
    // Each horizontal axis's u falls between two columns of its own colour: -X at 0.25, -Z at 0.5, +X at 0.75, +Z at 0 and 1.
    const std::array<std::uint32_t, WIDTH> band{positiveZ, negativeX, negativeX, negativeZ, negativeZ, positiveX, positiveX, positiveZ};
    std::vector<std::uint32_t> texels(WIDTH, up);
    texels.insert(texels.end(), band.begin(), band.end());
    texels.insert(texels.end(), band.begin(), band.end());
    texels.insert(texels.end(), WIDTH, down);
    const Texture sky = skyTexture(SKY_IMAGE_ID, WIDTH, HEIGHT, texels);

    std::array<std::vector<float>, 6> faces;
    bool baked = false;
    runForward("Sky cube axes test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 1)}, FIRST_FRAME, finished);
        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
        renderer.prepare(view, copies);
        const TechEngine::TextureHandle cube = renderer.getSkyCube();
        baked = cube.valid();
        if (baked) {
            for (std::uint32_t face = 0; face < faces.size(); face++) {
                faces[face].resize(static_cast<std::size_t>(SKY_CUBE_SIZE) * SKY_CUBE_SIZE * 4);
                device.readTexture(cube, 0, face, std::as_writable_bytes(std::span{faces[face]}));
            }
        }
    });

    REQUIRE(baked);
    // GL's face order: +X, -X, +Y, -Y, +Z, -Z.
    const std::array<LinearColor, 6> expected{LinearColor{0.0f, 1.0f, 1.0f}, LinearColor{0.0f, 0.0f, 1.0f}, LinearColor{1.0f, 0.0f, 0.0f}, LinearColor{0.0f, 1.0f, 0.0f}, LinearColor{1.0f, 0.0f, 1.0f}, LinearColor{1.0f, 1.0f, 0.0f}};
    const std::size_t centre = (static_cast<std::size_t>(SKY_CUBE_SIZE / 2) * SKY_CUBE_SIZE + SKY_CUBE_SIZE / 2) * 4;
    for (std::size_t face = 0; face < faces.size(); face++) {
        INFO("face " << face);
        for (std::size_t channel = 0; channel < 3; channel++) {
            CHECK(faces[face][centre + channel] == Catch::Approx(expected[face][channel]).margin(0.01));
        }
    }
}

TEST_CASE("the sky cube bakes again when the image's sampler changes and its texture stays", "[client][render][window][gpu][sky][sampler]") {
    // The two columns meet at u 0.5, which is the -Z axis: a linear filter blends them there and a nearest one does not.
    const std::array<std::uint32_t, 2> texels{packSkyTexel(256, 0, 0), packSkyTexel(0, 0, 256)};
    const Texture linear = skyTexture(SKY_IMAGE_ID, 2, 1, texels);
    Texture nearest = linear;
    nearest.sampler.filter = TechEngine::TextureFilter::Nearest;

    constexpr std::uint32_t NEGATIVE_Z_FACE = 5;
    std::vector<float> linearFace(static_cast<std::size_t>(SKY_CUBE_SIZE) * SKY_CUBE_SIZE * 4);
    std::vector<float> nearestFace(linearFace.size());
    bool baked = false;
    bool keptTexture = false;
    runForward("Sky sampler change test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &linear, 1)}, FIRST_FRAME, finished);
        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
        renderer.prepare(view, copies);
        baked = renderer.getSkyCube().valid();
        if (!baked) {
            return;
        }
        device.readTexture(renderer.getSkyCube(), 0, NEGATIVE_Z_FACE, std::as_writable_bytes(std::span{linearFace}));

        const TechEngine::TextureHandle texture = copies.findCopy(SKY_IMAGE_SLOT)->texture;
        ResourceUploadRecord edit = uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &nearest, 2);
        edit.isSamePixels = true;
        copies.apply(std::vector<ResourceUploadRecord>{edit}, FIRST_FRAME + 1, finished);
        keptTexture = copies.findCopy(SKY_IMAGE_SLOT)->texture == texture;
        renderer.prepare(view, copies);
        device.readTexture(renderer.getSkyCube(), 0, NEGATIVE_Z_FACE, std::as_writable_bytes(std::span{nearestFace}));
    });

    REQUIRE(baked);
    CHECK(keptTexture);
    const std::size_t centre = (static_cast<std::size_t>(SKY_CUBE_SIZE / 2) * SKY_CUBE_SIZE + SKY_CUBE_SIZE / 2) * 4;
    CHECK(linearFace[centre] == Catch::Approx(0.5).margin(0.02));
    CHECK(linearFace[centre + 2] == Catch::Approx(0.5).margin(0.02));
    CHECK(std::max(nearestFace[centre], nearestFace[centre + 2]) == Catch::Approx(1.0).margin(0.01));
    CHECK(std::min(nearestFace[centre], nearestFace[centre + 2]) == Catch::Approx(0.0).margin(0.01));
}

// The ambient term a uniform sky of radiance 1 gives through Fdez-Aguera's split, read from the grid integral of the lobes.
static double uniformSkyAmbient(const double NoV, const double roughness, const double f0, const double albedo) {
    const DfgTexel texel = integrateDfg(NoV, roughness);
    const double singleScatterAlbedo = texel.scale + texel.bias;
    const double singleScatter = f0 * texel.scale + texel.bias;
    const double averageFresnel = f0 + (1.0 - f0) / 21.0;
    const double multipleScatter = singleScatter * averageFresnel / (1.0 - averageFresnel * (1.0 - singleScatterAlbedo));
    return singleScatter + multipleScatter * (1.0 - singleScatterAlbedo) + albedo * texel.diffuse;
}

// The face the camera sees has normal +Z, and a 90 degree field of view makes a pixel's ray (ndc x, ndc y, -1).
static double pixelNoV(const int x, const int y) {
    const double ndcX = (x + 0.5) / IMAGE_SIZE * 2.0 - 1.0;
    const double ndcY = (y + 0.5) / IMAGE_SIZE * 2.0 - 1.0;
    return 1.0 / std::sqrt(ndcX * ndcX + ndcY * ndcY + 1.0);
}

static std::size_t hdrIndex(const int x, const int y) {
    return (static_cast<std::size_t>(y) * IMAGE_SIZE + static_cast<std::size_t>(x)) * 4;
}

static constexpr std::array<float, 5> FURNACE_ROUGHNESSES{0.045f, 0.25f, 0.5f, 0.75f, 1.0f};
static constexpr std::uint32_t FURNACE_FIRST_SLOT = 70;
static constexpr std::uint64_t FURNACE_FIRST_ID = 0x6301;

TEST_CASE("under a uniform grey sky a white metal reflects the sky's radiance at every roughness, and a white dielectric reflects the grid integral of its lobes", "[client][render][window][gpu][sky][lit]") {
    constexpr float SKY_RADIANCE = 0.5f;
    const Texture sky = solidSkyTexture(SKY_IMAGE_ID, 128, 128, 128);
    const Mesh cube = makeInwardCube(ResourceId{});
    std::vector<Material> materials;
    for (std::size_t i = 0; i < FURNACE_ROUGHNESSES.size(); i++) {
        Material metal = makeMaterial(ResourceId{FURNACE_FIRST_ID + 2 * i}, Vec4(1.0f));
        metal.metallicFactor = 1.0f;
        metal.roughnessFactor = FURNACE_ROUGHNESSES[i];
        Material dielectric = makeMaterial(ResourceId{FURNACE_FIRST_ID + 2 * i + 1}, Vec4(1.0f));
        dielectric.metallicFactor = 0.0f;
        dielectric.roughnessFactor = FURNACE_ROUGHNESSES[i];
        materials.push_back(metal);
        materials.push_back(dielectric);
    }
    const auto slotOf = [](const std::size_t material) {
        return ResourceSlotId{FURNACE_FIRST_SLOT + static_cast<std::uint32_t>(material), 0};
    };
    std::vector<std::vector<float>> images(materials.size(), std::vector<float>(static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE * 4));
    runForward("White furnace test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        std::vector<ResourceUploadRecord> records{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1), uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 2)};
        for (std::size_t i = 0; i < materials.size(); i++) {
            records.push_back(uploadOf(slotOf(i), TechEngine::MATERIAL_TYPE_TAG, materials[i].id, &materials[i], 3 + i));
        }
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        for (std::size_t i = 0; i < materials.size(); i++) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(slotOf(i))}, true);
            addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
            view.camera.settings.exposure = std::log2(1.0f / 1.2f);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
            device.readTexture(target.hdrColor, 0, 0, std::as_writable_bytes(std::span{images[i]}));
        }
    });

    // The centre sees the face head-on and the left edge at about 45 degrees, as two points of a sphere would.
    const std::array<std::array<int, 2>, 2> pixels{std::array<int, 2>{IMAGE_SIZE / 2, IMAGE_SIZE / 2}, std::array<int, 2>{0, IMAGE_SIZE / 2}};
    for (std::size_t i = 0; i < FURNACE_ROUGHNESSES.size(); i++) {
        for (const std::array<int, 2>& pixel: pixels) {
            const double NoV = pixelNoV(pixel[0], pixel[1]);
            const std::size_t at = hdrIndex(pixel[0], pixel[1]);
            INFO("roughness " << FURNACE_ROUGHNESSES[i] << ", NoV " << NoV);
            CHECK(images[2 * i][at] == Catch::Approx(SKY_RADIANCE).epsilon(AMBIENT_TOLERANCE));
            const double dielectric = SKY_RADIANCE * uniformSkyAmbient(NoV, FURNACE_ROUGHNESSES[i], 0.04, 1.0);
            CHECK(images[2 * i + 1][at] == Catch::Approx(dielectric).epsilon(AMBIENT_TOLERANCE));
        }
    }
}

TEST_CASE("the sky's ambient term follows a new image and a reimported one, scales with the intensity, and is gone without an active sky light", "[client][render][window][gpu][sky][lit]") {
    const Texture grey = solidSkyTexture(SKY_IMAGE_ID, 128, 128, 128);
    const Texture darker = solidSkyTexture(SECOND_SKY_IMAGE_ID, 64, 64, 64);
    const Texture reimported = solidSkyTexture(SKY_IMAGE_ID, 32, 32, 32);
    const Mesh cube = makeInwardCube(ResourceId{});
    Material matte = makeMaterial(GREEN_ID, Vec4(1.0f));
    matte.metallicFactor = 0.0f;
    matte.roughnessFactor = 1.0f;
    float first = 0.0f;
    float otherImage = 0.0f;
    float reimportedImage = 0.0f;
    float doubled = 0.0f;
    float noSkyLight = -1.0f;
    runForward("Sky ambient change test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &matte, 2),
            uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &grey, 3),
            uploadOf(SECOND_SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SECOND_SKY_IMAGE_ID, &darker, 4),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        std::vector<float> image(static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE * 4);
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        view.camera.settings.exposure = std::log2(1.0f / 1.2f);
        const auto drawCentre = [&] {
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
            device.readTexture(target.hdrColor, 0, 0, std::as_writable_bytes(std::span{image}));
            return image[hdrIndex(IMAGE_SIZE / 2, IMAGE_SIZE / 2)];
        };

        addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
        first = drawCentre();
        addSkyLight(packet, SECOND_SKY_IMAGE_SLOT, SECOND_SKY_IMAGE_ID, 1.0f);
        otherImage = drawCentre();
        addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &reimported, 5)}, FIRST_FRAME + 1, finished);
        reimportedImage = drawCentre();
        packet.skyLight.intensity = 2.0f;
        doubled = drawCentre();
        packet.hasSkyLight = false;
        noSkyLight = drawCentre();
    });

    CHECK(first > 0.0f);
    CHECK(otherImage == Catch::Approx(first / 2.0f).epsilon(AMBIENT_TOLERANCE));
    CHECK(reimportedImage == Catch::Approx(first / 4.0f).epsilon(AMBIENT_TOLERANCE));
    CHECK(doubled == Catch::Approx(first / 2.0f).epsilon(AMBIENT_TOLERANCE));
    CHECK(noSkyLight == 0.0f);
}

TEST_CASE("the surface's occlusion scales the sky's ambient term and leaves the sun's light as it is", "[client][render][window][gpu][sky][lit]") {
    constexpr std::uint8_t OCCLUSION_BYTE = 63;
    const Texture sky = solidSkyTexture(SKY_IMAGE_ID, 128, 128, 128);
    const Mesh cube = makeInwardCube(ResourceId{});
    const Texture packedMap = solidTexture(PACKED_TEXTURE_ID, TextureFormat::Bc7Unorm, solidBc7Block({OCCLUSION_BYTE, 255, 255, 255}));
    Material unoccluded = makeMaterial(FACTORS_ID, Vec4(1.0f));
    unoccluded.metallicFactor = 0.0f;
    unoccluded.roughnessFactor = 1.0f;
    Material occluded = unoccluded;
    occluded.id = PACKED_ID;
    occluded.occlusionStrength = 1.0f;
    occluded.occlusionRoughnessMetallicTexture.id = PACKED_TEXTURE_ID;
    std::array<float, 4> centres{};
    runForward("Sky occlusion test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 2),
            uploadOf(PACKED_TEXTURE_SLOT, TechEngine::TEXTURE_TYPE_TAG, PACKED_TEXTURE_ID, &packedMap, 3),
            uploadOf(FACTORS_SLOT, TechEngine::MATERIAL_TYPE_TAG, FACTORS_ID, &unoccluded, 4),
            uploadOf(PACKED_SLOT, TechEngine::MATERIAL_TYPE_TAG, PACKED_ID, &occluded, 5, {PACKED_TEXTURE_SLOT}),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        std::vector<float> image(static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE * 4);
        const auto drawCentre = [&](const ResourceSlotId material, const bool underSky) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(material)}, true);
            if (underSky) {
                addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
            } else {
                addSun(packet, view, Mat4(1.0f), std::numbers::pi_v<float>);
            }
            view.camera.settings.exposure = std::log2(1.0f / 1.2f);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
            device.readTexture(target.hdrColor, 0, 0, std::as_writable_bytes(std::span{image}));
            return image[hdrIndex(IMAGE_SIZE / 2, IMAGE_SIZE / 2)];
        };
        centres[0] = drawCentre(FACTORS_SLOT, true);
        centres[1] = drawCentre(PACKED_SLOT, true);
        centres[2] = drawCentre(FACTORS_SLOT, false);
        centres[3] = drawCentre(PACKED_SLOT, false);
    });

    CHECK(centres[0] > 0.0f);
    CHECK(centres[1] == Catch::Approx(centres[0] * OCCLUSION_BYTE / 255.0f).epsilon(AMBIENT_TOLERANCE));
    CHECK(centres[2] > 0.0f);
    CHECK(centres[3] == Catch::Approx(centres[2]).epsilon(AMBIENT_TOLERANCE));
}

TEST_CASE("under a grey sky with a sun at the zenith, each rough level of the sky cube holds the same value on all four side faces, so the prefilter leaves no sample pattern and no noise", "[client][render][window][gpu][sky]") {
    // The top row of the image is the zenith, about 0.7 degrees across, so the sky is the same seen from every side.
    constexpr std::uint32_t WIDTH = 8;
    constexpr std::uint32_t HEIGHT = 256;
    std::vector<std::uint32_t> texels(static_cast<std::size_t>(WIDTH) * HEIGHT, packSkyTexel(128, 128, 128));
    std::fill(texels.begin(), texels.begin() + WIDTH, packSkyTexel(256, 256, 256, 31));
    const Texture sky = skyTexture(SKY_IMAGE_ID, WIDTH, HEIGHT, texels);

    constexpr std::uint32_t FIRST_ROUGH_LEVEL = 1;
    constexpr std::uint32_t LAST_LEVEL = 4;
    // GL's +X, -X, +Z and -Z. A turn of 90 degrees about +Y takes each to the next with the same texel coordinates, so a
    // sky that is the same from every side gives the same texel on all four.
    constexpr std::array<std::uint32_t, 4> SIDE_FACES{0, 1, 4, 5};
    std::array<std::array<std::vector<float>, SIDE_FACES.size()>, LAST_LEVEL + 1> levels;
    bool baked = false;
    runForward("Sky prefilter sun test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 1)}, FIRST_FRAME, finished);
        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
        renderer.prepare(view, copies);
        const TechEngine::TextureHandle cube = renderer.getSkyCube();
        baked = cube.valid();
        if (baked) {
            for (std::uint32_t level = FIRST_ROUGH_LEVEL; level <= LAST_LEVEL; level++) {
                const std::size_t size = static_cast<std::size_t>(SKY_CUBE_SIZE >> level);
                for (std::size_t side = 0; side < SIDE_FACES.size(); side++) {
                    levels[level][side].resize(size * size * 4);
                    device.readTexture(cube, level, SIDE_FACES[side], std::as_writable_bytes(std::span{levels[level][side]}));
                }
            }
        }
    });

    REQUIRE(baked);
    // Room for half floats and for the noise that 1024 samples still leave.
    constexpr float SPREAD_TOLERANCE = 0.05f;
    for (std::uint32_t level = FIRST_ROUGH_LEVEL; level <= LAST_LEVEL; level++) {
        float worstSpread = 0.0f;
        for (std::size_t texel = 0; texel < levels[level][0].size(); texel += 4) {
            float lowest = levels[level][0][texel];
            float highest = lowest;
            float sum = 0.0f;
            for (const std::vector<float>& face: levels[level]) {
                lowest = std::min(lowest, face[texel]);
                highest = std::max(highest, face[texel]);
                sum += face[texel];
            }
            const float mean = sum / static_cast<float>(SIDE_FACES.size());
            worstSpread = std::max(worstSpread, (highest - lowest) / mean);
        }
        INFO("level " << level);
        CHECK(worstSpread <= SPREAD_TOLERANCE);
    }
}

// The DFG table's sampling noise and the half floats, on top of a highlight steep enough to magnify both.
static constexpr double LIT_TOLERANCE = 0.05;

// Texels whose red is first and second in turn along a row.
static Block alternatingBc5Block(const std::uint8_t first, const std::uint8_t second, const std::uint8_t green) {
    Block block = solidBc5Block(first, green);
    block[1] = std::byte{second};
    std::uint32_t position = 16;
    for (std::uint32_t texel = 0; texel < 16; texel++) {
        writeBits(block, position, texel % 2, 3);
    }
    return block;
}

// The mapped normal of a BC5 texel on the face in front of the camera, whose own normal is +Z.
static glm::dvec3 texelNormal(const std::uint8_t red, const std::uint8_t green) {
    const double x = red / 255.0 * 2.0 - 1.0;
    const double y = green / 255.0 * 2.0 - 1.0;
    return glm::normalize(glm::dvec3{x, y, std::sqrt(std::max(0.0, 1.0 - x * x - y * y))});
}

static glm::dvec3 pixelToView(const int x, const int y) {
    const double ndcX = (x + 0.5) / IMAGE_SIZE * 2.0 - 1.0;
    const double ndcY = (y + 0.5) / IMAGE_SIZE * 2.0 - 1.0;
    return glm::normalize(glm::dvec3{-ndcX, -ndcY, 1.0});
}

// Toward a light turned by degrees from the camera's side of the face to +X. Past 90 it is behind the face.
static glm::dvec3 toLightAt(const double degrees) {
    return glm::dvec3{std::sin(glm::radians(degrees)), 0.0, std::cos(glm::radians(degrees))};
}

// What a white metal shows of a light of 1 lux, with alphaSquared the perceptual roughness to the fourth power.
static double whiteMetalHighlight(const glm::dvec3& normal, const glm::dvec3& toView, const glm::dvec3& toLight, const double alphaSquared) {
    const double alpha = std::sqrt(alphaSquared);
    const double NoV = glm::dot(normal, toView);
    const double NoL = glm::dot(normal, toLight);
    const double NoH = glm::dot(normal, glm::normalize(toView + toLight));
    const DfgTexel dfg = integrateDfg(NoV, std::sqrt(alpha));
    return ggxDistribution(NoH, alpha) * smithVisibility(NoV, NoL, alpha) * NoL / (dfg.scale + dfg.bias);
}

// A sun of 1 lux with no disk, so its highlight has the direction toLightAt gives.
static void addPointlikeSun(FramePacket& packet, FrameView& view, const double degrees) {
    addSun(packet, view, glm::rotate(Mat4(1.0f), glm::radians(static_cast<float>(degrees)), Vec3{0.0f, 1.0f, 0.0f}), 1.0f);
    packet.directionalLights.back().light.angularDiameter = 0.0f;
}

static Material whiteNormalMapped(const ResourceId id, const ResourceId map, const float metallic, const float roughness) {
    Material material = normalMapped(id, map, 1.0f);
    material.baseColorFactor = Vec4(1.0f);
    material.metallicFactor = metallic;
    material.roughnessFactor = roughness;
    return material;
}

// Calls body with drawLit(material, addLights), which returns the red of the image's centre pixel at an exposure of 1.
template<typename Body>
static void runLitMaterials(const char* title, const std::vector<ResourceUploadRecord>& records, Body&& body) {
    runForward(title, [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);
        std::vector<float> image(static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE * 4);
        const auto drawLit = [&](const ResourceSlotId material, const auto& addLights) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(material)}, true);
            addLights(packet, view);
            view.camera.settings.exposure = std::log2(1.0f / 1.2f);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
            device.readTexture(target.hdrColor, 0, 0, std::as_writable_bytes(std::span{image}));
            return image[hdrIndex(IMAGE_SIZE / 2, IMAGE_SIZE / 2)];
        };
        body(drawLit);
    });
}

TEST_CASE("a flat surface keeps the highlight of its own roughness, with a flat normal map and with none", "[client][render][window][gpu][lit][specular-aa]") {
    constexpr float ROUGHNESS = 0.25f;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Texture flatMap = solidTexture(FLAT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(128, 128));
    const Material mapped = whiteNormalMapped(FLAT_NORMAL_ID, FLAT_MAP_ID, 1.0f, ROUGHNESS);
    const Material unmapped = whiteNormalMapped(FACTORS_ID, ResourceId{}, 1.0f, ROUGHNESS);
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
        uploadOf(FLAT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, FLAT_MAP_ID, &flatMap, 2),
        uploadOf(FLAT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, FLAT_NORMAL_ID, &mapped, 3, {FLAT_MAP_SLOT}),
        uploadOf(FACTORS_SLOT, TechEngine::MATERIAL_TYPE_TAG, FACTORS_ID, &unmapped, 4),
    };
    float withMap = 0.0f;
    float withoutMap = 0.0f;
    runLitMaterials("Flat highlight test", records, [&](const auto& drawLit) {
        const auto addHeadOnSun = [](FramePacket& packet, FrameView& view) {
            addPointlikeSun(packet, view, 0.0);
        };
        withMap = drawLit(FLAT_NORMAL_SLOT, addHeadOnSun);
        withoutMap = drawLit(FACTORS_SLOT, addHeadOnSun);
    });

    const double alphaSquared = std::pow(ROUGHNESS, 4.0);
    const glm::dvec3 toView = pixelToView(IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    CHECK(withMap == Catch::Approx(whiteMetalHighlight(texelNormal(128, 128), toView, toLightAt(0.0), alphaSquared)).epsilon(LIT_TOLERANCE));
    CHECK(withoutMap == Catch::Approx(whiteMetalHighlight(glm::dvec3{0.0, 0.0, 1.0}, toView, toLightAt(0.0), alphaSquared)).epsilon(LIT_TOLERANCE));
}

TEST_CASE("a normal map that changes from pixel to pixel gives a dimmer peak highlight, by a widening that grows with the change up to a limit, and the Roughness view keeps the material's value", "[client][render][window][gpu][lit][specular-aa]") {
    constexpr float ROUGHNESS = 0.25f;
    constexpr std::uint8_t GREEN = 128;
    struct Bumps {
        std::uint8_t first = 0;
        std::uint8_t second = 0;
        bool reachesLimit = false;
    };
    constexpr std::array<Bumps, 2> CASES{Bumps{136, 119, false}, Bumps{191, 64, true}};
    for (const Bumps& bumps: CASES) {
        INFO("reds " << static_cast<int>(bumps.first) << " and " << static_cast<int>(bumps.second));
        // The face fills the image, so 16 repeats of a 4x4 map put one texel on each pixel.
        Mesh cube = makeInwardCube(ResourceId{});
        for (std::size_t face = 0; face < cube.positions.size() / 4; face++) {
            cube.uv0.insert(cube.uv0.end(), {TechEngine::Vec2{0.0f, 0.0f}, TechEngine::Vec2{16.0f, 0.0f}, TechEngine::Vec2{16.0f, 16.0f}, TechEngine::Vec2{0.0f, 16.0f}});
        }
        const Texture steadyMap = solidTexture(TANGENT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(bumps.first, GREEN));
        const Texture changingMap = solidTexture(BITANGENT_MAP_ID, TextureFormat::Bc5Unorm, alternatingBc5Block(bumps.first, bumps.second, GREEN));
        const Material steady = whiteNormalMapped(TANGENT_NORMAL_ID, TANGENT_MAP_ID, 1.0f, ROUGHNESS);
        const Material changing = whiteNormalMapped(BITANGENT_NORMAL_ID, BITANGENT_MAP_ID, 1.0f, ROUGHNESS);
        const std::vector<ResourceUploadRecord> textures{
            uploadOf(TANGENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, TANGENT_MAP_ID, &steadyMap, 2),
            uploadOf(BITANGENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, BITANGENT_MAP_ID, &changingMap, 3),
        };
        const std::vector<ResourceUploadRecord> materials{
            uploadOf(TANGENT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, TANGENT_NORMAL_ID, &steady, 4, {TANGENT_MAP_SLOT}),
            uploadOf(BITANGENT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, BITANGENT_NORMAL_ID, &changing, 5, {BITANGENT_MAP_SLOT}),
        };
        std::vector<ResourceUploadRecord> records{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1)};
        records.insert(records.end(), textures.begin(), textures.end());
        records.insert(records.end(), materials.begin(), materials.end());

        // The centre pixel's column is even, so it holds the first normal. A sun at twice its lean puts the peak there.
        const glm::dvec3 normal = texelNormal(bumps.first, GREEN);
        const double sunDegrees = 2.0 * glm::degrees(std::atan2(normal.x, normal.z));
        float steadyPeak = 0.0f;
        float changingPeak = 0.0f;
        runLitMaterials("Changing normal highlight test", records, [&](const auto& drawLit) {
            const auto addPeakSun = [sunDegrees](FramePacket& packet, FrameView& view) {
                addPointlikeSun(packet, view, sunDegrees);
            };
            steadyPeak = drawLit(TANGENT_NORMAL_SLOT, addPeakSun);
            changingPeak = drawLit(BITANGENT_NORMAL_SLOT, addPeakSun);
        });

        constexpr double LIMIT = 0.18;
        const glm::dvec3 change = texelNormal(bumps.second, GREEN) - normal;
        const double variance = glm::dot(change, change) / std::numbers::pi;
        REQUIRE((variance > LIMIT) == bumps.reachesLimit);
        const double alphaSquared = std::pow(ROUGHNESS, 4.0);
        const glm::dvec3 toView = pixelToView(IMAGE_SIZE / 2, IMAGE_SIZE / 2);
        CHECK(steadyPeak == Catch::Approx(whiteMetalHighlight(normal, toView, toLightAt(sunDegrees), alphaSquared)).epsilon(LIT_TOLERANCE));
        CHECK(changingPeak == Catch::Approx(whiteMetalHighlight(normal, toView, toLightAt(sunDegrees), alphaSquared + std::min(variance, LIMIT))).epsilon(LIT_TOLERANCE));
        CHECK(changingPeak < steadyPeak * 0.6f);

        Image roughness{};
        runMaterialViews("Changing normal roughness view test", textures, materials, cube, [&](const auto& drawIn) {
            drawIn(BITANGENT_NORMAL_SLOT, Mat4(1.0f), TechEngine::ViewMode::Roughness, roughness);
        });
        CHECK(showsData(roughness, {ROUGHNESS, ROUGHNESS, ROUGHNESS}));
    }
}

TEST_CASE("a light behind the surface that only the normal map faces gives no highlight, from the sun or a point light, and its diffuse stays", "[client][render][window][gpu][lit][specular-aa]") {
    constexpr float ROUGHNESS = 0.5f;
    constexpr double IN_FRONT = 80.0;
    constexpr double BEHIND = 100.0;
    const glm::dvec3 normal = texelNormal(217, 128);
    const glm::dvec3 toView = pixelToView(IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    REQUIRE(glm::dot(normal, toLightAt(BEHIND)) > 0.5);

    const Mesh cube = makeInwardCube(ResourceId{});
    const Texture tiltedMap = solidTexture(TANGENT_MAP_ID, TextureFormat::Bc5Unorm, solidBc5Block(217, 128));
    const Material metal = whiteNormalMapped(TANGENT_NORMAL_ID, TANGENT_MAP_ID, 1.0f, ROUGHNESS);
    const Material dielectric = whiteNormalMapped(BITANGENT_NORMAL_ID, TANGENT_MAP_ID, 0.0f, ROUGHNESS);
    const std::vector<ResourceUploadRecord> records{
        uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
        uploadOf(TANGENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, TANGENT_MAP_ID, &tiltedMap, 2),
        uploadOf(TANGENT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, TANGENT_NORMAL_ID, &metal, 3, {TANGENT_MAP_SLOT}),
        uploadOf(BITANGENT_NORMAL_SLOT, TechEngine::MATERIAL_TYPE_TAG, BITANGENT_NORMAL_ID, &dielectric, 4, {TANGENT_MAP_SLOT}),
    };
    float sunInFront = 0.0f;
    float sunBehind = -1.0f;
    float pointInFront = 0.0f;
    float pointBehind = -1.0f;
    float diffuseBehind = 0.0f;
    runLitMaterials("Light behind the surface test", records, [&](const auto& drawLit) {
        const auto sunAt = [](const double degrees) {
            return [degrees](FramePacket& packet, FrameView& view) {
                addPointlikeSun(packet, view, degrees);
            };
        };
        const auto pointAt = [&toView](const double degrees) {
            return [degrees, &toView](FramePacket& packet, FrameView& view) {
                // The face is 3 in front of the camera, and this is where the centre pixel sees it.
                const glm::dvec3 surface = toView * (-3.0 / toView.z);
                const Vec3 position = Vec3(surface + 2.0 * toLightAt(degrees));
                addPointLight(packet, view, glm::translate(Mat4(1.0f), position), 1000.0f, 10.0f);
            };
        };
        sunInFront = drawLit(TANGENT_NORMAL_SLOT, sunAt(IN_FRONT));
        sunBehind = drawLit(TANGENT_NORMAL_SLOT, sunAt(BEHIND));
        pointInFront = drawLit(TANGENT_NORMAL_SLOT, pointAt(IN_FRONT));
        pointBehind = drawLit(TANGENT_NORMAL_SLOT, pointAt(BEHIND));
        diffuseBehind = drawLit(BITANGENT_NORMAL_SLOT, sunAt(BEHIND));
    });

    const double alpha = ROUGHNESS * ROUGHNESS;
    CHECK(sunInFront == Catch::Approx(whiteMetalHighlight(normal, toView, toLightAt(IN_FRONT), alpha * alpha)).epsilon(LIT_TOLERANCE));
    CHECK(pointInFront > 0.0f);
    CHECK(sunBehind == 0.0f);
    CHECK(pointBehind == 0.0f);

    const glm::dvec3 toLight = toLightAt(BEHIND);
    const glm::dvec3 halfVector = glm::normalize(toView + toLight);
    const double NoL = glm::dot(normal, toLight);
    const double diffuse = chanDiffuse(glm::dot(normal, toView), NoL, glm::dot(normal, halfVector), glm::dot(toLight, halfVector), chanGloss(alpha)) * NoL / std::numbers::pi;
    CHECK(diffuseBehind == Catch::Approx(diffuse).epsilon(LIT_TOLERANCE));
}

TEST_CASE("a normal map that tilts the sky's reflection below the surface's horizon fades it out, and one that keeps it above changes nothing", "[client][render][window][gpu][sky][lit]") {
    constexpr float SKY_RADIANCE = 0.5f;
    constexpr double FADE = 3.0;
    // The reflection turns by twice the normal's tilt: straight back, along the surface, about 10 degrees below it and 30.
    constexpr std::array<std::uint8_t, 4> REDS{128, 217, 225, 238};
    constexpr std::array<ResourceSlotId, 4> MAP_SLOTS{FLAT_MAP_SLOT, TANGENT_MAP_SLOT, BITANGENT_MAP_SLOT, HALF_TANGENT_MAP_SLOT};
    constexpr std::array<ResourceId, 4> MAP_IDS{FLAT_MAP_ID, TANGENT_MAP_ID, BITANGENT_MAP_ID, HALF_TANGENT_MAP_ID};
    constexpr std::array<ResourceSlotId, 4> MATERIAL_SLOTS{FLAT_NORMAL_SLOT, TANGENT_NORMAL_SLOT, BITANGENT_NORMAL_SLOT, UNSCALED_NORMAL_SLOT};
    constexpr std::array<ResourceId, 4> MATERIAL_IDS{FLAT_NORMAL_ID, TANGENT_NORMAL_ID, BITANGENT_NORMAL_ID, UNSCALED_NORMAL_ID};

    const Texture sky = solidSkyTexture(SKY_IMAGE_ID, 128, 128, 128);
    const Mesh cube = makeInwardCube(ResourceId{});
    std::array<Texture, 4> maps;
    std::array<Material, 4> materials;
    std::vector<ResourceUploadRecord> records{uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1), uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 2)};
    for (std::size_t i = 0; i < REDS.size(); i++) {
        maps[i] = solidTexture(MAP_IDS[i], TextureFormat::Bc5Unorm, solidBc5Block(REDS[i], 128));
        materials[i] = whiteNormalMapped(MATERIAL_IDS[i], MAP_IDS[i], 1.0f, 1.0f);
        records.push_back(uploadOf(MAP_SLOTS[i], TechEngine::TEXTURE_TYPE_TAG, MAP_IDS[i], &maps[i], 3 + i));
    }
    for (std::size_t i = 0; i < REDS.size(); i++) {
        records.push_back(uploadOf(MATERIAL_SLOTS[i], TechEngine::MATERIAL_TYPE_TAG, MATERIAL_IDS[i], &materials[i], 7 + i, {MAP_SLOTS[i]}));
    }

    std::array<float, 4> reflected{};
    runLitMaterials("Sky horizon fade test", records, [&](const auto& drawLit) {
        for (std::size_t i = 0; i < REDS.size(); i++) {
            reflected[i] = drawLit(MATERIAL_SLOTS[i], [](FramePacket& packet, FrameView&) {
                addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 1.0f);
            });
        }
    });

    const glm::dvec3 toView = pixelToView(IMAGE_SIZE / 2, IMAGE_SIZE / 2);
    for (std::size_t i = 0; i < REDS.size(); i++) {
        INFO("red " << static_cast<int>(REDS[i]));
        const glm::dvec3 normal = texelNormal(REDS[i], 128);
        const double NoV = glm::dot(normal, toView);
        const glm::dvec3 reflection = 2.0 * NoV * normal - toView;
        const double horizon = std::clamp(1.0 + FADE * reflection.z, 0.0, 1.0);
        // A white metal's multiple scattering gives back all that its single scattering loses, and only the single scattering fades.
        const DfgTexel dfg = integrateDfg(NoV, 1.0);
        const double singleScatterAlbedo = dfg.scale + dfg.bias;
        const double expected = SKY_RADIANCE * (singleScatterAlbedo * horizon * horizon + 1.0 - singleScatterAlbedo);
        CHECK(reflected[i] == Catch::Approx(expected).epsilon(AMBIENT_TOLERANCE));
    }
    CHECK(reflected[1] > reflected[0] * 0.95f);
    CHECK(reflected[2] < reflected[1] * 0.8f);
    CHECK(reflected[3] < reflected[2] * 0.9f);
}

static constexpr ResourceSlotId ROOM_MESH_SLOT{80, 0};
static constexpr ResourceId ROOM_MESH_ID{0x6501};

// In upload order, so the room and the far boxes have the lowest records and draw before the boxes in front of them.
static constexpr std::array<ResourceSlotId, 6> OVERLAP_SLOTS{ResourceSlotId{81, 0}, ResourceSlotId{82, 0}, ResourceSlotId{83, 0}, ResourceSlotId{84, 0}, ResourceSlotId{85, 0}, ResourceSlotId{86, 0}};
static constexpr std::array<ResourceId, 6> OVERLAP_IDS{ResourceId{0x6511}, ResourceId{0x6512}, ResourceId{0x6513}, ResourceId{0x6514}, ResourceId{0x6515}, ResourceId{0x6516}};

// A white room with half of each wall missing, a blue box far away in each quarter of the image, and a box partly in front of
// each: mirrored green, double-sided yellow, cut-out cyan and blended magenta. No two surfaces touch, because at an equal
// depth the surface drawn last wins after a pre-pass, and the one drawn first wins without it.
struct OverlapScene {
    Mesh box = makeInwardCube(ResourceId{});
    Mesh room = makeInwardTriangles();
    Texture gradient = solidTexture(GRADIENT_MAP_ID, TextureFormat::Bc7Unorm, alphaGradientBc7Block());
    Texture sky = solidSkyTexture(SKY_IMAGE_ID, 128, 64, 256);
    std::array<Material, 6> materials{
        makeMaterial(OVERLAP_IDS[0], Vec4{1.0f, 1.0f, 1.0f, 1.0f}),
        makeMaterial(OVERLAP_IDS[1], Vec4{0.0f, 0.0f, 1.0f, 1.0f}),
        makeMaterial(OVERLAP_IDS[2], Vec4{0.0f, 1.0f, 0.0f, 1.0f}),
        makeMaterial(OVERLAP_IDS[3], Vec4{1.0f, 1.0f, 0.0f, 1.0f}),
        makeMaterial(OVERLAP_IDS[4], Vec4{0.0f, 1.0f, 1.0f, 1.0f}, MaterialAlphaMode::Cutout),
        makeMaterial(OVERLAP_IDS[5], Vec4{1.0f, 0.0f, 1.0f, 0.5f}, MaterialAlphaMode::Blended),
    };
    FramePacket packet;
    FrameView view;

    OverlapScene() {
        room.id = ROOM_MESH_ID;
        for (std::size_t face = 0; face < box.positions.size() / 4; face++) {
            box.uv0.insert(box.uv0.end(), {TechEngine::Vec2{0.0f, 0.0f}, TechEngine::Vec2{1.0f, 0.0f}, TechEngine::Vec2{1.0f, 1.0f}, TechEngine::Vec2{0.0f, 1.0f}});
        }
        materials[3].doubleSided = true;
        materials[4].baseColorTexture.id = GRADIENT_MAP_ID;
    }

    OverlapScene(const OverlapScene&) = delete;

    OverlapScene& operator=(const OverlapScene&) = delete;

    void upload(TechEngine::GpuCopies& copies) const {
        std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &box, 1),
            uploadOf(ROOM_MESH_SLOT, TechEngine::MESH_TYPE_TAG, ROOM_MESH_ID, &room, 2),
            uploadOf(GRADIENT_MAP_SLOT, TechEngine::TEXTURE_TYPE_TAG, GRADIENT_MAP_ID, &gradient, 3),
            uploadOf(SKY_IMAGE_SLOT, TechEngine::TEXTURE_TYPE_TAG, SKY_IMAGE_ID, &sky, 4),
        };
        for (std::size_t i = 0; i < materials.size(); i++) {
            std::vector<ResourceSlotId> dependencies;
            if (i == 4) {
                dependencies.push_back(GRADIENT_MAP_SLOT);
            }
            records.push_back(uploadOf(OVERLAP_SLOTS[i], TechEngine::MATERIAL_TYPE_TAG, OVERLAP_IDS[i], &materials[i], 5 + i, dependencies));
        }
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);
    }

    void fill() {
        fillFrame(packet, view, Mat4(1.0f), {}, true);
        packet.instances.clear();
        packet.instanceWorlds.clear();
        for (const ResourceSlotId slot: OVERLAP_SLOTS) {
            packet.materials.push_back(materialHandle(slot));
        }
        add(ROOM_MESH_SLOT, 0, Mat4(1.0f));
        constexpr std::array<std::array<float, 2>, 4> QUARTERS{std::array<float, 2>{-1.0f, 1.0f}, std::array<float, 2>{1.0f, 1.0f}, std::array<float, 2>{-1.0f, -1.0f}, std::array<float, 2>{1.0f, -1.0f}};
        for (std::uint32_t i = 0; i < QUARTERS.size(); i++) {
            const float x = QUARTERS[i][0];
            const float y = QUARTERS[i][1];
            const bool isMirrored = i == 0;
            add(MESH_SLOT, 1, boxWorld(Vec3{0.53f * x, 0.53f * y, -2.3f}, 0.1f));
            add(MESH_SLOT, 2 + i, boxWorld(Vec3{0.54f * x, 0.54f * y, -1.2f}, isMirrored ? -0.1f : 0.1f));
        }
        addSun(packet, view, glm::rotate(Mat4(1.0f), glm::radians(30.0f), Vec3{0.0f, 1.0f, 0.0f}), 2.0f);
        addSkyLight(packet, SKY_IMAGE_SLOT, SKY_IMAGE_ID, 0.5f);
        packet.skyLight.drawAsBackground = true;
    }

private:
    void add(const ResourceSlotId mesh, const std::uint32_t material, const Mat4& world) {
        packet.instanceWorlds.push_back(world);
        packet.instances.push_back(TechEngine::PacketInstance{
            .mesh = ResourceHandle<Mesh>{mesh.index, mesh.generation},
            .firstMaterial = material,
            .materialCount = 1,
        });
    }

    static Mat4 boxWorld(const Vec3& position, const float scaleX) {
        const Mat4 rotated = glm::rotate(glm::translate(Mat4(1.0f), position), 0.5f, glm::normalize(Vec3{1.0f, 1.0f, 0.0f}));
        return glm::scale(rotated, Vec3{scaleX, 0.1f, 0.1f});
    }
};

TEST_CASE("every kind of draw shows its colour over the clear colour: opaque, mirrored, double-sided, cut-out and blended", "[client][render][window][gpu][depth-pre-pass]") {
    TechEngine::AntiAliasing antiAliasing = TechEngine::AntiAliasing::Off;
    SECTION("Off") {
        antiAliasing = TechEngine::AntiAliasing::Off;
    }
    SECTION("MSAA 4x") {
        antiAliasing = TechEngine::AntiAliasing::Msaa4x;
    }

    Image drawn{};
    OverlapScene scene;
    const auto body = [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        scene.upload(copies);
        scene.fill();
        renderer.prepare(scene.view, copies);
        renderer.draw(scene.view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &scene.view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, 0, 0, drawn);
    };
    runForward("Draw kinds test", body, true, antiAliasing);

    const auto countShown = [&](const bool red, const bool green, const bool blue) {
        std::size_t count = 0;
        for (int y = 0; y < IMAGE_SIZE; y++) {
            for (int x = 0; x < IMAGE_SIZE; x++) {
                const std::array<unsigned char, 4> pixel = pixelAt(drawn, x, y);
                if ((pixel[0] > 200) == red && (pixel[1] > 200) == green && (pixel[2] > 200) == blue) {
                    count++;
                }
            }
        }
        return count;
    };
    CHECK(countShown(true, true, true) > 0);
    CHECK(countShown(false, false, true) > 0);
    CHECK(countShown(false, true, false) > 0);
    CHECK(countShown(true, true, false) > 0);
    CHECK(countShown(false, true, true) > 0);
    // The clear colour, and the blended magenta over the white room.
    CHECK(countShown(true, false, false) > 0);
    CHECK(countShown(true, false, true) > 0);
}

TEST_CASE("each pixel shows the nearest of the surfaces that cover it, as when each instance is drawn alone, for opaque, mirrored, double-sided, cut-out and blended draws", "[client][render][window][gpu][depth-pre-pass]") {
    Image together{};
    std::vector<Image> alone;
    OverlapScene scene;
    runForward("Nearest surface test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        scene.upload(copies);
        scene.fill();
        const auto drawDepth = [&](Image& out) {
            renderer.prepare(scene.view, copies);
            renderer.draw(scene.view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &scene.view.camera, .viewMode = TechEngine::ViewMode::Depth});
            device.readTexture(color, 0, 0, out);
        };
        drawDepth(together);

        const std::vector<TechEngine::PacketInstance> instances = scene.packet.instances;
        const std::vector<Mat4> worlds = scene.packet.instanceWorlds;
        alone.resize(instances.size());
        for (std::size_t i = 0; i < instances.size(); i++) {
            scene.packet.instances = {instances[i]};
            scene.packet.instanceWorlds = {worlds[i]};
            scene.packet.sequence = nextPacketSequence();
            drawDepth(alone[i]);
        }
    });

    // The Depth view is grey, darker when nearer, and the clear colour is red.
    const auto isClear = [](const std::array<unsigned char, 4>& pixel) {
        return pixel[0] == 255 && pixel[1] == 0;
    };
    std::size_t overlapped = 0;
    std::size_t wrong = 0;
    for (int y = 0; y < IMAGE_SIZE; y++) {
        for (int x = 0; x < IMAGE_SIZE; x++) {
            std::array<unsigned char, 4> nearest{255, 0, 0, 255};
            std::size_t surfaces = 0;
            for (const Image& image: alone) {
                const std::array<unsigned char, 4> pixel = pixelAt(image, x, y);
                if (isClear(pixel)) {
                    continue;
                }
                if (surfaces == 0 || pixel[0] < nearest[0]) {
                    nearest = pixel;
                }
                surfaces++;
            }
            overlapped += surfaces > 1 ? 1 : 0;
            wrong += pixelAt(together, x, y) == nearest ? 0 : 1;
        }
    }
    CHECK(overlapped > 0);
    CHECK(wrong == 0);
}

// Counts the fragments that pass the depth test, which early_fragment_tests runs before the shader.
static constexpr std::string_view COUNTING_FRAGMENT_SOURCE = "layout(early_fragment_tests) in;\n"
                                                             "layout(std430, binding = 7) buffer LitFragments {\n    uint litFragments;\n};\n"
                                                             "out vec4 outColor;\n"
                                                             "void main() {\n    atomicAdd(litFragments, 1u);\n    outColor = vec4(0.0, 0.0, 1.0, 1.0);\n}\n";
static constexpr std::uint32_t LIT_FRAGMENT_BINDING = 7;

TEST_CASE("the forward pass lights each pixel once, for the nearest opaque surface, although a farther one is drawn first", "[client][render][window][gpu][depth-pre-pass]") {
    std::uint32_t lit = 0;
    std::error_code bufferError;
    const Mesh cube = makeInwardCube(ResourceId{});
    // The lower record sorts first, so the far cube draws before the near one.
    const Material farMaterial = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const Material nearMaterial = makeMaterial(UNLIT_GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    Shader counting = shaders.forward;
    for (TechEngine::ShaderStageSource& stage: counting.stages) {
        if (stage.stage == TechEngine::ShaderStage::Fragment) {
            stage.source = std::string(COUNTING_FRAGMENT_SOURCE);
        }
    }
    runForward("Depth pre-pass count test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, farMaterial);
        const std::vector<ResourceUploadRecord> records{
            uploadOf(UNLIT_GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, UNLIT_GREEN_ID, &nearMaterial, 3),
            shaderUpload(FORWARD_SHADER_SLOT, counting, 4),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT), materialHandle(UNLIT_GREEN_SLOT)}, true);
        packet.instances[0].materialCount = 1;
        TechEngine::PacketInstance nearCube = packet.instances[0];
        nearCube.firstMaterial = 1;
        packet.instances.push_back(nearCube);
        packet.instanceWorlds.push_back(glm::scale(Mat4(1.0f), Vec3{0.3f, 0.3f, 0.3f}));
        renderer.prepare(view, copies);

        const std::uint32_t zero = 0;
        TechEngine::BufferHandle counter;
        bufferError = device.createBuffer({sizeof(zero), TechEngine::BufferUsage::Dynamic, std::as_bytes(std::span{&zero, 1})}, counter);
        if (bufferError) {
            return;
        }
        device.bindStorageBuffer(LIT_FRAGMENT_BINDING, counter, 0, sizeof(zero));
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera});
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        device.readBuffer(counter, 0, std::as_writable_bytes(std::span{&lit, 1}));
        device.destroyBuffer(counter);
    });

    REQUIRE(bufferError == std::error_code{});
    CHECK(lit == static_cast<std::uint32_t>(IMAGE_SIZE) * IMAGE_SIZE);
}

TEST_CASE("a frame of every kind of draw fires no check on the null device in Lit, which has a depth pre-pass, and in Wireframe, which has none, counts each view once and leaks nothing", "[client][render][depth-pre-pass]") {
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    OverlapScene scene;
    TechEngine::NullRenderDevice device;
    TechEngine::GpuCopies copies;
    TechEngine::ViewTargets targets;
    TechEngine::FrameRenderer renderer;
    REQUIRE(copies.initialize(device) == std::error_code{});
    targets.initialize(device);
    REQUIRE(targets.update(std::vector<TechEngine::ViewRequest>{requestOf(VIEW_TOKEN, IMAGE_SIZE, IMAGE_SIZE)}, TechEngine::AntiAliasing::Msaa4x) == std::error_code{});
    const TechEngine::ViewTarget* target = targets.findTarget(VIEW_TOKEN);
    REQUIRE(target != nullptr);

    std::vector<TechEngine::FinishedUpload> finished;
    copies.apply(
        std::vector<ResourceUploadRecord>{
            settingsUpload(shaders, FIRST_SHADER_TOKEN),
            shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, FIRST_SHADER_TOKEN + 1),
            shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, FIRST_SHADER_TOKEN + 2),
            shaderUpload(INSTANCE_WORLDS_SHADER_SLOT, shaders.instanceWorlds, FIRST_SHADER_TOKEN + 3),
        },
        FIRST_FRAME,
        finished);
    scene.upload(copies);
    scene.fill();
    const std::size_t liveBefore = device.getLiveObjectCount();
    std::size_t fired = 0;
    std::uint32_t views = 0;
    {
        const TechEngineTests::AssertHandlerGuard asserts;
        renderer.initialize(device);
        renderer.prepare(scene.view, copies);
        for (const TechEngine::ViewMode mode: {TechEngine::ViewMode::Lit, TechEngine::ViewMode::Wireframe}) {
            renderer.draw(scene.view, copies, TechEngine::ViewDraw{.target = target, .extent = target->extent, .camera = &scene.view.camera, .viewMode = mode});
        }
        views = renderer.getStats().views;
        renderer.shutdown();
        fired = TechEngineTests::g_fired.size();
    }
    const std::size_t liveAfter = device.getLiveObjectCount();
    targets.shutdown();
    copies.shutdown();
    device.shutdown();

    CHECK(fired == 0);
    CHECK(views == 2);
    CHECK(liveAfter == liveBefore);
}

// More than one mask word, spread through the overlap scene's room and past its walls. One light in four is a spot light.
static void addScatteredLights(FramePacket& packet, FrameView& view) {
    constexpr int COUNT = 70;
    const Vec3 step{0.8191725f, 0.6710436f, 0.5497005f};
    for (int i = 0; i < COUNT; i++) {
        const Vec3 position = glm::fract(static_cast<float>(i + 1) * step) * 7.0f - 3.5f;
        const float turn = static_cast<float>(i) * 2.4f;
        const Mat4 world = glm::rotate(glm::translate(Mat4(1.0f), position), turn, glm::normalize(Vec3{1.0f, 0.5f, 0.2f}));
        if (i % 4 == 3) {
            addSpotLight(packet, view, world, 30.0f, i % 8 == 3 ? 25.0f : 70.0f);
        } else {
            addPointLight(packet, view, world, 10.0f, 0.4f + static_cast<float>(i % 5) * 0.4f);
        }
    }
}

// The forward shader with every light's bit set in every mask it reads.
static bool makeUnculledForward(const Shader& forward, Shader& out) {
    static constexpr std::string_view LOOKUP = "getLightMask(word)";
    static constexpr std::string_view EVERY_LIGHT = "(lightCount - word * 32u >= 32u ? 0xFFFFFFFFu : (1u << (lightCount - word * 32u)) - 1u)";
    out = forward;
    for (TechEngine::ShaderStageSource& stage: out.stages) {
        if (stage.stage != TechEngine::ShaderStage::Fragment) {
            continue;
        }
        const std::size_t position = stage.source.find(LOOKUP);
        if (position == std::string::npos) {
            return false;
        }
        stage.source.replace(position, LOOKUP.size(), EVERY_LIGHT);
        return true;
    }
    return false;
}

TEST_CASE("the image with culled lights is the one with every light's bit set, for each of two views in a frame, over opaque, mirrored, cut-out and blended draws", "[client][render][window][gpu][lit][light-tiles]") {
    TechEngine::AntiAliasing antiAliasing = TechEngine::AntiAliasing::Off;
    SECTION("Off") {
        antiAliasing = TechEngine::AntiAliasing::Off;
    }
    SECTION("MSAA 4x") {
        antiAliasing = TechEngine::AntiAliasing::Msaa4x;
    }

    std::array<Image, 2> culled{};
    std::array<Image, 2> unculled{};
    std::array<Image, 2> withoutLights{};
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    Shader unculledForward;
    const bool lookupReplaced = makeUnculledForward(shaders.forward, unculledForward);
    REQUIRE(lookupReplaced);
    OverlapScene scene;
    const auto body = [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        scene.upload(copies);
        scene.fill();
        const auto drawViews = [&](std::array<Image, 2>& out) {
            // Scaled, so a depth along the view is not in metres, and with other clip planes than the first.
            TechEngine::PacketCamera turned = scene.view.camera;
            turned.world = glm::scale(glm::rotate(glm::translate(Mat4(1.0f), Vec3{0.5f, -0.3f, 1.0f}), 0.7f, Vec3{0.0f, 1.0f, 0.0f}), Vec3{2.0f, 2.0f, 2.0f});
            turned.settings.nearPlane = 0.05f;
            turned.settings.farPlane = 6.0f;
            renderer.prepare(scene.view, copies);
            const std::array<const TechEngine::PacketCamera*, 2> cameras{&scene.view.camera, &turned};
            for (std::size_t i = 0; i < cameras.size(); i++) {
                renderer.draw(scene.view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = cameras[i]});
                device.readTexture(color, 0, 0, out[i]);
            }
        };
        drawViews(withoutLights);
        addScatteredLights(scene.packet, scene.view);
        drawViews(culled);
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, unculledForward, 50)}, FIRST_FRAME + 1, finished);
        drawViews(unculled);
    };
    runForward("Light culling image test", body, true, antiAliasing);

    for (std::size_t i = 0; i < culled.size(); i++) {
        CAPTURE(i);
        const bool lightsShow = unculled[i] != withoutLights[i];
        const bool same = culled[i] == unculled[i];
        CHECK(lightsShow);
        CHECK(same);
    }
}

TEST_CASE("each 32-pixel tile's mask holds every light that reaches a pixel of the tile, on a view whose size is no multiple of 32, and leaves out a light far from it", "[client][render][window][gpu][light-tiles]") {
    constexpr int WIDTH = 200;
    constexpr int HEIGHT = 70;
    constexpr std::uint32_t TILE_SIZE = 32;
    constexpr std::uint32_t COLUMNS = 7;
    constexpr std::uint32_t ROWS = 3;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material white = makeMaterial(GREEN_ID, Vec4{1.0f, 1.0f, 1.0f, 1.0f});
    bool targetCreated = false;
    bool hasTiles = false;
    std::vector<std::uint32_t> masks;
    FramePacket packet;
    FrameView view;
    TechEngine::LightList lights;
    std::uint32_t wordCount = 0;
    runForward("Light tile mask test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        uploadMeshAndMaterial(copies, cube, white);
        TechEngine::ViewTargets targets;
        targets.initialize(device);
        const std::error_code targetError = targets.update(std::vector<TechEngine::ViewRequest>{requestOf(SECOND_VIEW_TOKEN, WIDTH, HEIGHT)}, TechEngine::AntiAliasing::Off);
        const TechEngine::ViewTarget* target = targets.findTarget(SECOND_VIEW_TOKEN);
        targetCreated = !targetError && target != nullptr;
        if (targetCreated) {
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            // The last light is alone in the top right corner of the view.
            addScatteredLights(packet, view);
            addSpotLight(packet, view, glm::translate(Mat4(1.0f), Vec3{5.4f, 1.8f, -2.0f}), 10.0f, 5.0f);
            packet.spotLights.back().light.range = 0.1f;
            lights.build(view);
            wordCount = TechEngine::LightBins::getWordCount(lights.getLights().size());

            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = target->extent, .camera = &view.camera});
            hasTiles = renderer.getLightTiles().valid();
            if (hasTiles) {
                masks.resize(static_cast<std::size_t>(COLUMNS) * ROWS * wordCount);
                device.readBuffer(renderer.getLightTiles(), 0, std::as_writable_bytes(std::span{masks}));
            }
        }
        targets.shutdown();
    });

    REQUIRE(targetCreated);
    REQUIRE(hasTiles);
    REQUIRE(wordCount == 3);
    const auto holds = [&](const std::uint32_t column, const std::uint32_t row, const std::size_t light) {
        const std::size_t word = (static_cast<std::size_t>(row) * COLUMNS + column) * wordCount + light / 32;
        return (masks[word] >> (light % 32) & 1u) != 0;
    };

    const Mat4 viewProjection = view.camera.settings.getProjection(static_cast<float>(WIDTH) / static_cast<float>(HEIGHT));
    std::size_t reached = 0;
    std::size_t missing = 0;
    for (std::size_t i = 0; i < lights.getLights().size(); i++) {
        const TechEngine::GpuLight& light = lights.getLights()[i];
        for (int x = -10; x <= 10; x++) {
            for (int y = -10; y <= 10; y++) {
                for (int z = -10; z <= 10; z++) {
                    const Vec3 offset = Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} * 0.0999f;
                    if (glm::dot(offset, offset) > 0.998f) {
                        continue;
                    }
                    const Vec4 clip = viewProjection * Vec4(light.boundsCenter + offset * light.boundsRadius, 1.0f);
                    if (clip.w < view.camera.settings.nearPlane) {
                        continue;
                    }
                    const float pixelX = (clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(WIDTH);
                    const float pixelY = (clip.y / clip.w * 0.5f + 0.5f) * static_cast<float>(HEIGHT);
                    if (pixelX < 0.0f || pixelY < 0.0f || pixelX >= static_cast<float>(WIDTH) || pixelY >= static_cast<float>(HEIGHT)) {
                        continue;
                    }
                    reached++;
                    if (!holds(static_cast<std::uint32_t>(pixelX) / TILE_SIZE, static_cast<std::uint32_t>(pixelY) / TILE_SIZE, i)) {
                        missing++;
                    }
                }
            }
        }
    }
    CHECK(reached > 0);
    CHECK(missing == 0);
    const std::size_t corner = lights.getLights().size() - 1;
    CHECK(holds(COLUMNS - 1, ROWS - 1, corner));
    CHECK_FALSE(holds(0, 0, corner));
    CHECK_FALSE(holds(COLUMNS / 2, ROWS - 1, corner));
    CHECK_FALSE(holds(COLUMNS - 1, 0, corner));
}

TEST_CASE("a light tiles shader that fails to compile keeps the previous program, so the image stays the same and nothing leaks", "[client][render][window][gpu][light-tiles]") {
    Image before{};
    Image after{};
    Image withoutLights{};
    std::size_t liveBefore = 0;
    std::size_t liveAfter = 0;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material white = makeMaterial(GREEN_ID, Vec4{1.0f, 1.0f, 1.0f, 1.0f});
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    Shader broken = shaders.lightTiles;
    broken.stages.front().source = "invalid shader source";
    runForward("Light tiles failure test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, white);
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        const auto drawLit = [&](Image& out) {
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera});
            device.readTexture(color, 0, 0, out);
        };
        drawLit(withoutLights);
        addScatteredLights(packet, view);
        drawLit(before);
        liveBefore = device.getLiveObjectCount();
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(LIGHT_TILES_SHADER_SLOT, broken, 50)}, FIRST_FRAME + 1, finished);
        drawLit(after);
        liveAfter = device.getLiveObjectCount();
    });

    const bool lightsShow = before != withoutLights;
    const bool same = after == before;
    CHECK(lightsShow);
    CHECK(same);
    CHECK(liveAfter == liveBefore);
}

TEST_CASE("frames whose light count grows and falls to none fire no check on the null device, over two views of different sizes, and leak nothing", "[client][render][light-tiles]") {
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    OverlapScene scene;
    TechEngine::NullRenderDevice device;
    TechEngine::GpuCopies copies;
    TechEngine::ViewTargets targets;
    TechEngine::FrameRenderer renderer;
    REQUIRE(copies.initialize(device) == std::error_code{});
    targets.initialize(device);
    REQUIRE(targets.update(std::vector<TechEngine::ViewRequest>{requestOf(VIEW_TOKEN, IMAGE_SIZE, IMAGE_SIZE), requestOf(SECOND_VIEW_TOKEN, 200, 70)}, TechEngine::AntiAliasing::Msaa4x) == std::error_code{});

    std::vector<TechEngine::FinishedUpload> finished;
    copies.apply(
        std::vector<ResourceUploadRecord>{
            settingsUpload(shaders, FIRST_SHADER_TOKEN),
            shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, FIRST_SHADER_TOKEN + 1),
            shaderUpload(FINAL_SHADER_SLOT, shaders.finalPass, FIRST_SHADER_TOKEN + 2),
            shaderUpload(LIGHT_TILES_SHADER_SLOT, shaders.lightTiles, FIRST_SHADER_TOKEN + 3),
            shaderUpload(INSTANCE_WORLDS_SHADER_SLOT, shaders.instanceWorlds, FIRST_SHADER_TOKEN + 4),
        },
        FIRST_FRAME,
        finished);
    scene.upload(copies);
    scene.fill();
    const std::size_t liveBefore = device.getLiveObjectCount();
    std::size_t fired = 0;
    bool hadTiles = false;
    bool hadTilesAfterShutdown = false;
    {
        const TechEngineTests::AssertHandlerGuard asserts;
        renderer.initialize(device);
        const auto drawFrame = [&] {
            renderer.prepare(scene.view, copies);
            for (const std::uint64_t token: {VIEW_TOKEN, SECOND_VIEW_TOKEN}) {
                const TechEngine::ViewTarget* target = targets.findTarget(token);
                for (const TechEngine::ViewMode mode: {TechEngine::ViewMode::Lit, TechEngine::ViewMode::Wireframe}) {
                    renderer.draw(scene.view, copies, TechEngine::ViewDraw{.target = target, .extent = target->extent, .camera = &scene.view.camera, .viewMode = mode});
                }
            }
        };
        drawFrame();
        addPointLight(scene.packet, scene.view, Mat4(1.0f), 10.0f, 2.0f);
        drawFrame();
        addScatteredLights(scene.packet, scene.view);
        drawFrame();
        hadTiles = renderer.getLightTiles().valid();
        scene.packet.pointLights.clear();
        scene.packet.spotLights.clear();
        scene.view.pointLightWorlds.clear();
        scene.view.spotLightWorlds.clear();
        drawFrame();
        renderer.shutdown();
        hadTilesAfterShutdown = renderer.getLightTiles().valid();
        fired = TechEngineTests::g_fired.size();
    }
    const std::size_t liveAfter = device.getLiveObjectCount();
    targets.shutdown();
    copies.shutdown();
    device.shutdown();

    CHECK(fired == 0);
    CHECK(hadTiles);
    CHECK_FALSE(hadTilesAfterShutdown);
    CHECK(liveAfter == liveBefore);
}

static constexpr LinearColor LIGHT_VIEW_BASE_COLOR{0.2f, 0.4f, 0.6f};
static constexpr float LIGHT_VIEW_WALL_DEPTH = 3.0f;

// A light view's colour for a light count over LIGHT_VIEW_BASE_COLOR, as the values its bytes hold.
static LinearColor lightViewColor(const std::uint32_t count) {
    constexpr std::size_t LAST_STOP = TechEngine::LIGHT_COUNT_RAMP.size() - 1;
    const float heat = std::min(std::log2(1.0f + static_cast<float>(count)) / std::log2(1.0f + TechEngine::LIGHT_COUNT_RAMP_MAX), 1.0f);
    const float position = heat * static_cast<float>(LAST_STOP);
    const std::size_t stop = std::min(static_cast<std::size_t>(position), LAST_STOP - 1);
    const float blend = position - static_cast<float>(stop);
    LinearColor color{};
    for (std::size_t i = 0; i < color.size(); i++) {
        const float ramp = TechEngine::LIGHT_COUNT_RAMP[stop][i] * (1.0f - blend) + TechEngine::LIGHT_COUNT_RAMP[stop + 1][i] * blend;
        color[i] = 0.5f * static_cast<float>(srgbByte(LIGHT_VIEW_BASE_COLOR[i])) / 255.0f + 0.5f * ramp;
    }
    return color;
}

static void addPointLights(FramePacket& packet, FrameView& view, const std::uint32_t count, const Vec3& position, const float range) {
    for (std::uint32_t i = 0; i < count; i++) {
        addPointLight(packet, view, glm::translate(Mat4(1.0f), position), 10.0f, range);
    }
}

static constexpr std::uint32_t BIN_ONLY_LIGHTS = 30;
static constexpr std::uint32_t TILE_ONLY_LIGHTS = 4;
static constexpr std::uint32_t SHARED_LIGHTS = 3;

// The view is 2 tiles a side. The first group is at the wall's depth in the bottom left tile, the second in the top right tile in
// front of the wall, and the third at the wall's depth in the top right tile. The other two tiles hold none, and the tile's
// lights and the bin's both cross from a mask's first word into its second.
static void addCountedLights(FramePacket& packet, FrameView& view) {
    addPointLights(packet, view, BIN_ONLY_LIGHTS, Vec3{-1.5f, -1.5f, -LIGHT_VIEW_WALL_DEPTH}, 0.2f);
    addPointLights(packet, view, TILE_ONLY_LIGHTS, Vec3{0.5f, 0.5f, -1.0f}, 0.1f);
    addPointLights(packet, view, SHARED_LIGHTS, Vec3{1.5f, 1.5f, -LIGHT_VIEW_WALL_DEPTH}, 0.2f);
}

// Calls body with drawWall(material, wallDepth, addLights, mode, out), which draws a wall that fills the view and faces the camera.
// GREEN_SLOT holds a lit material and UNLIT_GREEN_SLOT an unlit one, both of LIGHT_VIEW_BASE_COLOR.
template<typename Body>
static void runLightViews(const char* title, Body&& body) {
    const Mesh cube = makeInwardCube(ResourceId{});
    const Vec4 baseColor{LIGHT_VIEW_BASE_COLOR[0], LIGHT_VIEW_BASE_COLOR[1], LIGHT_VIEW_BASE_COLOR[2], 1.0f};
    const Material lit = makeMaterial(GREEN_ID, baseColor);
    Material unlit = makeMaterial(UNLIT_GREEN_ID, baseColor);
    unlit.shadingModel = TechEngine::MaterialShadingModel::Unlit;
    runForward(title, [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::ViewTarget& target) {
        uploadMeshAndMaterial(copies, cube, lit);
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(std::vector<ResourceUploadRecord>{uploadOf(UNLIT_GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, UNLIT_GREEN_ID, &unlit, 3)}, FIRST_FRAME, finished);
        const auto drawWall = [&](const ResourceSlotId material, const float wallDepth, const auto& addLights, const TechEngine::ViewMode mode, Image& out) {
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, glm::scale(Mat4(1.0f), Vec3(wallDepth / 3.0f)), {materialHandle(material)}, true);
            addLights(packet, view);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, TechEngine::ViewDraw{.target = &target, .extent = TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, .camera = &view.camera, .viewMode = mode});
            device.readTexture(color, 0, 0, out);
        };
        body(drawWall);
    });
}

TEST_CASE("Tile lights colours a pixel by its tile's lights and draws the tiles' edges, and Shaded lights by the lights in both its masks with no edges, which are 0 on an unlit material", "[client][render][window][gpu][viewmodes][light-views]") {
    Image tile{};
    Image shaded{};
    Image unlitTile{};
    Image unlitShaded{};
    Image tileWithoutLights{};
    Image shadedWithoutLights{};
    runLightViews("Light view count test", [&](const auto& drawWall) {
        const auto addNone = [](FramePacket&, FrameView&) {
        };
        drawWall(GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addNone, TechEngine::ViewMode::TileLights, tileWithoutLights);
        drawWall(GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addNone, TechEngine::ViewMode::ShadedLights, shadedWithoutLights);
        drawWall(GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addCountedLights, TechEngine::ViewMode::TileLights, tile);
        drawWall(GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addCountedLights, TechEngine::ViewMode::ShadedLights, shaded);
        drawWall(UNLIT_GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addCountedLights, TechEngine::ViewMode::TileLights, unlitTile);
        drawWall(UNLIT_GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addCountedLights, TechEngine::ViewMode::ShadedLights, unlitShaded);
    });

    constexpr int TILE_SIZE = 32;
    constexpr int LOW = TILE_SIZE / 2;
    constexpr int HIGH = TILE_SIZE + TILE_SIZE / 2;
    const LinearColor none = lightViewColor(0);
    const LinearColor tileColor = lightViewColor(TILE_ONLY_LIGHTS + SHARED_LIGHTS);

    CHECK(showsDataAt(tile, HIGH, HIGH, tileColor));
    CHECK(showsDataAt(tile, LOW, LOW, lightViewColor(BIN_ONLY_LIGHTS)));
    CHECK(showsDataAt(tile, LOW, HIGH, none));
    CHECK(showsDataAt(tile, HIGH, LOW, none));
    CHECK(showsDataAt(tileWithoutLights, HIGH, HIGH, none));
    CHECK(showsDataAt(unlitTile, HIGH, HIGH, tileColor));

    std::size_t edgePixels = 0;
    for (int x = TILE_SIZE - 2; x < TILE_SIZE + 2; x++) {
        if (!showsDataAt(tile, x, HIGH, none) && !showsDataAt(tile, x, HIGH, tileColor)) {
            edgePixels++;
        }
    }
    CHECK(edgePixels > 0);

    std::size_t wrongShaded = 0;
    std::size_t wrongUnlit = 0;
    std::size_t wrongWithoutLights = 0;
    for (int y = 0; y < IMAGE_SIZE; y++) {
        for (int x = 0; x < IMAGE_SIZE; x++) {
            std::uint32_t expected = 0;
            if (x < TILE_SIZE && y < TILE_SIZE) {
                expected = BIN_ONLY_LIGHTS;
            } else if (x >= TILE_SIZE && y >= TILE_SIZE) {
                expected = SHARED_LIGHTS;
            }
            wrongShaded += showsDataAt(shaded, x, y, lightViewColor(expected)) ? 0 : 1;
            wrongUnlit += showsDataAt(unlitShaded, x, y, none) ? 0 : 1;
            wrongWithoutLights += showsDataAt(shadedWithoutLights, x, y, none) ? 0 : 1;
        }
    }
    CHECK(wrongShaded == 0);
    CHECK(wrongUnlit == 0);
    CHECK(wrongWithoutLights == 0);
}

TEST_CASE("Depth bin lights colours the whole of a wall by the lights in its depth bin, whichever tile they are in, and draws every second bin darker, with lights and with none", "[client][render][window][gpu][viewmodes][light-views]") {
    // Three neighbouring bins, each seen at its middle. They all hold the lights at the wall's depth, which reach 0.2 m to either side.
    constexpr std::uint32_t FIRST_BIN = 189;
    std::array<Image, 3> withLights{};
    std::array<Image, 3> withoutLights{};
    runLightViews("Depth bin view test", [&](const auto& drawWall) {
        const auto addNone = [](FramePacket&, FrameView&) {
        };
        for (std::size_t i = 0; i < withLights.size(); i++) {
            // fillFrame's clip planes are at 0.1 m and 10 m.
            const float middle = (static_cast<float>(FIRST_BIN + i) + 0.5f) / static_cast<float>(TechEngine::LightBins::BIN_COUNT);
            const float wallDepth = 0.1f * std::pow(100.0f, middle);
            drawWall(GREEN_SLOT, wallDepth, addNone, TechEngine::ViewMode::DepthBinLights, withoutLights[i]);
            drawWall(GREEN_SLOT, wallDepth, addCountedLights, TechEngine::ViewMode::DepthBinLights, withLights[i]);
        }
    });

    const auto checkStripes = [](const std::array<Image, 3>& images, const std::uint32_t count) {
        CAPTURE(count);
        const LinearColor plain = lightViewColor(count);
        const bool isFirstPlain = showsData(images[0], plain);
        const bool isSecondPlain = showsData(images[1], plain);
        REQUIRE(isFirstPlain != isSecondPlain);
        const bool repeats = images[2] == images[0];
        CHECK(repeats);

        const std::array<unsigned char, 4> plainPixel = pixelAt(isFirstPlain ? images[0] : images[1], IMAGE_SIZE / 2, IMAGE_SIZE / 2);
        const std::array<unsigned char, 4> darkPixel = pixelAt(isFirstPlain ? images[1] : images[0], IMAGE_SIZE / 2, IMAGE_SIZE / 2);
        for (std::size_t channel = 0; channel < 3; channel++) {
            CAPTURE(channel);
            CHECK(darkPixel[channel] < plainPixel[channel]);
        }

        for (const Image& image: images) {
            const std::array<unsigned char, 4> centre = pixelAt(image, IMAGE_SIZE / 2, IMAGE_SIZE / 2);
            CHECK(countPixels(image, centre[0], centre[1], centre[2]) == static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE);
        }
    };
    checkStripes(withLights, BIN_ONLY_LIGHTS + SHARED_LIGHTS);
    checkStripes(withoutLights, 0);
}

TEST_CASE("a light view's colour follows the ramp from one light to 512, across the ends of a mask's words, and stays at its last colour above 512", "[client][render][window][gpu][viewmodes][light-views]") {
    constexpr std::array<std::uint32_t, 8> COUNTS{1, 2, 31, 32, 33, 64, 512, 600};
    std::array<Image, COUNTS.size()> images{};
    runLightViews("Light count ramp test", [&](const auto& drawWall) {
        for (std::size_t i = 0; i < COUNTS.size(); i++) {
            const auto addShared = [&](FramePacket& packet, FrameView& view) {
                addPointLights(packet, view, COUNTS[i], Vec3{1.5f, 1.5f, -LIGHT_VIEW_WALL_DEPTH}, 0.2f);
            };
            drawWall(GREEN_SLOT, LIGHT_VIEW_WALL_DEPTH, addShared, TechEngine::ViewMode::ShadedLights, images[i]);
        }
    });

    for (std::size_t i = 0; i < COUNTS.size(); i++) {
        CAPTURE(COUNTS[i]);
        CHECK(showsDataAt(images[i], 48, 48, lightViewColor(COUNTS[i])));
        CHECK(showsDataAt(images[i], 16, 48, lightViewColor(0)));
    }
}

// A renderer on the null device, with the shaders the forward pass needs, a mesh of 12 triangles and a green material.
struct HeadlessRenderer {
    TechEngine::NullRenderDevice device;
    TechEngine::GpuCopies copies;
    TechEngine::FrameRenderer renderer;
    RendererShaders shaders;
    Mesh cube = makeInwardCube(ResourceId{});
    Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});

    HeadlessRenderer() {
        const bool shadersRead = readRendererShaders(shaders);
        REQUIRE(shadersRead);
        REQUIRE(copies.initialize(device) == std::error_code{});
        renderer.initialize(device);
        apply({
            settingsUpload(shaders, FIRST_SHADER_TOKEN),
            shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, FIRST_SHADER_TOKEN + 1),
            shaderUpload(INSTANCE_WORLDS_SHADER_SLOT, shaders.instanceWorlds, FIRST_SHADER_TOKEN + 2),
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        });
    }

    ~HeadlessRenderer() {
        renderer.shutdown();
        copies.shutdown();
        device.shutdown();
    }

    HeadlessRenderer(const HeadlessRenderer&) = delete;

    HeadlessRenderer& operator=(const HeadlessRenderer&) = delete;

    void apply(const std::vector<ResourceUploadRecord>& records) {
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);
    }

    TechEngine::RenderStats prepare(const FrameView& view) {
        renderer.prepare(view, copies);
        return renderer.getStats();
    }
};

TEST_CASE("draws are grouped again only for a packet with a new sequence or after a mesh or a material upload", "[client][render][instance-worlds]") {
    HeadlessRenderer headless;
    FramePacket packet;
    FrameView view;
    // UNLIT_GREEN_SLOT has no copy yet, so it draws record 0, as a null slot does.
    fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT), materialHandle(UNLIT_GREEN_SLOT), ResourceHandle<Material>{}}, true);
    packet.instances[0].materialCount = 1;
    const TechEngine::PacketInstance greenCube = packet.instances[0];
    packet.instances = {greenCube, greenCube, greenCube};
    packet.instanceWorlds.resize(3, Mat4(1.0f));
    REQUIRE(headless.prepare(view).drawCommands == 1);

    packet.instances[1].firstMaterial = 1;
    packet.instances[2].firstMaterial = 2;
    const TechEngine::RenderStats sameSequence = headless.prepare(view);
    CHECK(sameSequence.drawCommands == 1);
    CHECK(sameSequence.instances == 3);

    packet.sequence = nextPacketSequence();
    CHECK(headless.prepare(view).drawCommands == 2);

    const Material second = makeMaterial(UNLIT_GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    headless.apply({uploadOf(UNLIT_GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, UNLIT_GREEN_ID, &second, 3)});
    const TechEngine::RenderStats afterMaterial = headless.prepare(view);
    CHECK(afterMaterial.drawCommands == 3);
    CHECK(afterMaterial.triangles == 3 * (headless.cube.indices.size() / 3));

    Mesh oneFace;
    oneFace.id = MESH_ID;
    addInwardFace(oneFace, Vec3{0.0f, 0.0f, -1.0f}, Vec3{0.0f, 1.0f, 0.0f});
    oneFace.slots.push_back(MeshSlot{"face", 0, static_cast<std::uint32_t>(oneFace.indices.size()), ResourceId{}});
    headless.apply({uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &oneFace, 4)});
    CHECK(headless.prepare(view).triangles == 3 * (oneFace.indices.size() / 3));
}

TEST_CASE("a packet whose buffers are refused is not drawn that frame, and the next frame groups and draws it", "[client][render][instance-worlds]") {
    HeadlessRenderer headless;
    FramePacket packet;
    FrameView view;
    fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);

    headless.device.failNextBuffer(TechEngine::ClientError::GpuAllocationFailed);
    CHECK(headless.prepare(view).drawCommands == 0);

    CHECK(headless.prepare(view).drawCommands == 1);
}

TEST_CASE("packets whose instance count grows, shrinks and falls to none fire no check on the null device and leak nothing", "[client][render][instance-worlds]") {
    std::size_t fired = 0;
    std::size_t liveBefore = 0;
    std::size_t liveAfter = 0;
    {
        HeadlessRenderer headless;
        liveBefore = headless.device.getLiveObjectCount();
        const TechEngineTests::AssertHandlerGuard asserts;
        // Two packets take turns, as in the history, so each frame blends from the one before it.
        std::array<FramePacket, 2> packets;
        std::vector<std::uint32_t> matches;
        std::size_t frame = 0;
        for (const std::size_t count: {std::size_t{1}, std::size_t{65}, std::size_t{200}, std::size_t{3}, std::size_t{0}, std::size_t{70}}) {
            FramePacket& current = packets[frame % 2];
            const FramePacket& previous = packets[(frame + 1) % 2];
            FrameView view;
            fillFrame(current, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            const TechEngine::PacketInstance instance = current.instances[0];
            current.instances.assign(count, instance);
            current.instanceWorlds.assign(count, Mat4(1.0f));
            matches.clear();
            for (std::size_t i = 0; i < count; i++) {
                matches.push_back(frame > 0 && i < previous.instances.size() ? static_cast<std::uint32_t>(i) : TechEngine::NO_PREVIOUS_INSTANCE);
            }
            view.previousPacket = frame > 0 ? &previous : nullptr;
            view.previousInstances = matches;
            view.blend = 0.5f;
            CHECK(headless.prepare(view).instances == count);
            CHECK(headless.prepare(view).instances == count);
            frame++;
        }
        headless.renderer.shutdown();
        liveAfter = headless.device.getLiveObjectCount();
        fired = TechEngineTests::g_fired.size();
    }
    CHECK(fired == 0);
    CHECK(liveAfter == liveBefore);
}

static constexpr float WORLD_TOLERANCE = 1e-4f;

static bool isClose(const Mat4& a, const Mat4& b) {
    for (int column = 0; column < 4; column++) {
        for (int row = 0; row < 4; row++) {
            const float difference = std::abs(a[column][row] - b[column][row]);
            // Written this way round so that NaN is not close to anything.
            if (!(difference < WORLD_TOLERANCE)) {
                return false;
            }
        }
    }
    return true;
}

TEST_CASE("the instance worlds pass gives back each packet's world at its end of the blend, turns between them the short way round without losing scale, shear or a mirror, and leaves an unmatched instance at its current world", "[client][render][window][gpu][instance-worlds]") {
    const auto yaw = [](const float degrees) {
        return glm::angleAxis(glm::radians(degrees), Vec3{0.0f, 1.0f, 0.0f});
    };
    const Vec3 scale{2.0f, 1.0f, 0.5f};
    // A child tilted under a stretched entity, which is itself under a turning one.
    const TechEngine::Quat tilt = glm::angleAxis(glm::radians(30.0f), Vec3{0.0f, 0.0f, 1.0f});
    const Mat4 sheared = glm::scale(Mat4(1.0f), Vec3{3.0f, 1.0f, 1.0f}) * glm::mat4_cast(tilt);
    const auto scaledAt = [&](const TechEngine::Quat& rotation, const float x) {
        return glm::translate(Mat4(1.0f), Vec3{x, 0.0f, 0.0f}) * glm::mat4_cast(rotation) * glm::scale(Mat4(1.0f), scale);
    };

    constexpr std::size_t HALF_TURN = 0;
    constexpr std::size_t SHEARED = 1;
    constexpr std::size_t SHORT_WAY = 2;
    constexpr std::size_t MIRRORED = 3;
    constexpr std::size_t UNMATCHED = 4;
    const Mat4 mirror = glm::scale(Mat4(1.0f), Vec3{1.0f, -2.0f, 1.0f});
    const std::vector<Mat4> previousWorlds{
        glm::mat4_cast(yaw(170.0f)),
        sheared,
        scaledAt(yaw(0.0f), 0.0f),
        mirror,
    };
    const std::vector<Mat4> currentWorlds{
        scaledAt(yaw(180.0f), 4.0f),
        glm::mat4_cast(yaw(60.0f)) * sheared,
        glm::mat4_cast(yaw(190.0f)),
        glm::mat4_cast(yaw(60.0f)) * mirror,
        scaledAt(yaw(45.0f), 9.0f),
    };
    const std::vector<std::uint32_t> matches{2, 1, 0, 3, TechEngine::NO_PREVIOUS_INSTANCE};

    std::array<std::vector<Mat4>, 3> worlds;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Instance worlds test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        uploadMeshAndMaterial(copies, cube, green);
        FramePacket previous;
        FramePacket current;
        FrameView view;
        fillFrame(previous, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        fillFrame(current, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        const TechEngine::PacketInstance instance = current.instances[0];
        previous.instances.assign(previousWorlds.size(), instance);
        previous.instanceWorlds = previousWorlds;
        current.instances.assign(currentWorlds.size(), instance);
        current.instanceWorlds = currentWorlds;
        view.previousPacket = &previous;
        view.previousInstances = matches;
        for (std::size_t i = 0; i < worlds.size(); i++) {
            view.blend = static_cast<float>(i) * 0.5f;
            renderer.prepare(view, copies);
            if (renderer.getInstanceWorlds().valid()) {
                worlds[i].resize(currentWorlds.size());
                device.readBuffer(renderer.getInstanceWorlds(), 0, std::as_writable_bytes(std::span{worlds[i]}));
            }
        }
    });

    for (const std::vector<Mat4>& read: worlds) {
        REQUIRE(read.size() == currentWorlds.size());
    }
    for (std::size_t i = 0; i < currentWorlds.size(); i++) {
        CAPTURE(i);
        const Mat4& start = matches[i] == TechEngine::NO_PREVIOUS_INSTANCE ? currentWorlds[i] : previousWorlds[matches[i]];
        CHECK(isClose(worlds[0][i], start));
        CHECK(isClose(worlds[2][i], currentWorlds[i]));
    }

    // A half turn may go either way round, so only its shape and its position are known.
    const Mat4& halfTurn = worlds[1][HALF_TURN];
    for (int column = 0; column < 3; column++) {
        CHECK(glm::length(Vec3(halfTurn[column])) == Catch::Approx(scale[column]).margin(WORLD_TOLERANCE));
    }
    CHECK(glm::determinant(TechEngine::Mat3(halfTurn)) == Catch::Approx(1.0f).margin(WORLD_TOLERANCE));
    CHECK(halfTurn[3].x == Catch::Approx(2.0f).margin(WORLD_TOLERANCE));
    CHECK(halfTurn[3].w == Catch::Approx(1.0f));

    CHECK(isClose(worlds[1][SHEARED], glm::mat4_cast(yaw(30.0f)) * sheared));
    CHECK(isClose(worlds[1][SHORT_WAY], glm::mat4_cast(yaw(180.0f))));
    CHECK(isClose(worlds[1][MIRRORED], glm::mat4_cast(yaw(30.0f)) * mirror));
    CHECK(isClose(worlds[1][UNMATCHED], currentWorlds[UNMATCHED]));
}

TEST_CASE("each frame blends from the packet before its own, after a new tick, an edit at the same tick, a packet no frame prepared and a new timeline", "[client][render][window][gpu][instance-worlds]") {
    struct Step {
        std::uint64_t tick = 0;
        std::uint64_t timeline = 1;
        float x = 0.0f;
        // The entity goes behind this many others that only this packet holds, so its index changes.
        std::uint32_t others = 0;
        bool isPrepared = true;
        float expected = 0.0f;
    };
    const std::vector<Step> steps{
        {.tick = 1, .x = 0.0f, .expected = 0.0f},
        {.tick = 2, .x = 10.0f, .expected = 5.0f},
        {.tick = 3, .x = 30.0f, .others = 2, .expected = 20.0f},
        {.tick = 3, .x = 50.0f, .others = 1, .expected = 30.0f},
        {.tick = 4, .x = 70.0f, .others = 3, .isPrepared = false},
        {.tick = 5, .x = 90.0f, .expected = 80.0f},
        {.tick = 6, .timeline = 2, .x = -5.0f, .expected = -5.0f},
        {.tick = 7, .timeline = 2, .x = 5.0f, .others = 70, .expected = 0.0f},
    };
    std::vector<float> drawn(steps.size());
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    runForward("Packet order test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::ViewTarget&) {
        uploadMeshAndMaterial(copies, cube, green);
        TechEngine::FramePacketPool pool;
        TechEngine::PacketHistory history{pool};
        FrameView view;
        std::uint32_t nextOther = 100;
        for (std::size_t i = 0; i < steps.size(); i++) {
            const Step& step = steps[i];
            std::unique_ptr<FramePacket> packet = pool.acquire();
            if (packet == nullptr) {
                return;
            }
            FrameView unused;
            fillFrame(*packet, unused, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            packet->tick = step.tick;
            packet->timeline = step.timeline;
            packet->tickTime = TechEngine::Clock::TimePoint{std::chrono::milliseconds{100 * step.tick}};
            packet->fixedDeltaTime = 0.1;
            TechEngine::PacketInstance instance = packet->instances[0];
            packet->instances.clear();
            packet->instanceWorlds.assign(step.others, Mat4(1.0f));
            for (std::uint32_t other = 0; other < step.others; other++) {
                instance.entity = TechEngine::Entity{nextOther, 0};
                packet->instances.push_back(instance);
                nextOther++;
            }
            instance.entity = TechEngine::Entity{1, 0};
            packet->instances.push_back(instance);
            packet->instanceWorlds.push_back(glm::translate(Mat4(1.0f), Vec3{step.x, 0.0f, 0.0f}));
            history.acquire(std::move(packet));
            if (!step.isPrepared) {
                continue;
            }
            // Halfway between the two packets, one fixed step behind the current one.
            history.prepareFrame(TechEngine::Clock::TimePoint{std::chrono::milliseconds{100 * step.tick + 50}}, {}, view);
            renderer.prepare(view, copies);
            if (renderer.getInstanceWorlds().valid()) {
                Mat4 world = Mat4(0.0f);
                device.readBuffer(renderer.getInstanceWorlds(), step.others * sizeof(Mat4), std::as_writable_bytes(std::span{&world, 1}));
                drawn[i] = world[3].x;
            }
        }
    });

    for (std::size_t i = 0; i < steps.size(); i++) {
        if (steps[i].isPrepared) {
            CAPTURE(i);
            CHECK(drawn[i] == Catch::Approx(steps[i].expected).margin(1e-3));
        }
    }
}
