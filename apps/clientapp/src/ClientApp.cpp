#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/clientapp/ClientApp.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>

#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace TechEngine {
    ClientApp::ClientApp(const Role role, std::string title, const RenderBackend backend) : App(role), m_backend(backend), m_title(std::move(title)) {
    }

    void ClientApp::startClient(ImGuiHook* imguiHook) {
        const std::error_code startError = m_client.start(
            m_backend,
            m_engine,
            m_input,
            1280,
            720,
            m_title,
            [this] {
                requestStop();
            },
            imguiHook);
        if (startError) {
            throw std::runtime_error{"Failed to start the client session: " + startError.message()};
        }
    }

    void ClientApp::stopClient() {
        m_client.stop();
    }

    GLFWwindow* ClientApp::nativeWindow() const {
        return m_client.nativeWindow();
    }

    RenderBackend ClientApp::getRenderBackend() const {
        return m_backend;
    }

    void ClientApp::detachInput() {
        m_client.detachInput();
    }

    void ClientApp::cancelClose() {
        m_client.cancelClose();
    }

    void ClientApp::setTitle(std::string title) {
        if (title == m_title) {
            return;
        }
        m_title = std::move(title);
        m_client.setTitle(m_title);
    }

    void ClientApp::setViews(const std::span<const ViewRequest> views) {
        m_client.setViews(views);
    }

    std::error_code ClientApp::loadRendererSettings(const ResourceId id) {
        ResourceHandle<RendererSettings> handle;
        const std::error_code requestError = m_resources.request(id, handle);
        if (requestError) {
            return requestError;
        }

        const std::error_code phaseError = m_resources.runLoadingPhase();
        if (phaseError) {
            m_resources.release(handle);
            return phaseError;
        }

        m_rendererSettingsHandle = handle;
        return {};
    }

    void ClientApp::publishFrame(const Scene& scene, const SimulationContext& simulation) {
        // Before the packet is acquired, so an empty pool cannot hold an upload back.
        exchangeUploads();
        std::unique_ptr<FramePacket> packet = m_client.acquirePacket();
        if (packet == nullptr) {
            return;
        }
        packet->clearColor = {0.1F, 0.1F, 0.1F, 1.0F};
        packet->tick = simulation.tick;
        packet->tickTime = simulation.tickTime;
        packet->fixedDeltaTime = simulation.fixedDeltaTime;
        packet->timeline = simulation.timeline;
        packet->input = simulation.input.held;
        packet->sequence = m_packetSequence++;
        FrameExtractionOptions options;
        describeFrameExtraction(options);
        FrameExtraction::extractFramePacket(scene, options, m_warnedNoCamera, *packet);
        m_client.publish(std::move(packet));
    }

    void ClientApp::describeFrameExtraction(FrameExtractionOptions&) const {
    }

    void ClientApp::simulationShutdown() {
        // An app that publishes only on an edit has not collected what render finished since, and the
        // scene's release would leave every entry still waiting on an upload, with all it holds, unfreed.
        collectFinishedUploads();
        m_resources.release(m_rendererSettingsHandle);
        m_rendererSettingsHandle = {};
        App::simulationShutdown();
    }

    void ClientApp::mainThreadUpdate() {
        if (stopRequested()) {
            return;
        }
        const double waitTimeout = std::exchange(m_waitTimeout, 0.0);
        if (m_pollNextUpdate) {
            m_pollNextUpdate = false;
            TE_PROFILER_SCOPE("Main.PollEvents");
            m_client.pollEvents();
        } else if (waitTimeout > 0.0) {
            TE_PROFILER_SCOPE("Main.WaitEvents");
            m_client.waitEvents(waitTimeout);
        } else {
            TE_PROFILER_SCOPE("Main.WaitEvents");
            m_client.waitEvents();
        }
        if (m_client.failed()) {
            requestStop();
        }
    }

    void ClientApp::requestMainFrame(const double withinSeconds) {
        if (withinSeconds <= 0.0) {
            m_pollNextUpdate = true;
        } else if (m_waitTimeout <= 0.0 || withinSeconds < m_waitTimeout) {
            m_waitTimeout = withinSeconds;
        }
    }

    void ClientApp::wakeMainThread() {
        m_client.wakeMain();
    }

    bool ClientApp::renderTiming(RenderTiming& out) const {
        return m_client.renderTiming(out);
    }

    void ClientApp::shutdown() {
        stopClient();
        if (m_client.failed()) {
            throw std::runtime_error{"Render thread failed"};
        }
    }

    bool ClientApp::shouldClose() const {
        return m_client.shouldClose();
    }

    void ClientApp::exchangeUploads() {
        collectFinishedUploads();
        m_resources.drainFrees();
        m_resources.takeUploads(m_uploadRecords);
        m_client.sendUploads(m_uploadRecords);
    }

    void ClientApp::collectFinishedUploads() {
        m_client.takeFinishedUploads(m_finishedUploads);
        m_resources.finishUploads(m_finishedUploads);
    }
}
