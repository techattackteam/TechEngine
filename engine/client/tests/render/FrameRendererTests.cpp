#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/TimingMetrics.hpp>
#include <TechEngine/core/light/PointLight.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <render/FrameRenderer.hpp>
#include <render/FrameView.hpp>
#include <render/GpuCopies.hpp>
#include <render/device/GlRenderDevice.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <ios>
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
    } else if (g_shaderFailure == FrameShaderFailure::Link) {
        replacement = type == GL_VERTEX_SHADER ? "#version 460 core\nout vec3 mismatch; void main() { mismatch = vec3(1.0); gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }" : "#version 450 core\nin vec4 mismatch; out vec4 color; void main() { color = mismatch; }";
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

static constexpr ResourceSlotId SETTINGS_SLOT{20, 0};
static constexpr ResourceSlotId FORWARD_SHADER_SLOT{21, 0};
static constexpr ResourceSlotId SHAPE_SHADER_SLOT{22, 0};
static constexpr ResourceSlotId GRID_SHADER_SLOT{23, 0};
static constexpr ResourceId SETTINGS_ID{0x6101};

static constexpr const char* FORWARD_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/Forward.teshader";
static constexpr const char* SHAPE_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/Shape.teshader";
static constexpr const char* GRID_SHADER_PATH = TE_ENGINE_ASSETS_ROOT "/client/shaders/Grid.teshader";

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
    RendererSettings settings;
};

static bool readRendererShaders(RendererShaders& out) {
    const bool forwardRead = readEngineShader(FORWARD_SHADER_PATH, out.forward);
    const bool shapeRead = readEngineShader(SHAPE_SHADER_PATH, out.shape);
    const bool gridRead = readEngineShader(GRID_SHADER_PATH, out.grid);
    out.settings.id = SETTINGS_ID;
    out.settings.forwardShader = TechEngine::AssetRef<Shader>{out.forward.id, {}};
    out.settings.shapeShader = TechEngine::AssetRef<Shader>{out.shape.id, {}};
    out.settings.gridShader = TechEngine::AssetRef<Shader>{out.grid.id, {}};
    return forwardRead && shapeRead && gridRead;
}

static ResourceUploadRecord settingsUpload(const RendererShaders& shaders, const std::uint64_t token) {
    return uploadOf(SETTINGS_SLOT, TechEngine::RENDERER_SETTINGS_TYPE_TAG, SETTINGS_ID, &shaders.settings, token, {FORWARD_SHADER_SLOT, SHAPE_SHADER_SLOT, GRID_SHADER_SLOT});
}

static ResourceUploadRecord shaderUpload(const ResourceSlotId slot, const Shader& shader, const std::uint64_t token) {
    return uploadOf(slot, TechEngine::SHADER_TYPE_TAG, shader.id, &shader, token);
}

static ResourceHandle<Material> materialHandle(const ResourceSlotId slot) {
    return ResourceHandle<Material>{slot.index, slot.generation};
}

// The view points into packet, so both stay where the caller declared them.
static void fillFrame(FramePacket& packet, FrameView& view, const Mat4& world, const std::vector<ResourceHandle<Material>>& materials, const bool hasCamera) {
    packet.instances.clear();
    packet.materials = materials;
    packet.instances.push_back(TechEngine::PacketInstance{
        .world = world,
        .mesh = ResourceHandle<Mesh>{MESH_SLOT.index, MESH_SLOT.generation},
        .firstMaterial = 0,
        .materialCount = static_cast<std::uint32_t>(materials.size()),
    });
    view = FrameView{};
    view.packet = &packet;
    view.clearColor = RED_CLEAR;
    view.instanceWorlds = {world};
    view.hasCamera = hasCamera;
    view.camera.settings.verticalFieldOfView = 90.0f;
    view.camera.settings.nearPlane = 0.1f;
    view.camera.settings.farPlane = 10.0f;
}

