#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <render/device/GlRenderDevice.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/buffer/Buffer.hpp>
#include <render/device/pass/ComputePass.hpp>
#include <render/device/pass/RenderPass.hpp>
#include <render/device/pipeline/Pipeline.hpp>
#include <render/device/pipeline/VertexLayout.hpp>
#include <render/device/program/Program.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <latch>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <vector>

static constexpr int TARGET_SIZE = 64;
static constexpr std::size_t IMAGE_BYTES = static_cast<std::size_t>(TARGET_SIZE) * TARGET_SIZE * 4;

static constexpr std::array<float, 9> TRIANGLE_VERTICES{-0.5F, -0.5F, 0.0F, 0.5F, -0.5F, 0.0F, 0.0F, 0.5F, 0.0F};
static constexpr std::array<std::uint32_t, 3> TRIANGLE_INDICES{0, 1, 2};

static constexpr const char* POSITION_VERTEX_SOURCE = R"(
    #version 460 core
    layout(location = 0) in vec3 position;
    void main() {
        gl_Position = vec4(position, 1.0);
    }
)";

static constexpr const char* WHITE_FRAGMENT_SOURCE = R"(
    #version 460 core
    out vec4 color;
    void main() {
        color = vec4(1.0);
    }
)";

static constexpr const char* STORAGE_FRAGMENT_SOURCE = R"(
    #version 460 core
    layout(std430, binding = 3) readonly buffer Tint {
        vec4 tint;
    };
    out vec4 color;
    void main() {
        color = tint;
    }
)";

static constexpr std::array<TechEngine::VertexAttribute, 1> POSITION_ATTRIBUTES{TechEngine::VertexAttribute{0, 0, TechEngine::VertexFormat::Float3, 0}};
static constexpr std::array<TechEngine::VertexBinding, 1> POSITION_BINDINGS{TechEngine::VertexBinding{0, static_cast<std::uint32_t>(3 * sizeof(float))}};

struct DevicePixel {
    unsigned char r = 0;
    unsigned char g = 0;
    unsigned char b = 0;
    unsigned char a = 0;

    bool operator==(const DevicePixel&) const = default;
};

static constexpr DevicePixel RED{255, 0, 0, 255};
static constexpr DevicePixel BLUE{0, 0, 255, 255};
static constexpr DevicePixel BLACK{0, 0, 0, 255};
static constexpr DevicePixel WHITE{255, 255, 255, 255};
static constexpr DevicePixel GREEN{0, 255, 0, 255};

using Image = std::vector<std::byte>;

static DevicePixel pixelAt(const Image& image, const int x, const int y) {
    const std::size_t at = (static_cast<std::size_t>(y) * TARGET_SIZE + static_cast<std::size_t>(x)) * 4;
    return DevicePixel{static_cast<unsigned char>(image[at]), static_cast<unsigned char>(image[at + 1]), static_cast<unsigned char>(image[at + 2]), static_cast<unsigned char>(image[at + 3])};
}

static std::size_t countPixels(const Image& image, const DevicePixel color) {
    std::size_t count = 0;
    for (int y = 0; y < TARGET_SIZE; y++) {
        for (int x = 0; x < TARGET_SIZE; x++) {
            if (pixelAt(image, x, y) == color) {
                count++;
            }
        }
    }
    return count;
}

template<typename Body>
static void runOnContext(const char* title, Body&& body) {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, title) == std::error_code{});
    bool loaded = false;
    {
        std::jthread worker([&] {
            window.makeContextCurrent();
            const TechEngine::GlProcLoader loader = window.processLoader();
            loaded = loader != nullptr && gladLoadGL(loader) != 0 && GLAD_GL_VERSION_4_6 != 0;
            if (loaded) {
                body();
            }
            window.releaseContext();
        });
    }
    REQUIRE(loaded);
}

struct DeviceTriangleScene {
    TechEngine::TextureHandle color;
    TechEngine::TextureHandle depth;
    TechEngine::RenderTargetHandle target;
    TechEngine::BufferHandle vertices;
    TechEngine::BufferHandle indices;
    TechEngine::ProgramHandle program;
    std::error_code error;

    void create(TechEngine::IRenderDevice& device, const char* fragmentSource) {
        const std::error_code colorError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, color);
        const std::error_code depthError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, depth);
        const std::error_code targetError = device.createRenderTarget({color, depth}, target);
        const std::error_code vertexError = device.createBuffer({sizeof(TRIANGLE_VERTICES), TechEngine::BufferUsage::Static, std::as_bytes(std::span{TRIANGLE_VERTICES})}, vertices);
        const std::error_code indexError = device.createBuffer({sizeof(TRIANGLE_INDICES), TechEngine::BufferUsage::Static, std::as_bytes(std::span{TRIANGLE_INDICES})}, indices);
        const std::error_code programError = device.createProgram({POSITION_VERTEX_SOURCE, fragmentSource}, program);
        for (const std::error_code& step: {colorError, depthError, targetError, vertexError, indexError, programError}) {
            if (step && !error) {
                error = step;
            }
        }
    }

    TechEngine::PipelineDescription pipeline() const {
        TechEngine::PipelineDescription description;
        description.program = program;
        description.vertexLayout = TechEngine::VertexLayout{POSITION_ATTRIBUTES, POSITION_BINDINGS};
        return description;
    }

    void draw(TechEngine::IRenderDevice& device, const TechEngine::PipelineHandle pipeline, const float clearDepth = 1.0F) const {
        TechEngine::RenderPassDescription pass;
        pass.target = target;
        pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
        pass.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
        pass.clearDepth = clearDepth;
        device.beginRenderPass(pass);
        device.bindPipeline(pipeline);
        device.bindVertexBuffer(0, vertices, 0);
        device.bindIndexBuffer(indices);
        device.drawIndexed(3, 0, 0);
        device.endRenderPass();
    }

    Image read(const TechEngine::IRenderDevice& device) const {
        Image image(IMAGE_BYTES);
        device.readTexture(color, 0, 0, image);
        return image;
    }
};

TEST_CASE("The device creates and destroys each kind of object, and shutdown frees what is left", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    std::error_code dynamicError;
    std::size_t created = 0;
    std::size_t afterDestroy = 0;
    std::size_t afterShutdown = 0;
    std::size_t afterSecondShutdown = 0;
    bool handlesValid = false;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device lifetime test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::PipelineHandle pipeline;
        pipelineError = device.createPipeline(scene.pipeline(), pipeline);
        TechEngine::BufferHandle dynamic;
        dynamicError = device.createBuffer({256, TechEngine::BufferUsage::Dynamic, {}}, dynamic);
        handlesValid = scene.color.valid() && scene.depth.valid() && scene.target.valid() && scene.vertices.valid() && scene.indices.valid() && scene.program.valid() && pipeline.valid() && dynamic.valid();
        created = device.getLiveObjectCount();

        device.destroyPipeline(pipeline);
        device.destroyBuffer(dynamic);
        afterDestroy = device.getLiveObjectCount();

        device.shutdown();
        afterShutdown = device.getLiveObjectCount();
        device.shutdown();
        afterSecondShutdown = device.getLiveObjectCount();
        error = glGetError();
    });

    CHECK(setupError == std::error_code{});
    CHECK(pipelineError == std::error_code{});
    CHECK(dynamicError == std::error_code{});
    CHECK(handlesValid);
    CHECK(created == 8);
    CHECK(afterDestroy == 6);
    CHECK(afterShutdown == 0);
    CHECK(afterSecondShutdown == 0);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A description the device cannot build is refused with InvalidRenderDescription and creates nothing", "[client][render][window][gpu]") {
    std::vector<std::error_code> results;
    bool anyHandleSet = false;
    std::size_t before = 0;
    std::size_t after = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device description test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::ProgramHandle program;
        const std::error_code programError = device.createProgram({POSITION_VERTEX_SOURCE, WHITE_FRAGMENT_SOURCE}, program);
        TechEngine::TextureHandle small;
        const std::error_code smallError = device.createTexture({32, 32, 1, TechEngine::GpuTextureFormat::Rgba8}, small);
        TechEngine::TextureHandle color;
        const std::error_code colorError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, color);
        TechEngine::TextureHandle depth;
        const std::error_code depthError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, depth);
        TechEngine::TextureHandle stale;
        const std::error_code staleError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, stale);
        device.destroyTexture(stale);
        if (programError || smallError || colorError || depthError || staleError) {
            results.push_back(programError ? programError : smallError ? smallError : colorError ? colorError : depthError ? depthError : staleError);
            device.shutdown();
            return;
        }
        before = device.getLiveObjectCount();

        const std::array<std::byte, 8> bytes{};
        TechEngine::BufferHandle buffer;
        results.push_back(device.createBuffer({0, TechEngine::BufferUsage::Dynamic, {}}, buffer));
        results.push_back(device.createBuffer({16, TechEngine::BufferUsage::Static, {}}, buffer));
        results.push_back(device.createBuffer({16, TechEngine::BufferUsage::Static, bytes}, buffer));
        anyHandleSet = anyHandleSet || buffer.valid();

        TechEngine::TextureHandle texture;
        results.push_back(device.createTexture({0, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture));
        results.push_back(device.createTexture({TARGET_SIZE, -1, 1, TechEngine::GpuTextureFormat::Rgba8}, texture));
        results.push_back(device.createTexture({TARGET_SIZE, TARGET_SIZE, 0, TechEngine::GpuTextureFormat::Rgba8}, texture));
        anyHandleSet = anyHandleSet || texture.valid();

        TechEngine::PipelineHandle pipeline;
        TechEngine::PipelineDescription staleProgram;
        staleProgram.vertexLayout = TechEngine::VertexLayout{POSITION_ATTRIBUTES, POSITION_BINDINGS};
        results.push_back(device.createPipeline(staleProgram, pipeline));

        const std::array<TechEngine::VertexBinding, 1> tooHigh{TechEngine::VertexBinding{TechEngine::MAX_VERTEX_BINDINGS, 12}};
        const std::array<TechEngine::VertexAttribute, 1> onTooHigh{TechEngine::VertexAttribute{0, TechEngine::MAX_VERTEX_BINDINGS, TechEngine::VertexFormat::Float3, 0}};
        TechEngine::PipelineDescription bindingPastLimit;
        bindingPastLimit.program = program;
        bindingPastLimit.vertexLayout = TechEngine::VertexLayout{onTooHigh, tooHigh};
        results.push_back(device.createPipeline(bindingPastLimit, pipeline));

        const std::array<TechEngine::VertexAttribute, 1> undeclared{TechEngine::VertexAttribute{0, 1, TechEngine::VertexFormat::Float3, 0}};
        TechEngine::PipelineDescription undeclaredBinding;
        undeclaredBinding.program = program;
        undeclaredBinding.vertexLayout = TechEngine::VertexLayout{undeclared, POSITION_BINDINGS};
        results.push_back(device.createPipeline(undeclaredBinding, pipeline));
        anyHandleSet = anyHandleSet || pipeline.valid();

        TechEngine::RenderTargetHandle target;
        results.push_back(device.createRenderTarget({small, depth}, target));
        results.push_back(device.createRenderTarget({depth, TechEngine::TextureHandle{}}, target));
        results.push_back(device.createRenderTarget({color, color}, target));
        results.push_back(device.createRenderTarget({stale, depth}, target));
        anyHandleSet = anyHandleSet || target.valid();

        after = device.getLiveObjectCount();
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(results.size() == 13);
    for (const std::error_code& result: results) {
        CHECK(result == TechEngine::ClientError::InvalidRenderDescription);
    }
    CHECK_FALSE(anyHandleSet);
    CHECK(after == before);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A shader that fails to compile or link returns its own error and creates nothing", "[client][render][window][gpu]") {
    std::error_code vertexError;
    std::error_code fragmentError;
    std::error_code computeError;
    std::error_code linkError;
    std::error_code recoveredError;
    std::error_code recoveredComputeError;
    bool failedHandleSet = false;
    std::size_t afterFailures = 0;
    std::size_t afterRecovery = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device shader test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::ProgramHandle program;
        vertexError = device.createProgram({"#version 460 core\ninvalid shader source", WHITE_FRAGMENT_SOURCE}, program);
        fragmentError = device.createProgram({POSITION_VERTEX_SOURCE, "#version 460 core\ninvalid shader source"}, program);
        computeError = device.createProgram({"", "", "#version 460 core\ninvalid shader source"}, program);
        linkError = device.createProgram({"#version 460 core\nout vec3 mismatch; void main() { mismatch = vec3(1.0); gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }", "#version 460 core\nin vec4 mismatch; out vec4 color; void main() { color = mismatch; }"}, program);
        failedHandleSet = program.valid();
        afterFailures = device.getLiveObjectCount();
        recoveredError = device.createProgram({POSITION_VERTEX_SOURCE, WHITE_FRAGMENT_SOURCE}, program);
        TechEngine::ProgramHandle compute;
        recoveredComputeError = device.createProgram({"", "", "#version 460 core\nlayout(local_size_x = 1) in; void main() {}"}, compute);
        afterRecovery = device.getLiveObjectCount();
        device.shutdown();
        error = glGetError();
    });

    CHECK(vertexError == TechEngine::ClientError::ShaderCompileFailed);
    CHECK(fragmentError == TechEngine::ClientError::ShaderCompileFailed);
    CHECK(computeError == TechEngine::ClientError::ShaderCompileFailed);
    CHECK(linkError == TechEngine::ClientError::ShaderLinkFailed);
    CHECK_FALSE(failedHandleSet);
    CHECK(afterFailures == 0);
    CHECK(recoveredError == std::error_code{});
    CHECK(recoveredComputeError == std::error_code{});
    CHECK(afterRecovery == 2);
    CHECK(error == GL_NO_ERROR);
}

