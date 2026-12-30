#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <render/device/GpuZoneSite.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/NullRenderDevice.hpp>
#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/RenderObjects.hpp>
#include <render/device/buffer/Buffer.hpp>
#include <render/device/pass/ComputePass.hpp>
#include <render/device/pass/RenderPass.hpp>
#include <render/device/pipeline/Pipeline.hpp>
#include <render/device/pipeline/VertexLayout.hpp>
#include <render/device/program/Program.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <system_error>
#include <type_traits>
#include <vector>

static constexpr int TARGET_SIZE = 64;
static constexpr std::size_t IMAGE_BYTES = static_cast<std::size_t>(TARGET_SIZE) * TARGET_SIZE * 4;
static constexpr std::array<TechEngine::VertexAttribute, 1> POSITION_ATTRIBUTES{TechEngine::VertexAttribute{0, 0, TechEngine::VertexFormat::Float3, 0}};
static constexpr std::array<TechEngine::VertexBinding, 1> POSITION_BINDINGS{TechEngine::VertexBinding{0, static_cast<std::uint32_t>(3 * sizeof(float))}};
static constexpr std::array<std::byte, 36> VERTEX_BYTES{};
static constexpr std::array<std::byte, 12> INDEX_BYTES{};

static constexpr std::array<int, 4> SAMPLE_COUNTS{1, 2, 4, 8};
static constexpr std::array<TechEngine::GpuTextureFormat, 3> TARGET_FORMATS{TechEngine::GpuTextureFormat::Rgba8, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureFormat::Depth32F};
static constexpr std::array<TechEngine::GpuTextureFormat, 4> ASSET_FORMATS{TechEngine::GpuTextureFormat::Bc7Srgb, TechEngine::GpuTextureFormat::Bc7Unorm, TechEngine::GpuTextureFormat::Bc5Unorm, TechEngine::GpuTextureFormat::Rgb9E5};

static TechEngine::TextureDescription sampledDescription(const TechEngine::GpuTextureFormat format, const int samples) {
    TechEngine::TextureDescription description{TARGET_SIZE, TARGET_SIZE, 1, format};
    description.samples = samples;
    return description;
}

struct NullDeviceFixture {
    TechEngineTests::WindowTerminateGuard scope;
    TechEngine::Window window;
    TechEngine::NullRenderDevice device;

    NullDeviceFixture() {
        REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
        REQUIRE(window.open(320, 240, "Null device test") == std::error_code{});
        REQUIRE(device.start(window) == std::error_code{});
    }

    ~NullDeviceFixture() {
        device.shutdown();
    }

    NullDeviceFixture(const NullDeviceFixture&) = delete;

    NullDeviceFixture& operator=(const NullDeviceFixture&) = delete;
};

struct NullDeviceScene {
    TechEngine::BufferHandle vertices;
    TechEngine::BufferHandle indices;
    TechEngine::TextureHandle color;
    TechEngine::RenderTargetHandle target;
    TechEngine::ProgramHandle program;
    TechEngine::PipelineHandle pipeline;
    std::error_code error;

    void create(TechEngine::NullRenderDevice& device) {
        const std::array<std::error_code, 6> errors{
            device.createBuffer({VERTEX_BYTES.size(), TechEngine::BufferUsage::Static, VERTEX_BYTES}, vertices),
            device.createBuffer({INDEX_BYTES.size(), TechEngine::BufferUsage::Static, INDEX_BYTES}, indices),
            device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, color),
            device.createRenderTarget({color}, target),
            device.createProgram({"not a vertex shader", "not a fragment shader"}, program),
            device.createPipeline(pipelineDescription(), pipeline),
        };
        for (const std::error_code& stepError: errors) {
            if (stepError && !error) {
                error = stepError;
            }
        }
    }

    TechEngine::PipelineDescription pipelineDescription() const {
        TechEngine::PipelineDescription description;
        description.program = program;
        description.vertexLayout = TechEngine::VertexLayout{POSITION_ATTRIBUTES, POSITION_BINDINGS};
        return description;
    }

    TechEngine::RenderPassDescription pass() const {
        TechEngine::RenderPassDescription description;
        description.target = target;
        description.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
        return description;
    }
};

TEST_CASE("IRenderDevice is an interface that the null device implements", "[client][render]") {
    STATIC_REQUIRE(std::is_base_of_v<TechEngine::IRenderDevice, TechEngine::NullRenderDevice>);
}

TEST_CASE("The null device refuses a window that is not open with RendererStartFailed, and starts at once on an open one", "[client][render][window]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
    TechEngine::Window window;
    TechEngine::NullRenderDevice device;

    const std::error_code closedError = device.start(window);
    REQUIRE(window.open(320, 240, "Null device start test") == std::error_code{});
    const std::error_code openError = device.start(window);
    device.shutdown();

    CHECK(closedError == TechEngine::ClientError::RendererStartFailed);
    CHECK(openError == std::error_code{});
}

TEST_CASE("Setting vsync or presenting before start is caught by a check on the null device", "[client][render]") {
    const TechEngineTests::AssertHandlerGuard guard;
    TechEngine::NullRenderDevice device;
    device.setVSync(true);
    const std::size_t checksAfterVSync = TechEngineTests::g_fired.size();
    device.present();
    const std::size_t checksAfterPresent = TechEngineTests::g_fired.size();

    CHECK(checksAfterVSync == 1);
    CHECK(checksAfterPresent == 2);
}