static void drawOnce(TechEngine::FrameRenderer& renderer, const FrameView& view, const TechEngine::GpuCopies& copies, const TechEngine::RenderTargetHandle target, const TechEngine::RenderExtent& extent) {
    renderer.prepare(view, copies);
    const TechEngine::PacketCamera* camera = view.hasCamera ? &view.camera : nullptr;
    renderer.draw(view, copies, TechEngine::ViewDraw{target, extent, camera});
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

struct ForwardRun {
    bool loaded = false;
    std::error_code copiesError;
    bool shadersRead = false;
    bool initialized = false;
    unsigned int error = GL_NO_ERROR;
};

static constexpr std::uint64_t FIRST_SHADER_TOKEN = 101;

template<typename Body>
static ForwardRun runForward(const char* title, Body&& body, const bool uploadShaders = true) {
    TechEngine::Window window;
    ForwardRun run;
    RendererShaders shaders;
    run.shadersRead = !uploadShaders || readRendererShaders(shaders);
    INFO("The engine's shaders are read from " << FORWARD_SHADER_PATH << ", " << SHAPE_SHADER_PATH << " and " << GRID_SHADER_PATH);
    REQUIRE(run.shadersRead);
    REQUIRE(window.open(320, 240, title) == std::error_code{});
    run.loaded = runOnContext(window, [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::GpuCopies copies;
        TechEngine::FrameRenderer renderer;
        TechEngine::TextureHandle color;
        TechEngine::TextureHandle depth;
        TechEngine::RenderTargetHandle target;
        run.copiesError = copies.initialize(device);
        const std::error_code colorError = device.createTexture({IMAGE_SIZE, IMAGE_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, color);
        const std::error_code depthError = device.createTexture({IMAGE_SIZE, IMAGE_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, depth);
        const bool texturesCreated = !colorError && !depthError;
        const bool targetCreated = texturesCreated && !device.createRenderTarget({color, depth}, target);
        run.initialized = !run.copiesError && targetCreated && run.shadersRead;
        if (run.initialized) {
            renderer.initialize(device);
            if (uploadShaders) {
                const std::vector<ResourceUploadRecord> records{
                    settingsUpload(shaders, FIRST_SHADER_TOKEN),
                    shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, FIRST_SHADER_TOKEN + 1),
                    shaderUpload(SHAPE_SHADER_SLOT, shaders.shape, FIRST_SHADER_TOKEN + 2),
                    shaderUpload(GRID_SHADER_SLOT, shaders.grid, FIRST_SHADER_TOKEN + 3),
                };
                std::vector<TechEngine::FinishedUpload> finished;
                copies.apply(records, FIRST_FRAME, finished);
            }
            body(device, copies, renderer, color, target);
        }
        renderer.shutdown();
        copies.shutdown();
        device.shutdown();
        run.error = glGetError();
    });
    return run;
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

    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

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
    const ForwardRun run = runForward(
        "Shader failure test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
            const std::vector<ResourceUploadRecord> records{
                uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
                uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
                settingsUpload(shaders, 3),
                shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 4),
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
            device.readTexture(color, failed);
            liveAfterFailure = device.getLiveObjectCount();

            copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, shaders.forward, 5)}, FIRST_FRAME + 1, finished);
            drawOnce(renderer, view, copies, target, full);
            device.readTexture(color, rebuilt);

            renderer.shutdown();
            liveAfterShutdown = device.getLiveObjectCount();
        },
        false);

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(failed, 255, 0, 0) == total);
    CHECK(liveAfterFailure == liveBeforeBuild);
    CHECK(countPixels(rebuilt, 0, 255, 0) == total);
    CHECK(liveAfterShutdown == liveBeforeBuild);
}

TEST_CASE("the forward pass only clears until the renderer settings and their shader have both arrived, in either order", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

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
    const ForwardRun run = runForward(
        "Shader arrival test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
            const std::vector<ResourceUploadRecord> records{
                uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
                uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
            };
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(records, FIRST_FRAME, finished);

            const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
            FramePacket packet;
            FrameView view;
            fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
            drawOnce(renderer, view, copies, target, full);
            device.readTexture(color, beforeAny);

            for (std::size_t i = 0; i < arrivals.size(); i++) {
                copies.apply(arrivals[i], FIRST_FRAME + 1 + i, finished);
                drawOnce(renderer, view, copies, target, full);
                device.readTexture(color, afterEach[i]);
            }
        },
        false);

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(beforeAny, 255, 0, 0) == total);
    for (std::size_t i = 0; i + 1 < afterEach.size(); i++) {
        CHECK(countPixels(afterEach[i], 255, 0, 0) == total);
    }
    CHECK(countPixels(afterEach.back(), 0, 255, 0) == total);
}

