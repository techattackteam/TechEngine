#include <TechEngine/base/time/Clock.hpp>
#include <TechEngine/platform/input/InputBuffer.hpp>
#include <TechEngine/platform/window/Window.hpp>
#include <TechEngine/testing/WindowTerminateGuard.hpp>

#include <catch2/catch_test_macros.hpp>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <string_view>
#include <system_error>
#include <thread>

TEST_CASE("Window opens and closes on main without claiming the context", "[platform][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Window test") == std::error_code{});
    CHECK(glfwGetCurrentContext() == nullptr);
    CHECK_FALSE(window.shouldClose());
    CHECK(window.open(320, 240, "Duplicate open") == TechEngine::WindowError::AlreadyOpen);
    window.pollEvents();
    CHECK(glfwGetCurrentContext() == nullptr);
    window.close();
    CHECK(window.shouldClose());
    window.close();
    REQUIRE(window.open(320, 240, "Reopened window") == std::error_code{});
    CHECK(glfwGetCurrentContext() == nullptr);
}

TEST_CASE("Window exposes its native handle only while open", "[platform][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    CHECK(window.nativeWindow() == nullptr);
    REQUIRE(window.open(320, 240, "Native handle test") == std::error_code{});
    GLFWwindow* const native = window.nativeWindow();
    REQUIRE(native != nullptr);
    CHECK_FALSE(window.shouldClose());
    glfwSetWindowShouldClose(native, GLFW_TRUE);
    CHECK(window.shouldClose());
    window.close();
    CHECK(window.nativeWindow() == nullptr);
}

TEST_CASE("Window cancels a close request only while it is open", "[platform][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;

    window.cancelClose();
    CHECK(window.shouldClose());

    REQUIRE(window.open(320, 240, "Cancel close test") == std::error_code{});
    GLFWwindow* const native = window.nativeWindow();
    REQUIRE(native != nullptr);

    SECTION("a requested close is cleared and the window stays open") {
        glfwSetWindowShouldClose(native, GLFW_TRUE);
        REQUIRE(window.shouldClose());

        window.cancelClose();

        CHECK_FALSE(window.shouldClose());
        CHECK(window.nativeWindow() == native);
    }

    SECTION("a cancel with no close requested changes nothing") {
        window.cancelClose();

        CHECK_FALSE(window.shouldClose());
    }

    SECTION("a second close request after a cancel is seen again") {
        glfwSetWindowShouldClose(native, GLFW_TRUE);
        window.cancelClose();
        glfwSetWindowShouldClose(native, GLFW_TRUE);

        CHECK(window.shouldClose());
    }

    SECTION("a closed window stays closed after a cancel") {
        window.close();

        window.cancelClose();

        CHECK(window.shouldClose());
        CHECK(window.nativeWindow() == nullptr);
    }
}

TEST_CASE("GLFW grows and frees its blocks through the allocator Window installs", "[platform][window]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    // glfwInit allocates the built-in gamepad mapping table, so every mapping that parses and
    // has an unseen GUID grows that table through the reallocate callback. A mapping that fails
    // to parse raises an error and never reaches it, which is what the error check rules out.
    glfwGetError(nullptr);
    CHECK(glfwUpdateGamepadMappings("74656368656e67696e65000000000001,TechEngine test pad,a:b0,") == GLFW_TRUE);
    CHECK(glfwUpdateGamepadMappings("74656368656e67696e65000000000002,TechEngine test pad,a:b0,b:b1,") == GLFW_TRUE);
    CHECK(glfwGetError(nullptr) == GLFW_NO_ERROR);
}

TEST_CASE("Window releases a context on its owning worker", "[platform][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Context test") == std::error_code{});
    bool claimed = false;
    bool released = false;
    {
        std::jthread worker([&] {
            window.makeContextCurrent();
            claimed = glfwGetCurrentContext() != nullptr;
            window.releaseContext();
            released = glfwGetCurrentContext() == nullptr;
        });
    }
    CHECK(claimed);
    CHECK(released);
    CHECK(glfwGetCurrentContext() == nullptr);
}

TEST_CASE("Window title uses the supplied string view and buffers swap on the context owner", "[platform][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Original title") == std::error_code{});

    GLFWwindow* nativeWindow = nullptr;
    int swapError = GLFW_NO_ERROR;
    {
        std::jthread worker([&] {
            window.makeContextCurrent();
            nativeWindow = glfwGetCurrentContext();
            if (nativeWindow != nullptr) {
                glfwGetError(nullptr);
                window.swapBuffers();
                swapError = glfwGetError(nullptr);
            }
            window.releaseContext();
        });
    }
    REQUIRE(nativeWindow != nullptr);
    CHECK(swapError == GLFW_NO_ERROR);

    constexpr std::string_view title = "Updated title trailing text";
    window.setTitle(title.substr(0, 13));
    const char* actualTitle = glfwGetWindowTitle(nativeWindow);
    REQUIRE(actualTitle != nullptr);
    CHECK(std::string_view{actualTitle} == "Updated title");
    window.close();
    window.setTitle("Closed window");
    CHECK(window.shouldClose());
}