TEST_CASE("The null device creates and destroys each kind of object, and a destroyed handle stops resolving", "[client][render][window]") {
    NullDeviceFixture fixture;
    NullDeviceScene scene;
    scene.create(fixture.device);
    REQUIRE(scene.error == std::error_code{});
    TechEngine::TextureHandle depth;
    REQUIRE(fixture.device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, depth) == std::error_code{});
    const std::size_t created = fixture.device.getLiveObjectCount();

    fixture.device.destroyPipeline(scene.pipeline);
    fixture.device.destroyProgram(scene.program);
    fixture.device.destroyRenderTarget(scene.target);
    fixture.device.destroyTexture(depth);
    fixture.device.destroyBuffer(scene.indices);
    const std::size_t afterDestroy = fixture.device.getLiveObjectCount();

    TechEngine::BufferHandle reused;
    REQUIRE(fixture.device.createBuffer({INDEX_BYTES.size(), TechEngine::BufferUsage::Static, INDEX_BYTES}, reused) == std::error_code{});

    const TechEngineTests::AssertHandlerGuard asserts;
    fixture.device.destroyBuffer(scene.indices);
    const std::size_t checksAfterStaleDestroy = TechEngineTests::g_fired.size();
    const std::size_t afterStaleDestroy = fixture.device.getLiveObjectCount();

    CHECK(created == 7);
    CHECK(afterDestroy == 2);
    CHECK(reused.index == scene.indices.index);
    CHECK(reused.generation == scene.indices.generation + 1);
    CHECK(checksAfterStaleDestroy == 1);
    CHECK(afterStaleDestroy == 3);
}

TEST_CASE("Shutting down the null device frees every object it still holds", "[client][render][window]") {
    NullDeviceFixture fixture;
    NullDeviceScene scene;
    scene.create(fixture.device);
    REQUIRE(scene.error == std::error_code{});
    REQUIRE(fixture.device.getLiveObjectCount() == 6);

    fixture.device.shutdown();

    CHECK(fixture.device.getLiveObjectCount() == 0);
}

TEST_CASE("Every program builds on the null device, because it never reads GLSL, but an empty source is still refused", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::ProgramHandle garbage;
    TechEngine::ProgramHandle empty;

    const std::error_code garbageError = fixture.device.createProgram({"this is not GLSL", "{{{"}, garbage);
    const std::error_code emptyError = fixture.device.createProgram({"void main() {}", ""}, empty);

    CHECK(garbageError == std::error_code{});
    CHECK(garbage.valid());
    CHECK(emptyError == TechEngine::ClientError::InvalidRenderDescription);
    CHECK_FALSE(empty.valid());
}

TEST_CASE("The null device refuses every description the GL device refuses with InvalidRenderDescription, and creates nothing", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    NullDeviceScene scene;
    scene.create(device);
    REQUIRE(scene.error == std::error_code{});
    TechEngine::TextureHandle depth;
    TechEngine::TextureHandle smallDepth;
    TechEngine::TextureHandle cubeDepth;
    TechEngine::TextureHandle compressed;
    REQUIRE(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, depth) == std::error_code{});
    REQUIRE(device.createTexture({TARGET_SIZE / 2, TARGET_SIZE / 2, 1, TechEngine::GpuTextureFormat::Depth32F}, smallDepth) == std::error_code{});
    REQUIRE(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F, TechEngine::GpuTextureType::Cube}, cubeDepth) == std::error_code{});
    REQUIRE(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Bc7Srgb}, compressed) == std::error_code{});
    const std::size_t before = device.getLiveObjectCount();

    std::vector<std::error_code> results;
    TechEngine::BufferHandle buffer;
    results.push_back(device.createBuffer({0, TechEngine::BufferUsage::Dynamic}, buffer));
    results.push_back(device.createBuffer({INDEX_BYTES.size(), TechEngine::BufferUsage::Static}, buffer));
    results.push_back(device.createBuffer({INDEX_BYTES.size() + 1, TechEngine::BufferUsage::Static, INDEX_BYTES}, buffer));

    TechEngine::TextureHandle texture;
    results.push_back(device.createTexture({0, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture));
    results.push_back(device.createTexture({TARGET_SIZE, TARGET_SIZE, 0, TechEngine::GpuTextureFormat::Rgba8}, texture));
    results.push_back(device.createTexture({TARGET_SIZE, TARGET_SIZE / 2, 1, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureType::Cube}, texture));
    results.push_back(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, static_cast<TechEngine::GpuTextureFormat>(200)}, texture));

    TechEngine::PipelineHandle pipeline;
    TechEngine::PipelineDescription staleProgram = scene.pipelineDescription();
    staleProgram.program = {};
    results.push_back(device.createPipeline(staleProgram, pipeline));
    const std::array<TechEngine::VertexBinding, 1> farBinding{TechEngine::VertexBinding{TechEngine::MAX_VERTEX_BINDINGS, 12}};
    TechEngine::PipelineDescription outOfRange = scene.pipelineDescription();
    outOfRange.vertexLayout = TechEngine::VertexLayout{{}, farBinding};
    results.push_back(device.createPipeline(outOfRange, pipeline));
    const std::array<TechEngine::VertexAttribute, 1> undeclared{TechEngine::VertexAttribute{0, 1, TechEngine::VertexFormat::Float3, 0}};
    TechEngine::PipelineDescription orphan = scene.pipelineDescription();
    orphan.vertexLayout = TechEngine::VertexLayout{undeclared, POSITION_BINDINGS};
    results.push_back(device.createPipeline(orphan, pipeline));

    TechEngine::RenderTargetHandle target;
    results.push_back(device.createRenderTarget({depth}, target));
    results.push_back(device.createRenderTarget({compressed}, target));
    results.push_back(device.createRenderTarget({scene.color, scene.color}, target));
    results.push_back(device.createRenderTarget({scene.color, smallDepth}, target));
    results.push_back(device.createRenderTarget({scene.color, cubeDepth}, target));
    results.push_back(device.createRenderTarget({scene.color, {}, 1}, target));
    results.push_back(device.createRenderTarget({scene.color, {}, 0, 1}, target));

    REQUIRE(results.size() == 17);
    for (const std::error_code& result: results) {
        CHECK(result == TechEngine::ClientError::InvalidRenderDescription);
    }
    CHECK(device.getLiveObjectCount() == before);
}