static std::string labelOf(const unsigned int identifier, const unsigned int name) {
    std::array<char, 64> text{};
    int length = 0;
    glGetObjectLabel(identifier, name, static_cast<int>(text.size()), &length, text.data());
    return std::string(text.data(), static_cast<std::size_t>(length));
}

static std::string labelOfStorageBinding(const std::uint32_t binding) {
    int buffer = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, binding, &buffer);
    return labelOf(GL_BUFFER, static_cast<unsigned int>(buffer));
}

TEST_CASE("A texture's debug name becomes its GL label at one sample, at four and on a cube, and an unnamed texture has none", "[client][render][window][gpu]") {
    std::array<TechEngine::TextureDescription, 4> descriptions;
    for (TechEngine::TextureDescription& description: descriptions) {
        description.width = TARGET_SIZE;
        description.height = TARGET_SIZE;
        description.format = TechEngine::GpuTextureFormat::Rgba16F;
    }
    // A view into a longer string, so a label that reads past the view's end is caught.
    descriptions[0].debugName = std::string_view{"Named texture and more"}.substr(0, 13);
    descriptions[1].debugName = "Named multisampled";
    descriptions[1].samples = 4;
    descriptions[2].debugName = "Named cube";
    descriptions[2].type = TechEngine::GpuTextureType::Cube;

    std::array<std::error_code, 4> createErrors;
    std::array<std::string, 4> labels;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device texture names test", [&] {
        TechEngine::GlRenderDevice device;
        for (std::size_t i = 0; i < descriptions.size(); i++) {
            TechEngine::TextureHandle texture;
            createErrors[i] = device.createTexture(descriptions[i], texture);
            if (!createErrors[i]) {
                labels[i] = labelOf(GL_TEXTURE, static_cast<unsigned int>(device.getNativeTexture(texture)));
            }
        }
        device.shutdown();
        error = glGetError();
    });

    for (const std::error_code& createError: createErrors) {
        CHECK(createError == std::error_code{});
    }
    CHECK(labels[0] == "Named texture");
    CHECK(labels[1] == "Named multisampled");
    CHECK(labels[2] == "Named cube");
    CHECK(labels[3].empty());
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A buffer's debug name becomes its GL label, and each pass opens one debug group that its end closes", "[client][render][window][gpu]") {
    constexpr std::uint32_t BINDING = 3;
    std::error_code setupError;
    std::string namedLabel;
    std::string unnamedLabel;
    int depthBefore = -1;
    int depthInNamedPass = -1;
    int depthInUnnamedPass = -1;
    int depthAfter = -1;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device debug names test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::BufferHandle named;
        if (!setupError) {
            TechEngine::BufferDescription description;
            description.size = 64;
            description.usage = TechEngine::BufferUsage::Dynamic;
            description.debugName = "Named buffer";
            setupError = device.createBuffer(description, named);
        }
        if (!setupError) {
            device.bindStorageBuffer(BINDING, named, 0, 64);
            namedLabel = labelOfStorageBinding(BINDING);
            device.bindStorageBuffer(BINDING, scene.vertices, 0, sizeof(TRIANGLE_VERTICES));
            unnamedLabel = labelOfStorageBinding(BINDING);

            TechEngine::RenderPassDescription pass;
            pass.target = scene.target;
            pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
            pass.debugName = "Named pass";
            glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthBefore);
            device.beginRenderPass(pass);
            glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthInNamedPass);
            device.endRenderPass();
            pass.debugName = {};
            device.beginRenderPass(pass);
            glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthInUnnamedPass);
            device.endRenderPass();
            glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthAfter);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    CHECK(namedLabel == "Named buffer");
    CHECK(unnamedLabel.empty());
    CHECK(depthInNamedPass == depthBefore + 1);
    CHECK(depthInUnnamedPass == depthBefore + 1);
    CHECK(depthAfter == depthBefore);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A pass clears only its extent, and a Load pass keeps what the target held", "[client][render][window][gpu]") {
    std::error_code setupError;
    Image cleared;
    Image corner;
    Image loadedAgain;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device pass test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        if (!setupError) {
            TechEngine::RenderPassDescription red;
            red.target = scene.target;
            red.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
            red.clearColor = {1.0F, 0.0F, 0.0F, 1.0F};
            device.beginRenderPass(red);
            device.endRenderPass();
            cleared = scene.read(device);

            TechEngine::RenderPassDescription blue = red;
            blue.extent = TechEngine::RenderExtent{16, 16};
            blue.clearColor = {0.0F, 0.0F, 1.0F, 1.0F};
            device.beginRenderPass(blue);
            device.endRenderPass();
            corner = scene.read(device);

            TechEngine::RenderPassDescription keep = red;
            keep.colorLoad = TechEngine::LoadAction::Load;
            device.beginRenderPass(keep);
            device.endRenderPass();
            loadedAgain = scene.read(device);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    CHECK(countPixels(cleared, RED) == static_cast<std::size_t>(TARGET_SIZE * TARGET_SIZE));
    CHECK(countPixels(corner, BLUE) == 16 * 16);
    CHECK(countPixels(corner, RED) == static_cast<std::size_t>(TARGET_SIZE * TARGET_SIZE - 16 * 16));
    CHECK(pixelAt(corner, 0, 0) == BLUE);
    CHECK(pixelAt(corner, 15, 15) == BLUE);
    CHECK(pixelAt(corner, 16, 16) == RED);
    const bool loadKeptTheImage = loadedAgain == corner;
    CHECK(loadKeptTheImage);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A triangle draws through a pipeline, its buffers and a pass", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    Image first;
    Image second;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device triangle test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::PipelineHandle pipeline;
        pipelineError = device.createPipeline(scene.pipeline(), pipeline);
        if (!setupError && !pipelineError) {
            scene.draw(device, pipeline);
            first = scene.read(device);
            scene.draw(device, pipeline);
            second = scene.read(device);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(pipelineError == std::error_code{});
    const std::size_t white = countPixels(first, WHITE);
    CHECK(white > 0);
    CHECK(white < static_cast<std::size_t>(TARGET_SIZE * TARGET_SIZE) / 2);
    CHECK(white + countPixels(first, BLACK) == static_cast<std::size_t>(TARGET_SIZE * TARGET_SIZE));
    CHECK(pixelAt(first, TARGET_SIZE / 2, TARGET_SIZE / 2) == WHITE);
    CHECK(pixelAt(first, 0, 0) == BLACK);
    CHECK(pixelAt(first, TARGET_SIZE - 1, TARGET_SIZE - 1) == BLACK);
    const bool redrawIsIdentical = second == first;
    CHECK(redrawIsIdentical);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("Each pipeline carries its own raster and depth state, bound whole", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    std::size_t culled = 0;
    std::size_t drawnAfterCull = 0;
    std::size_t culledAgain = 0;
    std::size_t depthRejected = 0;
    std::size_t depthIgnored = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device pipeline state test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;

        TechEngine::PipelineDescription plainDescription = scene.pipeline();
        TechEngine::PipelineDescription cullingDescription = scene.pipeline();
        cullingDescription.cull = TechEngine::CullMode::Back;
        cullingDescription.frontFace = TechEngine::FrontFace::Clockwise;
        TechEngine::PipelineDescription depthDescription = scene.pipeline();
        depthDescription.depth = TechEngine::DepthState{true, true, TechEngine::CompareOp::Less};

        TechEngine::PipelineHandle plain;
        TechEngine::PipelineHandle culling;
        TechEngine::PipelineHandle depthTested;
        const std::error_code plainError = device.createPipeline(plainDescription, plain);
        const std::error_code cullingError = device.createPipeline(cullingDescription, culling);
        const std::error_code depthError = device.createPipeline(depthDescription, depthTested);
        pipelineError = plainError ? plainError : cullingError ? cullingError : depthError;

        if (!setupError && !pipelineError) {
            scene.draw(device, culling);
            culled = countPixels(scene.read(device), WHITE);
            scene.draw(device, plain);
            drawnAfterCull = countPixels(scene.read(device), WHITE);
            scene.draw(device, culling);
            culledAgain = countPixels(scene.read(device), WHITE);
            scene.draw(device, depthTested, 0.0F);
            depthRejected = countPixels(scene.read(device), WHITE);
            scene.draw(device, plain, 0.0F);
            depthIgnored = countPixels(scene.read(device), WHITE);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(pipelineError == std::error_code{});
    CHECK(culled == 0);
    CHECK(drawnAfterCull > 0);
    CHECK(culledAgain == 0);
    CHECK(depthRejected == 0);
    CHECK(depthIgnored == drawnAfterCull);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A Line pipeline draws only a triangle's edges, and a Solid pipeline bound after it fills the triangle again", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    std::size_t solid = 0;
    std::size_t lines = 0;
    std::size_t solidAfterLines = 0;
    DevicePixel lineCenter;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device fill mode test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;

        const TechEngine::PipelineDescription solidDescription = scene.pipeline();
        TechEngine::PipelineDescription lineDescription = scene.pipeline();
        lineDescription.fill = TechEngine::FillMode::Line;

        TechEngine::PipelineHandle solidPipeline;
        TechEngine::PipelineHandle linePipeline;
        const std::error_code solidError = device.createPipeline(solidDescription, solidPipeline);
        const std::error_code lineError = device.createPipeline(lineDescription, linePipeline);
        pipelineError = solidError ? solidError : lineError;

        if (!setupError && !pipelineError) {
            scene.draw(device, solidPipeline);
            solid = countPixels(scene.read(device), WHITE);
            scene.draw(device, linePipeline);
            const Image lineImage = scene.read(device);
            lines = countPixels(lineImage, WHITE);
            lineCenter = pixelAt(lineImage, TARGET_SIZE / 2, TARGET_SIZE / 2);
            scene.draw(device, solidPipeline);
            solidAfterLines = countPixels(scene.read(device), WHITE);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(pipelineError == std::error_code{});
    CHECK(solid > 0);
    CHECK(lines > 0);
    CHECK(lines < solid);
    CHECK(lineCenter == BLACK);
    CHECK(solidAfterLines == solid);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A storage buffer binds at its binding, and a Dynamic buffer's update reaches the next draw", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    std::error_code tintError;
    DevicePixel before;
    DevicePixel after;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device storage buffer test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, STORAGE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::PipelineHandle pipeline;
        pipelineError = device.createPipeline(scene.pipeline(), pipeline);
        const std::array<float, 4> green{0.0F, 1.0F, 0.0F, 1.0F};
        const std::array<float, 4> red{1.0F, 0.0F, 0.0F, 1.0F};
        TechEngine::BufferHandle tint;
        tintError = device.createBuffer({sizeof(green), TechEngine::BufferUsage::Dynamic, std::as_bytes(std::span{green})}, tint);

        if (!setupError && !pipelineError && !tintError) {
            device.bindStorageBuffer(3, tint, 0, sizeof(green));
            scene.draw(device, pipeline);
            before = pixelAt(scene.read(device), TARGET_SIZE / 2, TARGET_SIZE / 2);
            device.updateBuffer(tint, 0, std::as_bytes(std::span{red}));
            scene.draw(device, pipeline);
            after = pixelAt(scene.read(device), TARGET_SIZE / 2, TARGET_SIZE / 2);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(pipelineError == std::error_code{});
    REQUIRE(tintError == std::error_code{});
    CHECK(before == GREEN);
    CHECK(after == RED);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("readTexture returns Rgba16F as floats and Depth32F as one float per pixel", "[client][render][window][gpu]") {
    constexpr int SIZE = 8;
    constexpr std::size_t PIXELS = static_cast<std::size_t>(SIZE) * SIZE;
    std::error_code setupError;
    std::vector<std::byte> colorBytes(PIXELS * TechEngine::getReadBytesPerPixel(TechEngine::GpuTextureFormat::Rgba16F));
    std::vector<std::byte> depthBytes(PIXELS * TechEngine::getReadBytesPerPixel(TechEngine::GpuTextureFormat::Depth32F));
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device read formats test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle color;
        TechEngine::TextureHandle depth;
        TechEngine::RenderTargetHandle target;
        const std::error_code colorError = device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Rgba16F}, color);
        const std::error_code depthError = device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, depth);
        const std::error_code targetError = device.createRenderTarget({color, depth}, target);
        setupError = colorError ? colorError : depthError ? depthError : targetError;
        if (!setupError) {
            TechEngine::RenderPassDescription pass;
            pass.target = target;
            pass.extent = TechEngine::RenderExtent{SIZE, SIZE};
            pass.clearColor = {0.25F, 0.5F, 2.0F, 1.0F};
            pass.clearDepth = 0.75F;
            pass.depthStore = TechEngine::StoreAction::Store;
            device.beginRenderPass(pass);
            device.endRenderPass();
            device.readTexture(color, 0, 0, colorBytes);
            device.readTexture(depth, 0, 0, depthBytes);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    CHECK(colorBytes.size() == PIXELS * 16);
    CHECK(depthBytes.size() == PIXELS * 4);
    bool colorMatches = true;
    bool depthMatches = true;
    for (std::size_t i = 0; i < PIXELS; i++) {
        std::array<float, 4> rgba{};
        std::memcpy(rgba.data(), colorBytes.data() + i * 16, 16);
        colorMatches = colorMatches && rgba[0] == 0.25F && rgba[1] == 0.5F && rgba[2] == 2.0F && rgba[3] == 1.0F;
        float value = 0.0F;
        std::memcpy(&value, depthBytes.data() + i * 4, 4);
        depthMatches = depthMatches && value == 0.75F;
    }
    CHECK(colorMatches);
    CHECK(depthMatches);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A stale handle or a call out of order is caught by a check and reaches no GL call", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::vector<std::size_t> firedAfterEachStep;
    std::uint64_t staleNative = 1;
    unsigned int error = GL_NO_ERROR;
    const TechEngineTests::AssertHandlerGuard asserts;
    runOnContext("Device misuse test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::PipelineHandle pipeline;
        const std::error_code pipelineError = device.createPipeline(scene.pipeline(), pipeline);
        if (setupError || pipelineError) {
            device.shutdown();
            return;
        }
        const auto record = [&] {
            firedAfterEachStep.push_back(TechEngineTests::g_fired.size());
        };
        record();

        device.bindPipeline(pipeline);
        record();
        device.endRenderPass();
        record();
        const std::array<float, 4> bytes{};
        device.updateBuffer(scene.vertices, 0, std::as_bytes(std::span{bytes}));
        record();

        TechEngine::RenderPassDescription pass;
        pass.target = scene.target;
        pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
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
        device.bindPipeline(pipeline);
        device.bindIndexBuffer(stale);
        record();
        device.endRenderPass();

        TechEngine::TextureHandle staleTexture;
        const std::error_code textureError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, staleTexture);
        if (!textureError) {
            device.destroyTexture(staleTexture);
            staleNative = device.getNativeTexture(staleTexture);
        }
        record();

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(firedAfterEachStep.size() == 13);
    CHECK(firedAfterEachStep[0] == 0);
    CHECK(firedAfterEachStep[1] == 1);
    CHECK(firedAfterEachStep[2] == 2);
    CHECK(firedAfterEachStep[3] == 3);
    CHECK(firedAfterEachStep[4] == 3);
    CHECK(firedAfterEachStep[5] == 4);
    CHECK(firedAfterEachStep[6] == 5);
    CHECK(firedAfterEachStep[7] == 5);
    CHECK(firedAfterEachStep[8] == firedAfterEachStep[7] + 1);
    CHECK(firedAfterEachStep[9] == firedAfterEachStep[8]);
    CHECK(firedAfterEachStep[10] == firedAfterEachStep[9] + 1);
    CHECK(firedAfterEachStep[11] == firedAfterEachStep[10] + 1);
    CHECK(firedAfterEachStep[12] == firedAfterEachStep[11] + 1);
    CHECK(staleNative == 0);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A storage or uniform bind with a stale handle or a range past the buffer is caught by a check and binds nothing", "[client][render][window][gpu]") {
    std::error_code createError;
    std::vector<std::size_t> firedAfterEachStep;
    int storageBound = 0;
    int storageRefused = 0;
    int uniformRefused = 0;
    int staleStorage = 0;
    int staleUniform = 0;
    unsigned int error = GL_NO_ERROR;
    const TechEngineTests::AssertHandlerGuard asserts;
    runOnContext("Device buffer range test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::BufferHandle buffer;
        createError = device.createBuffer({16, TechEngine::BufferUsage::Dynamic, {}}, buffer);
        if (createError) {
            device.shutdown();
            return;
        }
        const auto record = [&] {
            firedAfterEachStep.push_back(TechEngineTests::g_fired.size());
        };

        device.bindStorageBuffer(0, buffer, 0, 16);
        record();
        device.bindStorageBuffer(1, buffer, 8, 16);
        record();
        device.bindUniformBuffer(1, buffer, 17, 0);
        record();
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 0, &storageBound);
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 1, &storageRefused);
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 1, &uniformRefused);

        device.destroyBuffer(buffer);
        device.bindStorageBuffer(2, buffer, 0, 16);
        record();
        device.bindUniformBuffer(2, buffer, 0, 16);
        record();
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 2, &staleStorage);
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 2, &staleUniform);

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(createError == std::error_code{});
    REQUIRE(firedAfterEachStep.size() == 5);
    CHECK(firedAfterEachStep[0] == 0);
    CHECK(firedAfterEachStep[1] == 1);
    CHECK(firedAfterEachStep[2] == 2);
    CHECK(firedAfterEachStep[3] == 3);
    CHECK(firedAfterEachStep[4] == 4);
    CHECK(storageBound != 0);
    CHECK(storageRefused == 0);
    CHECK(uniformRefused == 0);
    CHECK(staleStorage == 0);
    CHECK(staleUniform == 0);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("An asset texture takes every level, is made resident once, and is refused as a render target's colour", "[client][render][window][gpu]") {
    const TechEngineTests::AssertHandlerGuard guard;
    constexpr int SIZE = 8;
    constexpr int LEVELS = 4;
    constexpr std::size_t BC7_BLOCK_BYTES = 16;
    std::error_code createError;
    std::error_code targetError;
    std::uint64_t handleBeforeResidency = 1;
    std::uint64_t handle = 0;
    std::uint64_t handleAfterSecondCall = 0;
    bool resident = false;
    std::size_t checksAfterUpload = 0;
    std::size_t checksAfterBadLevel = 0;
    std::size_t checksAfterBadSize = 0;
    std::size_t checksAfterBadFormat = 0;
    std::size_t checksAfterSecondCall = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device asset texture test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle texture;
        createError = device.createTexture({SIZE, SIZE, LEVELS, TechEngine::GpuTextureFormat::Bc7Srgb}, texture);
        if (!createError) {
            for (std::uint32_t level = 0; level < LEVELS; level++) {
                const int side = std::max(1, SIZE >> level);
                const std::size_t blocks = static_cast<std::size_t>((side + 3) / 4) * static_cast<std::size_t>((side + 3) / 4);
                const std::vector<std::byte> bytes(blocks * BC7_BLOCK_BYTES);
                device.updateTexture(texture, level, bytes);
            }
            checksAfterUpload = TechEngineTests::g_fired.size();
            const std::vector<std::byte> block(BC7_BLOCK_BYTES);
            device.updateTexture(texture, LEVELS, block);
            checksAfterBadLevel = TechEngineTests::g_fired.size();
            device.updateTexture(texture, 0, {});
            checksAfterBadSize = TechEngineTests::g_fired.size();
            TechEngine::TextureHandle runtimeTexture;
            device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, runtimeTexture);
            device.updateTexture(runtimeTexture, 0, std::vector<std::byte>(SIZE * SIZE * 4));
            checksAfterBadFormat = TechEngineTests::g_fired.size();
            device.destroyTexture(runtimeTexture);
            handleBeforeResidency = device.getBindlessHandle(texture);
            device.makeTextureResident(texture);
            handle = device.getBindlessHandle(texture);
            resident = handle != 0 && glIsTextureHandleResidentARB(handle) == GL_TRUE;
            device.makeTextureResident(texture);
            checksAfterSecondCall = TechEngineTests::g_fired.size();
            handleAfterSecondCall = device.getBindlessHandle(texture);
            TechEngine::RenderTargetHandle target;
            targetError = device.createRenderTarget({texture, TechEngine::TextureHandle{}}, target);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(createError == std::error_code{});
    CHECK(checksAfterUpload == 0);
    CHECK(checksAfterBadLevel == 1);
    CHECK(checksAfterBadSize == 2);
    CHECK(checksAfterBadFormat == 3);
    CHECK(handleBeforeResidency == 0);
    CHECK(resident);
    CHECK(checksAfterSecondCall == 4);
    CHECK(handleAfterSecondCall == handle);
    CHECK(targetError == TechEngine::ClientError::InvalidRenderDescription);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A signalled frame is reported complete once the GPU has finished it, and shutdown starts the count again", "[client][render][window][gpu]") {
    std::uint64_t beforeAny = 99;
    std::uint64_t afterFirst = 0;
    std::uint64_t afterThird = 0;
    std::uint64_t afterShutdown = 99;
    std::uint64_t afterRestart = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device frame fence test", [&] {
        TechEngine::GlRenderDevice device;
        beforeAny = device.getCompletedFrame();
        device.signalFrame(1);
        glFinish();
        afterFirst = device.getCompletedFrame();
        device.signalFrame(2);
        device.signalFrame(3);
        glFinish();
        afterThird = device.getCompletedFrame();

        device.signalFrame(4);
        device.shutdown();
        afterShutdown = device.getCompletedFrame();
        device.signalFrame(1);
        glFinish();
        afterRestart = device.getCompletedFrame();
        device.shutdown();
        error = glGetError();
    });

    CHECK(beforeAny == 0);
    CHECK(afterFirst == 1);
    CHECK(afterThird == 3);
    CHECK(afterShutdown == 0);
    CHECK(afterRestart == 1);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("Signalling a frame that does not rise is caught by a check and inserts no fence", "[client][render][window][gpu]") {
    const TechEngineTests::AssertHandlerGuard guard;
    std::size_t checksAfterRising = 99;
    std::size_t checksAfterRepeat = 0;
    std::size_t checksAfterLower = 0;
    std::uint64_t completed = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device frame fence misuse test", [&] {
        TechEngine::GlRenderDevice device;
        device.signalFrame(1);
        device.signalFrame(2);
        checksAfterRising = TechEngineTests::g_fired.size();
        device.signalFrame(2);
        checksAfterRepeat = TechEngineTests::g_fired.size();
        device.signalFrame(1);
        checksAfterLower = TechEngineTests::g_fired.size();
        glFinish();
        completed = device.getCompletedFrame();
        device.shutdown();
        error = glGetError();
    });

    CHECK(checksAfterRising == 0);
    CHECK(checksAfterRepeat == 1);
    CHECK(checksAfterLower == 2);
    CHECK(completed == 2);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("IRenderDevice is an interface that the GL device implements", "[client][render]") {
    STATIC_REQUIRE(std::is_abstract_v<TechEngine::IRenderDevice>);
    STATIC_REQUIRE(std::has_virtual_destructor_v<TechEngine::IRenderDevice>);
    STATIC_REQUIRE(std::is_base_of_v<TechEngine::IRenderDevice, TechEngine::GlRenderDevice>);
}