TEST_CASE("Window publishes framebuffer pixels and callback changes to the render thread", "[platform][window][framebuffer][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    CHECK(window.framebufferSize().width == 0);
    CHECK(window.framebufferSize().height == 0);
    REQUIRE(window.open(320, 240, "Framebuffer size test") == std::error_code{});

    GLFWwindow* nativeWindow = nullptr;
    TechEngine::FramebufferSize observed;
    {
        std::jthread worker([&] {
            window.makeContextCurrent();
            nativeWindow = glfwGetCurrentContext();
            observed = window.framebufferSize();
            window.releaseContext();
        });
    }
    REQUIRE(nativeWindow != nullptr);
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(nativeWindow, &width, &height);
    CHECK(observed.width == width);
    CHECK(observed.height == height);
    CHECK(glfwGetCurrentContext() == nullptr);

    const GLFWframebuffersizefun callback = glfwSetFramebufferSizeCallback(nativeWindow, nullptr);
    REQUIRE(callback != nullptr);
    glfwSetFramebufferSizeCallback(nativeWindow, callback);
    callback(nativeWindow, 640, 360);
    {
        std::jthread worker([&] {
            observed = window.framebufferSize();
        });
    }
    CHECK(observed.width == 640);
    CHECK(observed.height == 360);

    callback(nativeWindow, 1, 2);
    std::barrier start{2};
    bool coherent = true;
    {
        std::jthread worker([&] {
            start.arrive_and_wait();
            for (int i = 0; i < 20000; i++) {
                const TechEngine::FramebufferSize size = window.framebufferSize();
                if (size.width <= 0 || size.height != size.width * 2) {
                    coherent = false;
                }
            }
        });
        start.arrive_and_wait();
        for (int i = 1; i <= 20000; i++) {
            callback(nativeWindow, i, i * 2);
        }
    }
    CHECK(coherent);
    CHECK(window.framebufferSize().width == 20000);
    CHECK(window.framebufferSize().height == 40000);
    callback(nativeWindow, 0, 0);
    CHECK(window.framebufferSize().width == 0);
    CHECK(window.framebufferSize().height == 0);
    callback(nativeWindow, 800, 600);
    CHECK(window.framebufferSize().width == 800);
    CHECK(window.framebufferSize().height == 600);
    CHECK(glfwGetCurrentContext() == nullptr);
    window.close();
    CHECK(window.framebufferSize().width == 0);
    CHECK(window.framebufferSize().height == 0);
    REQUIRE(window.open(160, 120, "Reopened framebuffer test") == std::error_code{});
    CHECK(window.framebufferSize().width > 0);
    CHECK(window.framebufferSize().height > 0);
}

TEST_CASE("Window event waiting returns when another thread posts an empty event", "[platform][window][gpu]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize() == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Wait test") == std::error_code{});
    window.waitEvents(0.0);

    std::atomic<bool> posted = false;
    const auto started = std::chrono::steady_clock::now();
    std::jthread waker([&posted] {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        posted = true;
        TechEngine::Window::postEmptyEvent();
    });
    while (!posted.load()) {
        window.waitEvents(30.0);
    }
    waker.join();
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds{10});
}

struct GlfwInputCallbacks {
    GLFWkeyfun key = nullptr;
    GLFWmousebuttonfun button = nullptr;
    GLFWcursorposfun cursor = nullptr;
    GLFWwindowfocusfun focus = nullptr;
};

static GlfwInputCallbacks takeInputCallbacks(GLFWwindow* nativeWindow) {
    return GlfwInputCallbacks{
        .key = glfwSetKeyCallback(nativeWindow, nullptr),
        .button = glfwSetMouseButtonCallback(nativeWindow, nullptr),
        .cursor = glfwSetCursorPosCallback(nativeWindow, nullptr),
        .focus = glfwSetWindowFocusCallback(nativeWindow, nullptr),
    };
}

struct InputWindowFixture {
    TechEngineTests::WindowTerminateGuard scope;
    const TechEngine::Clock clock;
    TechEngine::InputBuffer input{clock};
    TechEngine::Window window;
    GLFWwindow* nativeWindow = nullptr;
    GlfwInputCallbacks callbacks;