TEST_CASE("The null device names each texture with a nonzero native name and bindless handle of its own", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    std::array<TechEngine::TextureHandle, 3> textures;
    for (TechEngine::TextureHandle& texture: textures) {
        REQUIRE(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == std::error_code{});
    }
    const std::array<std::uint64_t, 3> natives{device.getNativeTexture(textures[0]), device.getNativeTexture(textures[1]), device.getNativeTexture(textures[2])};
    const std::uint64_t bindlessBefore = device.getBindlessHandle(textures[0]);
    device.makeTextureResident(textures[0]);
    device.makeTextureResident(textures[1]);
    const std::uint64_t first = device.getBindlessHandle(textures[0]);
    const std::uint64_t second = device.getBindlessHandle(textures[1]);

    const TechEngineTests::AssertHandlerGuard asserts;
    device.makeTextureResident(textures[0]);
    const std::size_t checksAfterSecondResident = TechEngineTests::g_fired.size();
    const std::uint64_t firstAfterSecondResident = device.getBindlessHandle(textures[0]);
    device.destroyTexture(textures[2]);
    const std::uint64_t staleNative = device.getNativeTexture(textures[2]);
    const std::size_t checksAfterStale = TechEngineTests::g_fired.size();

    for (const std::uint64_t native: natives) {
        CHECK(native != 0);
    }
    CHECK(natives[0] != natives[1]);
    CHECK(natives[0] != natives[2]);
    CHECK(natives[1] != natives[2]);
    CHECK(bindlessBefore == 0);
    CHECK(first != 0);
    CHECK(second != 0);
    CHECK(first != second);
    CHECK(checksAfterSecondResident == 1);
    CHECK(firstAfterSecondResident == first);
    CHECK(staleNative == 0);
    CHECK(checksAfterStale == 2);
}

TEST_CASE("readTexture on the null device fills zeros, and a level the texture lacks is caught by a check and writes nothing", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::TextureHandle texture;
    REQUIRE(fixture.device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == std::error_code{});
    std::vector<std::byte> pixels(IMAGE_BYTES, std::byte{0xFF});
    std::vector<std::byte> untouched(IMAGE_BYTES, std::byte{0xFF});

    fixture.device.readTexture(texture, 0, 0, pixels);
    const TechEngineTests::AssertHandlerGuard asserts;
    fixture.device.readTexture(texture, 1, 0, untouched);

    CHECK(std::ranges::all_of(pixels, [](const std::byte value) {
        return value == std::byte{0};
    }));
    CHECK(TechEngineTests::g_fired.size() == 1);
    CHECK(std::ranges::all_of(untouched, [](const std::byte value) {
        return value == std::byte{0xFF};
    }));
}

TEST_CASE("A stale handle or a call out of order is caught by the null device's checks, in the GL device's order", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    NullDeviceScene scene;
    scene.create(device);
    REQUIRE(scene.error == std::error_code{});

    const TechEngineTests::AssertHandlerGuard asserts;
    std::vector<std::size_t> firedAfterEachStep;
    const auto record = [&] {
        firedAfterEachStep.push_back(TechEngineTests::g_fired.size());
    };
    record();

    device.bindPipeline(scene.pipeline);
    record();
    device.endRenderPass();
    record();
    const std::array<float, 4> bytes{};
    device.updateBuffer(scene.vertices, 0, std::as_bytes(std::span{bytes}));
    record();

    const TechEngine::RenderPassDescription pass = scene.pass();
    device.beginRenderPass(pass);
    record();
    device.drawIndexed(3, 0, 0);
    record();
    device.beginRenderPass(pass);
    record();
    device.endRenderPass();
    record();

    TechEngine::RenderPassDescription tooLarge = pass;
    tooLarge.extent = TechEngine::RenderExtent{TARGET_SIZE + 1, TARGET_SIZE};
    device.beginRenderPass(tooLarge);
    record();

    const TechEngine::BufferHandle stale = scene.indices;
    device.destroyBuffer(stale);
    record();
    device.destroyBuffer(stale);
    record();
    device.beginRenderPass(pass);
    device.bindPipeline(scene.pipeline);
    device.bindIndexBuffer(stale);
    record();
    device.drawIndexed(3, 0, 0);
    record();
    device.endRenderPass();

    REQUIRE(firedAfterEachStep.size() == 13);
    CHECK(firedAfterEachStep[0] == 0);
    CHECK(firedAfterEachStep[1] == 1);
    CHECK(firedAfterEachStep[2] == 2);
    CHECK(firedAfterEachStep[3] == 3);
    CHECK(firedAfterEachStep[4] == 3);
    CHECK(firedAfterEachStep[5] == 4);
    CHECK(firedAfterEachStep[6] == 5);
    CHECK(firedAfterEachStep[7] == 5);
    CHECK(firedAfterEachStep[8] == 6);
    CHECK(firedAfterEachStep[9] == 6);
    CHECK(firedAfterEachStep[10] == 7);
    CHECK(firedAfterEachStep[11] == 8);
    CHECK(firedAfterEachStep[12] == 9);
}