TEST_CASE("The GL device claims the window's context and loads GL at start, and releases the context at shutdown", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Device start test") == std::error_code{});

    std::error_code startError;
    std::error_code bufferError;
    bool versionQueried = false;
    std::size_t afterShutdown = 99;
    bool claimedElsewhere = false;
    std::latch released{1};
    std::latch checked{1};
    {
        std::jthread owner([&] {
            TechEngine::GlRenderDevice device;
            startError = device.start(window);
            if (!startError) {
                versionQueried = glGetString(GL_VERSION) != nullptr;
                TechEngine::BufferHandle buffer;
                bufferError = device.createBuffer({256, TechEngine::BufferUsage::Dynamic, {}}, buffer);
                device.setVSync(false);
                device.present();
            }
            device.shutdown();
            afterShutdown = device.getLiveObjectCount();
            released.count_down();
            checked.wait();
        });
        released.wait();
        {
            std::jthread other([&] {
                window.makeContextCurrent();
                claimedElsewhere = glGetString(GL_VERSION) != nullptr;
                window.releaseContext();
            });
        }
        checked.count_down();
    }

    REQUIRE(startError == std::error_code{});
    CHECK(versionQueried);
    CHECK(bufferError == std::error_code{});
    CHECK(afterShutdown == 0);
    CHECK(claimedElsewhere);
}