    explicit InputWindowFixture(std::string_view title, const TechEngine::WindowPlatform platform = TechEngine::WindowPlatform::Native) {
        REQUIRE(TechEngine::Window::initialize(platform) == std::error_code{});
        REQUIRE(window.open(320, 240, title) == std::error_code{});
        nativeWindow = window.nativeWindow();
        REQUIRE(nativeWindow != nullptr);
        callbacks = takeInputCallbacks(nativeWindow);
        window.setInputBuffer(&input);
    }
};

TEST_CASE("Window callbacks publish input into the attached buffer", "[platform][window][input][gpu]") {
    InputWindowFixture env{"Input test"};
    REQUIRE(env.callbacks.key != nullptr);
    REQUIRE(env.callbacks.button != nullptr);
    REQUIRE(env.callbacks.cursor != nullptr);
    REQUIRE(env.callbacks.focus != nullptr);

    env.callbacks.focus(env.nativeWindow, GLFW_TRUE);
    env.callbacks.cursor(env.nativeWindow, 10.0, 10.0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_REPEAT, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    env.callbacks.cursor(env.nativeWindow, 13.0, 6.0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_RELEASE, 0);

    TechEngine::InputFrame frame;
    env.input.consume(frame);
    REQUIRE(frame.events.size() == 5);
    CHECK(frame.events[0].kind == TechEngine::InputKind::Focus);
    CHECK(frame.events[0].pressed);
    CHECK(frame.events[1].kind == TechEngine::InputKind::Key);
    CHECK(frame.events[1].key == TechEngine::Key::W);
    CHECK(frame.events[1].pressed);
    CHECK(frame.events[2].kind == TechEngine::InputKind::Button);
    CHECK(frame.events[2].button == TechEngine::MouseButton::Left);
    CHECK(frame.events[2].pressed);
    CHECK(frame.events[3].kind == TechEngine::InputKind::Motion);
    CHECK(frame.events[3].x == 3.0);
    CHECK(frame.events[3].y == -4.0);
    CHECK(frame.events[4].kind == TechEngine::InputKind::Key);
    CHECK(frame.events[4].key == TechEngine::Key::W);
    CHECK_FALSE(frame.events[4].pressed);
    CHECK_FALSE(frame.held.isHeld(TechEngine::Key::W));
    CHECK(frame.held.isHeld(TechEngine::MouseButton::Left));
    CHECK(env.input.presentationState().lookX == 3.0);
}

TEST_CASE("Window translates known controls and drops unknown ones before the buffer", "[platform][window][input][gpu]") {
    InputWindowFixture env{"Unknown input test"};

    env.callbacks.focus(env.nativeWindow, GLFW_TRUE);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_UNKNOWN, 0, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_LAST + 1, 0, GLFW_PRESS, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_LAST + 1, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_KP_EQUAL, 0, GLFW_PRESS, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_8, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_UNKNOWN, 0, GLFW_RELEASE, 0);

    TechEngine::InputFrame frame;
    env.input.consume(frame);
    REQUIRE(frame.events.size() == 3);
    CHECK(frame.events[0].kind == TechEngine::InputKind::Focus);
    CHECK(frame.events[0].pressed);
    CHECK(frame.events[1].kind == TechEngine::InputKind::Key);
    CHECK(frame.events[1].key == TechEngine::Key::KeypadEqual);
    CHECK(frame.events[2].kind == TechEngine::InputKind::Button);
    CHECK(frame.events[2].button == TechEngine::MouseButton::Extra5);
    CHECK(frame.events[1].sequence == 3);
    CHECK(frame.events[2].sequence == 4);
    CHECK(frame.held.keys.count() == 1);
    CHECK(frame.held.buttons.count() == 1);
    CHECK(frame.held.isHeld(TechEngine::Key::KeypadEqual));
    CHECK(frame.held.isHeld(TechEngine::MouseButton::Extra5));
    CHECK(env.input.presentationState().sequence == frame.events[2].sequence);
}