TEST_CASE("A storage, uniform or indirect range past its buffer is caught by a check on the null device", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    NullDeviceScene scene;
    scene.create(device);
    REQUIRE(scene.error == std::error_code{});

    const TechEngineTests::AssertHandlerGuard asserts;
    device.bindStorageBuffer(0, scene.vertices, 0, VERTEX_BYTES.size());
    device.bindUniformBuffer(0, scene.vertices, 0, VERTEX_BYTES.size());
    const std::size_t afterInRange = TechEngineTests::g_fired.size();
    device.bindStorageBuffer(0, scene.vertices, 4, VERTEX_BYTES.size());
    device.bindUniformBuffer(0, scene.vertices, VERTEX_BYTES.size() + 1, 0);
    const std::size_t afterPastRange = TechEngineTests::g_fired.size();

    device.beginRenderPass(scene.pass());
    device.bindPipeline(scene.pipeline);
    device.bindIndexBuffer(scene.indices);
    device.drawIndexedIndirect(scene.vertices, 0, 2);
    const std::size_t afterIndirectPast = TechEngineTests::g_fired.size();
    device.endRenderPass();

    CHECK(afterInRange == 0);
    CHECK(afterPastRange == 2);
    CHECK(afterIndirectPast == 3);
}

TEST_CASE("The null device keeps cubes in its tables: a target names one face and one level, and an update takes all six faces", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    TechEngine::TextureHandle cube;
    REQUIRE(device.createTexture({32, 32, 6, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureType::Cube}, cube) == std::error_code{});
    TechEngine::TextureHandle compressedCube;
    REQUIRE(device.createTexture({8, 8, 1, TechEngine::GpuTextureFormat::Bc7Srgb, TechEngine::GpuTextureType::Cube}, compressedCube) == std::error_code{});
    TechEngine::RenderTargetHandle faceTarget;
    REQUIRE(device.createRenderTarget({cube, {}, 2, 5}, faceTarget) == std::error_code{});
    TechEngine::RenderTargetHandle noFace;
    const std::error_code faceError = device.createRenderTarget({cube, {}, 0, 6}, noFace);
    const std::vector<std::byte> sixFaces(4 * 16 * 6);
    const std::vector<std::byte> oneFace(4 * 16);

    const TechEngineTests::AssertHandlerGuard asserts;
    TechEngine::RenderPassDescription pass;
    pass.target = faceTarget;
    pass.extent = TechEngine::RenderExtent{8, 8};
    device.beginRenderPass(pass);
    device.endRenderPass();
    const std::size_t afterLevelPass = TechEngineTests::g_fired.size();
    pass.extent = TechEngine::RenderExtent{9, 8};
    device.beginRenderPass(pass);
    const std::size_t afterTooLarge = TechEngineTests::g_fired.size();
    device.updateTexture(compressedCube, 0, sixFaces);
    const std::size_t afterSixFaces = TechEngineTests::g_fired.size();
    device.updateTexture(compressedCube, 0, oneFace);
    const std::size_t afterOneFace = TechEngineTests::g_fired.size();
    device.generateMipmaps(cube);
    const std::size_t afterMipmaps = TechEngineTests::g_fired.size();
    device.destroyTexture(cube);
    device.generateMipmaps(cube);
    const std::size_t afterStaleMipmaps = TechEngineTests::g_fired.size();

    CHECK(faceError == TechEngine::ClientError::InvalidRenderDescription);
    CHECK(afterLevelPass == 0);
    CHECK(afterTooLarge == 1);
    CHECK(afterSixFaces == 1);
    CHECK(afterOneFace == 2);
    CHECK(afterMipmaps == 2);
    CHECK(afterStaleMipmaps == 3);
}

TEST_CASE("The null device ignores debug names and GPU zones: a named, zoned pass opens and closes with no check", "[client][render][window]") {
    NullDeviceFixture fixture;
    NullDeviceScene scene;
    scene.create(fixture.device);
    REQUIRE(scene.error == std::error_code{});
    TechEngine::BufferHandle named;
    const std::error_code namedError = fixture.device.createBuffer({INDEX_BYTES.size(), TechEngine::BufferUsage::Static, INDEX_BYTES, "Named buffer"}, named);
    TechEngine::TextureDescription textureDescription{TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8};
    TechEngine::TextureHandle unnamedTexture;
    const std::error_code unnamedTextureError = fixture.device.createTexture(textureDescription, unnamedTexture);
    textureDescription.debugName = "Named texture";
    TechEngine::TextureHandle namedTexture;
    const std::error_code namedTextureError = fixture.device.createTexture(textureDescription, namedTexture);
    TE_PROFILER_GPU_SITE(zone, "Null pass");

    const TechEngineTests::AssertHandlerGuard asserts;
    TechEngine::RenderPassDescription pass = scene.pass();
    pass.debugName = "Null pass";
    pass.gpuZone = &zone;
    fixture.device.beginRenderPass(pass);
    fixture.device.endRenderPass();

    CHECK(namedError == std::error_code{});
    CHECK(unnamedTextureError == std::error_code{});
    CHECK(namedTextureError == std::error_code{});
    CHECK(unnamedTexture.valid());
    CHECK(namedTexture.valid());
    CHECK(TechEngineTests::g_fired.empty());
}

TEST_CASE("A signalled frame is complete at once on the null device, a frame that does not rise is caught by a check, and shutdown starts the count again", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    const std::uint64_t beforeAny = device.getCompletedFrame();
    device.signalFrame(1);
    const std::uint64_t afterFirst = device.getCompletedFrame();
    device.signalFrame(2);
    device.signalFrame(3);
    const std::uint64_t afterThird = device.getCompletedFrame();

    const TechEngineTests::AssertHandlerGuard asserts;
    device.signalFrame(3);
    device.signalFrame(2);
    const std::size_t checksAfterFalling = TechEngineTests::g_fired.size();
    const std::uint64_t afterFalling = device.getCompletedFrame();
    device.shutdown();
    const std::uint64_t afterShutdown = device.getCompletedFrame();

    CHECK(beforeAny == 0);
    CHECK(afterFirst == 1);
    CHECK(afterThird == 3);
    CHECK(checksAfterFalling == 2);
    CHECK(afterFalling == 3);
    CHECK(afterShutdown == 0);
}

