#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/diagnostics/StoredLogRecord.hpp>
#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/client/render/ImGuiHook.hpp>
#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <render/ViewTargets.hpp>
#include <render/device/GlRenderDevice.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/NullRenderDevice.hpp>

#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <system_error>
#include <thread>
#include <vector>

using TechEngine::AntiAliasing;
using TechEngine::GlRenderDevice;
using TechEngine::ImGuiViewTexture;
using TechEngine::IRenderDevice;
using TechEngine::VIEW_TEXTURE_TOKEN_BIT;
using TechEngine::ViewRequest;
using TechEngine::ViewTarget;
using TechEngine::ViewTargets;

static constexpr std::uint64_t SCENE_TOKEN = VIEW_TEXTURE_TOKEN_BIT | 1;
static constexpr std::uint64_t GAME_TOKEN = VIEW_TEXTURE_TOKEN_BIT | 2;
// The HDR image, its depth and their target, then the display texture and its target.
static constexpr std::size_t OBJECTS_PER_VIEW = 5;
// The window's target has no display texture.
static constexpr std::size_t OBJECTS_PER_WINDOW = 3;

static PFNGLCHECKNAMEDFRAMEBUFFERSTATUSPROC g_originalFramebufferStatus = nullptr;
static int g_failingFramebufferChecks = 0;

static GLenum GLAD_API_PTR failingFramebufferStatus(const GLuint framebuffer, const GLenum target) {
    if (g_failingFramebufferChecks > 0) {
        g_failingFramebufferChecks--;
        return GL_FRAMEBUFFER_UNSUPPORTED;
    }
    return g_originalFramebufferStatus(framebuffer, target);
}

// Construct it on the context's thread after glad has loaded, or the load overwrites it.
struct FailingFramebufferScope {
    explicit FailingFramebufferScope(const int failures) {
        g_failingFramebufferChecks = failures;
        g_originalFramebufferStatus = glad_glCheckNamedFramebufferStatus;
        glad_glCheckNamedFramebufferStatus = failingFramebufferStatus;
    }

    ~FailingFramebufferScope() {
        glad_glCheckNamedFramebufferStatus = g_originalFramebufferStatus;
        g_failingFramebufferChecks = 0;
    }
};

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

static ViewRequest requestOf(const std::uint64_t token, const int width, const int height) {
    ViewRequest request;
    request.token = token;
    request.width = width;
    request.height = height;
    request.visible = true;
    return request;
}

template<typename Body>
static bool runWithTargets(const char* title, Body&& body) {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, title) == std::error_code{});
    return runOnContext(window, [&] {
        GlRenderDevice device;
        ViewTargets targets;
        targets.initialize(device);
        body(device, targets);
        targets.shutdown();
        device.shutdown();
    });
}