TEST_CASE("Window keeps press and release order and never turns GLFW repeat into a press", "[platform][window][input][gpu]") {
    InputWindowFixture env{"Input order test"};

    env.callbacks.focus(env.nativeWindow, GLFW_TRUE);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_S, 0, GLFW_REPEAT, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_REPEAT, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_A, 0, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_REPEAT, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_RIGHT, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_RELEASE, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_A, 0, GLFW_REPEAT, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_RIGHT, GLFW_RELEASE, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_A, 0, GLFW_RELEASE, 0);

    TechEngine::InputFrame frame;
    env.input.consume(frame);
    REQUIRE(frame.events.size() == 7);
    CHECK(frame.events[0].kind == TechEngine::InputKind::Focus);
    CHECK(frame.events[0].pressed);
    CHECK(frame.events[1].key == TechEngine::Key::W);
    CHECK(frame.events[1].pressed);
    CHECK(frame.events[2].key == TechEngine::Key::A);
    CHECK(frame.events[2].pressed);
    CHECK(frame.events[3].kind == TechEngine::InputKind::Button);
    CHECK(frame.events[3].button == TechEngine::MouseButton::Right);
    CHECK(frame.events[3].pressed);
    CHECK(frame.events[4].key == TechEngine::Key::W);
    CHECK_FALSE(frame.events[4].pressed);
    CHECK(frame.events[5].kind == TechEngine::InputKind::Button);
    CHECK_FALSE(frame.events[5].pressed);
    CHECK(frame.events[6].key == TechEngine::Key::A);
    CHECK_FALSE(frame.events[6].pressed);
    for (std::size_t i = 1; i < frame.events.size(); i++) {
        CHECK(frame.events[i - 1].sequence < frame.events[i].sequence);
    }
    CHECK_FALSE(frame.held.isHeld(TechEngine::Key::S));
    CHECK(frame.held.keys.none());
    CHECK(frame.held.buttons.none());
}

TEST_CASE("Window translated controls reach the presentation copy without a simulation consume", "[platform][window][input][gpu]") {
    InputWindowFixture env{"Presentation input test"};

    env.callbacks.focus(env.nativeWindow, GLFW_TRUE);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_PRESS, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_MIDDLE, GLFW_PRESS, 0);
    CHECK(env.input.presentationState().isHeld(TechEngine::Key::W));
    CHECK(env.input.presentationState().isHeld(TechEngine::MouseButton::Middle));

    TechEngine::InputFrame frame;
    env.input.consume(frame);
    REQUIRE(frame.held.isHeld(TechEngine::Key::W));

    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_RELEASE, 0);
    CHECK_FALSE(env.input.presentationState().isHeld(TechEngine::Key::W));
    CHECK(env.input.presentationState().isHeld(TechEngine::MouseButton::Middle));
    CHECK(frame.held.isHeld(TechEngine::Key::W));

    env.input.consume(frame);
    CHECK_FALSE(frame.held.isHeld(TechEngine::Key::W));
    CHECK(frame.held.isHeld(TechEngine::MouseButton::Middle));
}

TEST_CASE("Window initialize selects its platform on every call", "[platform][window]") {
    {
        const TechEngineTests::WindowTerminateGuard scope;
        REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
        CHECK(glfwGetPlatform() == GLFW_PLATFORM_NULL);
    }
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Native) == std::error_code{});
    CHECK(glfwGetPlatform() != GLFW_PLATFORM_NULL);
}

TEST_CASE("Window opens and closes on the null platform with no client API", "[platform][window]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
    REQUIRE(glfwGetPlatform() == GLFW_PLATFORM_NULL);
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Null window test") == std::error_code{});
    GLFWwindow* const native = window.nativeWindow();
    REQUIRE(native != nullptr);
    CHECK(glfwGetWindowAttrib(native, GLFW_CLIENT_API) == GLFW_NO_API);
    CHECK(glfwGetCurrentContext() == nullptr);
    CHECK_FALSE(window.shouldClose());
    CHECK(window.open(320, 240, "Duplicate open") == TechEngine::WindowError::AlreadyOpen);
    window.pollEvents();
    window.waitEvents(0.0);
    CHECK_FALSE(window.shouldClose());

    window.close();
    CHECK(window.shouldClose());
    CHECK(window.nativeWindow() == nullptr);
    window.close();

    REQUIRE(window.open(320, 240, "Reopened null window") == std::error_code{});
    REQUIRE(window.nativeWindow() != nullptr);
    CHECK(glfwGetWindowAttrib(window.nativeWindow(), GLFW_CLIENT_API) == GLFW_NO_API);
    CHECK_FALSE(window.shouldClose());
}