TEST_CASE("The null device presents at most 60 frames a second, with vsync on or off", "[client][render][window]") {
    constexpr int PACED_FRAMES = 5;
    NullDeviceFixture fixture;
    std::array<std::chrono::steady_clock::duration, 2> elapsed{};
    const std::array<bool, 2> vsyncs{false, true};
    for (std::size_t i = 0; i < vsyncs.size(); i++) {
        fixture.device.setVSync(vsyncs[i]);
        fixture.device.present();
        const auto started = std::chrono::steady_clock::now();
        for (int frame = 0; frame < PACED_FRAMES; frame++) {
            fixture.device.present();
        }
        elapsed[i] = std::chrono::steady_clock::now() - started;
    }

    // Five 1/60 s frames are 83.3 ms; the margin only absorbs the clock's own granularity.
    CHECK(elapsed[0] >= std::chrono::milliseconds{80});
    CHECK(elapsed[1] >= std::chrono::milliseconds{80});
}

TEST_CASE("The null device supports 1, 2, 4 and 8 samples and no other count, and creates a texture at each in every target format", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;

    for (const TechEngine::GpuTextureFormat format: TARGET_FORMATS) {
        for (const int samples: SAMPLE_COUNTS) {
            CAPTURE(static_cast<int>(format), samples);
            TechEngine::TextureHandle texture;
            const std::error_code createError = device.createTexture(sampledDescription(format, samples), texture);
            CHECK(device.supportsSampleCount(format, samples));
            CHECK(createError == std::error_code{});
            CHECK(texture.valid());
        }
        for (const int samples: {-4, 0, 3, 5, 6, 16}) {
            CAPTURE(static_cast<int>(format), samples);
            CHECK_FALSE(device.supportsSampleCount(format, samples));
        }
    }
    CHECK(device.getLiveObjectCount() == TARGET_FORMATS.size() * SAMPLE_COUNTS.size());
}

TEST_CASE("A count other than 1, 2, 4 or 8, and more than one sample on a cube, with mips or in an asset format, are refused with InvalidRenderDescription and create nothing", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;

    std::vector<TechEngine::TextureDescription> refused;
    for (const int samples: {-4, 0, 3, 5, 16}) {
        refused.push_back(sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, samples));
    }
    for (const int samples: {2, 4, 8}) {
        TechEngine::TextureDescription cube = sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, samples);
        cube.type = TechEngine::GpuTextureType::Cube;
        refused.push_back(cube);
        TechEngine::TextureDescription mipped = sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, samples);
        mipped.mipLevels = 2;
        refused.push_back(mipped);
        for (const TechEngine::GpuTextureFormat format: ASSET_FORMATS) {
            refused.push_back(sampledDescription(format, samples));
        }
    }

    REQUIRE(refused.size() == 23);
    for (std::size_t i = 0; i < refused.size(); i++) {
        CAPTURE(i, refused[i].samples);
        TechEngine::TextureHandle texture;
        const std::error_code createError = device.createTexture(refused[i], texture);
        CHECK(createError == TechEngine::ClientError::InvalidRenderDescription);
        CHECK_FALSE(texture.valid());
    }
    CHECK(device.getLiveObjectCount() == 0);
}

TEST_CASE("A sample count the device does not support for the format is refused, and a device's support does not widen the counts allowed", "[client][render]") {
    const TechEngine::RenderObjects objects{};
    for (const int samples: {2, 4, 8}) {
        CAPTURE(samples);
        const TechEngine::TextureDescription description = sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, samples);
        CHECK(objects.checkTexture(description, false) == TechEngine::ClientError::InvalidRenderDescription);
        CHECK(objects.checkTexture(description, true) == std::error_code{});
    }
    CHECK(objects.checkTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, 16), true) == TechEngine::ClientError::InvalidRenderDescription);
}

TEST_CASE("A render target whose colour and depth sample counts differ is refused with InvalidRenderDescription, and matching counts are accepted", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    std::array<TechEngine::TextureHandle, SAMPLE_COUNTS.size()> colors;
    std::array<TechEngine::TextureHandle, SAMPLE_COUNTS.size()> depths;
    for (std::size_t i = 0; i < SAMPLE_COUNTS.size(); i++) {
        REQUIRE(device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, SAMPLE_COUNTS[i]), colors[i]) == std::error_code{});
        REQUIRE(device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Depth32F, SAMPLE_COUNTS[i]), depths[i]) == std::error_code{});
    }
    const std::size_t before = device.getLiveObjectCount();

    for (std::size_t color = 0; color < SAMPLE_COUNTS.size(); color++) {
        for (std::size_t depth = 0; depth < SAMPLE_COUNTS.size(); depth++) {
            CAPTURE(SAMPLE_COUNTS[color], SAMPLE_COUNTS[depth]);
            TechEngine::RenderTargetHandle target;
            const std::error_code targetError = device.createRenderTarget({colors[color], depths[depth]}, target);
            const std::error_code expected = color == depth ? std::error_code{} : TechEngine::ClientError::InvalidRenderDescription;
            CHECK(targetError == expected);
            CHECK(target.valid() == (color == depth));
        }
        TechEngine::RenderTargetHandle colorOnly;
        CHECK(device.createRenderTarget({colors[color]}, colorOnly) == std::error_code{});
    }
    CHECK(device.getLiveObjectCount() == before + 2 * SAMPLE_COUNTS.size());
}