TEST_CASE("The GL device refuses a window that is not open with RendererStartFailed and leaves no context claimed", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;

    std::error_code startError;
    std::size_t afterShutdown = 99;
    {
        std::jthread worker([&] {
            TechEngine::GlRenderDevice device;
            startError = device.start(window);
            device.shutdown();
            afterShutdown = device.getLiveObjectCount();
        });
    }

    CHECK(startError == TechEngine::ClientError::RendererStartFailed);
    CHECK(afterShutdown == 0);
}

TEST_CASE("Shutting down a device that never started leaves the caller's context current", "[client][render][window][gpu]") {
    bool currentAfterShutdown = false;
    runOnContext("Device unstarted shutdown test", [&] {
        TechEngine::GlRenderDevice device;
        device.shutdown();
        currentAfterShutdown = glGetString(GL_VERSION) != nullptr;
    });

    CHECK(currentAfterShutdown);
}

TEST_CASE("Setting vsync or presenting before start is caught by a check", "[client][render]") {
    const TechEngineTests::AssertHandlerGuard guard;
    TechEngine::GlRenderDevice device;
    device.setVSync(true);
    const std::size_t checksAfterVSync = TechEngineTests::g_fired.size();
    device.present();
    const std::size_t checksAfterPresent = TechEngineTests::g_fired.size();

    CHECK(checksAfterVSync == 1);
    CHECK(checksAfterPresent == 2);
}

TEST_CASE("A pass whose target lost its colour or depth texture is refused by a check, opens no pass and reaches no GL call", "[client][render][window][gpu]") {
    bool destroyColor = true;
    SECTION("the colour texture is destroyed") {
        destroyColor = true;
    }
    SECTION("the depth texture is destroyed") {
        destroyColor = false;
    }

    std::error_code setupError;
    std::size_t firedBefore = 0;
    std::size_t firedAfterBegin = 0;
    std::size_t firedAfterEnd = 0;
    std::size_t firedAfterValidPass = 0;
    unsigned int error = GL_NO_ERROR;
    const TechEngineTests::AssertHandlerGuard asserts;
    runOnContext("Device lost texture test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        DeviceTriangleScene other;
        other.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error ? scene.error : other.error;
        if (setupError) {
            device.shutdown();
            return;
        }
        device.destroyTexture(destroyColor ? scene.color : scene.depth);

        TechEngine::RenderPassDescription pass;
        pass.target = scene.target;
        pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
        firedBefore = TechEngineTests::g_fired.size();
        device.beginRenderPass(pass);
        firedAfterBegin = TechEngineTests::g_fired.size();
        // No pass is open, so closing one is a misuse of its own.
        device.endRenderPass();
        firedAfterEnd = TechEngineTests::g_fired.size();

        TechEngine::RenderPassDescription valid = pass;
        valid.target = other.target;
        device.beginRenderPass(valid);
        device.endRenderPass();
        firedAfterValidPass = TechEngineTests::g_fired.size();

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    CHECK(firedAfterBegin == firedBefore + 1);
    CHECK(firedAfterEnd == firedAfterBegin + 1);
    CHECK(firedAfterValidPass == firedAfterEnd);
    CHECK(error == GL_NO_ERROR);
}

static void clearTarget(TechEngine::IRenderDevice& device, const TechEngine::RenderTargetHandle target, const TechEngine::RenderExtent extent, const std::array<float, 4>& color) {
    TechEngine::RenderPassDescription pass;
    pass.target = target;
    pass.extent = extent;
    pass.clearColor = color;
    device.beginRenderPass(pass);
    device.endRenderPass();
}

static bool allTexelsAre(const std::vector<float>& rgba, const std::array<float, 4>& color) {
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        if (rgba[i] != color[0] || rgba[i + 1] != color[1] || rgba[i + 2] != color[2] || rgba[i + 3] != color[3]) {
            return false;
        }
    }
    return !rgba.empty();
}

TEST_CASE("A level's extent halves per level and stops at one texel, and a cube has six faces", "[client][render]") {
    CHECK(TechEngine::getFaceCount(TechEngine::GpuTextureType::Texture2D) == 1);
    CHECK(TechEngine::getFaceCount(TechEngine::GpuTextureType::Cube) == 6);

    const TechEngine::RenderExtent base{256, 64};
    const TechEngine::RenderExtent level0 = TechEngine::getLevelExtent(base, 0);
    const TechEngine::RenderExtent level3 = TechEngine::getLevelExtent(base, 3);
    const TechEngine::RenderExtent level7 = TechEngine::getLevelExtent(base, 7);
    const TechEngine::RenderExtent level8 = TechEngine::getLevelExtent(base, 8);
    const TechEngine::RenderExtent odd = TechEngine::getLevelExtent(TechEngine::RenderExtent{7, 5}, 1);
    const TechEngine::RenderExtent pastIntBits = TechEngine::getLevelExtent(base, 64);
    CHECK((level0.width == 256 && level0.height == 64));
    CHECK((level3.width == 32 && level3.height == 8));
    CHECK((level7.width == 2 && level7.height == 1));
    CHECK((level8.width == 1 && level8.height == 1));
    CHECK((odd.width == 3 && odd.height == 2));
    CHECK((pastIntBits.width == 1 && pastIntBits.height == 1));
}