TEST_CASE("Window on the null platform reports its framebuffer size and follows a resize", "[platform][window][framebuffer]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
    TechEngine::Window window;
    CHECK(window.framebufferSize().width == 0);
    CHECK(window.framebufferSize().height == 0);
    REQUIRE(window.open(320, 240, "Null framebuffer test") == std::error_code{});
    GLFWwindow* const native = window.nativeWindow();
    REQUIRE(native != nullptr);
    CHECK(window.framebufferSize().width == 320);
    CHECK(window.framebufferSize().height == 240);

    glfwSetWindowSize(native, 640, 360);
    TechEngine::FramebufferSize observed;
    {
        std::jthread worker([&] {
            observed = window.framebufferSize();
        });
    }
    CHECK(observed.width == 640);
    CHECK(observed.height == 360);

    window.close();
    CHECK(window.framebufferSize().width == 0);
    CHECK(window.framebufferSize().height == 0);
    REQUIRE(window.open(160, 120, "Reopened null framebuffer test") == std::error_code{});
    CHECK(window.framebufferSize().width == 160);
    CHECK(window.framebufferSize().height == 120);
}

TEST_CASE("Window on the null platform takes a title and a close request", "[platform][window]") {
    const TechEngineTests::WindowTerminateGuard scope;
    REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Original title") == std::error_code{});
    GLFWwindow* const native = window.nativeWindow();
    REQUIRE(native != nullptr);

    constexpr std::string_view title = "Updated title trailing text";
    window.setTitle(title.substr(0, 13));
    const char* actualTitle = glfwGetWindowTitle(native);
    REQUIRE(actualTitle != nullptr);
    CHECK(std::string_view{actualTitle} == "Updated title");

    glfwSetWindowShouldClose(native, GLFW_TRUE);
    CHECK(window.shouldClose());
    window.cancelClose();
    CHECK_FALSE(window.shouldClose());

    window.close();
    window.setTitle("Closed window");
    window.cancelClose();
    CHECK(window.shouldClose());
}

TEST_CASE("Window on the null platform publishes the focus changes GLFW reports", "[platform][window][input]") {
    const TechEngineTests::WindowTerminateGuard scope;
    const TechEngine::Clock clock;
    TechEngine::InputBuffer input{clock};
    REQUIRE(TechEngine::Window::initialize(TechEngine::WindowPlatform::Null) == std::error_code{});
    TechEngine::Window window;
    REQUIRE(window.open(320, 240, "Null focus test") == std::error_code{});
    GLFWwindow* const native = window.nativeWindow();
    REQUIRE(native != nullptr);
    window.setInputBuffer(&input);

    glfwHideWindow(native);
    glfwShowWindow(native);

    TechEngine::InputFrame frame;
    input.consume(frame);
    REQUIRE(frame.events.size() == 3);
    CHECK(frame.events[0].kind == TechEngine::InputKind::Focus);
    CHECK(frame.events[0].pressed);
    CHECK(frame.events[1].kind == TechEngine::InputKind::Focus);
    CHECK_FALSE(frame.events[1].pressed);
    CHECK(frame.events[2].kind == TechEngine::InputKind::Focus);
    CHECK(frame.events[2].pressed);
}

TEST_CASE("Window on the null platform feeds its input buffer", "[platform][window][input]") {
    InputWindowFixture env{"Null input test", TechEngine::WindowPlatform::Null};
    REQUIRE(env.callbacks.key != nullptr);
    REQUIRE(env.callbacks.button != nullptr);
    REQUIRE(env.callbacks.cursor != nullptr);
    REQUIRE(env.callbacks.focus != nullptr);

    env.callbacks.cursor(env.nativeWindow, 10.0, 10.0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_PRESS, 0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_REPEAT, 0);
    env.callbacks.button(env.nativeWindow, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    env.callbacks.cursor(env.nativeWindow, 13.0, 6.0);
    env.callbacks.key(env.nativeWindow, GLFW_KEY_W, 0, GLFW_RELEASE, 0);

    TechEngine::InputFrame frame;
    env.input.consume(frame);
    REQUIRE(frame.events.size() == 5);
    CHECK(frame.events[0].kind == TechEngine::InputKind::Focus);
    CHECK(frame.events[0].pressed);
    CHECK(frame.events[1].kind == TechEngine::InputKind::Key);
    CHECK(frame.events[1].key == TechEngine::Key::W);
    CHECK(frame.events[1].pressed);
    CHECK(frame.events[2].kind == TechEngine::InputKind::Button);
    CHECK(frame.events[2].button == TechEngine::MouseButton::Left);
    CHECK(frame.events[3].kind == TechEngine::InputKind::Motion);
    CHECK(frame.events[3].x == 3.0);
    CHECK(frame.events[3].y == -4.0);
    CHECK(frame.events[4].kind == TechEngine::InputKind::Key);
    CHECK_FALSE(frame.events[4].pressed);
    CHECK_FALSE(frame.held.isHeld(TechEngine::Key::W));
    CHECK(frame.held.isHeld(TechEngine::MouseButton::Left));
    CHECK(env.input.presentationState().lookX == 3.0);
}