TEST_CASE("Updating, reading or building mips on a multisampled texture fires one check each and writes nothing, and making it resident fires none", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    TechEngine::TextureHandle texture;
    REQUIRE(device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba8, 4), texture) == std::error_code{});
    std::vector<std::byte> pixels(IMAGE_BYTES, std::byte{0xFF});

    const TechEngineTests::AssertHandlerGuard asserts;
    device.updateTexture(texture, 0, pixels);
    const std::size_t afterUpdate = TechEngineTests::g_fired.size();
    device.readTexture(texture, 0, 0, pixels);
    const std::size_t afterRead = TechEngineTests::g_fired.size();
    device.generateMipmaps(texture);
    const std::size_t afterMipmaps = TechEngineTests::g_fired.size();
    device.makeTextureResident(texture);
    const std::size_t afterResident = TechEngineTests::g_fired.size();

    CHECK(afterUpdate == 1);
    CHECK(afterRead == 2);
    CHECK(afterMipmaps == 3);
    CHECK(afterResident == 3);
    CHECK(device.getBindlessHandle(texture) != 0);
    CHECK(std::ranges::all_of(pixels, [](const std::byte value) {
        return value == std::byte{0xFF};
    }));
}

TEST_CASE("failNextBuffer fails one createBuffer with the given error, and a refused description does not use it up", "[client][render]") {
    TechEngine::NullRenderDevice device;
    TechEngine::BufferHandle buffer;
    device.failNextBuffer(TechEngine::ClientError::RendererStartFailed);

    CHECK(device.createBuffer({0, TechEngine::BufferUsage::Dynamic}, buffer) == TechEngine::ClientError::InvalidRenderDescription);
    CHECK(device.createBuffer({16, TechEngine::BufferUsage::Dynamic}, buffer) == TechEngine::ClientError::RendererStartFailed);
    CHECK_FALSE(buffer.valid());
    CHECK(device.getLiveObjectCount() == 0);

    CHECK(device.createBuffer({16, TechEngine::BufferUsage::Dynamic}, buffer) == std::error_code{});
    CHECK(buffer.valid());
    device.destroyBuffer(buffer);
}

TEST_CASE("failNextTexture fails one createTexture with the given error, and neither a refused description nor a buffer uses it up", "[client][render][texture]") {
    TechEngine::NullRenderDevice device;
    TechEngine::TextureHandle texture;
    TechEngine::BufferHandle buffer;
    device.failNextTexture(TechEngine::ClientError::GpuAllocationFailed);

    CHECK(device.createTexture({0, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == TechEngine::ClientError::InvalidRenderDescription);
    CHECK(device.createBuffer({16, TechEngine::BufferUsage::Dynamic}, buffer) == std::error_code{});
    CHECK(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == TechEngine::ClientError::GpuAllocationFailed);
    CHECK_FALSE(texture.valid());
    CHECK(device.getLiveObjectCount() == 1);

    CHECK(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == std::error_code{});
    CHECK(texture.valid());
    device.shutdown();
}

TEST_CASE("The null device gives a texture one bindless handle per sampler, the same one when the sampler comes back, and uploads no pixels", "[client][render][texture][sampler]") {
    TechEngine::NullRenderDevice device;
    std::array<TechEngine::TextureHandle, 2> textures;
    std::vector<std::uint64_t> handles;
    for (TechEngine::TextureHandle& texture: textures) {
        REQUIRE(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == std::error_code{});
        device.makeTextureResident(texture);
        for (std::size_t wrapU = 0; wrapU < TechEngine::GPU_TEXTURE_WRAP_COUNT; wrapU++) {
            for (std::size_t wrapV = 0; wrapV < TechEngine::GPU_TEXTURE_WRAP_COUNT; wrapV++) {
                for (std::size_t filter = 0; filter < TechEngine::GPU_TEXTURE_FILTER_COUNT; filter++) {
                    device.setTextureSampler(texture, TechEngine::GpuSampler{static_cast<TechEngine::GpuTextureWrap>(wrapU), static_cast<TechEngine::GpuTextureWrap>(wrapV), static_cast<TechEngine::GpuTextureFilter>(filter)});
                    handles.push_back(device.getBindlessHandle(texture));
                }
            }
        }
    }
    device.setTextureSampler(textures[0], TechEngine::GpuSampler{});
    const std::uint64_t returned = device.getBindlessHandle(textures[0]);
    const std::uint64_t first = handles.front();
    const std::size_t uploads = device.getPixelUploadCount();
    device.shutdown();

    CHECK(handles.size() == 2 * TechEngine::GPU_SAMPLER_COUNT);
    CHECK(std::ranges::count(handles, std::uint64_t{0}) == 0);
    std::ranges::sort(handles);
    CHECK(std::ranges::adjacent_find(handles) == handles.end());
    CHECK(returned == first);
    CHECK(uploads == 0);
}

TEST_CASE("A sampler set before makeTextureResident leaves the texture with no handle, and a multisampled or destroyed texture refuses one", "[client][render][texture][sampler]") {
    TechEngine::NullRenderDevice device;
    TechEngine::TextureHandle texture;
    TechEngine::TextureHandle multisampled;
    REQUIRE(device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture) == std::error_code{});
    REQUIRE(device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba8, 4), multisampled) == std::error_code{});
    const TechEngine::GpuSampler sampler{TechEngine::GpuTextureWrap::Clamp, TechEngine::GpuTextureWrap::Clamp, TechEngine::GpuTextureFilter::Nearest};

    device.setTextureSampler(texture, sampler);
    const std::uint64_t beforeResident = device.getBindlessHandle(texture);
    device.makeTextureResident(texture);
    const std::uint64_t afterResident = device.getBindlessHandle(texture);
    device.destroyTexture(texture);
    std::size_t checksAfterMultisampled = 0;
    std::size_t checksAfterDestroyed = 0;
    {
        const TechEngineTests::AssertHandlerGuard asserts;
        device.setTextureSampler(multisampled, sampler);
        checksAfterMultisampled = TechEngineTests::g_fired.size();
        device.setTextureSampler(texture, sampler);
        checksAfterDestroyed = TechEngineTests::g_fired.size();
    }
    device.shutdown();

    CHECK(beforeResident == 0);
    CHECK(afterResident != 0);
    CHECK(checksAfterMultisampled == 1);
    CHECK(checksAfterDestroyed == 2);
}