TEST_CASE("a new upload of a forward shader rebuilds the programs from its source and frees the ones it replaces", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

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
    const ForwardRun run = runForward("Shader rebuild test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, before);
        liveBefore = device.getLiveObjectCount();

        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, blue, 3)}, FIRST_FRAME + 1, finished);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, after);
        liveAfter = device.getLiveObjectCount();
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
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

    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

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
    const ForwardRun run = runForward("Shader reload failure test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, before);
        liveBefore = device.getLiveObjectCount();

        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, blue, 3)}, FIRST_FRAME + 1, finished);
        {
            const FrameShaderFailureScope failureScope{failure};
            drawOnce(renderer, view, copies, target, full);
        }
        device.readTexture(color, kept);
        liveAfterFailure = device.getLiveObjectCount();

        copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(FORWARD_SHADER_SLOT, blue, 4)}, FIRST_FRAME + 2, finished);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, rebuilt);
        liveAfterRebuild = device.getLiveObjectCount();
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(before, 0, 255, 0) == total);
    CHECK(countPixels(kept, 0, 255, 0) == total);
    CHECK(liveAfterFailure == liveBefore);
    CHECK(countPixels(rebuilt, 0, 0, 255) == total);
    CHECK(liveAfterRebuild == liveBefore);
}

TEST_CASE("the forward pass draws base color times its factor through the main camera, and only clears without one", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    constexpr int SMALL_WIDTH = 32;
    constexpr int SMALL_HEIGHT = 48;
    Image noCamera{};
    Image drawn{};
    Image repeated{};
    Image small{};
    Image minimized{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Forward pass test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, false);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, noCamera);

        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, drawn);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, repeated);

        FrameView clearOnly;
        FramePacket clearPacket;
        fillFrame(clearPacket, clearOnly, Mat4(1.0f), {}, false);
        drawOnce(renderer, clearOnly, copies, target, full);
        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{SMALL_WIDTH, SMALL_HEIGHT});
        device.readTexture(color, small);

        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{0, SMALL_HEIGHT});
        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{SMALL_WIDTH, 0});
        device.readTexture(color, minimized);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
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
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image mirrored{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Mirrored instance test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, glm::scale(Mat4(1.0f), Vec3{-1.0f, 1.0f, 1.0f}), {materialHandle(GREEN_SLOT)}, true);
        drawOnce(renderer, view, copies, target, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE});
        device.readTexture(color, mirrored);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    CHECK(countPixels(mirrored, 0, 255, 0) == static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE);
}

TEST_CASE("a cut-out material discards a texel whose alpha is under its cutoff and keeps one over it", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image discarded{};
    Image kept{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material under = makeMaterial(DISCARDED_CUTOUT_ID, Vec4{0.0f, 1.0f, 0.0f, 0.2f}, MaterialAlphaMode::Cutout, 0.5f);
    const Material over = makeMaterial(KEPT_CUTOUT_ID, Vec4{0.0f, 1.0f, 0.0f, 0.75f}, MaterialAlphaMode::Cutout, 0.5f);
    const ForwardRun run = runForward("Cut-out test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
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
        device.readTexture(color, discarded);
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(KEPT_CUTOUT_SLOT)}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, kept);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(discarded, 255, 0, 0) == total);
    CHECK(countPixels(kept, 0, 255, 0) == total);
}

TEST_CASE("a null slot material draws record 0's white, and a slot past the instance's materials draws the mesh slot's default", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image nullMaterial{};
    Image meshDefault{};
    const Mesh cube = makeInwardCube(GREEN_ID);
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Slot fallback test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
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
        device.readTexture(color, nullMaterial);
        fillFrame(packet, view, Mat4(1.0f), {}, true);
        drawOnce(renderer, view, copies, target, full);
        device.readTexture(color, meshDefault);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(nullMaterial, 255, 255, 255) == total);
    CHECK(countPixels(meshDefault, 0, 255, 0) == total);
}

