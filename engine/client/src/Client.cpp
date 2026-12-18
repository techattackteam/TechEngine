#include <TechEngine/client/Client.hpp>
#include <TechEngine/core/EngineContext.hpp>
#include <TechEngine/platform/window/Window.hpp>

#include <render/RenderThread.hpp>

#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace TechEngine {
    struct Client::State {
        Window window;
        RenderThread renderer;
        std::mutex wakeMutex;
        bool initialized = false;
        std::atomic<bool> active = false;
    };

    Client::Client() : m_state(std::make_unique<State>()) {
    }

    Client::~Client() {
        stop();
    }

    std::error_code Client::start(const RenderBackend backend, const EngineContext& engine, InputBuffer& input, int width, int height, std::string_view title, std::function<void()> onFailure, ImGuiHook* imguiHook) {
        {
            const std::lock_guard lock{m_state->wakeMutex};
            if (m_state->initialized) {
                return ClientError::AlreadyStarted;
            }
            const WindowPlatform platform = backend == RenderBackend::Null ? WindowPlatform::Null : WindowPlatform::Native;
            const std::error_code initializeError = Window::initialize(platform);
            if (initializeError) {
                return initializeError;
            }
            m_state->initialized = true;
        }
        try {
            const std::error_code openError = m_state->window.open(width, height, title);
            if (openError) {
                stop();
                return openError;
            }
            m_state->window.setInputBuffer(&input);
            if (!m_state->renderer.start(backend, engine.jobs, engine.clock, m_state->window, input, std::move(onFailure), imguiHook)) {
                stop();
                return ClientError::RendererStartFailed;
            }
        } catch (...) {
            stop();
            throw;
        }
        m_state->active.store(true);
        return {};
    }

    void Client::pollEvents() {
        if (m_state->active.load()) {
            m_state->window.pollEvents();
        }
    }

    void Client::waitEvents() {
        if (m_state->active.load()) {
            m_state->window.waitEvents();
        }
    }

    void Client::waitEvents(double timeoutSeconds) {
        if (m_state->active.load()) {
            m_state->window.waitEvents(timeoutSeconds);
        }
    }

    void Client::wakeMain() {
        const std::lock_guard lock{m_state->wakeMutex};
        if (m_state->initialized) {
            Window::postEmptyEvent();
        }
    }

    std::unique_ptr<FramePacket> Client::acquirePacket() const {
        return m_state->renderer.acquirePacket();
    }

    void Client::publish(std::unique_ptr<FramePacket> packet) const {
        m_state->renderer.publish(std::move(packet));
    }

    void Client::sendUploads(std::vector<ResourceUploadRecord>& records) const {
        m_state->renderer.sendUploads(records);
    }

    void Client::takeFinishedUploads(std::vector<FinishedUpload>& out) const {
        m_state->renderer.takeFinishedUploads(out);
    }

    void Client::setViews(const std::span<const ViewRequest> views) const {
        m_state->renderer.setViews(views);
    }

    bool Client::renderTiming(RenderTiming& out) const {
        if (!m_state->active.load()) {
            return false;
        }
        out = m_state->renderer.timing();
        return true;
    }

    void Client::setTitle(std::string_view title) const {
        m_state->window.setTitle(title);
    }

    void Client::setVSync(bool enabled) const {
        m_state->renderer.setVSync(enabled);
    }

    void Client::detachInput() {
        m_state->window.setInputBuffer(nullptr);
    }

    void Client::cancelClose() const {
        m_state->window.cancelClose();
    }

    bool Client::shouldClose() const {
        return !m_state->active.load() || m_state->window.shouldClose();
    }

    bool Client::failed() const {
        return m_state->renderer.completion().status == ThreadCompletionStatus::Failed;
    }

    GLFWwindow* Client::nativeWindow() const {
        return m_state->window.nativeWindow();
    }

    void Client::stop() {
        m_state->active.store(false);
        m_state->renderer.stop();
        const std::lock_guard lock{m_state->wakeMutex};
        m_state->window.setInputBuffer(nullptr);
        m_state->window.close();
        if (m_state->initialized) {
            Window::terminate();
            m_state->initialized = false;
        }
    }
}