TEST_CASE("A program is a vertex and a fragment stage, or a compute stage alone, and any other mix is refused with InvalidRenderDescription and creates nothing", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    TechEngine::ProgramHandle graphics;
    TechEngine::ProgramHandle compute;
    const std::error_code graphicsError = device.createProgram({"vertex", "fragment"}, graphics);
    const std::error_code computeError = device.createProgram({"", "", "compute"}, compute);
    const std::size_t before = device.getLiveObjectCount();

    const std::array<TechEngine::ProgramDescription, 6> refused{
        TechEngine::ProgramDescription{"", "", ""},
        TechEngine::ProgramDescription{"vertex", "", ""},
        TechEngine::ProgramDescription{"", "fragment", ""},
        TechEngine::ProgramDescription{"vertex", "", "compute"},
        TechEngine::ProgramDescription{"", "fragment", "compute"},
        TechEngine::ProgramDescription{"vertex", "fragment", "compute"},
    };
    for (std::size_t i = 0; i < refused.size(); i++) {
        CAPTURE(i);
        TechEngine::ProgramHandle program;
        const std::error_code refusedError = device.createProgram(refused[i], program);
        CHECK(refusedError == TechEngine::ClientError::InvalidRenderDescription);
        CHECK_FALSE(program.valid());
    }

    CHECK(graphicsError == std::error_code{});
    CHECK(graphics.valid());
    CHECK(computeError == std::error_code{});
    CHECK(compute.valid());
    CHECK(before == 2);
    CHECK(device.getLiveObjectCount() == before);
}

TEST_CASE("A pipeline built on a compute program is refused with InvalidRenderDescription and creates nothing", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    NullDeviceScene scene;
    scene.create(device);
    REQUIRE(scene.error == std::error_code{});
    TechEngine::PipelineDescription description = scene.pipelineDescription();
    REQUIRE(device.createProgram({"", "", "compute"}, description.program) == std::error_code{});
    const std::size_t before = device.getLiveObjectCount();

    TechEngine::PipelineHandle pipeline;
    const std::error_code pipelineError = device.createPipeline(description, pipeline);

    CHECK(pipelineError == TechEngine::ClientError::InvalidRenderDescription);
    CHECK_FALSE(pipeline.valid());
    CHECK(device.getLiveObjectCount() == before);
}

TEST_CASE("Compute calls outside a compute pass, and passes that overlap, fire one check each and leave the open pass open", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    NullDeviceScene scene;
    scene.create(device);
    REQUIRE(scene.error == std::error_code{});
    TechEngine::ProgramHandle compute;
    REQUIRE(device.createProgram({"", "", "compute"}, compute) == std::error_code{});

    const TechEngineTests::AssertHandlerGuard asserts;
    const auto checksFired = [](const auto& call) {
        const std::size_t before = TechEngineTests::g_fired.size();
        call();
        return TechEngineTests::g_fired.size() - before;
    };
    const auto beginRender = [&] {
        device.beginRenderPass(scene.pass());
    };
    const auto endRender = [&] {
        device.endRenderPass();
    };
    const auto beginCompute = [&] {
        device.beginComputePass({});
    };
    const auto endCompute = [&] {
        device.endComputePass();
    };
    const auto dispatch = [&] {
        device.dispatch(compute, 1, 1, 1);
    };
    const auto barrier = [&] {
        device.memoryBarrier();
    };
    const auto bindPipeline = [&] {
        device.bindPipeline(scene.pipeline);
    };
    const auto draw = [&] {
        device.draw(3, 0);
    };

    CHECK(checksFired(dispatch) == 1);
    CHECK(checksFired(barrier) == 1);
    CHECK(checksFired(endCompute) == 1);

    CHECK(checksFired(beginRender) == 0);
    CHECK(checksFired(bindPipeline) == 0);
    CHECK(checksFired(beginCompute) == 1);
    CHECK(checksFired(dispatch) == 1);
    CHECK(checksFired(barrier) == 1);
    CHECK(checksFired(endCompute) == 1);
    CHECK(checksFired(draw) == 0);
    CHECK(checksFired(endRender) == 0);

    CHECK(checksFired(beginCompute) == 0);
    CHECK(checksFired(beginCompute) == 1);
    CHECK(checksFired(beginRender) == 1);
    CHECK(checksFired(bindPipeline) == 1);
    CHECK(checksFired(draw) == 1);
    CHECK(checksFired(endRender) == 1);
    CHECK(checksFired(dispatch) == 0);
    CHECK(checksFired(barrier) == 0);
    CHECK(checksFired(dispatch) == 0);
    CHECK(checksFired(endCompute) == 0);

    CHECK(checksFired(endCompute) == 1);
    CHECK(checksFired(beginRender) == 0);
    CHECK(checksFired(draw) == 1);
    CHECK(checksFired(endRender) == 0);
}