TEST_CASE("view targets create one target per sized request, at its size", "[client][render][view][window][gpu]") {
    std::error_code updateError;
    bool sceneFound = false;
    bool gameFound = false;
    int sceneWidth = 0;
    int sceneHeight = 0;
    int gameWidth = 0;
    int gameHeight = 0;
    std::size_t liveObjects = 0;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("View targets create test", [&](IRenderDevice& device, ViewTargets& targets) {
        const std::vector<ViewRequest> requests{requestOf(SCENE_TOKEN, 640, 360), requestOf(GAME_TOKEN, 320, 200)};
        updateError = targets.update(requests, AntiAliasing::Off);
        const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
        const ViewTarget* game = targets.findTarget(GAME_TOKEN);
        sceneFound = scene != nullptr && scene->hdrTarget.valid() && scene->displayTarget.valid();
        gameFound = game != nullptr && game->hdrTarget.valid() && game->displayTarget.valid();
        if (sceneFound && gameFound) {
            sceneWidth = scene->extent.width;
            sceneHeight = scene->extent.height;
            gameWidth = game->extent.width;
            gameHeight = game->extent.height;
        }
        liveObjects = device.getLiveObjectCount();
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK_FALSE(updateError);
    REQUIRE(sceneFound);
    REQUIRE(gameFound);
    CHECK(sceneWidth == 640);
    CHECK(sceneHeight == 360);
    CHECK(gameWidth == 320);
    CHECK(gameHeight == 200);
    CHECK(liveObjects == 2 * OBJECTS_PER_VIEW);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("view targets replace a resized view's target and keep an unchanged one", "[client][render][view][window][gpu]") {
    std::error_code beforeError;
    std::error_code afterError;
    bool found = false;
    bool unchangedKept = false;
    int resizedWidth = 0;
    int resizedHeight = 0;
    std::size_t liveObjects = 0;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("View targets resize test", [&](IRenderDevice& device, ViewTargets& targets) {
        const std::vector<ViewRequest> before{requestOf(SCENE_TOKEN, 640, 360), requestOf(GAME_TOKEN, 320, 200)};
        const std::vector<ViewRequest> after{requestOf(SCENE_TOKEN, 800, 450), requestOf(GAME_TOKEN, 320, 200)};
        beforeError = targets.update(before, AntiAliasing::Off);
        const ViewTarget* gameBefore = targets.findTarget(GAME_TOKEN);
        const TechEngine::RenderTargetHandle gameTargetBefore = gameBefore != nullptr ? gameBefore->displayTarget : TechEngine::RenderTargetHandle{};

        afterError = targets.update(after, AntiAliasing::Off);
        const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
        const ViewTarget* game = targets.findTarget(GAME_TOKEN);
        found = gameBefore != nullptr && scene != nullptr && game != nullptr;
        if (!found) {
            return;
        }
        resizedWidth = scene->extent.width;
        resizedHeight = scene->extent.height;
        unchangedKept = game->displayTarget == gameTargetBefore;
        liveObjects = device.getLiveObjectCount();
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK_FALSE(beforeError);
    CHECK_FALSE(afterError);
    REQUIRE(found);
    CHECK(resizedWidth == 800);
    CHECK(resizedHeight == 450);
    CHECK(unchangedKept);
    CHECK(liveObjects == 2 * OBJECTS_PER_VIEW);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("view targets free a view that is no longer requested, and a zero-size view has none", "[client][render][view][window][gpu]") {
    std::error_code updateError;
    bool sceneGone = false;
    bool gameKept = false;
    bool zeroWidthHasNone = false;
    bool zeroHeightHasNone = false;
    std::size_t afterRemoval = 0;
    std::size_t afterZero = 0;
    std::size_t afterShutdown = 1;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("View targets removal test", [&](IRenderDevice& device, ViewTargets& targets) {
        const std::vector<ViewRequest> both{requestOf(SCENE_TOKEN, 640, 360), requestOf(GAME_TOKEN, 320, 200)};
        const std::vector<ViewRequest> gameOnly{requestOf(GAME_TOKEN, 320, 200)};
        const std::vector<ViewRequest> zeroWidth{requestOf(SCENE_TOKEN, 0, 360), requestOf(GAME_TOKEN, 320, 200)};
        const std::vector<ViewRequest> zeroHeight{requestOf(SCENE_TOKEN, 640, 0), requestOf(GAME_TOKEN, 320, 200)};
        const std::error_code bothError = targets.update(both, AntiAliasing::Off);
        const std::error_code gameOnlyError = targets.update(gameOnly, AntiAliasing::Off);
        sceneGone = targets.findTarget(SCENE_TOKEN) == nullptr;
        gameKept = targets.findTarget(GAME_TOKEN) != nullptr;
        afterRemoval = device.getLiveObjectCount();

        const std::error_code zeroWidthError = targets.update(zeroWidth, AntiAliasing::Off);
        zeroWidthHasNone = targets.findTarget(SCENE_TOKEN) == nullptr;
        const std::error_code zeroHeightError = targets.update(zeroHeight, AntiAliasing::Off);
        updateError = bothError ? bothError : (gameOnlyError ? gameOnlyError : (zeroWidthError ? zeroWidthError : zeroHeightError));
        zeroHeightHasNone = targets.findTarget(SCENE_TOKEN) == nullptr;
        afterZero = device.getLiveObjectCount();

        targets.shutdown();
        afterShutdown = device.getLiveObjectCount();
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK_FALSE(updateError);
    CHECK(sceneGone);
    CHECK(gameKept);
    CHECK(afterRemoval == OBJECTS_PER_VIEW);
    CHECK(zeroWidthHasNone);
    CHECK(zeroHeightHasNone);
    CHECK(afterZero == OBJECTS_PER_VIEW);
    CHECK(afterShutdown == 0);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("view targets name each target's display texture for ImGui by its token", "[client][render][view][window][gpu]") {
    std::vector<ImGuiViewTexture> textures{ImGuiViewTexture{7, 7}};
    std::vector<ImGuiViewTexture> empty{ImGuiViewTexture{7, 7}};
    std::error_code updateError;
    bool found = false;
    std::uint64_t sceneColor = 0;
    std::uint64_t gameColor = 0;
    const bool loaded = runWithTargets("View targets ImGui test", [&](IRenderDevice& device, ViewTargets& targets) {
        targets.collectImGuiTextures(empty);

        const std::vector<ViewRequest> requests{requestOf(SCENE_TOKEN, 64, 64), requestOf(GAME_TOKEN, 32, 32)};
        updateError = targets.update(requests, AntiAliasing::Off);
        targets.collectImGuiTextures(textures);
        const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
        const ViewTarget* game = targets.findTarget(GAME_TOKEN);
        found = scene != nullptr && game != nullptr;
        if (!found) {
            return;
        }
        sceneColor = device.getNativeTexture(scene->displayColor);
        gameColor = device.getNativeTexture(game->displayColor);
    });

    REQUIRE(loaded);
    CHECK_FALSE(updateError);
    REQUIRE(found);
    CHECK(empty.empty());
    REQUIRE(textures.size() == 2);
    CHECK(sceneColor != 0);
    CHECK(gameColor != 0);
    CHECK(sceneColor != gameColor);
    for (const ImGuiViewTexture& texture: textures) {
        CHECK((texture.token == SCENE_TOKEN || texture.token == GAME_TOKEN));
        const std::uint64_t expected = texture.token == SCENE_TOKEN ? sceneColor : gameColor;
        CHECK(texture.nativeTexture == expected);
    }
    const bool distinctTokens = textures[0].token != textures[1].token;
    CHECK(distinctTokens);
}

TEST_CASE("view targets build every view they can when one fails, return the failure, and retry it on the next update", "[client][render][view][window][gpu]") {
    std::error_code firstError;
    std::error_code retryError;
    std::error_code resizeError;
    bool sceneMissing = false;
    bool gameBuilt = false;
    bool sceneRetried = false;
    bool gameDropped = false;
    bool sceneKept = false;
    std::size_t afterFailure = 0;
    std::size_t afterResizeFailure = 0;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("View targets failure test", [&](IRenderDevice& device, ViewTargets& targets) {
        const std::vector<ViewRequest> both{requestOf(SCENE_TOKEN, 64, 64), requestOf(GAME_TOKEN, 32, 32)};
        const std::vector<ViewRequest> gameResized{requestOf(SCENE_TOKEN, 64, 64), requestOf(GAME_TOKEN, 48, 48)};
        {
            const FailingFramebufferScope failing{1};
            firstError = targets.update(both, AntiAliasing::Off);
        }
        sceneMissing = targets.findTarget(SCENE_TOKEN) == nullptr;
        gameBuilt = targets.findTarget(GAME_TOKEN) != nullptr;
        afterFailure = device.getLiveObjectCount();

        retryError = targets.update(both, AntiAliasing::Off);
        sceneRetried = targets.findTarget(SCENE_TOKEN) != nullptr;

        {
            const FailingFramebufferScope failing{1};
            resizeError = targets.update(gameResized, AntiAliasing::Off);
        }
        gameDropped = targets.findTarget(GAME_TOKEN) == nullptr;
        sceneKept = targets.findTarget(SCENE_TOKEN) != nullptr;
        afterResizeFailure = device.getLiveObjectCount();
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK(firstError == TechEngine::ClientError::IncompleteRenderTarget);
    CHECK(sceneMissing);
    CHECK(gameBuilt);
    CHECK(afterFailure == OBJECTS_PER_VIEW);
    CHECK_FALSE(retryError);
    CHECK(sceneRetried);
    CHECK(resizeError == TechEngine::ClientError::IncompleteRenderTarget);
    CHECK(gameDropped);
    CHECK(sceneKept);
    CHECK(afterResizeFailure == OBJECTS_PER_VIEW);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("view targets name no ImGui texture and shut down quietly before they are initialized", "[client][view]") {
    ViewTargets targets;
    std::vector<ImGuiViewTexture> textures{ImGuiViewTexture{SCENE_TOKEN, 7}};

    targets.collectImGuiTextures(textures);
    targets.shutdown();

    CHECK(textures.empty());
    CHECK(targets.findTarget(SCENE_TOKEN) == nullptr);
    CHECK(targets.getWindowTarget() == nullptr);
}

static int internalFormatOf(const IRenderDevice& device, const TechEngine::TextureHandle texture) {
    int format = 0;
    glGetTextureLevelParameteriv(static_cast<GLuint>(device.getNativeTexture(texture)), 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
    return format;
}

TEST_CASE("a view's target draws into a resident Rgba16F image with a depth, and shows an Rgba8 display texture of the same size", "[client][render][view][window][gpu]") {
    std::error_code updateError;
    bool found = false;
    int hdrFormat = 0;
    int depthFormat = 0;
    int displayFormat = 0;
    std::uint64_t hdrHandle = 0;
    int displayWidth = 0;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("View targets formats test", [&](IRenderDevice& device, ViewTargets& targets) {
        updateError = targets.update(std::vector<ViewRequest>{requestOf(SCENE_TOKEN, 96, 48)}, AntiAliasing::Off);
        const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
        found = scene != nullptr;
        if (!found) {
            return;
        }
        hdrFormat = internalFormatOf(device, scene->hdrColor);
        depthFormat = internalFormatOf(device, scene->depth);
        displayFormat = internalFormatOf(device, scene->displayColor);
        hdrHandle = device.getBindlessHandle(scene->hdrColor);
        glGetTextureLevelParameteriv(static_cast<GLuint>(device.getNativeTexture(scene->displayColor)), 0, GL_TEXTURE_WIDTH, &displayWidth);
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK_FALSE(updateError);
    REQUIRE(found);
    CHECK(hdrFormat == GL_RGBA16F);
    CHECK(depthFormat == GL_DEPTH_COMPONENT32F);
    CHECK(displayFormat == GL_RGBA8);
    CHECK(hdrHandle != 0);
    CHECK(displayWidth == 96);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("the window's target has an image and a depth but no display texture, follows the window's size, and a zero size frees it", "[client][render][view][window][gpu]") {
    std::error_code firstError;
    std::error_code sameError;
    std::error_code resizedError;
    std::error_code zeroError;
    bool built = false;
    bool noDisplay = false;
    bool keptWhenUnchanged = false;
    int resizedWidth = 0;
    bool freedAtZero = false;
    bool rebuilt = false;
    std::size_t afterBuild = 0;
    std::size_t afterZero = 1;
    std::size_t afterShutdown = 1;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("Window target test", [&](IRenderDevice& device, ViewTargets& targets) {
        firstError = targets.updateWindowTarget(TechEngine::RenderExtent{320, 240}, AntiAliasing::Off);
        const ViewTarget* window = targets.getWindowTarget();
        built = window != nullptr && window->hdrTarget.valid() && window->depth.valid();
        if (!built) {
            return;
        }
        noDisplay = !window->displayColor.valid() && !window->displayTarget.valid();
        afterBuild = device.getLiveObjectCount();
        const TechEngine::RenderTargetHandle before = window->hdrTarget;

        sameError = targets.updateWindowTarget(TechEngine::RenderExtent{320, 240}, AntiAliasing::Off);
        keptWhenUnchanged = targets.getWindowTarget() != nullptr && targets.getWindowTarget()->hdrTarget == before;

        resizedError = targets.updateWindowTarget(TechEngine::RenderExtent{640, 360}, AntiAliasing::Off);
        resizedWidth = targets.getWindowTarget() != nullptr ? targets.getWindowTarget()->extent.width : 0;

        zeroError = targets.updateWindowTarget(TechEngine::RenderExtent{0, 360}, AntiAliasing::Off);
        freedAtZero = targets.getWindowTarget() == nullptr;
        afterZero = device.getLiveObjectCount();

        const std::error_code rebuildError = targets.updateWindowTarget(TechEngine::RenderExtent{320, 240}, AntiAliasing::Off);
        rebuilt = !rebuildError && targets.getWindowTarget() != nullptr;
        targets.shutdown();
        afterShutdown = device.getLiveObjectCount();
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK_FALSE(firstError);
    REQUIRE(built);
    CHECK(noDisplay);
    CHECK(afterBuild == OBJECTS_PER_WINDOW);
    CHECK_FALSE(sameError);
    CHECK(keptWhenUnchanged);
    CHECK_FALSE(resizedError);
    CHECK(resizedWidth == 640);
    CHECK_FALSE(zeroError);
    CHECK(freedAtZero);
    CHECK(afterZero == 0);
    CHECK(rebuilt);
    CHECK(afterShutdown == 0);
    CHECK(error == GL_NO_ERROR);
}

TEST_CASE("the sample count is the smallest the device supports at or above the setting's, or its largest when none is", "[client][view]") {
    constexpr std::array<int, 4> ALL_COUNTS{1, 2, 4, 8};
    CHECK(ViewTargets::selectSamples(AntiAliasing::Off, ALL_COUNTS) == 1);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa2x, ALL_COUNTS) == 2);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa4x, ALL_COUNTS) == 4);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa8x, ALL_COUNTS) == 8);

    constexpr std::array<int, 2> LAVAPIPE_COUNTS{1, 4};
    CHECK(ViewTargets::selectSamples(AntiAliasing::Off, LAVAPIPE_COUNTS) == 1);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa2x, LAVAPIPE_COUNTS) == 4);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa4x, LAVAPIPE_COUNTS) == 4);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa8x, LAVAPIPE_COUNTS) == 4);

    constexpr std::array<int, 2> FAR_APART_COUNTS{1, 8};
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa2x, FAR_APART_COUNTS) == 8);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa4x, FAR_APART_COUNTS) == 8);

    constexpr std::array<int, 1> SINGLE_COUNT{1};
    CHECK(ViewTargets::selectSamples(AntiAliasing::Off, SINGLE_COUNT) == 1);
    CHECK(ViewTargets::selectSamples(AntiAliasing::Msaa8x, SINGLE_COUNT) == 1);
}

TEST_CASE("every view's target and the window's are built at the setting's count, kept while it is unchanged and rebuilt when it changes", "[client][view]") {
    struct Step {
        AntiAliasing antiAliasing;
        int samples;
    };
    constexpr std::array<Step, 5> STEPS{Step{AntiAliasing::Msaa4x, 4}, Step{AntiAliasing::Msaa8x, 8}, Step{AntiAliasing::Msaa2x, 2}, Step{AntiAliasing::Off, 1}, Step{AntiAliasing::Msaa4x, 4}};
    constexpr TechEngine::RenderExtent WINDOW_EXTENT{320, 240};
    const std::vector<ViewRequest> requests{requestOf(SCENE_TOKEN, 64, 32), requestOf(GAME_TOKEN, 32, 32)};
    TechEngine::NullRenderDevice device;
    ViewTargets targets;
    targets.initialize(device);

    TechEngine::RenderTargetHandle previousScene;
    TechEngine::RenderTargetHandle previousWindow;
    for (const Step& step: STEPS) {
        CAPTURE(step.samples);
        REQUIRE(targets.update(requests, step.antiAliasing) == std::error_code{});
        REQUIRE(targets.updateWindowTarget(WINDOW_EXTENT, step.antiAliasing) == std::error_code{});
        const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
        const ViewTarget* game = targets.findTarget(GAME_TOKEN);
        const ViewTarget* window = targets.getWindowTarget();
        REQUIRE(scene != nullptr);
        REQUIRE(game != nullptr);
        REQUIRE(window != nullptr);
        CHECK(scene->samples == step.samples);
        CHECK(game->samples == step.samples);
        CHECK(window->samples == step.samples);
        CHECK(scene->extent.width == 64);
        CHECK(window->extent.width == 320);
        CHECK_FALSE(scene->hdrTarget == previousScene);
        CHECK_FALSE(window->hdrTarget == previousWindow);
        CHECK(device.getLiveObjectCount() == 2 * OBJECTS_PER_VIEW + OBJECTS_PER_WINDOW);
        previousScene = scene->hdrTarget;
        previousWindow = window->hdrTarget;

        REQUIRE(targets.update(requests, step.antiAliasing) == std::error_code{});
        REQUIRE(targets.updateWindowTarget(WINDOW_EXTENT, step.antiAliasing) == std::error_code{});
        REQUIRE(targets.findTarget(SCENE_TOKEN) != nullptr);
        REQUIRE(targets.getWindowTarget() != nullptr);
        CHECK(targets.findTarget(SCENE_TOKEN)->hdrTarget == previousScene);
        CHECK(targets.getWindowTarget()->hdrTarget == previousWindow);
    }

    targets.shutdown();
    CHECK(device.getLiveObjectCount() == 0);
    device.shutdown();
}

TEST_CASE("a view that previews an anti-aliasing is built at its count while the other view and the window keep the setting's, and ending the preview returns it to the setting", "[client][view]") {
    constexpr TechEngine::RenderExtent WINDOW_EXTENT{320, 240};
    const std::vector<ViewRequest> plain{requestOf(SCENE_TOKEN, 64, 32), requestOf(GAME_TOKEN, 32, 32)};
    TechEngine::NullRenderDevice device;
    ViewTargets targets;
    targets.initialize(device);
    REQUIRE(targets.updateWindowTarget(WINDOW_EXTENT, AntiAliasing::Msaa4x) == std::error_code{});
    REQUIRE(targets.update(plain, AntiAliasing::Msaa4x) == std::error_code{});
    REQUIRE(targets.findTarget(GAME_TOKEN) != nullptr);
    const TechEngine::RenderTargetHandle gameTarget = targets.findTarget(GAME_TOKEN)->hdrTarget;

    struct Preview {
        AntiAliasing antiAliasing;
        int samples;
    };
    constexpr std::array<Preview, 4> PREVIEWS{Preview{AntiAliasing::Off, 1}, Preview{AntiAliasing::Msaa8x, 8}, Preview{AntiAliasing::Msaa2x, 2}, Preview{AntiAliasing::Msaa4x, 4}};
    std::vector<ViewRequest> previewing = plain;
    previewing[0].overridesAntiAliasing = true;
    for (const Preview& preview: PREVIEWS) {
        CAPTURE(preview.samples);
        previewing[0].antiAliasing = preview.antiAliasing;
        REQUIRE(targets.update(previewing, AntiAliasing::Msaa4x) == std::error_code{});
        REQUIRE(targets.findTarget(SCENE_TOKEN) != nullptr);
        REQUIRE(targets.findTarget(GAME_TOKEN) != nullptr);
        REQUIRE(targets.getWindowTarget() != nullptr);
        CHECK(targets.findTarget(SCENE_TOKEN)->samples == preview.samples);
        CHECK(targets.findTarget(GAME_TOKEN)->samples == 4);
        CHECK(targets.findTarget(GAME_TOKEN)->hdrTarget == gameTarget);
        CHECK(targets.getWindowTarget()->samples == 4);
        CHECK(device.getLiveObjectCount() == 2 * OBJECTS_PER_VIEW + OBJECTS_PER_WINDOW);
    }

    previewing[0].antiAliasing = AntiAliasing::Off;
    REQUIRE(targets.update(previewing, AntiAliasing::Msaa4x) == std::error_code{});
    REQUIRE(targets.findTarget(SCENE_TOKEN) != nullptr);
    const TechEngine::RenderTargetHandle previewTarget = targets.findTarget(SCENE_TOKEN)->hdrTarget;
    REQUIRE(targets.update(previewing, AntiAliasing::Msaa8x) == std::error_code{});
    REQUIRE(targets.findTarget(SCENE_TOKEN) != nullptr);
    REQUIRE(targets.findTarget(GAME_TOKEN) != nullptr);
    CHECK(targets.findTarget(SCENE_TOKEN)->samples == 1);
    CHECK(targets.findTarget(SCENE_TOKEN)->hdrTarget == previewTarget);
    CHECK(targets.findTarget(GAME_TOKEN)->samples == 8);

    previewing[0].overridesAntiAliasing = false;
    REQUIRE(targets.update(previewing, AntiAliasing::Msaa8x) == std::error_code{});
    REQUIRE(targets.findTarget(SCENE_TOKEN) != nullptr);
    CHECK(targets.findTarget(SCENE_TOKEN)->samples == 8);

    targets.shutdown();
    CHECK(device.getLiveObjectCount() == 0);
    device.shutdown();
}

TEST_CASE("a multisampled view's image and depth cannot be read back, and its display texture can", "[client][view]") {
    constexpr int SIZE = 16;
    std::vector<std::byte> depthPixels(static_cast<std::size_t>(SIZE) * SIZE * 4);
    std::vector<std::byte> hdrPixels(static_cast<std::size_t>(SIZE) * SIZE * 16);
    std::vector<std::byte> displayPixels(static_cast<std::size_t>(SIZE) * SIZE * 4);
    TechEngine::NullRenderDevice device;
    ViewTargets targets;
    targets.initialize(device);
    REQUIRE(targets.update(std::vector<ViewRequest>{requestOf(SCENE_TOKEN, SIZE, SIZE)}, AntiAliasing::Msaa4x) == std::error_code{});
    const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
    REQUIRE(scene != nullptr);

    std::size_t afterDisplay = 0;
    std::size_t afterHdr = 0;
    std::size_t afterDepth = 0;
    {
        const TechEngineTests::AssertHandlerGuard asserts;
        device.readTexture(scene->displayColor, 0, 0, displayPixels);
        afterDisplay = TechEngineTests::g_fired.size();
        device.readTexture(scene->hdrColor, 0, 0, hdrPixels);
        afterHdr = TechEngineTests::g_fired.size();
        device.readTexture(scene->depth, 0, 0, depthPixels);
        afterDepth = TechEngineTests::g_fired.size();
    }
    CHECK(afterDisplay == 0);
    CHECK(afterHdr == 1);
    CHECK(afterDepth == 2);

    targets.shutdown();
    device.shutdown();
}

static int samplesOf(const IRenderDevice& device, const TechEngine::TextureHandle texture) {
    int samples = 0;
    glGetTextureLevelParameteriv(static_cast<GLuint>(device.getNativeTexture(texture)), 0, GL_TEXTURE_SAMPLES, &samples);
    return samples;
}

TEST_CASE("at MSAA 4x GL holds four samples in the view's image and depth and in the window's, and the display texture is not multisampled", "[client][render][view][window][gpu]") {
    std::error_code viewError;
    std::error_code windowError;
    bool found = false;
    int hdrSamples = 0;
    int depthSamples = 0;
    int displaySamples = -1;
    int windowSamples = 0;
    std::uint64_t hdrHandle = 0;
    unsigned int error = GL_NO_ERROR;
    const bool loaded = runWithTargets("View targets multisample test", [&](IRenderDevice& device, ViewTargets& targets) {
        viewError = targets.update(std::vector<ViewRequest>{requestOf(SCENE_TOKEN, 96, 48)}, AntiAliasing::Msaa4x);
        windowError = targets.updateWindowTarget(TechEngine::RenderExtent{320, 240}, AntiAliasing::Msaa4x);
        const ViewTarget* scene = targets.findTarget(SCENE_TOKEN);
        const ViewTarget* window = targets.getWindowTarget();
        found = scene != nullptr && window != nullptr;
        if (!found) {
            return;
        }
        hdrSamples = samplesOf(device, scene->hdrColor);
        depthSamples = samplesOf(device, scene->depth);
        displaySamples = samplesOf(device, scene->displayColor);
        windowSamples = samplesOf(device, window->hdrColor);
        hdrHandle = device.getBindlessHandle(scene->hdrColor);
        error = glGetError();
    });

    REQUIRE(loaded);
    CHECK_FALSE(viewError);
    CHECK_FALSE(windowError);
    REQUIRE(found);
    CHECK(hdrSamples == 4);
    CHECK(depthSamples == 4);
    CHECK(displaySamples == 0);
    CHECK(windowSamples == 4);
    CHECK(hdrHandle != 0);
    CHECK(error == GL_NO_ERROR);
}

// CI's lavapipe has no 2x, so there this proves the warning; a GPU that has 2x proves only that nothing is logged.
TEST_CASE("a setting the GPU has no count for is warned about once, however many frames and targets ask for it, and a supported one never is", "[client][render][view][window][gpu]") {
    const TechEngineTests::LogCaptureGuard logs;
    bool supportsTwo = false;
    std::error_code updateError;
    const bool loaded = runWithTargets("View targets warning test", [&](IRenderDevice& device, ViewTargets& targets) {
        supportsTwo = device.supportsSampleCount(TechEngine::GpuTextureFormat::Rgba16F, 2) && device.supportsSampleCount(TechEngine::GpuTextureFormat::Depth32F, 2);
        const std::vector<ViewRequest> requests{requestOf(SCENE_TOKEN, 64, 64), requestOf(GAME_TOKEN, 32, 32)};
        for (const AntiAliasing antiAliasing: {AntiAliasing::Msaa4x, AntiAliasing::Msaa2x, AntiAliasing::Msaa2x, AntiAliasing::Off, AntiAliasing::Msaa2x}) {
            const std::error_code viewError = targets.update(requests, antiAliasing);
            const std::error_code windowError = targets.updateWindowTarget(TechEngine::RenderExtent{320, 240}, antiAliasing);
            if (viewError || windowError) {
                updateError = viewError ? viewError : windowError;
            }
        }
    });

    REQUIRE(loaded);
    CHECK_FALSE(updateError);
    std::size_t warnings = 0;
    for (const TechEngine::StoredLogRecord& record: logs.getRecords()) {
        if (record.level == TechEngine::Level::Warn) {
            warnings++;
        }
    }
    const std::size_t expected = supportsTwo ? 0 : 1;
    CHECK(warnings == expected);
}