TEST_CASE("one prepared frame draws each view through its own camera and size, and a view with no camera only clears", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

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
    const ForwardRun run = runForward("Two views test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        TechEngine::TextureHandle secondColor;
        TechEngine::TextureHandle secondDepth;
        TechEngine::RenderTargetHandle secondTarget;
        const std::error_code colorError = device.createTexture({IMAGE_SIZE, IMAGE_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, secondColor);
        const std::error_code depthError = device.createTexture({IMAGE_SIZE, IMAGE_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, secondDepth);
        secondTargetCreated = !colorError && !depthError && !device.createRenderTarget({secondColor, secondDepth}, secondTarget);
        if (!secondTargetCreated) {
            return;
        }

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        TechEngine::PacketCamera shortSighted = view.camera;
        shortSighted.settings.farPlane = 1.0f;

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, &view.camera});
        device.readTexture(color, first);
        renderer.draw(view, copies, TechEngine::ViewDraw{secondTarget, TechEngine::RenderExtent{SMALL_WIDTH, SMALL_HEIGHT}, &view.camera});
        device.readTexture(secondColor, second);
        device.readTexture(color, firstAfterSecond);
        renderer.draw(view, copies, TechEngine::ViewDraw{secondTarget, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, &shortSighted});
        device.readTexture(secondColor, clipped);
        renderer.draw(view, copies, TechEngine::ViewDraw{secondTarget, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, nullptr});
        device.readTexture(secondColor, cleared);

        device.destroyRenderTarget(secondTarget);
        device.destroyTexture(secondDepth);
        device.destroyTexture(secondColor);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    REQUIRE(secondTargetCreated);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t smallArea = static_cast<std::size_t>(SMALL_WIDTH) * SMALL_HEIGHT;
    CHECK(countPixels(first, 0, 255, 0) == total);
    const bool firstKept = firstAfterSecond == first;
    CHECK(firstKept);
    CHECK(countPixels(second, 0, 255, 0, SMALL_WIDTH, SMALL_HEIGHT) == smallArea);
    CHECK(countPixels(clipped, 255, 0, 0) == total);
    CHECK(countPixels(cleared, 255, 0, 0) == total);
}

TEST_CASE("the stats record counts a known packet's draw commands, instances, triangles and lights, and the views that drew it", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    TechEngine::RenderStats prepared;
    TechEngine::RenderStats drawn;
    TechEngine::RenderStats noPacket;
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Render stats test", [&](TechEngine::IRenderDevice&, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        const TechEngine::PacketInstance greenCube = packet.instances[0];
        TechEngine::PacketInstance defaultCube = greenCube;
        defaultCube.materialCount = 0;
        packet.instances = {greenCube, greenCube, defaultCube};
        view.instanceWorlds = {Mat4(1.0f), Mat4(1.0f), Mat4(1.0f)};
        packet.directionalLights.resize(1);
        packet.pointLights.resize(2);
        packet.spotLights.resize(1);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        renderer.prepare(view, copies);
        prepared = renderer.getStats();
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera});
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, nullptr});
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera});
        drawn = renderer.getStats();

        FrameView empty;
        empty.clearColor = RED_CLEAR;
        drawOnce(renderer, empty, copies, target, full);
        noPacket = renderer.getStats();
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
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
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image withGrid{};
    Image withoutGrid{};
    const ForwardRun run = runForward("Grid pass test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        FramePacket packet;
        FrameView view;
        fillGridFrame(packet, view);
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, false, true});
        device.readTexture(color, withGrid);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, false, false});
        device.readTexture(color, withoutGrid);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(withGrid, 255, 0, 0) < total);
    CHECK(countPixels(withoutGrid, 255, 0, 0) == total);
}

TEST_CASE("the grid is depth-tested, so a mesh between it and the camera hides it", "[client][render][window][gpu][grid]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image withGrid{};
    Image withoutGrid{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Grid depth test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        // Half a metre above the grid, a cube 3 metres wide whose inward faces show their floor and walls to a camera above it.
        const Mat4 world = glm::translate(Mat4(1.0f), Vec3{0.0f, 2.0f, 0.0f}) * glm::scale(Mat4(1.0f), Vec3{0.5f});
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, world, {materialHandle(GREEN_SLOT)}, true);
        view.camera.world = lookingDownFrom(8.0f);
        view.camera.settings.farPlane = GRID_TEST_FAR_PLANE;
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, false, true});
        device.readTexture(color, withGrid);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, false, false});
        device.readTexture(color, withoutGrid);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t greenWithout = countPixels(withoutGrid, 0, 255, 0);
    CHECK(greenWithout > 0);
    CHECK(countPixels(withGrid, 0, 255, 0) == greenWithout);
    CHECK(countPixels(withGrid, 255, 0, 0) < countPixels(withoutGrid, 255, 0, 0));
}