TEST_CASE("A render target names one face and one level of a cube, and a pass through it draws only that face and level", "[client][render][window][gpu]") {
    constexpr int SIZE = 8;
    constexpr int LEVELS = 4;
    constexpr std::uint32_t DRAWN_LEVEL = 1;
    constexpr std::uint32_t DRAWN_FACE = 2;
    constexpr std::array<float, 4> CLEARED{0.0F, 0.0F, 0.0F, 0.0F};
    constexpr std::array<float, 4> DRAWN{0.25F, 0.5F, 2.0F, 1.0F};
    std::error_code setupError;
    std::size_t firedAfterFittingPass = 99;
    std::size_t firedAfterFullSizePass = 99;
    std::vector<float> drawnFace(static_cast<std::size_t>(4 * 4 * 4));
    std::vector<float> neighbourFace(static_cast<std::size_t>(4 * 4 * 4));
    std::vector<float> levelAbove(static_cast<std::size_t>(SIZE * SIZE * 4));
    std::vector<float> levelBelow(static_cast<std::size_t>(2 * 2 * 4));
    std::vector<float> lastFaceLastLevel(4);
    std::vector<float> flatLevel(static_cast<std::size_t>(4 * 4 * 4));
    unsigned int error = GL_NO_ERROR;
    const TechEngineTests::AssertHandlerGuard asserts;
    runOnContext("Device cube target test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle cube;
        const std::error_code cubeError = device.createTexture({SIZE, SIZE, LEVELS, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureType::Cube}, cube);
        TechEngine::TextureHandle flat;
        const std::error_code flatError = device.createTexture({SIZE, SIZE, 2, TechEngine::GpuTextureFormat::Rgba16F}, flat);
        setupError = cubeError ? cubeError : flatError;
        if (setupError) {
            device.shutdown();
            return;
        }

        for (std::uint32_t level = 0; level < LEVELS; level++) {
            for (std::uint32_t face = 0; face < 6; face++) {
                TechEngine::RenderTargetHandle target;
                const std::error_code targetError = device.createRenderTarget({cube, TechEngine::TextureHandle{}, level, face}, target);
                if (targetError) {
                    setupError = targetError;
                    device.shutdown();
                    return;
                }
                clearTarget(device, target, TechEngine::getLevelExtent({SIZE, SIZE}, level), CLEARED);
                device.destroyRenderTarget(target);
            }
        }

        TechEngine::RenderTargetHandle drawnTarget;
        const std::error_code drawnError = device.createRenderTarget({cube, TechEngine::TextureHandle{}, DRAWN_LEVEL, DRAWN_FACE}, drawnTarget);
        TechEngine::RenderTargetHandle flatTarget;
        const std::error_code flatTargetError = device.createRenderTarget({flat, TechEngine::TextureHandle{}, 1, 0}, flatTarget);
        setupError = drawnError ? drawnError : flatTargetError;
        if (setupError) {
            device.shutdown();
            return;
        }
        clearTarget(device, drawnTarget, TechEngine::RenderExtent{4, 4}, DRAWN);
        firedAfterFittingPass = TechEngineTests::g_fired.size();
        TechEngine::RenderPassDescription fullSize;
        fullSize.target = drawnTarget;
        fullSize.extent = TechEngine::RenderExtent{SIZE, SIZE};
        fullSize.clearColor = CLEARED;
        device.beginRenderPass(fullSize);
        firedAfterFullSizePass = TechEngineTests::g_fired.size();
        clearTarget(device, flatTarget, TechEngine::RenderExtent{4, 4}, DRAWN);

        device.readTexture(cube, DRAWN_LEVEL, DRAWN_FACE, std::as_writable_bytes(std::span{drawnFace}));
        device.readTexture(cube, DRAWN_LEVEL, DRAWN_FACE + 1, std::as_writable_bytes(std::span{neighbourFace}));
        device.readTexture(cube, DRAWN_LEVEL - 1, DRAWN_FACE, std::as_writable_bytes(std::span{levelAbove}));
        device.readTexture(cube, DRAWN_LEVEL + 1, DRAWN_FACE, std::as_writable_bytes(std::span{levelBelow}));
        device.readTexture(cube, LEVELS - 1, 5, std::as_writable_bytes(std::span{lastFaceLastLevel}));
        device.readTexture(flat, 1, 0, std::as_writable_bytes(std::span{flatLevel}));

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    CHECK(firedAfterFittingPass == 0);
    CHECK(firedAfterFullSizePass == 1);
    CHECK(allTexelsAre(drawnFace, DRAWN));
    CHECK(allTexelsAre(neighbourFace, CLEARED));
    CHECK(allTexelsAre(levelAbove, CLEARED));
    CHECK(allTexelsAre(levelBelow, CLEARED));
    CHECK(allTexelsAre(lastFaceLastLevel, CLEARED));
    CHECK(allTexelsAre(flatLevel, DRAWN));
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A cube that is not square, or a target naming a level or face its texture lacks, is refused with InvalidRenderDescription and creates nothing", "[client][render][window][gpu]") {
    constexpr int SIZE = 8;
    std::error_code setupError;
    std::vector<std::error_code> refused;
    std::error_code levelDepthError;
    bool anyRefusedHandleSet = false;
    bool acceptedHandleSet = false;
    std::size_t before = 0;
    std::size_t after = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device cube description test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle cube;
        const std::error_code cubeError = device.createTexture({SIZE, SIZE, 2, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureType::Cube}, cube);
        TechEngine::TextureHandle depthCube;
        const std::error_code depthCubeError = device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Depth32F, TechEngine::GpuTextureType::Cube}, depthCube);
        TechEngine::TextureHandle flat;
        const std::error_code flatError = device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Rgba16F}, flat);
        TechEngine::TextureHandle fullDepth;
        const std::error_code fullDepthError = device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Depth32F}, fullDepth);
        TechEngine::TextureHandle levelDepth;
        const std::error_code levelDepthTextureError = device.createTexture({SIZE / 2, SIZE / 2, 1, TechEngine::GpuTextureFormat::Depth32F}, levelDepth);
        for (const std::error_code& step: {cubeError, depthCubeError, flatError, fullDepthError, levelDepthTextureError}) {
            if (step && !setupError) {
                setupError = step;
            }
        }
        if (setupError) {
            device.shutdown();
            return;
        }
        before = device.getLiveObjectCount();

        TechEngine::TextureHandle texture;
        refused.push_back(device.createTexture({SIZE, SIZE / 2, 1, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureType::Cube}, texture));
        anyRefusedHandleSet = anyRefusedHandleSet || texture.valid();

        TechEngine::RenderTargetHandle target;
        refused.push_back(device.createRenderTarget({cube, TechEngine::TextureHandle{}, 2, 0}, target));
        refused.push_back(device.createRenderTarget({cube, TechEngine::TextureHandle{}, 0, 6}, target));
        refused.push_back(device.createRenderTarget({flat, TechEngine::TextureHandle{}, 0, 1}, target));
        refused.push_back(device.createRenderTarget({flat, TechEngine::TextureHandle{}, 1, 0}, target));
        refused.push_back(device.createRenderTarget({cube, depthCube, 0, 0}, target));
        refused.push_back(device.createRenderTarget({cube, fullDepth, 1, 0}, target));
        anyRefusedHandleSet = anyRefusedHandleSet || target.valid();
        after = device.getLiveObjectCount();

        TechEngine::RenderTargetHandle levelTarget;
        levelDepthError = device.createRenderTarget({cube, levelDepth, 1, 3}, levelTarget);
        acceptedHandleSet = levelTarget.valid();

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(refused.size() == 7);
    for (const std::error_code& result: refused) {
        CHECK(result == TechEngine::ClientError::InvalidRenderDescription);
    }
    CHECK_FALSE(anyRefusedHandleSet);
    CHECK(after == before);
    CHECK(levelDepthError == std::error_code{});
    CHECK(acceptedHandleSet);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("Reading a level or face the texture lacks is caught by a check and writes nothing", "[client][render][window][gpu]") {
    constexpr int SIZE = 8;
    constexpr std::byte UNTOUCHED{0xAB};
    const std::size_t bytesPerPixel = TechEngine::getReadBytesPerPixel(TechEngine::GpuTextureFormat::Rgba16F);
    std::error_code setupError;
    std::vector<std::size_t> firedAfterEachRead;
    std::vector<std::byte> pastLevels(2 * 2 * bytesPerPixel, UNTOUCHED);
    std::vector<std::byte> pastCubeFaces(SIZE * SIZE * bytesPerPixel, UNTOUCHED);
    std::vector<std::byte> pastFlatFaces(SIZE * SIZE * bytesPerPixel, UNTOUCHED);
    unsigned int error = GL_NO_ERROR;
    const TechEngineTests::AssertHandlerGuard asserts;
    runOnContext("Device read range test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle cube;
        const std::error_code cubeError = device.createTexture({SIZE, SIZE, 2, TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureType::Cube}, cube);
        TechEngine::TextureHandle flat;
        const std::error_code flatError = device.createTexture({SIZE, SIZE, 1, TechEngine::GpuTextureFormat::Rgba16F}, flat);
        setupError = cubeError ? cubeError : flatError;
        if (setupError) {
            device.shutdown();
            return;
        }

        device.readTexture(cube, 2, 0, pastLevels);
        firedAfterEachRead.push_back(TechEngineTests::g_fired.size());
        device.readTexture(cube, 0, 6, pastCubeFaces);
        firedAfterEachRead.push_back(TechEngineTests::g_fired.size());
        device.readTexture(flat, 0, 1, pastFlatFaces);
        firedAfterEachRead.push_back(TechEngineTests::g_fired.size());

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(firedAfterEachRead.size() == 3);
    CHECK(firedAfterEachRead[0] == 1);
    CHECK(firedAfterEachRead[1] == 2);
    CHECK(firedAfterEachRead[2] == 3);
    const auto untouched = [&](const std::vector<std::byte>& bytes) {
        return std::all_of(bytes.begin(), bytes.end(), [&](const std::byte value) {
            return value == UNTOUCHED;
        });
    };
    CHECK(untouched(pastLevels));
    CHECK(untouched(pastCubeFaces));
    CHECK(untouched(pastFlatFaces));
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A cube in an asset format takes all six faces of a level in one update and is made resident", "[client][render][window][gpu]") {
    const TechEngineTests::AssertHandlerGuard guard;
    constexpr int SIZE = 8;
    constexpr int LEVELS = 2;
    constexpr std::size_t BC7_BLOCK_BYTES = 16;
    std::error_code createError;
    std::size_t checksAfterUpload = 99;
    std::size_t checksAfterOneFace = 99;
    bool resident = false;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device asset cube test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle cube;
        createError = device.createTexture({SIZE, SIZE, LEVELS, TechEngine::GpuTextureFormat::Bc7Srgb, TechEngine::GpuTextureType::Cube}, cube);
        if (!createError) {
            for (std::uint32_t level = 0; level < LEVELS; level++) {
                const int side = std::max(1, SIZE >> level);
                const std::size_t faceBlocks = static_cast<std::size_t>((side + 3) / 4) * static_cast<std::size_t>((side + 3) / 4);
                device.updateTexture(cube, level, std::vector<std::byte>(6 * faceBlocks * BC7_BLOCK_BYTES));
            }
            checksAfterUpload = TechEngineTests::g_fired.size();
            const std::size_t levelZeroFaceBlocks = static_cast<std::size_t>(SIZE / 4) * static_cast<std::size_t>(SIZE / 4);
            device.updateTexture(cube, 0, std::vector<std::byte>(levelZeroFaceBlocks * BC7_BLOCK_BYTES));
            checksAfterOneFace = TechEngineTests::g_fired.size();
            device.makeTextureResident(cube);
            const std::uint64_t handle = device.getBindlessHandle(cube);
            resident = handle != 0 && glIsTextureHandleResidentARB(handle) == GL_TRUE;
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(createError == std::error_code{});
    CHECK(checksAfterUpload == 0);
    CHECK(checksAfterOneFace == 1);
    CHECK(resident);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("Start turns on seamless filtering across a cube's faces", "[client][render][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Device seamless cube test") == std::error_code{});

    std::error_code startError;
    unsigned char seamless = GL_FALSE;
    {
        std::jthread owner([&] {
            TechEngine::GlRenderDevice device;
            startError = device.start(window);
            if (!startError) {
                seamless = glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS);
            }
            device.shutdown();
        });
    }

    REQUIRE(startError == std::error_code{});
    CHECK(seamless == GL_TRUE);
}