TEST_CASE("A dispatch of a stale or graphics program, or with a group count of 0 or past the limit on any axis, fires one check", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    TechEngine::ProgramHandle graphics;
    TechEngine::ProgramHandle compute;
    TechEngine::ProgramHandle stale;
    REQUIRE(device.createProgram({"vertex", "fragment"}, graphics) == std::error_code{});
    REQUIRE(device.createProgram({"", "", "compute"}, compute) == std::error_code{});
    REQUIRE(device.createProgram({"", "", "compute"}, stale) == std::error_code{});
    device.destroyProgram(stale);

    const TechEngineTests::AssertHandlerGuard asserts;
    const auto checksFired = [&](const TechEngine::ProgramHandle program, const std::uint32_t x, const std::uint32_t y, const std::uint32_t z) {
        const std::size_t before = TechEngineTests::g_fired.size();
        device.dispatch(program, x, y, z);
        return TechEngineTests::g_fired.size() - before;
    };
    constexpr std::uint32_t LIMIT = TechEngine::MAX_DISPATCH_GROUPS;
    device.beginComputePass({});

    CHECK(checksFired(compute, 1, 1, 1) == 0);
    CHECK(checksFired(compute, LIMIT, LIMIT, LIMIT) == 0);
    CHECK(checksFired(stale, 1, 1, 1) == 1);
    CHECK(checksFired({}, 1, 1, 1) == 1);
    CHECK(checksFired(graphics, 1, 1, 1) == 1);
    for (const std::uint32_t refused: {std::uint32_t{0}, LIMIT + 1, std::numeric_limits<std::uint32_t>::max()}) {
        CAPTURE(refused);
        CHECK(checksFired(compute, refused, 1, 1) == 1);
        CHECK(checksFired(compute, 1, refused, 1) == 1);
        CHECK(checksFired(compute, 1, 1, refused) == 1);
    }
    CHECK(checksFired(compute, 1, 1, 1) == 0);

    device.endComputePass();
    CHECK(TechEngineTests::g_fired.size() == 12);
}

TEST_CASE("Shutting down inside a compute pass closes it, so the next pass opens with no check", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    const TechEngineTests::AssertHandlerGuard asserts;

    device.beginComputePass({});
    device.shutdown();
    device.beginComputePass({});
    device.endComputePass();

    CHECK(TechEngineTests::g_fired.empty());
}

TEST_CASE("readBuffer on the null device fills zeros in the range it was given, and a stale handle or a range past the buffer is caught by a check and writes nothing", "[client][render][window]") {
    NullDeviceFixture fixture;
    TechEngine::NullRenderDevice& device = fixture.device;
    TechEngine::BufferHandle buffer;
    TechEngine::BufferHandle stale;
    REQUIRE(device.createBuffer({VERTEX_BYTES.size(), TechEngine::BufferUsage::Static, VERTEX_BYTES}, buffer) == std::error_code{});
    REQUIRE(device.createBuffer({VERTEX_BYTES.size(), TechEngine::BufferUsage::Static, VERTEX_BYTES}, stale) == std::error_code{});
    device.destroyBuffer(stale);
    const auto isAll = [](const std::span<const std::byte> bytes, const std::byte expected) {
        return std::ranges::all_of(bytes, [expected](const std::byte value) {
            return value == expected;
        });
    };
    std::array<std::byte, 36> whole{};
    std::array<std::byte, 8> tail{};
    std::array<std::byte, 8> untouched{};
    whole.fill(std::byte{0xFF});
    tail.fill(std::byte{0xFF});
    untouched.fill(std::byte{0xFF});

    const TechEngineTests::AssertHandlerGuard asserts;
    device.readBuffer(buffer, 0, whole);
    device.readBuffer(buffer, VERTEX_BYTES.size() - tail.size(), tail);
    device.readBuffer(buffer, VERTEX_BYTES.size(), {});
    const std::size_t afterInRange = TechEngineTests::g_fired.size();
    device.readBuffer(buffer, VERTEX_BYTES.size() - untouched.size() + 1, untouched);
    const std::size_t afterPastEnd = TechEngineTests::g_fired.size();
    device.readBuffer(buffer, std::numeric_limits<std::size_t>::max(), untouched);
    const std::size_t afterHugeOffset = TechEngineTests::g_fired.size();
    device.readBuffer(stale, 0, untouched);
    const std::size_t afterStale = TechEngineTests::g_fired.size();

    CHECK(isAll(whole, std::byte{0}));
    CHECK(isAll(tail, std::byte{0}));
    CHECK(afterInRange == 0);
    CHECK(afterPastEnd == 1);
    CHECK(afterHugeOffset == 2);
    CHECK(afterStale == 3);
    CHECK(isAll(untouched, std::byte{0xFF}));
}

TEST_CASE("A pass that clears after a pipeline that writes no colour opens and closes with no check on the null device", "[client][render][window]") {
    NullDeviceFixture fixture;
    NullDeviceScene scene;
    scene.create(fixture.device);
    REQUIRE(scene.error == std::error_code{});
    TechEngine::PipelineDescription colorlessDescription = scene.pipelineDescription();
    colorlessDescription.depth = TechEngine::DepthState{true, true, TechEngine::CompareOp::Less};
    colorlessDescription.writesColor = false;
    TechEngine::PipelineHandle colorless;
    REQUIRE(fixture.device.createPipeline(colorlessDescription, colorless) == std::error_code{});

    const TechEngineTests::AssertHandlerGuard asserts;
    for (const TechEngine::PipelineHandle pipeline: {colorless, scene.pipeline, colorless}) {
        TechEngine::RenderPassDescription pass = scene.pass();
        pass.colorLoad = TechEngine::LoadAction::Clear;
        pass.depthLoad = TechEngine::LoadAction::Clear;
        fixture.device.beginRenderPass(pass);
        fixture.device.bindPipeline(pipeline);
        fixture.device.bindVertexBuffer(0, scene.vertices, 0);
        fixture.device.bindIndexBuffer(scene.indices);
        fixture.device.drawIndexed(3, 0, 0);
        fixture.device.endRenderPass();
    }

    CHECK(TechEngineTests::g_fired.empty());
}