TEST_CASE("a grid shader that fails to compile builds no grid pass and leaks nothing, and the next shader upload builds it", "[client][render][window][gpu][grid]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image failed{};
    Image rebuilt{};
    std::size_t liveBeforeBuild = 0;
    std::size_t liveAfterFailure = 0;
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    const ForwardRun run = runForward(
        "Grid failure test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(std::vector<ResourceUploadRecord>{settingsUpload(shaders, 1), shaderUpload(GRID_SHADER_SLOT, shaders.grid, 2)}, FIRST_FRAME, finished);

            FramePacket packet;
            FrameView view;
            fillGridFrame(packet, view);
            const TechEngine::ViewDraw gridView{target, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, &view.camera, false, true};

            liveBeforeBuild = device.getLiveObjectCount();
            {
                const FrameShaderFailureScope failureScope{FrameShaderFailure::FragmentCompile};
                renderer.prepare(view, copies);
            }
            renderer.draw(view, copies, gridView);
            device.readTexture(color, failed);
            liveAfterFailure = device.getLiveObjectCount();

            copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(GRID_SHADER_SLOT, shaders.grid, 3)}, FIRST_FRAME + 1, finished);
            renderer.prepare(view, copies);
            renderer.draw(view, copies, gridView);
            device.readTexture(color, rebuilt);
        },
        false);

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(failed, 255, 0, 0) == total);
    CHECK(liveAfterFailure == liveBeforeBuild);
    CHECK(countPixels(rebuilt, 255, 0, 0) < total);
}

TEST_CASE("a grid shader reload that fails to compile keeps the previous grid pass, so the view draws it as before", "[client][render][window][gpu][grid]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image before{};
    Image kept{};
    std::size_t liveBefore = 0;
    std::size_t liveAfterFailure = 0;
    RendererShaders shaders;
    const bool shadersRead = readRendererShaders(shaders);
    REQUIRE(shadersRead);
    const ForwardRun run = runForward(
        "Grid reload failure test",
        [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
            std::vector<TechEngine::FinishedUpload> finished;
            copies.apply(std::vector<ResourceUploadRecord>{settingsUpload(shaders, 1), shaderUpload(GRID_SHADER_SLOT, shaders.grid, 2)}, FIRST_FRAME, finished);

            FramePacket packet;
            FrameView view;
            fillGridFrame(packet, view);
            const TechEngine::ViewDraw gridView{target, TechEngine::RenderExtent{IMAGE_SIZE, IMAGE_SIZE}, &view.camera, false, true};

            renderer.prepare(view, copies);
            renderer.draw(view, copies, gridView);
            device.readTexture(color, before);
            liveBefore = device.getLiveObjectCount();

            copies.apply(std::vector<ResourceUploadRecord>{shaderUpload(GRID_SHADER_SLOT, shaders.grid, 3)}, FIRST_FRAME + 1, finished);
            {
                const FrameShaderFailureScope failureScope{FrameShaderFailure::FragmentCompile};
                renderer.prepare(view, copies);
            }
            renderer.draw(view, copies, gridView);
            device.readTexture(color, kept);
            liveAfterFailure = device.getLiveObjectCount();
        },
        false);

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(before, 255, 0, 0) < total);
    CHECK(kept == before);
    CHECK(liveAfterFailure == liveBefore);
}

TEST_CASE("a view whose record asks for shapes draws the packet's visualizers, the selected ones brighter, and a view that does not only clears", "[client][render][window][gpu][visualizers]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image withShapes{};
    Image withSelection{};
    Image withoutShapes{};
    const TechEngine::Entity light{3, 0};
    const ForwardRun run = runForward("Visualizer test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        FramePacket packet;
        TechEngine::PacketLight<TechEngine::PointLight> point;
        point.entity = light;
        point.world = glm::translate(Mat4(1.0f), Vec3{0.0f, 0.0f, -5.0f});
        point.light.range = 2.0f;
        packet.pointLights.push_back(point);
        FrameView view;
        view.packet = &packet;
        view.clearColor = RED_CLEAR;
        view.hasCamera = true;
        view.camera.settings.verticalFieldOfView = 90.0f;
        view.camera.settings.nearPlane = 0.1f;
        view.camera.settings.farPlane = 10.0f;
        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        const std::vector<TechEngine::Entity> selection{light};

        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, true, false});
        device.readTexture(color, withShapes);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, true, false, selection});
        device.readTexture(color, withSelection);
        renderer.draw(view, copies, TechEngine::ViewDraw{target, full, &view.camera, false, false, selection});
        device.readTexture(color, withoutShapes);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t plainLines = total - countPixels(withShapes, 255, 0, 0);
    CHECK(plainLines > 0);
    CHECK(total - countPixels(withSelection, 255, 0, 0) == plainLines);
    const bool selectionChangedColour = withSelection != withShapes;
    CHECK(selectionChangedColour);
    CHECK(countPixels(withoutShapes, 255, 0, 0) == total);
}