static constexpr const char* FULLSCREEN_VERTEX_SOURCE = R"(
    #version 460 core
    void main() {
        vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
        gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
    }
)";

static constexpr const char* SAMPLE_ID_FRAGMENT_SOURCE = R"(
    #version 460 core
    out vec4 color;
    void main() {
        color = vec4(float(gl_SampleID + 1) * 0.25, 0.0, 0.0, 1.0);
    }
)";

static constexpr const char* READ_SAMPLES_FRAGMENT_SOURCE = R"(
    #version 460 core
    #extension GL_ARB_bindless_texture : require
    layout(std430, binding = 0) readonly buffer Source {
        uvec2 image;
    };
    out vec4 color;
    void main() {
        sampler2DMS source = sampler2DMS(image);
        ivec2 texel = ivec2(gl_FragCoord.xy);
        color = vec4(texelFetch(source, texel, 0).r, texelFetch(source, texel, 1).r, texelFetch(source, texel, 2).r, texelFetch(source, texel, 3).r);
    }
)";

static TechEngine::TextureDescription sampledDescription(const TechEngine::GpuTextureFormat format, const int samples) {
    TechEngine::TextureDescription description{TARGET_SIZE, TARGET_SIZE, 1, format};
    description.samples = samples;
    return description;
}

static int samplesOf(const TechEngine::IRenderDevice& device, const TechEngine::TextureHandle texture) {
    int samples = 0;
    glGetTextureLevelParameteriv(static_cast<unsigned int>(device.getNativeTexture(texture)), 0, GL_TEXTURE_SAMPLES, &samples);
    return samples;
}

TEST_CASE("A 4x colour and depth target is created and cleared with no GL error, and GL holds four samples in each", "[client][render][window][gpu]") {
    std::error_code colorError;
    std::error_code depthError;
    std::error_code targetError;
    int colorSamples = 0;
    int depthSamples = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device multisampled target test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle color;
        TechEngine::TextureHandle depth;
        TechEngine::RenderTargetHandle target;
        colorError = device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, 4), color);
        depthError = device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Depth32F, 4), depth);
        if (!colorError && !depthError) {
            colorSamples = samplesOf(device, color);
            depthSamples = samplesOf(device, depth);
            targetError = device.createRenderTarget({color, depth}, target);
            if (!targetError) {
                clearTarget(device, target, TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE}, {0.25F, 0.5F, 2.0F, 1.0F});
            }
        }
        error = glGetError();
        device.shutdown();
    });

    REQUIRE(colorError == std::error_code{});
    REQUIRE(depthError == std::error_code{});
    CHECK(targetError == std::error_code{});
    CHECK(colorSamples == 4);
    CHECK(depthSamples == 4);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("The GL device supports 1 and 4 samples for the view formats, creates 2 and 8 exactly when it says it supports them, and refuses an unknown format with no GL error", "[client][render][window][gpu]") {
    constexpr std::array<TechEngine::GpuTextureFormat, 2> FORMATS{TechEngine::GpuTextureFormat::Rgba16F, TechEngine::GpuTextureFormat::Depth32F};
    constexpr std::array<int, 2> OPTIONAL_COUNTS{2, 8};
    std::array<bool, 2> supportsOne{};
    std::array<bool, 2> supportsFour{};
    std::array<std::array<bool, 2>, 2> supported{};
    std::array<std::array<std::error_code, 2>, 2> createErrors;
    std::error_code unknownError;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device sample count test", [&] {
        TechEngine::GlRenderDevice device;
        for (std::size_t format = 0; format < FORMATS.size(); format++) {
            supportsOne[format] = device.supportsSampleCount(FORMATS[format], 1);
            supportsFour[format] = device.supportsSampleCount(FORMATS[format], 4);
            for (std::size_t count = 0; count < OPTIONAL_COUNTS.size(); count++) {
                TechEngine::TextureHandle texture;
                supported[format][count] = device.supportsSampleCount(FORMATS[format], OPTIONAL_COUNTS[count]);
                createErrors[format][count] = device.createTexture(sampledDescription(FORMATS[format], OPTIONAL_COUNTS[count]), texture);
            }
        }
        TechEngine::TextureHandle unknown;
        unknownError = device.createTexture(sampledDescription(static_cast<TechEngine::GpuTextureFormat>(200), 4), unknown);
        error = glGetError();
        device.shutdown();
    });

    for (std::size_t format = 0; format < FORMATS.size(); format++) {
        CHECK(supportsOne[format]);
        CHECK(supportsFour[format]);
        for (std::size_t count = 0; count < OPTIONAL_COUNTS.size(); count++) {
            CAPTURE(format, OPTIONAL_COUNTS[count]);
            const std::error_code expected = supported[format][count] ? std::error_code{} : TechEngine::ClientError::InvalidRenderDescription;
            CHECK(createErrors[format][count] == expected);
        }
    }
    CHECK(unknownError == TechEngine::ClientError::InvalidRenderDescription);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A fragment pass reads every sample of a 4x texture through a bindless sampler2DMS", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::uint64_t handle = 0;
    std::vector<float> samples(static_cast<std::size_t>(TARGET_SIZE) * TARGET_SIZE * 4);
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device multisampled read test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::TextureHandle multisampled;
        TechEngine::TextureHandle output;
        TechEngine::RenderTargetHandle multisampledTarget;
        TechEngine::RenderTargetHandle outputTarget;
        TechEngine::ProgramHandle writeProgram;
        TechEngine::ProgramHandle readProgram;
        TechEngine::PipelineHandle writePipeline;
        TechEngine::PipelineHandle readPipeline;
        const auto step = [&](const std::error_code& stepError) {
            if (stepError && !setupError) {
                setupError = stepError;
            }
        };
        step(device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, 4), multisampled));
        step(device.createTexture(sampledDescription(TechEngine::GpuTextureFormat::Rgba16F, 1), output));
        step(device.createRenderTarget({multisampled}, multisampledTarget));
        step(device.createRenderTarget({output}, outputTarget));
        step(device.createProgram({FULLSCREEN_VERTEX_SOURCE, SAMPLE_ID_FRAGMENT_SOURCE}, writeProgram));
        step(device.createProgram({FULLSCREEN_VERTEX_SOURCE, READ_SAMPLES_FRAGMENT_SOURCE}, readProgram));
        TechEngine::PipelineDescription writeDescription;
        writeDescription.program = writeProgram;
        step(device.createPipeline(writeDescription, writePipeline));
        TechEngine::PipelineDescription readDescription;
        readDescription.program = readProgram;
        step(device.createPipeline(readDescription, readPipeline));
        if (setupError) {
            device.shutdown();
            return;
        }

        device.makeTextureResident(multisampled);
        handle = device.getBindlessHandle(multisampled);
        const std::array<std::uint64_t, 1> handles{handle};
        TechEngine::BufferHandle source;
        step(device.createBuffer({sizeof(handles), TechEngine::BufferUsage::Static, std::as_bytes(std::span{handles})}, source));
        if (setupError || handle == 0) {
            device.shutdown();
            return;
        }

        TechEngine::RenderPassDescription pass;
        pass.target = multisampledTarget;
        pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
        device.beginRenderPass(pass);
        device.bindPipeline(writePipeline);
        device.draw(3, 0);
        device.endRenderPass();

        pass.target = outputTarget;
        device.beginRenderPass(pass);
        device.bindPipeline(readPipeline);
        device.bindStorageBuffer(0, source, 0, sizeof(handles));
        device.draw(3, 0);
        device.endRenderPass();

        device.readTexture(output, 0, 0, std::as_writable_bytes(std::span{samples}));
        error = glGetError();
        device.shutdown();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(handle != 0);
    CHECK(allTexelsAre(samples, {0.25F, 0.5F, 0.75F, 1.0F}));
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("Every pipeline bind turns alpha-to-coverage on or off, so it never leaks into the next pipeline", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code coverageError;
    std::error_code plainError;
    std::array<unsigned char, 3> enabled{GL_FALSE, GL_TRUE, GL_FALSE};
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device alpha-to-coverage test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::PipelineDescription coverageDescription = scene.pipeline();
        coverageDescription.alphaToCoverage = true;
        TechEngine::PipelineHandle coverage;
        TechEngine::PipelineHandle plain;
        coverageError = device.createPipeline(coverageDescription, coverage);
        plainError = device.createPipeline(scene.pipeline(), plain);
        if (!setupError && !coverageError && !plainError) {
            TechEngine::RenderPassDescription pass;
            pass.target = scene.target;
            pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
            device.beginRenderPass(pass);
            device.bindPipeline(coverage);
            enabled[0] = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
            device.bindPipeline(plain);
            enabled[1] = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
            device.bindPipeline(coverage);
            enabled[2] = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
            device.endRenderPass();
        }
        error = glGetError();
        device.shutdown();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(coverageError == std::error_code{});
    REQUIRE(plainError == std::error_code{});
    CHECK(enabled[0] == GL_TRUE);
    CHECK(enabled[1] == GL_FALSE);
    CHECK(enabled[2] == GL_TRUE);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A pipeline that writes no colour writes only depth, and neither the next pass's clear nor the next pipeline keeps its colour mask", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    std::size_t blackAfterColorless = 0;
    std::size_t blueAfterClear = 0;
    std::size_t whiteBehindDepth = 0;
    std::size_t whiteAtDepth = 0;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device colour write test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;

        TechEngine::PipelineDescription colorlessDescription = scene.pipeline();
        colorlessDescription.depth = TechEngine::DepthState{true, true, TechEngine::CompareOp::Less};
        colorlessDescription.writesColor = false;
        TechEngine::PipelineDescription lessDescription = scene.pipeline();
        lessDescription.depth = TechEngine::DepthState{true, false, TechEngine::CompareOp::Less};
        TechEngine::PipelineDescription lessOrEqualDescription = scene.pipeline();
        lessOrEqualDescription.depth = TechEngine::DepthState{true, false, TechEngine::CompareOp::LessOrEqual};

        TechEngine::PipelineHandle colorless;
        TechEngine::PipelineHandle less;
        TechEngine::PipelineHandle lessOrEqual;
        const std::error_code colorlessError = device.createPipeline(colorlessDescription, colorless);
        const std::error_code lessError = device.createPipeline(lessDescription, less);
        const std::error_code lessOrEqualError = device.createPipeline(lessOrEqualDescription, lessOrEqual);
        pipelineError = colorlessError ? colorlessError : lessError ? lessError : lessOrEqualError;

        const auto drawTriangle = [&](const TechEngine::PipelineHandle pipeline) {
            device.bindPipeline(pipeline);
            device.bindVertexBuffer(0, scene.vertices, 0);
            device.bindIndexBuffer(scene.indices);
            device.drawIndexed(3, 0, 0);
        };
        if (!setupError && !pipelineError) {
            TechEngine::RenderPassDescription pass;
            pass.target = scene.target;
            pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
            pass.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            device.beginRenderPass(pass);
            drawTriangle(colorless);
            device.endRenderPass();
            blackAfterColorless = countPixels(scene.read(device), BLACK);

            pass.clearColor = {0.0F, 0.0F, 1.0F, 1.0F};
            pass.depthLoad = TechEngine::LoadAction::Load;
            device.beginRenderPass(pass);
            device.endRenderPass();
            blueAfterClear = countPixels(scene.read(device), BLUE);

            pass.colorLoad = TechEngine::LoadAction::Load;
            device.beginRenderPass(pass);
            drawTriangle(less);
            device.endRenderPass();
            whiteBehindDepth = countPixels(scene.read(device), WHITE);

            device.beginRenderPass(pass);
            drawTriangle(colorless);
            drawTriangle(lessOrEqual);
            device.endRenderPass();
            whiteAtDepth = countPixels(scene.read(device), WHITE);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(pipelineError == std::error_code{});
    const std::size_t total = static_cast<std::size_t>(TARGET_SIZE) * TARGET_SIZE;
    CHECK(blackAfterColorless == total);
    CHECK(blueAfterClear == total);
    CHECK(whiteBehindDepth == 0);
    CHECK(whiteAtDepth > 0);
    CHECK(whiteAtDepth < total);
    CHECK(error == GL_NO_ERROR);
}

// GL names no way to list its objects. Drivers hand names out from 1, so the few a case makes are found in this range.
// Pass glIsSampler, glIsTexture or glIsBuffer.
static std::size_t countObjects(const PFNGLISTEXTUREPROC isObject) {
    std::size_t count = 0;
    for (unsigned int name = 1; name <= 256; name++) {
        if (isObject(name) == GL_TRUE) {
            count++;
        }
    }
    return count;
}

TEST_CASE("The GL device creates one sampler object per sampler in use, keeps a texture's older handle resident, and deletes them all at shutdown", "[client][render][window][gpu][sampler]") {
    std::array<std::error_code, 2> createErrors;
    std::size_t atStart = 99;
    std::size_t afterShared = 0;
    std::size_t afterSwitch = 0;
    std::size_t afterReturn = 0;
    std::size_t afterShutdown = 99;
    std::uint64_t first = 0;
    std::uint64_t switched = 0;
    std::uint64_t returned = 0;
    bool firstStaysResident = false;
    bool switchedIsResident = false;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device sampler pool test", [&] {
        TechEngine::GlRenderDevice device;
        std::array<TechEngine::TextureHandle, 2> textures;
        atStart = countObjects(glIsSampler);
        for (std::size_t i = 0; i < textures.size(); i++) {
            createErrors[i] = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, textures[i]);
            if (!createErrors[i]) {
                device.makeTextureResident(textures[i]);
            }
        }
        if (!createErrors[0] && !createErrors[1]) {
            afterShared = countObjects(glIsSampler);
            first = device.getBindlessHandle(textures[0]);
            device.setTextureSampler(textures[0], TechEngine::GpuSampler{TechEngine::GpuTextureWrap::Clamp, TechEngine::GpuTextureWrap::Mirror, TechEngine::GpuTextureFilter::Nearest});
            switched = device.getBindlessHandle(textures[0]);
            afterSwitch = countObjects(glIsSampler);
            firstStaysResident = glIsTextureHandleResidentARB(first) == GL_TRUE;
            switchedIsResident = switched != 0 && glIsTextureHandleResidentARB(switched) == GL_TRUE;
            device.setTextureSampler(textures[0], TechEngine::GpuSampler{});
            returned = device.getBindlessHandle(textures[0]);
            afterReturn = countObjects(glIsSampler);
        }
        device.shutdown();
        afterShutdown = countObjects(glIsSampler);
        error = glGetError();
    });

    REQUIRE(createErrors[0] == std::error_code{});
    REQUIRE(createErrors[1] == std::error_code{});
    CHECK(atStart == 0);
    CHECK(afterShared == 1);
    CHECK(afterSwitch == 2);
    CHECK(afterReturn == 2);
    CHECK(switched != first);
    CHECK(returned == first);
    CHECK(firstStaysResident);
    CHECK(switchedIsResident);
    CHECK(afterShutdown == 0);
    CHECK(error == GL_NO_ERROR);
}

