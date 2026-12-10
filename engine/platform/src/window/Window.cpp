#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/platform/input/InputBuffer.hpp>
#include <TechEngine/platform/window/Window.hpp>

#include <window/GlfwControls.hpp>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <string>

namespace TechEngine {
    static constexpr char GLFW_MEMORY_POOL[] = "GLFW";

    static void logGlfwError(int code, const char* description) {
        TE_LOGGER_ERROR("GLFW error {0}: {1}", code, description);
    }

    static void* allocateGlfwMemory(std::size_t size, void*) {
        void* block = std::malloc(size);
        if (block != nullptr) {
            TE_PROFILER_ALLOC(block, size, GLFW_MEMORY_POOL);
        }
        return block;
    }

    static void* reallocateGlfwMemory(void* block, std::size_t size, void*) {
        void* resized = std::realloc(block, size);
        if (resized != nullptr) {
            TE_PROFILER_FREE(block, GLFW_MEMORY_POOL);
            TE_PROFILER_ALLOC(resized, size, GLFW_MEMORY_POOL);
        }
        return resized;
    }

    static void deallocateGlfwMemory(void* block, void*) {
        TE_PROFILER_FREE(block, GLFW_MEMORY_POOL);
        std::free(block);
    }

    Window::Window() = default;

    Window::~Window() {
        close();
    }

    std::error_code Window::initialize(const WindowPlatform platform) {
        const GLFWallocator allocator{.allocate = allocateGlfwMemory, .reallocate = reallocateGlfwMemory, .deallocate = deallocateGlfwMemory, .user = nullptr};
        glfwSetErrorCallback(logGlfwError);
        glfwInitAllocator(&allocator);
        glfwInitHint(GLFW_PLATFORM, platform == WindowPlatform::Native ? GLFW_ANY_PLATFORM : GLFW_PLATFORM_NULL);
        if (!glfwInit()) {
            return WindowError::PlatformInitFailed;
        }

        if (platform == WindowPlatform::Null) {
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        } else {
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__linux__)
            // zink, the only software driver that meets the renderer's GL floor, creates no context over GLX.
            glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
#endif
        }
        return {};
    }

    std::error_code Window::open(int width, int height, std::string_view const title) {
        if (m_window != nullptr) {
            return WindowError::AlreadyOpen;
        }
        if (width <= 0 || height <= 0) {
            return WindowError::InvalidSize;
        }
        const std::string windowTitle{title};
        m_window = glfwCreateWindow(width, height, windowTitle.c_str(), nullptr, nullptr);
        if (m_window == nullptr) {
            return WindowError::CreationFailed;
        }
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        glfwGetFramebufferSize(m_window, &framebufferWidth, &framebufferHeight);
        framebufferSizeCallback(framebufferWidth, framebufferHeight);
        glfwSetWindowUserPointer(m_window, this);

        glfwSetFramebufferSizeCallback(m_window, [](GLFWwindow* window, const int width, const int height) {
            static_cast<Window*>(glfwGetWindowUserPointer(window))->framebufferSizeCallback(width, height);
        });

        glfwSetKeyCallback(m_window, [](GLFWwindow* window, const int keyCode, int, const int action, int) {
            if (action == GLFW_PRESS || action == GLFW_RELEASE) {
                const Window& owner = *static_cast<Window*>(glfwGetWindowUserPointer(window));
                const Key key = translateGlfwKey(keyCode);
                if (key == Key::Unknown) {
                    return;
                }
                owner.publishInput(InputEvent{.kind = InputKind::Key, .key = key, .pressed = action == GLFW_PRESS});
            }
        });

        glfwSetMouseButtonCallback(m_window, [](GLFWwindow* window, const int button, const int action, int) {
            if (action == GLFW_PRESS || action == GLFW_RELEASE) {
                const Window& owner = *static_cast<Window*>(glfwGetWindowUserPointer(window));
                const MouseButton mouseButton = translateGlfwMouseButton(button);
                if (mouseButton == MouseButton::Unknown) {
                    return;
                }
                owner.publishInput(InputEvent{.kind = InputKind::Button, .button = mouseButton, .pressed = action == GLFW_PRESS});
            }
        });

        glfwSetCursorPosCallback(m_window, [](GLFWwindow* window, const double x, const double y) {
            static_cast<Window*>(glfwGetWindowUserPointer(window))->cursorPositionCallback(x, y);
        });
        glfwSetWindowFocusCallback(m_window, [](GLFWwindow* window, const int focused) {
            Window& owner = *static_cast<Window*>(glfwGetWindowUserPointer(window));
            owner.m_cursorKnown = false;
            owner.publishInput(InputEvent{.kind = InputKind::Focus, .pressed = focused != 0});
        });
        return {};
    }

    void Window::terminate() {
        glfwTerminate();
    }

    void Window::pollEvents() {
        glfwPollEvents();
    }

    void Window::waitEvents() {
        glfwWaitEvents();
    }

    void Window::waitEvents(const double timeoutSeconds) {
        if (std::isfinite(timeoutSeconds) && timeoutSeconds > 0.0) {
            glfwWaitEventsTimeout(timeoutSeconds);
        } else {
            glfwPollEvents();
        }
    }

    void Window::postEmptyEvent() {
        glfwPostEmptyEvent();
    }

    void Window::setInputBuffer(InputBuffer* input) {
        m_input = input;
        m_cursorKnown = false;
        if (m_window != nullptr) {
            publishInput(InputEvent{.kind = InputKind::Focus, .pressed = glfwGetWindowAttrib(m_window, GLFW_FOCUSED) != 0});
        }
    }

    void Window::setTitle(std::string_view title) {
        if (m_window != nullptr) {
            const std::string windowTitle{title};
            glfwSetWindowTitle(m_window, windowTitle.c_str());
        }
    }

    void Window::close() {
        m_cursorKnown = false;
        if (m_window != nullptr) {
            glfwDestroyWindow(m_window);
            m_window = nullptr;
        }
        framebufferSizeCallback(0, 0);
    }

    void Window::cancelClose() {
        if (m_window != nullptr) {
            glfwSetWindowShouldClose(m_window, false);
        }
    }

    bool Window::shouldClose() const {
        return m_window == nullptr || glfwWindowShouldClose(m_window) != 0;
    }

    FramebufferSize Window::framebufferSize() const {
        const std::lock_guard lock{m_framebufferMutex};
        return m_framebufferSize;
    }

    void Window::makeContextCurrent() const {
        glfwMakeContextCurrent(m_window);
    }

    void Window::releaseContext() {
        glfwMakeContextCurrent(nullptr);
    }

    void Window::swapBuffers() {
        glfwSwapBuffers(m_window);
    }

    void Window::setVSync(bool vsync) {
        glfwSwapInterval(vsync ? 1 : 0);
    }

    GlProcLoader Window::processLoader() const {
        return glfwGetProcAddress;
    }

    GLFWwindow* Window::nativeWindow() const {
        return m_window;
    }

    void Window::framebufferSizeCallback(int width, int height) {
        const std::lock_guard lock{m_framebufferMutex};
        m_framebufferSize = FramebufferSize{width, height};
    }

    void Window::cursorPositionCallback(const double x, const double y) {
        if (m_cursorKnown) {
            publishInput(InputEvent{.kind = InputKind::Motion, .x = x - m_cursorX, .y = y - m_cursorY});
        }
        m_cursorX = x;
        m_cursorY = y;
        m_cursorKnown = true;
    }

    void Window::publishInput(const InputEvent& event) const {
        if (m_input != nullptr) {
            m_input->publish(event);
        }
    }
}