TEST_CASE("a view in Lit or Unlit draws the base colour until the lit pass, and a view that names no mode draws Lit", "[client][render][window][gpu][viewmodes]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image unnamed{};
    Image lit{};
    Image unlit{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Lit and unlit view mode test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &view.camera});
        device.readTexture(color, unnamed);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
        device.readTexture(color, lit);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Unlit});
        device.readTexture(color, unlit);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    CHECK(countPixels(lit, 0, 255, 0) == total);
    const bool unnamedIsLit = unnamed == lit;
    CHECK(unnamedIsLit);
    const bool unlitIsLit = unlit == lit;
    CHECK(unlitIsLit);
}

TEST_CASE("a view in Wireframe draws only its triangles' edges over the clear colour, and the next Lit view fills them again", "[client][render][window][gpu][viewmodes]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image wireframe{};
    Image litAfter{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Wireframe view mode test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Wireframe});
        device.readTexture(color, wireframe);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Lit});
        device.readTexture(color, litAfter);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
    const std::size_t total = static_cast<std::size_t>(IMAGE_SIZE) * IMAGE_SIZE;
    const std::size_t edges = countPixels(wireframe, 0, 255, 0);
    CHECK(edges > 0);
    CHECK(edges + countPixels(wireframe, 255, 0, 0) == total);
    // The face in front of the camera splits along the diagonal through the image's centre, so this pixel is inside a triangle.
    const std::array<unsigned char, 4> inside = pixelAt(wireframe, IMAGE_SIZE / 4, IMAGE_SIZE / 2);
    CHECK(inside == std::array<unsigned char, 4>{255, 0, 0, 255});
    CHECK(countPixels(litAfter, 0, 255, 0) == total);
}

TEST_CASE("a view in Normals colours each surface by its world normal, not by its material", "[client][render][window][gpu][viewmodes]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});

    Image facingBack{};
    Image facingRight{};
    const Mesh cube = makeInwardCube(ResourceId{});
    const Material green = makeMaterial(GREEN_ID, Vec4{0.0f, 1.0f, 0.0f, 1.0f});
    const ForwardRun run = runForward("Normals view mode test", [&](TechEngine::IRenderDevice& device, TechEngine::GpuCopies& copies, TechEngine::FrameRenderer& renderer, const TechEngine::TextureHandle color, const TechEngine::RenderTargetHandle target) {
        const std::vector<ResourceUploadRecord> records{
            uploadOf(MESH_SLOT, TechEngine::MESH_TYPE_TAG, MESH_ID, &cube, 1),
            uploadOf(GREEN_SLOT, TechEngine::MATERIAL_TYPE_TAG, GREEN_ID, &green, 2),
        };
        std::vector<TechEngine::FinishedUpload> finished;
        copies.apply(records, FIRST_FRAME, finished);

        const TechEngine::RenderExtent full{IMAGE_SIZE, IMAGE_SIZE};
        FramePacket packet;
        FrameView view;
        fillFrame(packet, view, Mat4(1.0f), {materialHandle(GREEN_SLOT)}, true);
        renderer.prepare(view, copies);
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &view.camera, .viewMode = TechEngine::ViewMode::Normals});
        device.readTexture(color, facingBack);

        TechEngine::PacketCamera turnedRight = view.camera;
        turnedRight.world = glm::rotate(Mat4(1.0f), glm::radians(-90.0f), Vec3{0.0f, 1.0f, 0.0f});
        renderer.draw(view, copies, TechEngine::ViewDraw{.target = target, .extent = full, .camera = &turnedRight, .viewMode = TechEngine::ViewMode::Normals});
        device.readTexture(color, facingRight);
    });

    REQUIRE(run.loaded);
    REQUIRE(run.initialized);
    CHECK(run.error == GL_NO_ERROR);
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