static PFNGLNAMEDBUFFERSTORAGEPROC g_originalBufferStorage = nullptr;

// GL refuses a size of 0, so the error the device reads is a real one.
static void GLAD_API_PTR refusedBufferStorage(const GLuint buffer, const GLsizeiptr, const void* data, const GLbitfield flags) {
    g_originalBufferStorage(buffer, 0, data, flags);
}

// Construct it on the context's thread after glad has loaded, or the load overwrites it.
struct RefusedBufferStorageScope {
    RefusedBufferStorageScope() {
        g_originalBufferStorage = glad_glNamedBufferStorage;
        glad_glNamedBufferStorage = refusedBufferStorage;
    }

    ~RefusedBufferStorageScope() {
        glad_glNamedBufferStorage = g_originalBufferStorage;
    }
};

static std::size_t countErrorLines(const TechEngineTests::LogCaptureGuard& logs) {
    const std::vector<TechEngine::StoredLogRecord> records = logs.getRecords();
    return static_cast<std::size_t>(std::ranges::count_if(records, [](const TechEngine::StoredLogRecord& record) {
        return record.level == TechEngine::Level::Error;
    }));
}

TEST_CASE("A texture larger than the GPU's maximum size returns GpuAllocationFailed and is logged by name, and leaves no object and no GL error", "[client][render][window][gpu]") {
    const TechEngineTests::LogCaptureGuard logs;
    std::array<TechEngine::TextureDescription, 3> descriptions;
    descriptions[0].debugName = "Oversized plain";
    descriptions[1].debugName = "Oversized multisampled";
    descriptions[1].samples = 4;
    descriptions[2].debugName = "Oversized cube";
    descriptions[2].type = TechEngine::GpuTextureType::Cube;
    std::array<std::error_code, 3> results;
    std::array<unsigned int, 3> errors{};
    bool anyHandleSet = false;
    std::size_t liveObjects = 99;
    std::size_t texturesBefore = 0;
    std::size_t texturesAfter = 99;
    std::error_code recoveredError;
    bool recovered = false;
    runOnContext("Device refused texture test", [&] {
        TechEngine::GlRenderDevice device;
        int maxSize = 0;
        int maxCubeSize = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
        glGetIntegerv(GL_MAX_CUBE_MAP_TEXTURE_SIZE, &maxCubeSize);
        texturesBefore = countObjects(glIsTexture);
        for (std::size_t i = 0; i < descriptions.size(); i++) {
            const bool isCube = descriptions[i].type == TechEngine::GpuTextureType::Cube;
            descriptions[i].width = isCube ? maxCubeSize + 1 : maxSize + 1;
            descriptions[i].height = isCube ? maxCubeSize + 1 : 1;
            descriptions[i].format = TechEngine::GpuTextureFormat::Rgba16F;
            TechEngine::TextureHandle texture;
            results[i] = device.createTexture(descriptions[i], texture);
            errors[i] = glGetError();
            anyHandleSet = anyHandleSet || texture.valid();
        }
        liveObjects = device.getLiveObjectCount();
        texturesAfter = countObjects(glIsTexture);

        TechEngine::TextureHandle texture;
        recoveredError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture);
        recovered = texture.valid();
        device.shutdown();
    });

    for (std::size_t i = 0; i < descriptions.size(); i++) {
        CAPTURE(descriptions[i].debugName);
        CHECK(results[i] == TechEngine::ClientError::GpuAllocationFailed);
        CHECK(errors[i] == GL_NO_ERROR);
        CHECK(logs.contains(descriptions[i].debugName));
    }
    CHECK(countErrorLines(logs) == descriptions.size());
    CHECK_FALSE(anyHandleSet);
    CHECK(liveObjects == 0);
    CHECK(texturesAfter == texturesBefore);
    CHECK(recoveredError == std::error_code{});
    CHECK(recovered);
}

TEST_CASE("A buffer the driver refuses returns GpuAllocationFailed and is logged by name, and leaves no object and no GL error", "[client][render][window][gpu]") {
    const TechEngineTests::LogCaptureGuard logs;
    std::error_code refusedError;
    std::error_code recoveredError;
    bool refusedHandleSet = false;
    bool recovered = false;
    std::size_t liveObjects = 99;
    std::size_t buffersBefore = 0;
    std::size_t buffersAfter = 99;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device refused buffer test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::BufferDescription description;
        description.size = 256;
        description.usage = TechEngine::BufferUsage::Dynamic;
        description.debugName = "Refused buffer";
        TechEngine::BufferHandle buffer;
        buffersBefore = countObjects(glIsBuffer);
        {
            const RefusedBufferStorageScope refused;
            refusedError = device.createBuffer(description, buffer);
        }
        error = glGetError();
        refusedHandleSet = buffer.valid();
        liveObjects = device.getLiveObjectCount();
        buffersAfter = countObjects(glIsBuffer);

        recoveredError = device.createBuffer(description, buffer);
        recovered = buffer.valid();
        device.shutdown();
    });

    CHECK(refusedError == TechEngine::ClientError::GpuAllocationFailed);
    CHECK(error == GL_NO_ERROR);
    CHECK(logs.contains("Refused buffer"));
    CHECK(countErrorLines(logs) == 1);
    CHECK_FALSE(refusedHandleSet);
    CHECK(liveObjects == 0);
    CHECK(buffersAfter == buffersBefore);
    CHECK(recoveredError == std::error_code{});
    CHECK(recovered);
}

TEST_CASE("A GL error raised before a creation is logged and dropped, and the creation succeeds", "[client][render][window][gpu]") {
    constexpr unsigned int NOT_A_CAPABILITY = 0xFFFF;
    const TechEngineTests::LogCaptureGuard logs;
    std::error_code bufferError;
    std::error_code textureError;
    std::size_t linesAfterBuffer = 0;
    std::size_t linesAfterTexture = 0;
    std::size_t linesAfterCleanCreation = 0;
    std::error_code cleanError;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device older error test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::BufferHandle buffer;
        glEnable(NOT_A_CAPABILITY);
        bufferError = device.createBuffer({256, TechEngine::BufferUsage::Dynamic, {}}, buffer);
        linesAfterBuffer = countErrorLines(logs);

        TechEngine::TextureHandle texture;
        glEnable(NOT_A_CAPABILITY);
        textureError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, texture);
        linesAfterTexture = countErrorLines(logs);

        TechEngine::TextureHandle clean;
        cleanError = device.createTexture({TARGET_SIZE, TARGET_SIZE, 1, TechEngine::GpuTextureFormat::Rgba8}, clean);
        linesAfterCleanCreation = countErrorLines(logs);
        device.shutdown();
        error = glGetError();
    });

    CHECK(bufferError == std::error_code{});
    CHECK(textureError == std::error_code{});
    CHECK(cleanError == std::error_code{});
    CHECK(linesAfterBuffer == 1);
    CHECK(linesAfterTexture == 2);
    CHECK(linesAfterCleanCreation == 2);
    CHECK(error == GL_NO_ERROR);
}

static constexpr std::uint32_t UNWRITTEN = 0xFFFFFFFF;

// Each group writes its own id at its own index, so a swapped axis or a wrong group count shows in the values.
static constexpr const char* GROUP_ID_COMPUTE_SOURCE = R"(
    #version 460 core
    layout(local_size_x = 1) in;
    layout(std430, binding = 2) writeonly buffer Values {
        uint values[];
    };
    void main() {
        uvec3 id = gl_WorkGroupID;
        uint index = id.x + gl_NumWorkGroups.x * (id.y + gl_NumWorkGroups.y * id.z);
        values[index] = id.x | (id.y << 8) | (id.z << 16);
    }
)";

static constexpr const char* DOUBLE_COMPUTE_SOURCE = R"(
    #version 460 core
    layout(local_size_x = 1) in;
    layout(std430, binding = 2) buffer Values {
        uint values[];
    };
    void main() {
        values[gl_WorkGroupID.x] = values[gl_WorkGroupID.x] * 2 + 1;
    }
)";

static constexpr const char* COMMAND_COMPUTE_SOURCE = R"(
    #version 460 core
    layout(local_size_x = 1) in;
    layout(std430, binding = 2) writeonly buffer Command {
        uint words[5];
    };
    void main() {
        words[0] = 3;
        words[1] = 1;
        words[2] = 0;
        words[3] = 0;
        words[4] = 0;
    }
)";

static std::error_code createValues(TechEngine::IRenderDevice& device, const std::vector<std::uint32_t>& values, TechEngine::BufferHandle& out) {
    return device.createBuffer({values.size() * sizeof(std::uint32_t), TechEngine::BufferUsage::Dynamic, std::as_bytes(std::span{values})}, out);
}

TEST_CASE("A compute shader writes a storage buffer, one value per group on each axis, and readBuffer returns the whole buffer or a range of it", "[client][render][window][gpu]") {
    constexpr std::uint32_t GROUPS_X = 2;
    constexpr std::uint32_t GROUPS_Y = 3;
    constexpr std::uint32_t GROUPS_Z = 4;
    constexpr std::size_t GROUPS = static_cast<std::size_t>(GROUPS_X) * GROUPS_Y * GROUPS_Z;
    constexpr std::size_t RANGE_START = 5;
    std::error_code programError;
    std::error_code bufferError;
    std::vector<std::uint32_t> values(GROUPS + 1, 0);
    std::array<std::uint32_t, 3> range{};
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device compute test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::ProgramHandle program;
        TechEngine::BufferHandle buffer;
        programError = device.createProgram({"", "", GROUP_ID_COMPUTE_SOURCE}, program);
        bufferError = createValues(device, std::vector<std::uint32_t>(GROUPS + 1, UNWRITTEN), buffer);
        if (!programError && !bufferError) {
            device.bindStorageBuffer(2, buffer, 0, values.size() * sizeof(std::uint32_t));
            device.beginComputePass({});
            device.dispatch(program, GROUPS_X, GROUPS_Y, GROUPS_Z);
            device.memoryBarrier();
            device.endComputePass();
            device.readBuffer(buffer, 0, std::as_writable_bytes(std::span{values}));
            device.readBuffer(buffer, RANGE_START * sizeof(std::uint32_t), std::as_writable_bytes(std::span{range}));
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(programError == std::error_code{});
    REQUIRE(bufferError == std::error_code{});
    std::size_t index = 0;
    for (std::uint32_t z = 0; z < GROUPS_Z; z++) {
        for (std::uint32_t y = 0; y < GROUPS_Y; y++) {
            for (std::uint32_t x = 0; x < GROUPS_X; x++) {
                CAPTURE(x, y, z);
                CHECK(values[index] == (x | (y << 8) | (z << 16)));
                index++;
            }
        }
    }
    CHECK(values[GROUPS] == UNWRITTEN);
    for (std::size_t i = 0; i < range.size(); i++) {
        CAPTURE(i);
        CHECK(range[i] == values[RANGE_START + i]);
    }
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("After a memory barrier, the next dispatch in the same pass reads what the one before it wrote", "[client][render][window][gpu]") {
    constexpr std::uint32_t COUNT = 256;
    std::error_code groupIdError;
    std::error_code doubleError;
    std::error_code bufferError;
    std::vector<std::uint32_t> values(COUNT, 0);
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device compute barrier test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::ProgramHandle groupId;
        TechEngine::ProgramHandle twice;
        TechEngine::BufferHandle buffer;
        groupIdError = device.createProgram({"", "", GROUP_ID_COMPUTE_SOURCE}, groupId);
        doubleError = device.createProgram({"", "", DOUBLE_COMPUTE_SOURCE}, twice);
        bufferError = createValues(device, std::vector<std::uint32_t>(COUNT, UNWRITTEN), buffer);
        if (!groupIdError && !doubleError && !bufferError) {
            device.bindStorageBuffer(2, buffer, 0, COUNT * sizeof(std::uint32_t));
            device.beginComputePass({});
            device.dispatch(groupId, COUNT, 1, 1);
            device.memoryBarrier();
            device.dispatch(twice, COUNT, 1, 1);
            device.memoryBarrier();
            device.dispatch(twice, COUNT, 1, 1);
            device.memoryBarrier();
            device.endComputePass();
            device.readBuffer(buffer, 0, std::as_writable_bytes(std::span{values}));
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(groupIdError == std::error_code{});
    REQUIRE(doubleError == std::error_code{});
    REQUIRE(bufferError == std::error_code{});
    for (std::uint32_t i = 0; i < COUNT; i++) {
        CAPTURE(i);
        CHECK(values[i] == i * 4 + 3);
    }
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A render pass after a compute pass draws from the indirect command that compute wrote", "[client][render][window][gpu]") {
    std::error_code setupError;
    std::error_code pipelineError;
    std::error_code programError;
    std::error_code bufferError;
    DevicePixel center;
    DevicePixel corner;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device compute command test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::PipelineHandle pipeline;
        pipelineError = device.createPipeline(scene.pipeline(), pipeline);
        TechEngine::ProgramHandle program;
        programError = device.createProgram({"", "", COMMAND_COMPUTE_SOURCE}, program);
        TechEngine::BufferHandle command;
        bufferError = createValues(device, std::vector<std::uint32_t>(5, 0), command);
        if (!setupError && !pipelineError && !programError && !bufferError) {
            device.bindStorageBuffer(2, command, 0, 5 * sizeof(std::uint32_t));
            device.beginComputePass({});
            device.dispatch(program, 1, 1, 1);
            device.memoryBarrier();
            device.endComputePass();

            TechEngine::RenderPassDescription pass;
            pass.target = scene.target;
            pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};
            pass.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            device.beginRenderPass(pass);
            device.bindPipeline(pipeline);
            device.bindVertexBuffer(0, scene.vertices, 0);
            device.bindIndexBuffer(scene.indices);
            device.drawIndexedIndirect(command, 0, 1);
            device.endRenderPass();
            const Image image = scene.read(device);
            center = pixelAt(image, TARGET_SIZE / 2, TARGET_SIZE / 2);
            corner = pixelAt(image, 0, 0);
        }
        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(pipelineError == std::error_code{});
    REQUIRE(programError == std::error_code{});
    REQUIRE(bufferError == std::error_code{});
    CHECK(center == WHITE);
    CHECK(corner == BLACK);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A refused dispatch or read fires one check, reaches no GL call and writes nothing", "[client][render][window][gpu]") {
    constexpr std::size_t COUNT = 4;
    std::error_code setupError;
    std::error_code computeError;
    std::error_code bufferError;
    std::vector<std::size_t> firedPerStep;
    std::vector<std::uint32_t> values(COUNT, 0);
    std::array<std::uint32_t, 2> untouched{UNWRITTEN, UNWRITTEN};
    unsigned int error = GL_NO_ERROR;
    const TechEngineTests::AssertHandlerGuard asserts;
    runOnContext("Device compute misuse test", [&] {
        TechEngine::GlRenderDevice device;
        DeviceTriangleScene scene;
        scene.create(device, WHITE_FRAGMENT_SOURCE);
        setupError = scene.error;
        TechEngine::ProgramHandle compute;
        computeError = device.createProgram({"", "", GROUP_ID_COMPUTE_SOURCE}, compute);
        TechEngine::BufferHandle buffer;
        bufferError = createValues(device, std::vector<std::uint32_t>(COUNT, UNWRITTEN), buffer);
        if (setupError || computeError || bufferError) {
            device.shutdown();
            return;
        }
        const auto step = [&](const auto& call) {
            const std::size_t before = TechEngineTests::g_fired.size();
            call();
            firedPerStep.push_back(TechEngineTests::g_fired.size() - before);
        };
        device.bindStorageBuffer(2, buffer, 0, COUNT * sizeof(std::uint32_t));
        TechEngine::RenderPassDescription pass;
        pass.target = scene.target;
        pass.extent = TechEngine::RenderExtent{TARGET_SIZE, TARGET_SIZE};

        step([&] {
            device.dispatch(compute, 1, 1, 1);
        });
        step([&] {
            device.memoryBarrier();
        });
        device.beginRenderPass(pass);
        step([&] {
            device.dispatch(compute, 1, 1, 1);
        });
        device.endRenderPass();
        device.beginComputePass({});
        step([&] {
            device.dispatch(scene.program, 1, 1, 1);
        });
        step([&] {
            device.dispatch(compute, 0, 1, 1);
        });
        step([&] {
            device.dispatch(compute, 1, TechEngine::MAX_DISPATCH_GROUPS + 1, 1);
        });
        device.endComputePass();
        step([&] {
            device.readBuffer(buffer, (COUNT - 1) * sizeof(std::uint32_t), std::as_writable_bytes(std::span{untouched}));
        });
        device.readBuffer(buffer, 0, std::as_writable_bytes(std::span{values}));

        device.shutdown();
        error = glGetError();
    });

    REQUIRE(setupError == std::error_code{});
    REQUIRE(computeError == std::error_code{});
    REQUIRE(bufferError == std::error_code{});
    CHECK(firedPerStep == std::vector<std::size_t>(7, 1));
    CHECK(TechEngineTests::g_fired.size() == 7);
    CHECK(values == std::vector<std::uint32_t>(COUNT, UNWRITTEN));
    CHECK(untouched == std::array<std::uint32_t, 2>{UNWRITTEN, UNWRITTEN});
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("A compute pass opens one debug group, named or not, and its end closes it", "[client][render][window][gpu]") {
    int depthBefore = -1;
    int depthInNamedPass = -1;
    int depthInUnnamedPass = -1;
    int depthAfter = -1;
    unsigned int error = GL_NO_ERROR;
    runOnContext("Device compute debug group test", [&] {
        TechEngine::GlRenderDevice device;
        TechEngine::ComputePassDescription pass;
        pass.debugName = "Named compute pass";
        glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthBefore);
        device.beginComputePass(pass);
        glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthInNamedPass);
        device.endComputePass();
        pass.debugName = {};
        device.beginComputePass(pass);
        glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthInUnnamedPass);
        device.endComputePass();
        glGetIntegerv(GL_DEBUG_GROUP_STACK_DEPTH, &depthAfter);
        device.shutdown();
        error = glGetError();
    });

    CHECK(depthInNamedPass == depthBefore + 1);
    CHECK(depthInUnnamedPass == depthBefore + 1);
    CHECK(depthAfter == depthBefore);
    CHECK(error == GL_NO_ERROR);
}
